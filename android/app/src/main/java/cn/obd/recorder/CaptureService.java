package cn.obd.recorder;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.ParcelUuid;
import android.os.SystemClock;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;

/**
 * ESP32 companion client. Never connects to, or sends a command to, the OBD adapter.
 * All Bluetooth work runs on one HandlerThread; UI state is published through {@link TelemetryStore#live()}.
 */
public final class CaptureService extends Service {
    public static final String WATCH = "watch", STOP = "stop", RETRY = "retry", UI_STATE = "ui_state", CONFIG = "config";
    static final UUID SERVICE = UUID.fromString("c0de0001-4754-4900-8000-000000000001"),
            CFG = UUID.fromString("c0de0002-4754-4900-8000-000000000001"),
            DATA = UUID.fromString("c0de0003-4754-4900-8000-000000000001"),
            // Optional: firmware 0.3+ takes the phone's wall time so its trip files are named by day.
            TIME = UUID.fromString("c0de0004-4754-4900-8000-000000000001"),
            CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final long GATT_TIMEOUT_MS = 12000, SILENT_MS = 10000, RSSI_EVERY_MS = 5000, CONFIG_TIMEOUT_MS = 5000;

    private static volatile boolean alive;
    /** True while the service exists; the UI uses it to decide between start and command intents. */
    public static boolean isRunning() { return alive; }

    private final TelemetryStore store = TelemetryStore.live();
    private HandlerThread thread;
    private Handler h;
    private BluetoothAdapter adapter;
    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic cfg, timeChr;
    private boolean timeSent, logPaused;
    private SessionLog log;
    private boolean running, scanning, busy, ready;
    private long deadline, nextScan, lastRx, nextRssi;
    private int retries, reconnects;
    private byte[] expected;
    private final Map<Integer, String> seen = new HashMap<>();

    private static long now() { return SystemClock.elapsedRealtime(); }

