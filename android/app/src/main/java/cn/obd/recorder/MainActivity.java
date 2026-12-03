package cn.obd.recorder;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;
import android.widget.Toast;
import cn.obd.recorder.data.DemoFeed;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import cn.obd.recorder.ui.DashboardScreen;
import cn.obd.recorder.ui.MetricDetail;
import cn.obd.recorder.ui.MetricsScreen;
import cn.obd.recorder.ui.RecordsScreen;
import cn.obd.recorder.ui.Screen;
import cn.obd.recorder.ui.SettingsScreen;
import cn.obd.recorder.ui.Ui;
import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Single activity: top bar, four tabs, bottom navigation.
 * Daily flow is unchanged from 0.6: open the app and collection starts by itself after permissions.
 */
public final class MainActivity extends Activity implements TelemetryStore.Listener {
    private static final int REQ_PERMS = 10, REQ_BT = 11, REQ_EXPORT = 12, REQ_VOICE_LOCATION = 13;
    private static final int REQ_VOICE_MEDIA = 60;
    private static final int[] NAV_ICONS = {R.drawable.ic_nav_gauge, R.drawable.ic_nav_list, R.drawable.ic_nav_records, R.drawable.ic_nav_settings};
    private static final int[] NAV_LABELS = {R.string.tab_dashboard, R.string.tab_metrics, R.string.tab_records, R.string.tab_settings};

    /** A blocker only the user can clear (permission or Bluetooth), with the button that clears it. */
    public static final class Issue {
        public final String message, action; final int kind;
        Issue(String message, String action, int kind) { this.message = message; this.action = action; this.kind = kind; }
    }
    private static final int ISSUE_PERMISSION = 1, ISSUE_BLUETOOTH = 2, ISSUE_NO_BLE = 3, ISSUE_START = 4;

    private static final DemoFeed demoFeed = new DemoFeed();
    private static boolean userStopped;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Screen[] screens = new Screen[4];
    private final View[] nav = new View[4];
    private FrameLayout content;
    private TextView title, pill, demoChip;
    private int tab;
    private boolean attempted, requesting, exporting, resumed;
    private Issue issue;
    private String exportSession = "";
    private long autoSyncedFor = -1;

