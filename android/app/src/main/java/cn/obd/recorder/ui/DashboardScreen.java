package cn.obd.recorder.ui;

import android.view.MotionEvent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.MetricState;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import cn.obd.recorder.ui.widget.BandsView;
import cn.obd.recorder.ui.widget.BoostGaugeView;
import cn.obd.recorder.ui.widget.GaugeView;
import cn.obd.recorder.ui.widget.TrendChartView;

/**
 * Glanceable drive view, same hierarchy as the ESP32 main page: RPM, then boost and oil, then the rest.
 * The dial card has three modes, switched by swipe or the segmented control (same order as the ESP32 page ring):
 * tachometer, "三段式" temperatures (coolant / oil / intake) and boost.
 */
public final class DashboardScreen extends Screen {
    public static final int MODE_TACH = 0, MODE_BANDS = 1, MODE_BOOST = 2;
    private static final Metric[] BAND_METRICS = {Metrics.ALL[Metrics.COOLANT], Metrics.ALL[Metrics.OIL], Metrics.ALL[Metrics.INTAKE]};
    private final GaugeView gauge;
    private final BandsView bands;
    private final BoostGaugeView boostGauge;
    private final LinearLayout modes;
    private int mode;
    private String sessionShown = "";
    private final Tile boost, oil, coolant, intake, voltage;
    private final TrendChartView trend;
    private final TextView legend, bannerText;
    private final View banner;
    private final TextView bannerAction;
    private final int cRpm, cBoost;

