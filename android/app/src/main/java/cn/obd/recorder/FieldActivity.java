package cn.obd.recorder;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import cn.obd.recorder.field.FieldRun;
import cn.obd.recorder.field.FieldSummary;
import cn.obd.recorder.field.FieldVerdict;
import cn.obd.recorder.ui.Ui;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;

/**
 * "车上采集": pick the iCar 2S from a scan, run the one-minute direct test, optionally keep logging while
 * driving. The phone stands in for the ESP32 so the board's assumptions can be checked before flashing.
 */
public final class FieldActivity extends Activity implements FieldRun.Ui {
    private static final int REQ_PERMS = 31;

    private static final class Found {
        BluetoothDevice device;
        String address, name = "";
        int rssi;
        final List<String> uuids = new ArrayList<>();
        boolean likely;
    }

    private final Handler ui = new Handler(Looper.getMainLooper());
    private final LinkedHashMap<String, Found> found = new LinkedHashMap<>();
    private final ArrayDeque<String> lines = new ArrayDeque<>();
    private SharedPreferences prefs;
    private LinearLayout deviceList, verdictBox;
    private TextView scanState, phase, live, log, files;
    private Button test, record, stop;
    private FieldRun run;
    private boolean scanning, refreshQueued, busy;
    private String selected;
    private int hidden;

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        prefs = getSharedPreferences("field", MODE_PRIVATE);
        selected = prefs.getString("address", null);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setContentView(build());
        if (hasPermissions()) startScan();
        else requestPermissions(new String[]{Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT}, REQ_PERMS);
    }

    // ---- layout -------------------------------------------------------------------------------------

    private View build() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(getColor(R.color.bg));
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        int pad = Ui.dp(this, 16);
        col.setPadding(pad, pad, pad, pad);
        scroll.addView(col);
        scroll.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets i = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            col.setPadding(pad + i.left, pad + i.top, pad + i.right, pad + i.bottom);
            return WindowInsets.CONSUMED;
        });

        col.addView(text(R.style.T_Title, "车上采集 · 直连 iCar 2S"));
        TextView steps = text(R.style.T_Muted, "1. 先拔掉微雪的电源：2S 同时只能连一个设备。\n"
                + "2. 车钥匙打到点火，最好发动着车。\n"
                + "3. 在下面选中 2S，点「开始测试」，约 1 分钟，期间停在这一页。\n"
                + "4. 想记开车时的数据：测完点「记录行车数据」，结束点「停止」。\n"
                + "只读：只发初始化和读数命令，不清故障码、不写车。");
        col.addView(steps, margins(0, 6, 0, 0));

        LinearLayout pick = card();
        pick.addView(text(R.style.T_Section, "选择 2S"));
        scanState = text(R.style.T_Muted, "");
        pick.addView(scanState, margins(0, 4, 0, 6));
        deviceList = new LinearLayout(this);
        deviceList.setOrientation(LinearLayout.VERTICAL);
        pick.addView(deviceList);
        Button rescan = button(R.style.Btn_Text, "重新扫描");
        rescan.setOnClickListener(v -> startScan());
        pick.addView(rescan, new LinearLayout.LayoutParams(-2, -2));
        col.addView(pick, margins(0, 12, 0, 0));

        test = button(R.style.Btn_Primary, "开始测试（约 1 分钟）");
        test.setOnClickListener(v -> startTest());
        col.addView(test, margins(0, 12, 0, 0));
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        record = button(R.style.Btn_Tonal, "记录行车数据");
        record.setOnClickListener(v -> startRecord());
        stop = button(R.style.Btn_Tonal, "停止");
        stop.setOnClickListener(v -> { if (run != null) run.stop(); });
        row.addView(record, new LinearLayout.LayoutParams(0, -2, 1));
        LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(0, -2, 1);
        sp.setMarginStart(Ui.dp(this, 10));
        row.addView(stop, sp);
        col.addView(row, margins(0, 10, 0, 0));

        LinearLayout progress = card();
        phase = text(R.style.T_Section, "还没开始");
        progress.addView(phase);
        live = text(R.style.T_Body, "");
        live.setVisibility(View.GONE);
        progress.addView(live, margins(0, 6, 0, 0));
        log = text(R.style.T_Muted, "");
        log.setTypeface(Typeface.MONOSPACE);
        log.setTextSize(11);
        progress.addView(log, margins(0, 6, 0, 0));
        col.addView(progress, margins(0, 12, 0, 0));

        LinearLayout result = card();
        result.addView(text(R.style.T_Section, "结论：微雪能不能做"));
        verdictBox = new LinearLayout(this);
        verdictBox.setOrientation(LinearLayout.VERTICAL);
        result.addView(verdictBox, margins(0, 6, 0, 0));
        files = text(R.style.T_Muted, "测完在这里显示。");
        result.addView(files, margins(0, 8, 0, 0));
        col.addView(result, margins(0, 12, 0, 0));
        updateButtons();
        return scroll;
    }

    private TextView text(int style, String s) {
        TextView t = new TextView(this, null, 0, style);
        t.setText(s);
        return t;
    }

    private Button button(int style, String s) {
        Button b = new Button(this, null, 0, style);
        b.setText(s);
        return b;
    }

    private LinearLayout card() {
        LinearLayout l = new LinearLayout(this, null, 0, R.style.Card);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }

    private LinearLayout.LayoutParams margins(int l, int t, int r, int b) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        p.setMargins(Ui.dp(this, l), Ui.dp(this, t), Ui.dp(this, r), Ui.dp(this, b));
        return p;
    }

    private void updateButtons() {
        test.setEnabled(!busy && selected != null);
        record.setEnabled(!busy && selected != null);
        stop.setEnabled(busy);
    }

    // ---- scan ---------------------------------------------------------------------------------------

    private boolean hasPermissions() {
        return checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED
                && checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED;
    }

    private BluetoothAdapter adapter() {
        BluetoothManager m = getSystemService(BluetoothManager.class);
        return m == null ? null : m.getAdapter();
    }

    private void startScan() {
        if (!hasPermissions()) { scanState.setText("没有蓝牙权限：到系统设置里给本应用开「附近设备」"); return; }
        BluetoothAdapter a = adapter();
        if (a == null) { scanState.setText("这台手机没有蓝牙"); return; }
        if (!a.isEnabled()) {
            scanState.setText("蓝牙没开，开了以后点「重新扫描」");
            startActivity(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE));
            return;
        }
        BluetoothLeScanner s = a.getBluetoothLeScanner();
        if (s == null) { scanState.setText("蓝牙扫描不可用"); return; }
        stopScan();
        found.clear();
        hidden = 0;
        try {
            s.startScan(null, new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scanCallback);
        } catch (SecurityException e) {
            scanState.setText("没有蓝牙权限");
            return;
        }
        scanning = true;
        scanState.setText("扫描中…（15 秒）");
        refresh();
        ui.postDelayed(scanTimeout, 15000);
    }

    private final Runnable scanTimeout = () -> {
        stopScan();
        boolean any = false;
        for (Found f : found.values()) any |= f.likely;
        scanState.setText(any ? "扫描完成。像 OBD 的设备排在最前。"
                : "没看到像 2S 的设备：确认 2S 插好、已点火，微雪没在连着它（先拔微雪电源）。");
    };

    private void stopScan() {
        ui.removeCallbacks(scanTimeout);
        if (!scanning) return;
        scanning = false;
        try {
            BluetoothAdapter a = adapter();
            if (a != null && a.getBluetoothLeScanner() != null) a.getBluetoothLeScanner().stopScan(scanCallback);
        } catch (Exception ignored) {
        }
    }

    private final ScanCallback scanCallback = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult r) { ui.post(() -> seen(r)); }
        @Override public void onScanFailed(int code) { ui.post(() -> scanState.setText("扫描失败（" + code + "）")); }
    };

    private void seen(ScanResult r) {
        String address = r.getDevice().getAddress();
        Found f = found.get(address);
        if (f == null) { f = new Found(); f.address = address; found.put(address, f); }
        f.device = r.getDevice();
        f.rssi = r.getRssi();
        if (r.getScanRecord() != null) {
            String n = r.getScanRecord().getDeviceName();
            if (n != null && !n.isEmpty()) f.name = n;
            List<ParcelUuid> u = r.getScanRecord().getServiceUuids();
            if (u != null) for (ParcelUuid p : u) {
                String s = shortUuid(p.toString());
                if (!f.uuids.contains(s)) f.uuids.add(s);
            }
        }
        f.likely = likely(f);
        if (selected == null && f.likely && FieldSummary.firmwareKnowsName(f.name)) select(f); // the name the board looks for
        if (!refreshQueued) { refreshQueued = true; ui.postDelayed(() -> { refreshQueued = false; refresh(); }, 700); }
    }

    private static boolean likely(Found f) {
        String n = f.name.toLowerCase(Locale.ROOT);
        if (n.contains("vlink") || n.contains("v-link") || n.contains("vgate") || n.contains("icar") || n.contains("obd") || n.contains("elm"))
            return true;
        return f.uuids.contains("18F0") || f.uuids.contains("FFF0") || f.uuids.contains("FFE0");
    }

    private static String shortUuid(String s) {
        return s.endsWith("-0000-1000-8000-00805f9b34fb") && s.startsWith("0000") ? s.substring(4, 8).toUpperCase(Locale.ROOT) : s;
    }

    private void refresh() {
        deviceList.removeAllViews();
        List<Found> list = new ArrayList<>();
        hidden = 0;
        for (Found f : found.values()) {
            if (f.likely || !f.name.isEmpty() || f.address.equals(selected)) list.add(f);
            else hidden++;
        }
        Collections.sort(list, (a, b) -> a.likely != b.likely ? (a.likely ? -1 : 1) : b.rssi - a.rssi);
        if (selected != null && !found.containsKey(selected)) {
            TextView t = text(R.style.T_Body, "上次选的：" + prefs.getString("name", "") + "  " + selected + "（这次还没扫到）");
            t.setTextColor(getColor(R.color.warn));
            deviceList.addView(t);
        }
        int shown = 0;
        for (Found f : list) {
            if (shown++ >= 12) break;
            deviceList.addView(row(f));
        }
        if (list.isEmpty() && found.isEmpty()) deviceList.addView(text(R.style.T_Muted, scanning ? "还没发现设备" : "没有设备"));
        if (hidden > 0) deviceList.addView(text(R.style.T_Muted, "另有 " + hidden + " 个没名字的设备没列出"));
        updateButtons();
    }

    private View row(Found f) {
        boolean on = f.address.equals(selected);
        TextView t = text(R.style.T_Body, "");
        String title = (on ? "✓ " : "") + (f.name.isEmpty() ? "(无名字)" : f.name) + (f.likely ? "  · 像 OBD 适配器" : "");
        String sub = f.address + "  ·  " + f.rssi + " dBm" + (f.uuids.isEmpty() ? "" : "  ·  " + String.join(" ", f.uuids));
        t.setText(title + "\n" + sub);
        t.setTextColor(getColor(on ? R.color.accent : f.likely ? R.color.text : R.color.text_muted));
        t.setBackgroundResource(R.drawable.bg_row);
        int p = Ui.dp(this, 10);
        t.setPadding(p, p, p, p);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setOnClickListener(v -> { select(f); refresh(); });
        LinearLayout.LayoutParams lp = margins(0, 0, 0, 6);
        t.setLayoutParams(lp);
        return t;
    }

    private void select(Found f) {
        selected = f.address;
        prefs.edit().putString("address", f.address).putString("name", f.name).apply();
        updateButtons();
    }

    // ---- run ----------------------------------------------------------------------------------------

    private FieldRun newRun() {
        BluetoothAdapter a = adapter();
        if (a == null || selected == null) return null;
        Found f = found.get(selected);
        BluetoothDevice d = f != null ? f.device : a.getRemoteDevice(selected);
        String name = f != null ? f.name : prefs.getString("name", "");
        List<String> uuids = f != null ? f.uuids : new ArrayList<>();
        int rssi = f != null ? f.rssi : 0;
        if (run != null) run.close();
        return new FieldRun(this, d, name, rssi, uuids, MainActivity.version(this), this);
    }

    private void startTest() {
        stopScan();
        run = newRun();
        if (run == null) return;
        lines.clear();
        log.setText("");
        verdictBox.removeAllViews();
        files.setText("测试中…");
        live.setVisibility(View.GONE);
        busy = true;
        updateButtons();
        run.test();
    }

    private void startRecord() {
        stopScan();
        if (run == null) run = newRun();
        if (run == null) return;
        busy = true;
        updateButtons();
        live.setVisibility(View.VISIBLE);
        live.setText("准备记录…");
        files.setText("行车记录写到：" + run.folder());
        run.record();
    }

    // ---- FieldRun.Ui (main thread) ---------------------------------------------------------------------

    @Override public void phase(String text) { phase.setText(text); }

    @Override public void line(String text) {
        lines.addLast(text);
        while (lines.size() > 18) lines.removeFirst();
        log.setText(String.join("\n", lines));
    }

    @Override public void done(FieldSummary s, List<FieldVerdict.Line> verdict, String folder) {
        busy = false;
        updateButtons();
        phase.setText("测试完成");
        verdictBox.removeAllViews();
        for (FieldVerdict.Line l : verdict) {
            TextView t = text(R.style.T_Body, l.toString());
            t.setTextColor(getColor(l.level == FieldVerdict.OK ? R.color.ok : l.level == FieldVerdict.WARN ? R.color.warn
                    : l.level == FieldVerdict.BAD ? R.color.alarm : R.color.text_muted));
            verdictBox.addView(t, margins(0, 2, 0, 2));
        }
        files.setText("报告和日志在手机「下载」里：" + folder + "\n（report.json 是结论，test-log.txt 是每条命令的原始收发）");
    }

    @Override public void live(String text) { live.setVisibility(View.VISIBLE); live.setText(text); }

    @Override public void ended(String why) {
        busy = false;
        updateButtons();
        phase.setText(why);
    }

    // ---- lifecycle ----------------------------------------------------------------------------------

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == REQ_PERMS) startScan();
    }

    @Override protected void onDestroy() {
        stopScan();
        if (run != null) run.close();
        run = null;
        super.onDestroy();
    }
}
