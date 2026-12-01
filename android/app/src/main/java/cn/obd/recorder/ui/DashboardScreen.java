package cn.obd.recorder.ui;

import android.view.View;
import android.widget.TextView;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.R;
import cn.obd.recorder.data.MetricState;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import cn.obd.recorder.ui.widget.GaugeView;
import cn.obd.recorder.ui.widget.TrendChartView;

/** Glanceable drive view, same hierarchy as the ESP32 main page: RPM, then boost and oil, then the rest. */
public final class DashboardScreen extends Screen {
    private final GaugeView gauge;
    private final Tile boost, oil, coolant, intake, voltage;
    private final TrendChartView trend;
    private final TextView legend, bannerText;
    private final View banner;
    private final TextView bannerAction;
    private final int cRpm, cBoost;

    public DashboardScreen(MainActivity host) {
        super(host, R.layout.screen_dashboard);
        gauge = find(R.id.gauge);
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
        gauge.setOnClickListener(v -> host.openMetric(Metrics.ALL[Metrics.RPM]));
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
        gauge.set(rpm.current(now), rpmLive, rpm.max, Ui.value(speed.def, speed.current(now)), speed.def.unit);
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