    public static String version(Context c) {
        try { return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName; }
        catch (Exception e) { return "?"; }
    }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        setContentView(R.layout.activity_main);
        content = findViewById(R.id.content);
        title = findViewById(R.id.title);
        pill = findViewById(R.id.status_pill);
        demoChip = findViewById(R.id.demo_chip);
        View root = findViewById(R.id.root), topbar = findViewById(R.id.topbar), navBar = findViewById(R.id.nav);
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets i = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            topbar.setPadding(Ui.dp(this, 16) + i.left, i.top, Ui.dp(this, 16) + i.right, 0);
            navBar.setPadding(i.left, 0, i.right, i.bottom);
            content.setPadding(i.left, 0, i.right, 0);
            return WindowInsets.CONSUMED;
        });
        for (int i = 0; i < 4; i++) {
            final int index = i;
            nav[i] = findViewById(new int[]{R.id.nav_0, R.id.nav_1, R.id.nav_2, R.id.nav_3}[i]);
            ((ImageView) nav[i].findViewById(R.id.nav_icon)).setImageResource(NAV_ICONS[i]);
            ((TextView) nav[i].findViewById(R.id.nav_label)).setText(NAV_LABELS[i]);
            nav[i].setContentDescription(getString(NAV_LABELS[i]));
            nav[i].setOnClickListener(v -> select(index));
        }
        if (saved != null) exportSession = saved.getString("export", "");
        tab = saved != null ? saved.getInt("tab", 0) : getIntent().getIntExtra("tab", 0);
        select(Math.max(0, Math.min(3, tab)));
        root.requestApplyInsets();
    }

    private Screen screen(int i) {
        if (screens[i] == null) {
            screens[i] = i == 0 ? new DashboardScreen(this) : i == 1 ? new MetricsScreen(this) : i == 2 ? new RecordsScreen(this) : new SettingsScreen(this);
        }
        return screens[i];
    }

    private void select(int i) {
        if (screens[tab] != null && content.getChildCount() > 0) screens[tab].onHide();
        tab = i;
        Screen s = screen(i);
        content.removeAllViews();
        content.addView(s.view, new FrameLayout.LayoutParams(-1, -1));
        for (int k = 0; k < 4; k++) nav[k].setSelected(k == i);
        title.setText(i == 0 ? R.string.title_dashboard : s.title());
        s.onShow();
        renderNow();
    }

    /** Store shown on screen: demo data when demo mode is on, otherwise the live Bluetooth store. */
    public TelemetryStore store() { return Plan.demo(this) ? TelemetryStore.demo() : TelemetryStore.live(); }

    public Issue issue() { return Plan.demo(this) ? null : issue; }
    public boolean userStopped() { return userStopped; }

    // ---- lifecycle ----

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        TelemetryStore.live().addListener(this);
        TelemetryStore.demo().addListener(this);
        if (Plan.demo(this)) demoFeed.start();
        else autoStart();
        visibility(true);
        if (screens[tab] != null) screens[tab].onShow();
        ui.post(tick);
    }

    @Override protected void onPause() {
        resumed = false;
        ui.removeCallbacks(tick);
        TelemetryStore.live().removeListener(this);
        TelemetryStore.demo().removeListener(this);
        demoFeed.stop();
        visibility(false);
        super.onPause();
    }

    @Override protected void onStop() {
        if (!requesting && !isChangingConfigurations()) attempted = false;
        super.onStop();
    }

    @Override protected void onDestroy() {
        worker.shutdown();
        if (screens[2] != null) ((RecordsScreen) screens[2]).shutdown();
        super.onDestroy();
    }

    @Override public void onSaveInstanceState(Bundle out) {
        out.putInt("tab", tab);
        out.putString("export", exportSession);
        super.onSaveInstanceState(out);
    }

    private final Runnable tick = new Runnable() {
        @Override public void run() { renderNow(); ui.postDelayed(this, 1000); }
    };

    @Override public void onTelemetry(TelemetryStore s) {
        if (!resumed || s != store()) return;
        renderNow();
        maybeAutoSync(s);
    }

    private void renderNow() {
        TelemetryStore s = store();
        long now = SystemClock.elapsedRealtime();
        renderTopBar(s, now);
        if (screens[tab] != null) screens[tab].render(s, now);
    }

    private void renderTopBar(TelemetryStore s, long now) {
        demoChip.setVisibility(s.isDemo ? View.VISIBLE : View.GONE);
        if (s.isDemo) Ui.chip(demoChip, getString(R.string.chip_demo), getColor(R.color.info));
        int text, color;
        if (issue() != null) { text = R.string.pill_issue; color = R.color.warn; }
        else if (!s.running) { text = R.string.pill_idle; color = R.color.text_muted; }
        else if (s.link == TelemetryStore.LINK_READY) {
            boolean vehicle = s.vehicleFresh(now);
            text = vehicle ? R.string.pill_live : R.string.pill_wait_vehicle;
            color = vehicle ? R.color.ok : R.color.warn;
        } else if (s.link == TelemetryStore.LINK_RECOVERING) { text = R.string.pill_recovering; color = R.color.warn; }
        else { text = R.string.pill_searching; color = R.color.warn; }
        Ui.chip(pill, getString(text), getColor(color));
    }

    // ---- collection control ----

    private void autoStart() {
        if (attempted || userStopped) return;
        attempted = true;
        if (CaptureService.isRunning() && TelemetryStore.live().running) return;
        ArrayList<String> missing = new ArrayList<>();
        for (String p : new String[]{Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT})
            if (checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) missing.add(p);
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            missing.add(Manifest.permission.POST_NOTIFICATIONS);
        if (!missing.isEmpty()) { requesting = true; requestPermissions(missing.toArray(new String[0]), REQ_PERMS); return; }
        startWithPermissions();
    }

    private void startWithPermissions() {
        if (checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) != PackageManager.PERMISSION_GRANTED
                || checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) {
            setIssue(new Issue(getString(R.string.issue_permission), getString(R.string.issue_permission_action), ISSUE_PERMISSION));
            return;
        }
        BluetoothManager m = getSystemService(BluetoothManager.class);
        BluetoothAdapter a = m == null ? null : m.getAdapter();
        if (a == null) { setIssue(new Issue(getString(R.string.issue_no_ble), null, ISSUE_NO_BLE)); return; }
        if (!a.isEnabled()) {
            setIssue(new Issue(getString(R.string.issue_bluetooth), getString(R.string.issue_bluetooth_action), ISSUE_BLUETOOTH));
            requesting = true;
            startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), REQ_BT);
            return;
        }
        try {
            setIssue(null);
            startForegroundService(new Intent(this, CaptureService.class).setAction(CaptureService.WATCH));
        } catch (Exception e) {
            setIssue(new Issue(getString(R.string.issue_start, e.getMessage()), getString(R.string.rec_retry), ISSUE_START));
        }
    }

    private void setIssue(Issue i) { issue = i; renderNow(); }

    /** The banner/record button for the current issue. */
    public void resolveIssue() {
        if (issue == null) return;
        if (issue.kind == ISSUE_PERMISSION)
            startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName())));
        else { attempted = false; autoStart(); }
    }

    public void startCapture() { userStopped = false; attempted = false; autoStart(); }

    public void retryCapture() { send(CaptureService.RETRY); }

    public void stopCapture() {
        userStopped = true;
        send(CaptureService.STOP);
        renderNow();
    }

    /** Ask the service to write the saved plan now; false when it is not connected (the plan stays pending). */
    public boolean syncConfig() {
        TelemetryStore s = TelemetryStore.live();
        if (Plan.demo(this) || !CaptureService.isRunning() || s.link != TelemetryStore.LINK_READY) return false;
        send(CaptureService.CONFIG);
        return true;
    }

    /** A plan saved while disconnected is written once after the next connection has read the board's plan. */
    private void maybeAutoSync(TelemetryStore s) {
        if (s.isDemo || !Plan.pending(this) || s.link != TelemetryStore.LINK_READY || s.config != TelemetryStore.CFG_LOADED) return;
        if (autoSyncedFor == s.linkSince) return;
        autoSyncedFor = s.linkSince;
        syncConfig();
    }

    private void send(String action) {
        if (CaptureService.isRunning()) startService(new Intent(this, CaptureService.class).setAction(action));
    }

    private void visibility(boolean visible) {
        if (CaptureService.isRunning()) startService(new Intent(this, CaptureService.class).setAction(CaptureService.UI_STATE).putExtra("foreground", visible));
    }

    public void setDemo(boolean on) {
        if (on == Plan.demo(this)) return;
        Plan.setDemo(this, on);
        if (on) demoFeed.start();
        else { demoFeed.stop(); attempted = false; autoStart(); }
        if (screens[tab] != null) screens[tab].onShow();
        renderNow();
    }

    public void openMetric(Metric m) { MetricDetail.show(this, m); }

    public void toggleVoiceLocation() {
        boolean enable = !VoiceLocation.enabled(this);
        if (enable && !VoiceLocation.granted(this)) {
            requestPermissions(new String[]{Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION}, REQ_VOICE_LOCATION);
            return;
        }
        applyVoiceLocation(enable);
    }

    public void pickVoiceMedia(int slot) {
        if (!VoiceAssistant.boardLinked()) {
            Toast.makeText(this, "请先连接圆屏语音", Toast.LENGTH_SHORT).show();
            return;
        }
        Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType(slot <= VoiceMedia.FACE_SPEAK ? "image/*" : "audio/*");
        startActivityForResult(pick, REQ_VOICE_MEDIA + slot);
    }

    public void sendVoiceMedia(int slot, byte[] data, boolean preview) {
        if (!CaptureService.isRunning() || !VoiceAssistant.boardLinked()) {
            Toast.makeText(this, "请先连接圆屏语音", Toast.LENGTH_SHORT).show();
            return;
        }
        startService(new Intent(this, CaptureService.class).setAction(CaptureService.VOICE_ASSET)
                .putExtra("slot", slot).putExtra("data", data).putExtra("preview", preview));
    }

    private void applyVoiceLocation(boolean enabled) {
        VoiceLocation.setEnabled(this, enabled);
        if (CaptureService.isRunning())
            startService(new Intent(this, CaptureService.class).setAction(CaptureService.VOICE_LOCATION));
        else if (enabled && !Plan.demo(this)) startCapture();
        renderNow();
    }

    // ---- results ----

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == REQ_PERMS) { requesting = false; startWithPermissions(); }
        if (request == REQ_VOICE_LOCATION) {
            if (VoiceLocation.granted(this)) applyVoiceLocation(true);
            else Toast.makeText(this, "附近查询需要精确位置，可稍后在系统权限中开启", Toast.LENGTH_LONG).show();
        }
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request >= REQ_VOICE_MEDIA && request <= REQ_VOICE_MEDIA + VoiceMedia.HIGH) {
            if (result != RESULT_OK || data == null || data.getData() == null) return;
            final int slot = request - REQ_VOICE_MEDIA;
            final Uri uri = data.getData();
            Toast.makeText(this, "正在读取文件", Toast.LENGTH_SHORT).show();
            worker.execute(() -> {
                try {
                    byte[] bytes = VoiceMedia.read(this, uri, slot);
                    ui.post(() -> sendVoiceMedia(slot, bytes, false));
                } catch (Exception e) {
                    ui.post(() -> Toast.makeText(this, "无法导入，请换一份常见格式的文件", Toast.LENGTH_LONG).show());
                }
            });
        } else if (request == REQ_BT) {
            requesting = false;
            if (result == RESULT_OK) startWithPermissions();
            else setIssue(new Issue(getString(R.string.issue_bluetooth), getString(R.string.issue_bluetooth_action), ISSUE_BLUETOOTH));
        } else if (request == REQ_EXPORT && result == RESULT_OK && data != null && data.getData() != null) {
            final Uri uri = data.getData();
            final File dir = new File(new File(getFilesDir(), "sessions"), exportSession);
            exporting = true;
            worker.execute(() -> {
                String message;
                try (OutputStream out = getContentResolver().openOutputStream(uri, "wt")) {
                    if (out == null) throw new IOException(getString(R.string.export_no_file));
                    SessionLog.export(this, dir, out);
                    message = getString(R.string.export_ok);
                } catch (Exception e) {
                    message = getString(R.string.export_failed, e.getMessage());
                }
                final String m = message;
                ui.post(() -> { exporting = false; if (!isDestroyed()) Toast.makeText(this, m, Toast.LENGTH_LONG).show(); });
            });
        }
    }

    public void export(File session) {
        if (exporting) { Toast.makeText(this, R.string.export_busy, Toast.LENGTH_SHORT).show(); return; }
        exportSession = session.getName();
        startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("application/zip").addCategory(Intent.CATEGORY_OPENABLE)
                .putExtra(Intent.EXTRA_TITLE, "GTI_" + exportSession + ".zip"), REQ_EXPORT);
    }
}
