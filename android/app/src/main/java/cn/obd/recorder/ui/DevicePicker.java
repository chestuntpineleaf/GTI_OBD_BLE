package cn.obd.recorder.ui;

import android.Manifest;
import android.app.AlertDialog;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import cn.obd.recorder.FieldActivity;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.field.Devices;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;

/**
 * Opened from the top-bar status pill: pick which device to connect to.
 * A GTI board is remembered and the companion link reconnects to it; an OBD adapter (the iCar 2S)
 * opens 车上采集 with that adapter already chosen.
 */
public final class DevicePicker {
    private static final class Found {
        String address, name = "";
        int rssi;
        final List<String> uuids = new ArrayList<>();
    }

    private final MainActivity host;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final LinkedHashMap<String, Found> found = new LinkedHashMap<>();
    private LinearLayout boards, adapters;
    private TextView state, others;
    private AlertDialog dialog;
    private boolean scanning, queued;

    public static void show(MainActivity host) { new DevicePicker(host).open(); }

    private DevicePicker(MainActivity host) { this.host = host; }

    private void open() {
        ScrollView scroll = new ScrollView(host);
        LinearLayout col = new LinearLayout(host);
        col.setOrientation(LinearLayout.VERTICAL);
        int pad = Ui.dp(host, 20);
        col.setPadding(pad, pad, pad, Ui.dp(host, 8));
        scroll.addView(col);
        col.addView(text(R.style.T_Title, "选择要连接的设备"));
        state = text(R.style.T_Muted, "");
        col.addView(state, params(4));

        col.addView(text(R.style.T_Section, "微雪仪表"), params(16));
        String pinned = Plan.board(host);
        col.addView(text(R.style.T_Muted, pinned == null ? "现在：自动连第一个找到的仪表"
                : "现在：只连 " + (Plan.boardName(host).isEmpty() ? "仪表" : Plan.boardName(host)) + "（" + pinned + "）"), params(2));
        boards = new LinearLayout(host);
        boards.setOrientation(LinearLayout.VERTICAL);
        col.addView(boards, params(6));
        TextView auto = row((pinned == null ? "✓ " : "") + "自动：连第一个找到的仪表", "以前的做法，附近只有一块板子时用", pinned == null);
        auto.setOnClickListener(v -> pickBoard(null, null));
        col.addView(auto, params(0));

        col.addView(text(R.style.T_Section, "OBD 适配器（手机直连 2S）"), params(16));
        col.addView(text(R.style.T_Muted, "点一个就进入「车上采集」。2S 同时只能连一个设备：微雪连着它时这里看不到。"), params(2));
        adapters = new LinearLayout(host);
        adapters.setOrientation(LinearLayout.VERTICAL);
        col.addView(adapters, params(6));
        others = text(R.style.T_Muted, "");
        col.addView(others, params(8));

        dialog = new AlertDialog.Builder(host).setView(scroll).setNegativeButton("关闭", null)
                .setNeutralButton("重新扫描", null).create();
        dialog.setOnDismissListener(d -> stopScan());
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> startScan()); // keep the dialog open
        startScan();
    }

    private TextView text(int style, String s) {
        TextView t = new TextView(host, null, 0, style);
        t.setText(s);
        return t;
    }

    private LinearLayout.LayoutParams params(int topDp) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2);
        p.topMargin = Ui.dp(host, topDp);
        return p;
    }

    private TextView row(String title, String sub, boolean on) {
        TextView t = text(R.style.T_Body, title + "\n" + sub);
        t.setTextColor(host.getColor(on ? R.color.accent : R.color.text));
        t.setBackgroundResource(R.drawable.bg_row);
        int p = Ui.dp(host, 10);
        t.setPadding(p, p, p, p);
        return t;
    }

    // ---- scan ---------------------------------------------------------------------------------------

    private void startScan() {
        if (host.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) != PackageManager.PERMISSION_GRANTED
                || host.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) {
            state.setText("没有蓝牙权限：到系统设置里给本应用开「附近设备」");
            return;
        }
        BluetoothManager m = host.getSystemService(BluetoothManager.class);
        BluetoothAdapter a = m == null ? null : m.getAdapter();
        if (a == null || !a.isEnabled() || a.getBluetoothLeScanner() == null) { state.setText("手机蓝牙没开"); return; }
        stopScan();
        found.clear();
        try {
            a.getBluetoothLeScanner().startScan(null, new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), callback);
        } catch (SecurityException e) {
            state.setText("没有蓝牙权限");
            return;
        }
        scanning = true;
        state.setText("扫描中…（12 秒）");
        render();
        ui.postDelayed(done, 12000);
    }

    private final Runnable done = () -> { stopScan(); state.setText("扫描完成。没看到想要的设备就点「重新扫描」。"); };

    private void stopScan() {
        ui.removeCallbacks(done);
        if (!scanning) return;
        scanning = false;
        try {
            BluetoothManager m = host.getSystemService(BluetoothManager.class);
            BluetoothLeScanner s = m == null || m.getAdapter() == null ? null : m.getAdapter().getBluetoothLeScanner();
            if (s != null) s.stopScan(callback);
        } catch (Exception ignored) {
        }
    }

    private final ScanCallback callback = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult r) { ui.post(() -> seen(r)); }
        @Override public void onScanFailed(int code) { ui.post(() -> state.setText("扫描失败（" + code + "）")); }
    };

    private void seen(ScanResult r) {
        if (dialog == null || !dialog.isShowing()) return;
        String address = r.getDevice().getAddress();
        Found f = found.get(address);
        if (f == null) { f = new Found(); f.address = address; found.put(address, f); }
        f.rssi = r.getRssi();
        if (r.getScanRecord() != null) {
            String n = r.getScanRecord().getDeviceName();
            if (n != null && !n.isEmpty()) f.name = n;
            List<ParcelUuid> u = r.getScanRecord().getServiceUuids();
            if (u != null) for (ParcelUuid p : u) {
                String s = Devices.shortUuid(p.toString());
                if (!f.uuids.contains(s)) f.uuids.add(s);
            }
        }
        if (!queued) { queued = true; ui.postDelayed(() -> { queued = false; render(); }, 600); }
    }

    private void render() {
        if (dialog == null || !dialog.isShowing()) return;
        List<Found> b = new ArrayList<>(), o = new ArrayList<>();
        int named = 0;
        for (Found f : found.values()) {
            if (Devices.board(f.name, f.uuids)) b.add(f);
            else if (Devices.adapter(f.name, f.uuids)) o.add(f);
            else if (!f.name.isEmpty()) named++;
        }
        Collections.sort(b, (x, y) -> y.rssi - x.rssi);
        Collections.sort(o, (x, y) -> y.rssi - x.rssi);
        String pinned = Plan.board(host);
        boards.removeAllViews();
        for (Found f : b) {
            boolean on = f.address.equals(pinned);
            TextView t = row((on ? "✓ " : "") + (f.name.isEmpty() ? "GTI 仪表" : f.name), f.address + "  ·  " + f.rssi + " dBm", on);
            t.setOnClickListener(v -> pickBoard(f.address, f.name));
            boards.addView(t, params(0));
        }
        if (b.isEmpty()) boards.addView(text(R.style.T_Muted, scanning ? "还没找到仪表…" : "附近没有在广播的仪表（板子没上电，或已被别的手机连着）"));
        adapters.removeAllViews();
        for (Found f : o) {
            TextView t = row((f.name.isEmpty() ? "(无名字)" : f.name) + "  · 直连测试",
                    f.address + "  ·  " + f.rssi + " dBm" + (f.uuids.isEmpty() ? "" : "  ·  " + String.join(" ", f.uuids)), false);
            t.setOnClickListener(v -> pickAdapter(f));
            adapters.addView(t, params(0));
        }
        if (o.isEmpty()) adapters.addView(text(R.style.T_Muted, scanning ? "还没找到 OBD 适配器…" : "没看到 OBD 适配器：确认 2S 插好、已点火，微雪没连着它"));
        others.setText(named > 0 ? "另有 " + named + " 个其他蓝牙设备没列出" : "");
    }

    // ---- choices ------------------------------------------------------------------------------------

    private void pickBoard(String address, String name) {
        Plan.setBoard(host, address, name);
        host.reconnectBoard();
        Toast.makeText(host, address == null ? "改为自动连第一个找到的仪表" : "只连这块仪表，正在重连", Toast.LENGTH_SHORT).show();
        dialog.dismiss();
    }

    private void pickAdapter(Found f) {
        dialog.dismiss();
        host.startActivity(new Intent(host, FieldActivity.class).putExtra("address", f.address).putExtra("name", f.name));
    }
}