    @Override public void onCreate() {
        super.onCreate();
        alive = true;
        thread = new HandlerThread("gti-companion");
        thread.start();
        h = new Handler(thread.getLooper());
        BluetoothManager m = getSystemService(BluetoothManager.class);
        adapter = m == null ? null : m.getAdapter();
        getSystemService(NotificationManager.class).createNotificationChannel(
                new NotificationChannel("capture", getString(R.string.notify_channel), NotificationManager.IMPORTANCE_LOW));
    }

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent i, int flags, int id) {
        if (i == null) return START_NOT_STICKY;
        final String a = i.getAction();
        if (WATCH.equals(a)) {
            Notification n = new Notification.Builder(this, "capture")
                    .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
                    .setContentTitle(getString(R.string.notify_title))
                    .setContentText(getString(R.string.notify_text))
                    .setContentIntent(PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE))
                    .build();
            startForeground(26, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
            h.post(this::start);
        } else {
            final boolean foreground = i.getBooleanExtra("foreground", false);
            h.post(() -> {
                if (STOP.equals(a)) stop("user_stop");
                else if (RETRY.equals(a)) retry("manual_retry");
                else if (CONFIG.equals(a)) sendConfig();
                else if (UI_STATE.equals(a)) event("ui_visibility", "foreground", foreground);
            });
        }
        return START_NOT_STICKY;
    }

    private void start() {
        if (running) return;
        logPaused = false;
        try {
            log = new SessionLog(this, "GTI-COMPANION");
        } catch (Exception e) {
            store.post(() -> { store.event("log_failed", e.toString()); store.running(false); });
            stopSelf();
            return;
        }
        running = true;
        final String id = log.id;
        final long started = now();
        store.post(() -> { store.session(id, started); store.running(true); });
        event("session_start", "transport", "esp32_companion_v1");
        phase(TelemetryStore.LINK_SCANNING, "");
        h.post(pulse);
    }

    /**
     * Append to the session log. A full log rolls over to a new file; low phone storage pauses saving
     * but keeps receiving and showing data; any other write failure ends collection.
     */
    private void event(String kind, Object... fields) {
        try {
            if (log != null && log.lowSpace()) {
                SessionLog old = log;
                log = null;
                logPaused = true;
                try { old.close(); } catch (Exception ignored) { }
                store.post(() -> store.event("storage_low", "手机存储不足 64 MB，暂停保存记录；显示不受影响"));
            }
            if (log != null && log.full()) {
                SessionLog old = log;
                log = new SessionLog(this, "GTI-COMPANION");
                old.event("session_end", "reason", "rollover", "next", log.id);
                old.close();
                final String next = log.id;
                store.post(() -> store.event("log_rollover", "记录满 64 MB，接着写新文件 " + next));
            }
            if (log != null) log.event(kind, fields);
        } catch (Exception e) {
            final String why = e.getMessage();
            SessionLog broken = log;
            log = null; // stop() below must not write to the failed log again
            try { if (broken != null) broken.close(); } catch (Exception ignored) { }
            store.post(() -> store.event("log_failed", "日志写入失败：" + why));
            stop("log_failed");
            return;
        }
        final long bytes = log == null ? 0 : log.size();
        final int r = reconnects;
        store.post(() -> store.counters(bytes, r));
    }

    /** Diagnostic events shown on the records screen (only state changes, not every sample). */
    private void diag(String kind, String detail) { store.post(() -> store.event(kind, detail)); }

    private void phase(int phase, String detail) { store.post(() -> store.link(phase, detail)); }

    private final Runnable pulse = new Runnable() {
        @Override public void run() {
            if (!running) return;
            long t = now();
            try {
                if (deadline > 0 && t > deadline) retry("gatt_timeout");
                else if (ready && t - lastRx > SILENT_MS) retry("companion_silent");
                else if (gatt == null && !scanning && t >= nextScan) scan();
                else if (ready && t >= nextRssi && !busy) { nextRssi = t + RSSI_EVERY_MS; gatt.readRemoteRssi(); }
            } catch (Exception e) {
                retry("bluetooth_unavailable");
            }
            h.postDelayed(this, 1000);
        }
    };

    private void scan() {
        if (adapter == null || !adapter.isEnabled() || adapter.getBluetoothLeScanner() == null) {
            nextScan = now() + 5000;
            phase(TelemetryStore.LINK_RECOVERING, "手机蓝牙未开启");
            return;
        }
        scanning = true;
        deadline = now() + GATT_TIMEOUT_MS;
        // A board picked from the top-bar device list: only that one; otherwise the first GTI board found.
        ScanFilter.Builder filter = new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SERVICE));
        String pinned = Plan.board(this);
        if (pinned != null && BluetoothAdapter.checkBluetoothAddress(pinned)) filter.setDeviceAddress(pinned);
        adapter.getBluetoothLeScanner().startScan(Collections.singletonList(filter.build()),
                new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scanCallback);
        phase(TelemetryStore.LINK_SCANNING, "");
    }

    private final ScanCallback scanCallback = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult r) {
            h.post(() -> {
                if (!running || !scanning) return;
                stopScan();
                String address = r.getDevice().getAddress();
                event("advertisement", "address", address);
                deadline = now() + GATT_TIMEOUT_MS;
                phase(TelemetryStore.LINK_CONNECTING, address);
                gatt = r.getDevice().connectGatt(CaptureService.this, false, callback, BluetoothDevice.TRANSPORT_LE);
            });
        }
        @Override public void onScanFailed(int e) { h.post(() -> retry("scan_failed_" + e)); }
    };

    private void stopScan() {
        try {
            if (scanning && adapter != null && adapter.getBluetoothLeScanner() != null) adapter.getBluetoothLeScanner().stopScan(scanCallback);
        } catch (Exception ignored) {
        }
        scanning = false;
    }

    /** Tear down and schedule a rescan with capped exponential backoff (1 s .. 30 s). */
    private void retry(String why) {
        if (why.equals("manual_retry")) retries = 0; // user asked (or picked a board): rescan in 1 s, not after the backoff
        stopScan();
        BluetoothGatt old = gatt;
        gatt = null;
        if (old != null) {
            try { old.disconnect(); old.close(); } catch (Exception ignored) { }
        }
        boolean wasReady = ready;
        cfg = null; timeChr = null; timeSent = false; busy = false; expected = null; deadline = 0; ready = false;
        reconnects++;
        long wait = Math.min(30000, 1000L << Math.min(retries++, 5));
        nextScan = now() + wait;
        event("disconnect_recovery", "reason", why);
        phase(TelemetryStore.LINK_RECOVERING, why);
        if (wasReady || !why.equals("gatt_timeout")) diag("recovery", reason(why) + " · " + (wait / 1000) + " 秒后重试");
    }

    private static String reason(String why) {
        if (why.startsWith("link_lost_")) {
            try { return "连接断开 · " + RecoveryPolicy.disconnectMeaning(Integer.parseInt(why.substring(10))); }
            catch (NumberFormatException e) { return "连接断开"; }
        }
        switch (why) {
            case "gatt_timeout": return "连接超时";
            case "companion_silent": return "ESP32 10 秒无数据";
            case "manual_retry": return "手动重连";
            case "bluetooth_unavailable": return "蓝牙不可用";
            case "missing_companion_service": return "未找到仪表服务";
            default: return why;
        }
    }

    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt g, int status, int n) {
            h.post(() -> {
                if (g != gatt) return;
                event("connection_state", "status", status, "state", n);
                if (status != 0 || n == BluetoothProfile.STATE_DISCONNECTED) { retry("link_lost_" + status); return; }
                if (n == BluetoothProfile.STATE_CONNECTED) {
                    deadline = now() + GATT_TIMEOUT_MS;
                    if (!g.discoverServices()) retry("discover_submit_failed");
                }
            });
        }

        @Override public void onServicesDiscovered(BluetoothGatt g, int status) {
            h.post(() -> {
                if (g != gatt) return;
                if (status != 0) { retry("discover_failed"); return; }
                BluetoothGattService s = g.getService(SERVICE);
                cfg = s == null ? null : s.getCharacteristic(CFG);
                timeChr = s == null ? null : s.getCharacteristic(TIME);
                BluetoothGattCharacteristic data = s == null ? null : s.getCharacteristic(DATA);
                if (cfg == null || data == null || !g.setCharacteristicNotification(data, true)) { retry("missing_companion_service"); return; }
                BluetoothGattDescriptor d = data.getDescriptor(CCCD);
                if (d == null || g.writeDescriptor(d, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) != BluetoothStatusCodes.SUCCESS)
                    retry("subscribe_submit_failed");
            });
        }

        @Override public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor d, int status) {
            h.post(() -> {
                if (g != gatt) return;
                event("descriptor_write_result", "status", status);
                if (status != 0) { retry("subscribe_failed"); return; }
                ready = true; lastRx = now(); deadline = 0; retries = 0; nextRssi = now() + 1000;
                seen.clear();
                phase(TelemetryStore.LINK_READY, g.getDevice().getAddress());
                diag("connected", "已连接 GTI 仪表");
                readConfig();
            });
        }

        @Override public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] b) {
            final byte[] copy = b.clone();
            h.post(() -> { if (g == gatt && DATA.equals(c.getUuid())) receive(copy); });
        }

        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
            h.post(() -> {
                if (g != gatt) return;
                if (TIME.equals(c.getUuid())) {
                    busy = false; deadline = 0;
                    event("time_sync", "ok", status == 0);
                    return;
                }
                if (status != 0) {
                    expected = null; busy = false; deadline = 0;
                    event("config_rejected", "status", status);
                    store.post(() -> store.config(TelemetryStore.CFG_REJECTED, -1, -1));
                    diag("config", "ESP32 拒绝了采集方案");
                    return;
                }
                h.postDelayed(() -> { if (g == gatt) readConfig(); }, 500);
            });
        }

        @Override public void onCharacteristicRead(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] b, int status) {
            final byte[] copy = b.clone();
            h.post(() -> {
                if (g != gatt) return;
                busy = false; deadline = 0;
                boolean ok = status == 0 && CompanionProtocol.validConfig(copy);
                final int mask, interval;
                if (ok) {
                    ByteBuffer v = ByteBuffer.wrap(copy).order(ByteOrder.LITTLE_ENDIAN);
                    interval = v.getShort(1) & 65535; mask = v.getInt(3);
                } else { interval = -1; mask = -1; }
                if (expected != null) {
                    boolean match = ok && Arrays.equals(expected, copy);
                    event("config_verified", "ok", match);
                    if (match) Plan.confirmed(CaptureService.this);
                    expected = null;
                    store.post(() -> store.config(match ? TelemetryStore.CFG_CONFIRMED : TelemetryStore.CFG_REJECTED, mask, interval));
                    diag("config", match ? "采集方案已由 ESP32 保存并回读确认" : "回读不一致，仪表保留原方案");
                } else {
                    event("config_read", "ok", ok, "hex", Protocol.hex(copy));
                    if (ok) Plan.adopt(CaptureService.this, mask, interval);
                    store.post(() -> store.config(ok ? TelemetryStore.CFG_LOADED : TelemetryStore.CFG_UNREADABLE, mask, interval));
                    sendTime();
                }
            });
        }

        @Override public void onReadRemoteRssi(BluetoothGatt g, int rssi, int status) {
            if (status == 0) store.post(() -> store.rssi(rssi));
        }
    };

    private void readConfig() {
        if (gatt == null || cfg == null) return;
        busy = true;
        deadline = now() + CONFIG_TIMEOUT_MS;
        if (!gatt.readCharacteristic(cfg)) retry("config_read_submit_failed");
    }

    /** Once per connection, after the config read: give the board the wall time (older boards lack 0004). */
    private void sendTime() {
        if (timeChr == null || timeSent || busy || gatt == null) return;
        timeSent = true;
        byte[] t = CompanionProtocol.time(System.currentTimeMillis(), java.util.TimeZone.getDefault().getOffset(System.currentTimeMillis()) / 60000);
        busy = true;
        deadline = now() + CONFIG_TIMEOUT_MS;
        if (gatt.writeCharacteristic(timeChr, t, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) != BluetoothStatusCodes.SUCCESS) {
            busy = false; deadline = 0;
            event("time_sync", "ok", false);
        }
    }

    private void sendConfig() {
        if (!ready || busy || gatt == null || cfg == null) {
            diag("config", "方案已存在手机，连接仪表后再同步");
            return;
        }
        expected = CompanionProtocol.config(Plan.interval(this), Plan.mask(this));
        busy = true;
        deadline = now() + CONFIG_TIMEOUT_MS;
        event("config_write", "hex", Protocol.hex(expected));
        store.post(() -> store.config(TelemetryStore.CFG_WRITING, -1, -1));
        if (gatt.writeCharacteristic(cfg, expected, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) != BluetoothStatusCodes.SUCCESS)
            retry("config_write_submit_failed");
    }

    private void receive(byte[] b) {
        lastRx = now();
        CompanionProtocol.Sample s = CompanionProtocol.decode(b);
        // Raw bytes are kept only for bad packets; ~25 good packets/s would fill 64 MB in about 4 h.
        if (s == null) { event("companion_malformed", "hex", Protocol.hex(b)); return; }
        if (s.type == 2) {
            ByteBuffer v = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);
            final int timeouts = v.getInt(12), recoveries = v.getInt(16), state = s.pid;
            final boolean linked = s.flags != 0;
            final long epoch = s.epoch, uptime = s.uptime;
            event("board_status", "state", state, "linked", s.flags, "epoch", epoch, "uptime_ms", uptime,
                    "timeouts", timeouts, "recoveries", recoveries);
            store.post(() -> store.board(state, linked, epoch, uptime, timeouts, recoveries));
            return;
        }
        // The ESP32 re-sends a sample until a newer one exists; epoch:boardSample identifies a reading.
        String key = s.epoch + ":" + s.boardSample;
        boolean fresh = (s.flags & 1) != 0;
        boolean isNew = fresh && !key.equals(seen.get(s.pid));
        if (isNew) {
            seen.put(s.pid, key);
            event("vehicle_value", "pid", s.pid, "value", s.value, "board_sample_ms", s.boardSample, "board_uptime_ms", s.uptime,
                    "age_ms", s.age, "connection_epoch", s.epoch, "source", "esp32_elm", "unit", unit(s.pid));
        }
        final int pid = s.pid, flags = s.flags;
        final float value = s.value;
        final long at = fresh ? now() - s.age : 0;
        final boolean newReading = isNew;
        store.post(() -> store.sample(pid, value, flags, at, newReading));
    }

    private static String unit(int pid) {
        for (int i = 0; i < CompanionProtocol.PIDS.length; i++) if (CompanionProtocol.PIDS[i] == pid) return CompanionProtocol.UNITS[i];
        return "";
    }

    private void stop(String why) {
        if (!running && log == null) { stopSelf(); return; }
        running = false;
        h.removeCallbacks(pulse);
        event("session_end", "reason", why);
        stopScan();
        if (gatt != null) { try { gatt.close(); } catch (Exception ignored) { } gatt = null; }
        try { if (log != null) { log.close(); log = null; } } catch (Exception ignored) { }
        ready = false;
        store.post(() -> store.running(false));
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    @Override public void onDestroy() {
        alive = false;
        if (h != null) h.post(() -> { stop("service_destroyed"); thread.quitSafely(); });
        super.onDestroy();
    }
}