    public DashboardScreen(MainActivity host) {
        super(host, R.layout.screen_dashboard);
        gauge = find(R.id.gauge);
        bands = find(R.id.bands);
        boostGauge = find(R.id.boost_gauge);
        modes = find(R.id.dash_modes);
        mode = host.getSharedPreferences("ui", 0).getInt("dash_mode", MODE_TACH);
        Segmented.fill(modes, host.getResources().getStringArray(R.array.dash_modes), mode, true, this::setMode);
        for (int i = 0; i < 3; i++) { bands.rows[i].label = BAND_METRICS[i].code; bands.rows[i].unit = BAND_METRICS[i].unit; }
        boost = new Tile(find(R.id.tile_boost), Metrics.BOOST, false);
        oil = new Tile(find(R.id.tile_oil), Metrics.ALL[Metrics.OIL], false);
        coolant = new Tile(find(R.id.tile_coolant), Metrics.ALL[Metrics.COOLANT], true);
        intake = new Tile(find(R.id.tile_intake), Metrics.ALL[Metrics.INTAKE], true);
        voltage = new Tile(find(R.id.tile_voltage), Metrics.ALL[Metrics.VOLTAGE], true);
        trend = find(R.id.trend);
        legend = find(R.id.trend_legend);
        banner = find(R.id.banner);
        bannerText = find(R.id.banner_text);
        bannerAction = find(R.id.banner_action);
        cRpm = host.getColor(R.color.accent);
        cBoost = host.getColor(R.color.info);
        View.OnClickListener open = v -> host.openMetric(v == boost.root ? Metrics.BOOST : v == oil.root ? Metrics.ALL[Metrics.OIL]
                : v == coolant.root ? Metrics.ALL[Metrics.COOLANT] : v == intake.root ? Metrics.ALL[Metrics.INTAKE] : Metrics.ALL[Metrics.VOLTAGE]);
        for (Tile t : new Tile[]{boost, oil, coolant, intake, voltage}) t.root.setOnClickListener(open);
        // Horizontal swipe switches the dial mode; a tap opens the detail of what the dial shows.
        // Decided on ACTION_UP from the down/up positions, so it does not depend on fling velocity.
        final float slop = android.view.ViewConfiguration.get(host).getScaledTouchSlop(), swipeMin = Ui.dp(host, 56);
        final float[] down = new float[2];
        View.OnTouchListener swipe = (v, e) -> {
            float dx = e.getX() - down[0], dy = e.getY() - down[1];
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: down[0] = e.getX(); down[1] = e.getY(); return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(dx) > slop && Math.abs(dx) > Math.abs(dy)) v.getParent().requestDisallowInterceptTouchEvent(true);
                    return true;
                case MotionEvent.ACTION_UP:
                    if (Math.abs(dx) >= swipeMin && Math.abs(dx) > 1.5f * Math.abs(dy)) setMode((mode + (dx < 0 ? 1 : 2)) % 3);
                    else if (Math.abs(dx) < slop && Math.abs(dy) < slop) {
                        v.performClick();
                        host.openMetric(mode == MODE_BOOST ? Metrics.BOOST : mode == MODE_BANDS ? bandAt(e.getY()) : Metrics.ALL[Metrics.RPM]);
                    }
                    return true;
                default: return true;
            }
        };
        gauge.setOnTouchListener(swipe);
        bands.setOnTouchListener(swipe);
        boostGauge.setOnTouchListener(swipe);
        applyMode();
    }

    private Metric bandAt(float y) { return BAND_METRICS[Math.max(0, Math.min(2, (int) (y / (bands.getHeight() / 3f))))]; }

    private void setMode(int m) {
        mode = m;
        host.getSharedPreferences("ui", 0).edit().putInt("dash_mode", m).apply();
        Segmented.select(modes, m);
        applyMode();
        render(host.store(), android.os.SystemClock.elapsedRealtime());
    }

    private void applyMode() {
        gauge.setVisibility(mode == MODE_TACH ? View.VISIBLE : View.GONE);
        bands.setVisibility(mode == MODE_BANDS ? View.VISIBLE : View.GONE);
        boostGauge.setVisibility(mode == MODE_BOOST ? View.VISIBLE : View.GONE);
        View shown = mode == MODE_TACH ? gauge : mode == MODE_BANDS ? bands : boostGauge;
        shown.setAlpha(0f);
        shown.setTranslationX(Ui.dp(host, 24));
        shown.animate().alpha(1f).translationX(0).setDuration(180).start();
    }

    private void renderBands(TelemetryStore s, long now) {
        for (int i = 0; i < 3; i++) {
            Metric m = BAND_METRICS[i];
            MetricState st = s.metric(m);
            BandsView.Row row = bands.rows[i];
            int status = st.status(now, true);
            double v = st.current(now);
            row.live = status == MetricState.LIVE;
            int level = row.live ? m.level(v) : Metric.LEVEL_NORMAL;
            row.value = Ui.value(m, v);
            row.color = Ui.levelColor(host, level);
            row.fraction = m.fraction(v);
            row.warnAt = Float.isNaN(m.warnAbove) ? Float.NaN : m.fraction(m.warnAbove);
            row.alarmAt = Float.isNaN(m.alarmAbove) ? Float.NaN : m.fraction(m.alarmAbove);
            if (!row.live) { row.hint = Ui.statusText(host, status, st.ageMs(now)); row.hintColor = Ui.statusColor(host, status); }
            else if (level != Metric.LEVEL_NORMAL) { row.hint = Ui.levelHint(host, m, level, v); row.hintColor = Ui.levelColor(host, level); }
            else { row.hint = host.getString(R.string.tile_peak, Ui.value(m, st.max), m.unit); row.hintColor = host.getColor(R.color.text_dim); }
        }
        bands.invalidate();
    }

    @Override public int title() { return R.string.tab_dashboard; }

    @Override public void onShow() {
        MetricState rpm = host.store().metrics[Metrics.RPM];
        trend.setLines(
                new TrendChartView.Line(rpm.history, cRpm, 0, 7000, "0", "7000 rpm", false),
                new TrendChartView.Line(host.store().boost.history, cBoost, -1f, 1.5f, "-1.0", "1.5 bar", true));
    }

    @Override public void render(TelemetryStore s, long now) {
        int mask = Plan.mask(host);
        MetricState rpm = s.metrics[Metrics.RPM], speed = s.metrics[Metrics.SPEED];
        boolean rpmLive = rpm.fresh(now);
        if (!s.session.equals(sessionShown)) { sessionShown = s.session; boostGauge.resetPeak(); }
        if (mode == MODE_TACH) gauge.set(rpm.current(now), rpmLive, rpm.max, Ui.value(speed.def, speed.current(now)), speed.def.unit);
        else if (mode == MODE_BANDS) renderBands(s, now);
        else boostGauge.set(s.boost.current(now), host.getString(R.string.boost_sub,
                Ui.value(Metrics.ALL[Metrics.MAP], s.metrics[Metrics.MAP].current(now)), Ui.value(Metrics.ALL[Metrics.BARO], s.metrics[Metrics.BARO].current(now))));
        boost.bind(s.boost, now, true);
        oil.bind(s.metrics[Metrics.OIL], now, true);
        coolant.bind(s.metrics[Metrics.COOLANT], now, true);
        intake.bind(s.metrics[Metrics.INTAKE], now, true);
        voltage.bind(s.metrics[Metrics.VOLTAGE], now, Plan.enabled(mask, Metrics.ALL[Metrics.VOLTAGE]));
        trend.invalidate();
        legend.setText(Ui.legend(new String[]{
                host.getString(R.string.legend_rpm, Ui.value(rpm.def, rpm.current(now))),
                host.getString(R.string.legend_boost, Ui.value(s.boost.def, s.boost.current(now)))}, new int[]{cRpm, cBoost}));

        // One banner at a time: permission/Bluetooth issue first, then demo notice, then link trouble.
        MainActivity.Issue issue = host.issue();
        if (issue != null) {
            show(issue.message, issue.action, v -> host.resolveIssue());
        } else if (s.isDemo) {
            show(host.getString(R.string.banner_demo), host.getString(R.string.banner_demo_off), v -> host.setDemo(false));
        } else if (!s.running && host.userStopped()) {
            show(host.getString(R.string.banner_stopped), host.getString(R.string.rec_start), v -> host.startCapture());
        } else if (s.link == TelemetryStore.LINK_READY && !s.vehicleFresh(now) && s.saved > 0) {
            show(host.getString(R.string.banner_vehicle_silent), null, null);
        } else banner.setVisibility(View.GONE);
    }

    private void show(String text, String action, View.OnClickListener click) {
        banner.setVisibility(View.VISIBLE);
        bannerText.setText(text);
        bannerAction.setVisibility(action == null ? View.GONE : View.VISIBLE);
        bannerAction.setText(action);
        bannerAction.setOnClickListener(click);
    }
}
