package cn.obd.recorder.field;

import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.MediaStore;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.UUID;
import java.util.function.Consumer;
import java.util.function.Supplier;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * The phone talks to the iCar 2S directly, the way the ESP32 would, and measures what the board needs to
 * know: Bluetooth names and characteristics, whether the firmware's init commands pass, which PIDs the
 * car answers, and how fast requests come back. Optional second part: keep logging live data while driving.
 *
 * Read-only: every command passes {@link ElmText#allowed} (firmware init, adapter info, Mode 01 only).
 * Logs and the report go to Download/GTI-2S/&lt;time&gt;/ so they can be pulled with adb or a file manager.
 * All Bluetooth and file work runs on one HandlerThread; {@link Ui} calls arrive on the main thread.
 */
public final class FieldRun {
    public interface Ui {
        void phase(String text);
        void line(String text);
        void done(FieldSummary s, List<FieldVerdict.Line> verdict, String folder);
        void live(String text);
        void ended(String why);
    }

    private static final UUID CCCD = uuid16(0x2902);
    private static final UUID NUS = UUID.fromString("6e400001-b5a3-f393-e0a9-e50e24dcca9e"),
            NUS_RX = UUID.fromString("6e400002-b5a3-f393-e0a9-e50e24dcca9e"),
            NUS_TX = UUID.fromString("6e400003-b5a3-f393-e0a9-e50e24dcca9e");
    /** PIDs for the speed tests and the drive log, in priority order; only the ones the car answered are used. */
    private static final int[] FAST = {0x0c, 0x0d, 0x0b, 0x11, 0x05, 0x0f, 0x04, 0x33, 0x49};
    private static final int[] DRIVE_FAST = {0x0c, 0x0b, 0x0d, 0x11}, DRIVE_SLOW = {0x05, 0x0f, 0x5c, 0x33, 0x42, 0x04, 0x49, 0x46};

    private final Context ctx;
    private final Ui ui;
    private final BluetoothDevice device;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final HandlerThread thread = new HandlerThread("gti-field");
    private final Handler h;
    private final String stamp, version;
    private final long t0 = SystemClock.elapsedRealtime();

    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic tx, rx;
    private boolean linkReady, initDone, stopped, testFinished, recording, logChunks = true, physical;
    private Runnable onReady, connectTimeout;
    private final StringBuilder buf = new StringBuilder();
    private Pending pending;
    private final ArrayDeque<Runnable> phases = new ArrayDeque<>();
    private OutputStream log;
    private String logName = "";

    final FieldSummary sum = new FieldSummary();
    private final JSONArray gattDump = new JSONArray(), reads = new JSONArray();

    // drive log
    private long driveStart, driveRequests, driveTimeouts, driveErrors, lastLive;
    private int driveCycle, driveFails;
    private final java.util.HashMap<Integer, Double> lastValue = new java.util.HashMap<>();

    private static final class Pending {
        final String cmd;
        final long sent;
        long first;
        int chunks;
        final Consumer<Reply> done;
        Runnable timeout;
        Pending(String cmd, long sent, Consumer<Reply> done) { this.cmd = cmd; this.sent = sent; this.done = done; }
    }

    static final class Reply {
        final String cmd, text;
        final long rtt;
        final boolean timedOut;
        Reply(String cmd, String text, long rtt, boolean timedOut) { this.cmd = cmd; this.text = text; this.rtt = rtt; this.timedOut = timedOut; }
    }

    public FieldRun(Context c, BluetoothDevice d, String name, int rssi, List<String> advertised, String version, Ui ui) {
        ctx = c.getApplicationContext();
        device = d;
        this.ui = ui;
        this.version = version;
        sum.deviceName = name == null ? "" : name;
        sum.address = d.getAddress();
        sum.rssi = rssi;
        sum.advertisedServices.addAll(advertised);
        stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(new Date());
        thread.start();
        h = new Handler(thread.getLooper());
    }

    public String folder() { return Environment.DIRECTORY_DOWNLOADS + "/GTI-2S/" + stamp; }

    /** About one minute: init, info, supported PIDs, one read each, four speed tests. Keeps the link open. */
    public void test() {
        h.post(() -> {
            if (recording || (pending != null)) return;
            stopped = false;
            testFinished = false;
            openLog("test-log.txt");
            log("test_start", "device", sum.deviceName, "address", sum.address, "rssi", sum.rssi);
            phases.clear();
            phases.add(this::phaseInit);
            phases.add(this::phaseInfo);
            phases.add(this::phaseSupport);
            phases.add(this::phaseReads);
            phases.add(() -> burst("single", "一次读一个（和微雪现在一样）", 15000, roundRobin(false), this::next));
            phases.add(this::phaseFast);
            phases.add(this::phaseCount1);
            phases.add(this::phaseMulti);
            phases.add(this::phaseEnd);
            ensureConnected(this::next);
        });
    }

    /** Log live data until stop(); reconnects by itself if the link drops. */
    public void record() {
        h.post(() -> {
            if (recording) return;
            stopped = false;
            recording = true;
            openLog("drive-" + new SimpleDateFormat("HHmmss", Locale.ROOT).format(new Date()) + ".txt");
            log("drive_start", "device", sum.deviceName, "address", sum.address);
            driveStart = now(); driveRequests = 0; driveTimeouts = 0; driveErrors = 0; driveCycle = 0; driveFails = 0;
            startDrive();
        });
    }

    private void startDrive() {
        phases.clear();
        if (!initDone) phases.add(this::phaseInit);
        if (sum.values.isEmpty()) { phases.add(this::phaseSupport); phases.add(this::phaseReads); }
        phases.add(this::driveStep);
        ensureConnected(this::next);
    }

    public void stop() {
        h.post(() -> {
            if (stopped) return;
            stopped = true;
            phases.clear();
            if (pending != null) { h.removeCallbacks(pending.timeout); pending = null; }
            if (!testFinished && !recording && sum.connected) finishTest("stopped");
            if (recording) { recording = false; log("drive_end", "requests", driveRequests, "timeouts", driveTimeouts, "errors", driveErrors); }
            closeLog();
            post(() -> ui.ended("已停止"));
        });
    }

    /** Ends everything and releases Bluetooth. The object cannot be reused afterwards. */
    public void close() {
        h.post(() -> {
            stopped = true;
            phases.clear();
            if (recording) log("drive_end", "requests", driveRequests, "reason", "closed");
            recording = false;
            closeLog();
            BluetoothGatt g = gatt;
            gatt = null;
            linkReady = false;
            if (g != null) { try { g.disconnect(); g.close(); } catch (Exception ignored) { } }
            thread.quitSafely();
        });
    }

    // ---- connection ---------------------------------------------------------------------------------

    private void ensureConnected(Runnable ready) {
        if (linkReady && gatt != null) { ready.run(); return; }
        onReady = ready;
        phase("连接 2S（" + sum.address + "）");
        try {
            gatt = device.connectGatt(ctx, false, callback, BluetoothDevice.TRANSPORT_LE);
        } catch (SecurityException e) {
            fail("没有蓝牙权限");
            return;
        }
        connectTimeout = () -> fail("15 秒连不上 2S");
        h.postDelayed(connectTimeout, 15000);
    }

    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt g, int status, int state) { h.post(() -> onConnection(g, status, state)); }
        @Override public void onServicesDiscovered(BluetoothGatt g, int status) { h.post(() -> onServices(g, status)); }
        @Override public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor d, int status) { h.post(() -> onSubscribed(g, status)); }
        @Override public void onMtuChanged(BluetoothGatt g, int mtu, int status) {
            h.post(() -> { if (status == 0) sum.mtu = mtu; log("mtu", "mtu", mtu, "status", status); });
        }
        @Override public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] value) {
            final byte[] b = value == null ? new byte[0] : value.clone();
            h.post(() -> onRx(g, b));
        }
        @SuppressWarnings("deprecation")
        @Override public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c) {
            if (Build.VERSION.SDK_INT >= 33) return; // the 3-argument callback above handles it
            final byte[] b = c.getValue() == null ? new byte[0] : c.getValue().clone();
            h.post(() -> onRx(g, b));
        }
        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
            if (status != 0) h.post(() -> log("write_status", "status", status));
        }
    };

    private void onConnection(BluetoothGatt g, int status, int state) {
        if (g != gatt) return;
        log("connection", "status", status, "state", state);
        if (state == BluetoothProfile.STATE_CONNECTED && status == 0) {
            sum.connected = true;
            line("已连上，读蓝牙服务");
            h.postDelayed(() -> { if (g == gatt && !g.discoverServices()) fail("读服务失败"); }, 300);
            return;
        }
        // Disconnected (or failed to connect).
        boolean was = linkReady;
        linkReady = false;
        gatt = null;
        try { g.close(); } catch (Exception ignored) { }
        if (pending != null) { h.removeCallbacks(pending.timeout); pending = null; }
        if (stopped) return;
        if (recording) {
            initDone = false;
            phase("连接断开（" + status + "），3 秒后重连");
            log("link_lost", "status", status);
            h.postDelayed(() -> { if (recording && !stopped) startDrive(); }, 3000);
        } else if (!testFinished) {
            fail(was ? "测试中连接断开（" + status + "）" : "连不上 2S（" + status + "）");
        } else {
            post(() -> ui.phase("2S 已断开"));
        }
    }

    private void onServices(BluetoothGatt g, int status) {
        if (g != gatt) return;
        if (status != 0) { fail("读服务失败（" + status + "）"); return; }
        BluetoothGattCharacteristic[] pick = choose(g.getServices());
        if (pick == null) { fail("没找到收发数据的特征（看日志里的服务列表）"); return; }
        rx = pick[0];
        tx = pick[1];
        sum.notify = short16(rx.getUuid());
        sum.write = short16(tx.getUuid());
        sum.service = short16(rx.getService().getUuid());
        sum.writeType = (tx.getProperties() & BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0 ? "no_response" : "with_response";
        sum.channelMatchesFirmware = rx.getService().getUuid().equals(uuid16(0x18f0)) && rx.getUuid().equals(uuid16(0x2af0))
                && tx.getUuid().equals(uuid16(0x2af1));
        line("收 " + sum.notify + " / 发 " + sum.write + "（服务 " + sum.service + "）");
        log("channel", "service", sum.service, "notify", sum.notify, "write", sum.write, "write_type", sum.writeType,
                "matches_firmware", sum.channelMatchesFirmware);
        if (!g.setCharacteristicNotification(rx, true)) { fail("打开通知失败"); return; }
        BluetoothGattDescriptor d = rx.getDescriptor(CCCD);
        if (d == null) { onSubscribed(g, 0); return; } // some adapters notify without a CCCD
        byte[] on = (rx.getProperties() & BluetoothGattCharacteristic.PROPERTY_NOTIFY) != 0
                ? BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE : BluetoothGattDescriptor.ENABLE_INDICATION_VALUE;
        boolean ok;
        if (Build.VERSION.SDK_INT >= 33) ok = g.writeDescriptor(d, on) == BluetoothStatusCodes.SUCCESS;
        else { d.setValue(on); ok = g.writeDescriptor(d); }
        if (!ok) fail("订阅通知失败");
    }

    private void onSubscribed(BluetoothGatt g, int status) {
        if (g != gatt || linkReady) return;
        log("subscribed", "status", status);
        if (status != 0) { fail("订阅通知失败（" + status + "）"); return; }
        linkReady = true;
        if (connectTimeout != null) h.removeCallbacks(connectTimeout);
        buf.setLength(0);
        Runnable r = onReady;
        onReady = null;
        if (r != null) h.postDelayed(r, 200);
    }

    /** Notify + write pair: the firmware's 18F0 first, then other common OBD adapter layouts, then any pair. */
    private BluetoothGattCharacteristic[] choose(List<BluetoothGattService> services) {
        dumpGatt(services);
        int[][] known = {{0x18f0, 0x2af0, 0x2af1}, {0xfff0, 0xfff1, 0xfff2}, {0xffe0, 0xffe1, 0xffe1}};
        for (int[] k : known) {
            for (BluetoothGattService s : services) {
                if (!s.getUuid().equals(uuid16(k[0]))) continue;
                BluetoothGattCharacteristic n = s.getCharacteristic(uuid16(k[1])), w = s.getCharacteristic(uuid16(k[2]));
                if (n != null && w != null && canNotify(n) && canWrite(w)) { sum.channel = short16(s.getUuid()); return new BluetoothGattCharacteristic[]{n, w}; }
            }
        }
        for (BluetoothGattService s : services) {
            if (!s.getUuid().equals(NUS)) continue;
            BluetoothGattCharacteristic n = s.getCharacteristic(NUS_TX), w = s.getCharacteristic(NUS_RX);
            if (n != null && w != null) { sum.channel = "NUS"; return new BluetoothGattCharacteristic[]{n, w}; }
        }
        for (BluetoothGattService s : services) {
            String u = short16(s.getUuid());
            if (u.equals("1800") || u.equals("1801") || u.equals("180A")) continue;
            BluetoothGattCharacteristic n = null, w = null;
            for (BluetoothGattCharacteristic c : s.getCharacteristics()) {
                if (n == null && canNotify(c)) n = c;
                if (w == null && canWrite(c)) w = c;
            }
            if (n != null && w != null) { sum.channel = "other:" + u; return new BluetoothGattCharacteristic[]{n, w}; }
        }
        return null;
    }

    private void dumpGatt(List<BluetoothGattService> services) {
        try {
            for (BluetoothGattService s : services) {
                JSONObject o = new JSONObject();
                o.put("service", s.getUuid().toString());
                JSONArray chars = new JSONArray();
                StringBuilder lineText = new StringBuilder("服务 " + short16(s.getUuid()) + "：");
                for (BluetoothGattCharacteristic c : s.getCharacteristics()) {
                    JSONObject co = new JSONObject();
                    co.put("uuid", c.getUuid().toString());
                    co.put("props", props(c.getProperties()));
                    JSONArray ds = new JSONArray();
                    for (BluetoothGattDescriptor d : c.getDescriptors()) ds.put(d.getUuid().toString());
                    co.put("descriptors", ds);
                    chars.put(co);
                    lineText.append(short16(c.getUuid())).append('[').append(props(c.getProperties())).append("] ");
                }
                o.put("characteristics", chars);
                gattDump.put(o);
                line(lineText.toString().trim());
            }
            log("gatt", "services", gattDump);
        } catch (Exception ignored) {
        }
    }

    // ---- request / reply ---------------------------------------------------------------------------

    private void send(String cmd, long timeoutMs, Consumer<Reply> done) {
        if (stopped) return;
        if (!linkReady || gatt == null || tx == null) { done.accept(new Reply(cmd, "", 0, true)); return; }
        if (!ElmText.allowed(cmd)) { // never sent: only read-only commands go to the car
            log("blocked", "cmd", cmd);
            done.accept(new Reply(cmd, "BLOCKED", 0, false));
            return;
        }
        byte[] b = (cmd + "\r").getBytes(StandardCharsets.US_ASCII);
        buf.setLength(0);
        final Pending p = new Pending(cmd, now(), done);
        pending = p;
        p.timeout = () -> { if (pending == p) timedOut(p); };
        h.postDelayed(p.timeout, timeoutMs);
        if (logChunks) log("tx", "cmd", cmd);
        if (!write(b, 0)) {
            h.removeCallbacks(p.timeout);
            pending = null;
            log("tx_failed", "cmd", cmd);
            h.postDelayed(() -> done.accept(new Reply(cmd, "", 0, true)), 100);
        }
    }

    private boolean write(byte[] b, int attempt) {
        int type = (tx.getProperties() & BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0
                ? BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE : BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT;
        boolean ok;
        try {
            if (Build.VERSION.SDK_INT >= 33) ok = gatt.writeCharacteristic(tx, b, type) == BluetoothStatusCodes.SUCCESS;
            else { tx.setWriteType(type); tx.setValue(b); ok = gatt.writeCharacteristic(tx); }
        } catch (Exception e) {
            ok = false;
        }
        if (!ok && attempt < 3) { SystemClock.sleep(30); return write(b, attempt + 1); }
        return ok;
    }

    private void onRx(BluetoothGatt g, byte[] b) {
        if (g != gatt) return;
        sum.chunks++;
        sum.maxChunk = Math.max(sum.maxChunk, b.length);
        String s = new String(b, StandardCharsets.ISO_8859_1);
        if (logChunks) log("rx", "n", b.length, "s", ElmText.visible(s));
        Pending p = pending;
        if (p != null) { if (p.first == 0) p.first = now(); p.chunks++; }
        buf.append(s);
        int k = buf.indexOf(">");
        if (k < 0) { if (buf.length() > 4096) buf.setLength(0); return; }
        String text = buf.substring(0, k);
        buf.delete(0, k + 1);
        if (p == null) { log("late", "s", ElmText.visible(text)); return; }
        h.removeCallbacks(p.timeout);
        pending = null;
        Reply r = new Reply(p.cmd, text, now() - p.sent, false);
        if (!recording) log("done", "cmd", p.cmd, "ms", r.rtt, "first_ms", p.first - p.sent, "chunks", p.chunks, "s", ElmText.visible(text));
        p.done.accept(r);
    }

    private void timedOut(Pending p) {
        pending = null;
        log("timeout", "cmd", p.cmd, "partial", ElmText.visible(buf.toString()));
        p.done.accept(new Reply(p.cmd, buf.toString(), now() - p.sent, true));
    }

    /** Commands one after another; each reply goes to {@code each}, then {@code after} runs. */
    private void seq(List<String> cmds, int index, long timeout, java.util.function.BiConsumer<String, Reply> each, Runnable after) {
        if (stopped) return;
        if (index >= cmds.size()) { h.post(after); return; }
        String cmd = cmds.get(index);
        send(cmd, cmd.equals("ATZ") ? 5000 : timeout, r -> {
            each.accept(cmd, r);
            long gap = cmd.equals("ATZ") ? 600 : r.timedOut ? 300 : 0; // the ELM restarts after ATZ
            h.postDelayed(() -> { buf.setLength(0); seq(cmds, index + 1, timeout, each, after); }, gap);
        });
    }

    // ---- test phases --------------------------------------------------------------------------------

    private void next() {
        if (stopped) return;
        Runnable r = phases.poll();
        if (r != null) h.post(r);
    }

    private void phaseInit() {
        phase("初始化（和微雪同一套命令）");
        sum.init.clear();
        sum.initFailed.clear();
        physical = false;
        seq(Arrays.asList(ElmText.FIRMWARE_INIT), 0, 2000, (cmd, r) -> {
            String t = clean(r.text);
            sum.init.put(cmd, r.timedOut ? "(超时)" : t);
            boolean ok = !r.timedOut && ElmText.initOk(cmd, t);
            if (!ok) sum.initFailed.add(cmd);
            line((ok ? "✓ " : "✗ ") + cmd + "  " + t + "  " + r.rtt + " ms");
        }, () -> { initDone = sum.initFailed.isEmpty(); next(); });
    }

    private void phaseInfo() {
        phase("读适配器信息");
        seq(Arrays.asList(ElmText.INFO), 0, 2000, (cmd, r) -> {
            String t = r.timedOut ? "(超时)" : clean(r.text);
            sum.info.put(cmd, t);
            line(cmd + "  " + t);
        }, this::next);
    }

    private void phaseSupport() {
        phase("问车支持哪些数据");
        supportStep(0x00, 0);
    }

    private void supportStep(int base, int attempt) {
        send("01" + ElmText.hex2(base), 3000, r -> {
            boolean engine = false, more = false;
            for (ElmText.Message m : ElmText.messages(r.text)) {
                if (m.data.length < 6 || m.data[0] != 0x41 || m.data[1] != base) continue;
                int[] bits = Arrays.copyOfRange(m.data, 2, 6);
                sum.bitmaps.put(m.header + ":" + ElmText.hex2(base), ElmText.hex(bits));
                if (base == 0) sum.ecus.add(m.header);
                if (m.header.equals("7E8")) {
                    engine = true;
                    List<Integer> s = ElmText.supported(base, bits);
                    sum.supported.addAll(s);
                    more = s.contains(base + 0x20);
                }
            }
            line("01" + ElmText.hex2(base) + "  " + (engine ? "发动机支持 " + sum.supported.size() + " 项" : clean(r.text)) + "  " + r.rtt + " ms");
            if (base == 0 && !engine) {
                if (attempt == 0) { h.postDelayed(() -> supportStep(0, 1), 2000); return; }
                String e = ElmText.error(r.text);
                sum.supportError = r.timedOut ? "超时" : e.isEmpty() ? clean(r.text) : e;
                if (recording) { next(); return; } // drive log keeps trying slowly until the engine answers
                phases.clear();
                phases.add(this::phaseEnd);
                next();
                return;
            }
            if (more && base < 0xc0) { h.post(() -> supportStep(base + 0x20, 0)); return; }
            next();
        });
    }

    private void phaseReads() {
        phase("每项读一次");
        List<Integer> list = new ArrayList<>();
        for (int p : sum.supported) if (!ElmText.isBitmapPid(p) && p < 0x100) list.add(p);
        for (int p : new int[]{0x0b, 0x33, 0x5c}) if (!list.contains(p)) list.add(p); // tried even if the bitmap says no
        readEach(list, 0);
    }

    private void readEach(List<Integer> list, int i) {
        if (stopped) return;
        if (i >= list.size()) {
            sum.fast.clear();
            for (int p : FAST) if (sum.values.containsKey(p)) sum.fast.add(p);
            if (sum.fast.isEmpty()) sum.fast.add(0x0c);
            next();
            return;
        }
        int pid = list.get(i);
        send("01" + ElmText.hex2(pid), 2000, r -> {
            int[] d = ElmText.values(r.text).get("7E8:" + ElmText.hex2(pid));
            JSONObject o = new JSONObject();
            try {
                o.put("pid", ElmText.hex2(pid));
                o.put("in_bitmap", sum.supported.contains(pid));
                o.put("ms", r.rtt);
                o.put("raw", ElmText.visible(r.text));
                if (d != null) {
                    double v = ElmText.decode(pid, d);
                    sum.values.put(pid, v);
                    o.put("bytes", ElmText.hex(d));
                    if (!Double.isNaN(v)) o.put("value", v);
                } else {
                    String e = r.timedOut ? "超时" : ElmText.error(r.text);
                    sum.readErrors.put(pid, e.isEmpty() ? "无发动机回应" : e);
                    o.put("error", sum.readErrors.get(pid));
                }
                reads.put(o);
            } catch (Exception ignored) {
            }
            String label = ElmText.name(pid).isEmpty() ? "" : ElmText.name(pid) + " ";
            String value = d == null ? (r.timedOut ? "超时" : "无") : Double.isNaN(ElmText.decode(pid, d)) ? ElmText.hex(d)
                    : fmt(ElmText.decode(pid, d)) + " " + ElmText.unit(pid);
            line((d != null ? "✓ " : "✗ ") + ElmText.hex2(pid) + " " + label + value + "  " + r.rtt + " ms");
            h.postDelayed(() -> readEach(list, i + 1), r.timedOut ? 300 : 0);
        });
    }

    private Supplier<String> roundRobin(boolean count1) {
        final int[] i = {0};
        return () -> "01" + ElmText.hex2(sum.fast.get(i[0]++ % sum.fast.size())) + (count1 ? "1" : "");
    }

    /** Back-to-back requests for a fixed time; stops early after five failures in a row. */
    private void burst(String key, String label, long ms, Supplier<String> cmd, Runnable after) {
        final FieldSummary.Burst b = new FieldSummary.Burst(key, label);
        sum.bursts.add(b);
        phase(label + "，" + ms / 1000 + " 秒");
        logChunks = false;
        final long start = now();
        final int[] fails = {0};
        final Runnable[] step = new Runnable[1];
        step[0] = () -> {
            if (stopped) return;
            if (now() - start >= ms || fails[0] >= 5) {
                b.durationMs = now() - start;
                logChunks = true;
                log("burst", "key", key, "requests", b.requests, "ok", b.ok, "timeouts", b.timeouts, "errors", b.errors,
                        "values", b.values, "duration_ms", b.durationMs, "p50", b.p50(), "p95", b.p95(), "max", b.max());
                line(String.format(Locale.ROOT, "%s：%d 次，%.1f 次/秒，p50 %d ms，p95 %d ms，超时 %d，错误 %d",
                        label, b.requests, b.requestsPerSecond(), b.p50(), b.p95(), b.timeouts, b.errors));
                h.post(after);
                return;
            }
            send(cmd.get(), 1500, r -> {
                b.requests++;
                if (r.timedOut) {
                    b.timeouts++;
                    fails[0]++;
                    h.postDelayed(() -> { buf.setLength(0); step[0].run(); }, 300);
                    return;
                }
                int got = engineValues(r.text);
                if (got > 0) { b.ok++; b.values += got; b.rtt.add(r.rtt); fails[0] = 0; }
                else { b.errors++; fails[0]++; }
                h.post(step[0]);
            });
        };
        h.post(step[0]);
    }

    private static int engineValues(String text) {
        int n = 0;
        for (String k : ElmText.values(text).keySet()) if (k.startsWith("7E8:")) n++;
        return n;
    }

    /** Same requests as "single" with a short Bluetooth connection interval (firmware could ask for it). */
    private void phaseFast() {
        boolean asked = gatt != null && gatt.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH);
        log("connection_priority", "high", asked);
        h.postDelayed(() -> burst("fast", "蓝牙快速连接间隔", 10000, roundRobin(false), () -> {
            if (gatt != null) gatt.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_BALANCED);
            h.postDelayed(this::next, 1000);
        }), 1000);
    }

    /**
     * "010C1": the ELM returns after one reply instead of waiting out its timeout for more ECUs.
     * With several ECUs answering 7DF, address the engine only (ATSH7E0) so the one reply is the engine's.
     */
    private void phaseCount1() {
        phase("末尾加 1（只等一个回应）");
        Runnable probe = () -> send("01" + ElmText.hex2(sum.fast.get(0)) + "1", 2000, r -> {
            sum.count1Supported = !r.timedOut && ElmText.error(r.text).isEmpty() && engineValues(r.text) > 0;
            line("01" + ElmText.hex2(sum.fast.get(0)) + "1  " + (sum.count1Supported ? "可用" : "不可用：" + clean(r.text)) + "  " + r.rtt + " ms");
            if (!sum.count1Supported) { restoreHeader(this::next); return; }
            burst("count1", "末尾加 1", 10000, roundRobin(true), () -> restoreHeader(this::next));
        });
        if (sum.ecus.size() > 1) {
            send("ATSH7E0", 2000, r -> {
                physical = clean(r.text).contains("OK");
                line("ATSH7E0  " + clean(r.text) + "（只问发动机）");
                h.post(probe);
            });
        } else h.post(probe);
    }

    private void restoreHeader(Runnable after) {
        if (!physical) { h.post(after); return; }
        send("ATSH7DF", 2000, r -> { physical = false; line("ATSH7DF  " + clean(r.text)); h.post(after); });
    }

    /** One request for 2, 3, 4 and 6 PIDs; the largest one that returns every PID gets a speed test. */
    private void phaseMulti() {
        phase("一次读多个");
        List<Integer> sizes = new ArrayList<>();
        for (int n : new int[]{2, 3, 4, 6}) if (n <= sum.fast.size()) sizes.add(n);
        multiTry(sizes, 0);
    }

    private void multiTry(List<Integer> sizes, int i) {
        if (stopped) return;
        if (i >= sizes.size()) {
            if (sum.multiPids >= 2) { final String c = sum.multiCmd; burst("multi", "一次读 " + sum.multiPids + " 个", 10000, () -> c, this::next); }
            else next();
            return;
        }
        int n = sizes.get(i);
        StringBuilder c = new StringBuilder("01");
        for (int k = 0; k < n; k++) c.append(ElmText.hex2(sum.fast.get(k)));
        final String cmd = c.toString();
        send(cmd, 2500, r -> {
            int got = engineValues(r.text);
            line(cmd + "  返回 " + got + "/" + n + " 个  " + r.rtt + " ms");
            if (got == n) { sum.multiPids = n; sum.multiCmd = cmd; }
            h.postDelayed(() -> multiTry(sizes, i + 1), r.timedOut ? 300 : 0);
        });
    }

    private void phaseEnd() {
        send("ATRV", 2000, r -> {
            sum.voltageEnd = r.timedOut ? "" : clean(r.text);
            finishTest("completed");
        });
    }

    private void finishTest(String result) {
        testFinished = true;
        logChunks = true;
        List<FieldVerdict.Line> verdict = FieldVerdict.judge(sum);
        try {
            JSONObject report = report(result, verdict);
            log("test_end", "result", result);
            writeFile("report.json", "application/json", report.toString(2));
        } catch (Exception e) {
            line("报告写入失败：" + e.getMessage());
        }
        if (!recording) closeLog();
        final String where = folder();
        post(() -> ui.done(sum, verdict, where));
    }

    // ---- drive log ----------------------------------------------------------------------------------

    private void driveStep() {
        if (stopped || !recording) return;
        if (!linkReady) return; // reconnect path restarts the loop
        // Before the car has answered anything, try the whole list; afterwards only what it answers.
        boolean known = !sum.values.isEmpty();
        List<Integer> fast = new ArrayList<>(), slow = new ArrayList<>();
        for (int p : DRIVE_FAST) if (!known || sum.values.containsKey(p)) fast.add(p);
        for (int p : DRIVE_SLOW) if (!known || sum.values.containsKey(p)) slow.add(p);
        if (fast.isEmpty()) fast.add(0x0c);
        String cmd;
        if (!slow.isEmpty() && driveCycle % 4 == 3) cmd = "01" + ElmText.hex2(slow.get((driveCycle / 4) % slow.size()));
        else if (sum.multiPids >= 2) {
            StringBuilder c = new StringBuilder("01");
            for (int k = 0; k < Math.min(sum.multiPids, fast.size()); k++) c.append(ElmText.hex2(fast.get(k)));
            cmd = c.toString();
        } else cmd = "01" + ElmText.hex2(fast.get(driveCycle % fast.size()));
        driveCycle++;
        send(cmd, 1500, r -> {
            driveRequests++;
            Map<String, int[]> vals = ElmText.values(r.text);
            JSONObject v = new JSONObject();
            int got = 0;
            for (Map.Entry<String, int[]> e : vals.entrySet()) {
                if (!e.getKey().startsWith("7E8:")) continue;
                int pid = Integer.parseInt(e.getKey().substring(4), 16);
                double x = ElmText.decode(pid, e.getValue());
                got++;
                sum.values.put(pid, x);
                if (!Double.isNaN(x)) { lastValue.put(pid, x); try { v.put(ElmText.hex2(pid), x); } catch (Exception ignored) { } }
            }
            if (r.timedOut) driveTimeouts++;
            else if (got == 0) driveErrors++;
            driveFails = got > 0 ? 0 : driveFails + 1;
            log("v", "cmd", r.cmd, "ms", r.rtt, "to", r.timedOut, "v", v, "s", got == 0 ? ElmText.visible(r.text) : "");
            if (now() - lastLive >= 1000) { lastLive = now(); live(); }
            // Engine off or ECU asleep: slow down instead of hammering the bus.
            long wait = r.timedOut ? 300 : driveFails >= 5 ? 2000 : 0;
            h.postDelayed(() -> { buf.setLength(0); driveStep(); }, wait);
        });
    }

    private void live() {
        long s = (now() - driveStart) / 1000;
        double rate = s > 0 ? driveRequests / (double) s : 0;
        StringBuilder b = new StringBuilder(String.format(Locale.ROOT, "已记录 %02d:%02d · %d 次 · %.1f 次/秒 · 超时 %d · 无数据 %d",
                s / 60, s % 60, driveRequests, rate, driveTimeouts, driveErrors));
        if (lastValue.containsKey(0x0c)) b.append(String.format(Locale.ROOT, "\n转速 %.0f", lastValue.get(0x0c)));
        if (lastValue.containsKey(0x0b) && lastValue.containsKey(0x33))
            b.append(String.format(Locale.ROOT, " · 增压 %.2f bar", (lastValue.get(0x0b) - lastValue.get(0x33)) / 100));
        if (lastValue.containsKey(0x0d)) b.append(String.format(Locale.ROOT, " · 车速 %.0f", lastValue.get(0x0d)));
        if (lastValue.containsKey(0x05)) b.append(String.format(Locale.ROOT, " · 水温 %.0f", lastValue.get(0x05)));
        if (driveFails >= 5) b.append("\n车没回应，已放慢（熄火了吗？）");
        final String text = b.toString();
        post(() -> ui.live(text));
    }

    // ---- files --------------------------------------------------------------------------------------

    private JSONObject report(String result, List<FieldVerdict.Line> verdict) throws Exception {
        JSONObject o = new JSONObject();
        o.put("result", result);
        o.put("app", version);
        o.put("phone", Build.MANUFACTURER + " " + Build.MODEL);
        o.put("android", Build.VERSION.RELEASE + " / API " + Build.VERSION.SDK_INT);
        o.put("time", stamp);
        JSONObject dev = new JSONObject();
        dev.put("name", sum.deviceName);
        dev.put("address", sum.address);
        dev.put("rssi", sum.rssi);
        dev.put("advertised_services", new JSONArray(sum.advertisedServices));
        dev.put("name_known_to_firmware", FieldSummary.firmwareKnowsName(sum.deviceName));
        o.put("device", dev);
        JSONObject ch = new JSONObject();
        ch.put("layout", sum.channel);
        ch.put("service", sum.service);
        ch.put("notify", sum.notify);
        ch.put("write", sum.write);
        ch.put("write_type", sum.writeType);
        ch.put("matches_firmware", sum.channelMatchesFirmware);
        ch.put("mtu", sum.mtu);
        ch.put("max_chunk", sum.maxChunk);
        ch.put("chunks", sum.chunks);
        o.put("channel", ch);
        o.put("gatt", gattDump);
        o.put("init", new JSONObject(sum.init));
        o.put("init_failed", new JSONArray(sum.initFailed));
        o.put("info", new JSONObject(sum.info));
        o.put("voltage_end", sum.voltageEnd);
        o.put("support_error", sum.supportError);
        o.put("ecus", new JSONArray(sum.ecus));
        o.put("bitmaps", new JSONObject(sum.bitmaps));
        JSONArray sup = new JSONArray();
        for (int p : sum.supported) sup.put(ElmText.hex2(p));
        o.put("supported_7E8", sup);
        o.put("reads", reads);
        JSONArray fast = new JSONArray();
        for (int p : sum.fast) fast.put(ElmText.hex2(p));
        o.put("fast_pids", fast);
        o.put("count1_supported", sum.count1Supported);
        o.put("multi_cmd", sum.multiCmd);
        o.put("multi_pids", sum.multiPids);
        JSONArray bursts = new JSONArray();
        for (FieldSummary.Burst b : sum.bursts) {
            JSONObject x = new JSONObject();
            x.put("key", b.key);
            x.put("label", b.label);
            x.put("requests", b.requests);
            x.put("ok", b.ok);
            x.put("timeouts", b.timeouts);
            x.put("errors", b.errors);
            x.put("values", b.values);
            x.put("duration_ms", b.durationMs);
            x.put("p50_ms", b.p50());
            x.put("p95_ms", b.p95());
            x.put("max_ms", b.max());
            x.put("requests_per_s", round(b.requestsPerSecond()));
            x.put("values_per_s", round(b.valuesPerSecond()));
            bursts.put(x);
        }
        o.put("bursts", bursts);
        JSONArray v = new JSONArray();
        for (FieldVerdict.Line l : verdict) v.put(l.toString());
        o.put("verdict", v);
        return o;
    }

    private void openLog(String name) {
        closeLog();
        try {
            log = create(name, "text/plain");
            logName = name;
        } catch (Exception e) {
            log = null;
            line("日志文件建不了：" + e.getMessage());
        }
    }

    private void closeLog() {
        try { if (log != null) log.close(); } catch (Exception ignored) { }
        log = null;
    }

    private void writeFile(String name, String mime, String text) throws IOException {
        try (OutputStream o = create(name, mime)) { o.write(text.getBytes(StandardCharsets.UTF_8)); }
    }

    private OutputStream create(String name, String mime) throws IOException {
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
        v.put(MediaStore.MediaColumns.MIME_TYPE, mime);
        v.put(MediaStore.MediaColumns.RELATIVE_PATH, folder());
        Uri u = ctx.getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
        if (u == null) throw new IOException("无法在下载目录建文件");
        OutputStream o = ctx.getContentResolver().openOutputStream(u, "w");
        if (o == null) throw new IOException("无法打开文件");
        return o;
    }

    private void log(String kind, Object... kv) {
        if (log == null) return;
        try {
            JSONObject o = new JSONObject();
            o.put("t", now() - t0);
            o.put("k", kind);
            for (int i = 0; i + 1 < kv.length; i += 2) o.put((String) kv[i], kv[i + 1]);
            log.write((o.toString() + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            closeLog();
            line("日志写入失败：" + e.getMessage());
        }
    }

    // ---- small helpers ------------------------------------------------------------------------------

    private void fail(String why) {
        if (stopped) return;
        log("failed", "why", why);
        phases.clear();
        if (connectTimeout != null) h.removeCallbacks(connectTimeout);
        dropLink();
        if (recording) { // keep the drive log going: try again in a few seconds
            phase(why + "，5 秒后重试");
            h.postDelayed(() -> { if (recording && !stopped) startDrive(); }, 5000);
            return;
        }
        if (!testFinished) finishTest("failed: " + why);
        else closeLog();
        stopped = true;
        post(() -> ui.ended(why));
    }

    private void dropLink() {
        if (pending != null) { h.removeCallbacks(pending.timeout); pending = null; }
        BluetoothGatt g = gatt;
        gatt = null;
        linkReady = false;
        initDone = false;
        if (g != null) { try { g.disconnect(); g.close(); } catch (Exception ignored) { } }
    }

    private void phase(String text) { log("phase", "text", text); post(() -> ui.phase(text)); }
    private void line(String text) { post(() -> ui.line(text)); }
    private void post(Runnable r) { main.post(r); }
    private static long now() { return SystemClock.elapsedRealtime(); }
    private static double round(double v) { return Math.round(v * 10) / 10.0; }
    private static String fmt(double v) { return Math.abs(v) >= 100 ? String.format(Locale.ROOT, "%.0f", v) : String.format(Locale.ROOT, "%.1f", v); }

    /** Reply text on one line without the echo of control characters. */
    static String clean(String s) { return s.replace('\r', ' ').replace('\n', ' ').replaceAll("\\s+", " ").trim(); }

    private static boolean canNotify(BluetoothGattCharacteristic c) {
        return (c.getProperties() & (BluetoothGattCharacteristic.PROPERTY_NOTIFY | BluetoothGattCharacteristic.PROPERTY_INDICATE)) != 0;
    }
    private static boolean canWrite(BluetoothGattCharacteristic c) {
        return (c.getProperties() & (BluetoothGattCharacteristic.PROPERTY_WRITE | BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE)) != 0;
    }

    private static String props(int p) {
        StringBuilder b = new StringBuilder();
        if ((p & BluetoothGattCharacteristic.PROPERTY_READ) != 0) b.append("read,");
        if ((p & BluetoothGattCharacteristic.PROPERTY_WRITE) != 0) b.append("write,");
        if ((p & BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0) b.append("write_nr,");
        if ((p & BluetoothGattCharacteristic.PROPERTY_NOTIFY) != 0) b.append("notify,");
        if ((p & BluetoothGattCharacteristic.PROPERTY_INDICATE) != 0) b.append("indicate,");
        return b.length() == 0 ? "" : b.substring(0, b.length() - 1);
    }

    static UUID uuid16(int v) { return UUID.fromString(String.format(Locale.ROOT, "%08x-0000-1000-8000-00805f9b34fb", v)); }

    /** "18F0" for Bluetooth base UUIDs, the full UUID otherwise. */
    static String short16(UUID u) {
        String s = u.toString();
        if (s.endsWith("-0000-1000-8000-00805f9b34fb") && s.startsWith("0000")) return s.substring(4, 8).toUpperCase(Locale.ROOT);
        return s;
    }
}
