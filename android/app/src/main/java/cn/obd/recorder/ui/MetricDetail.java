package cn.obd.recorder.ui;

import android.app.AlertDialog;
import android.os.SystemClock;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.MetricState;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import cn.obd.recorder.ui.widget.TrendChartView;

/** Live detail of one metric: big value, 2 min chart, session min/avg/max and how the value is judged. */
public final class MetricDetail implements TelemetryStore.Listener {
    private final MainActivity host;
    private final Metric m;
    private final TextView value, status, stats, info;
    private final TrendChartView chart;
    private AlertDialog dialog;

    public static void show(MainActivity host, Metric m) { new MetricDetail(host, m).open(); }

    private MetricDetail(MainActivity host, Metric m) {
        this.host = host; this.m = m;
        int pad = Ui.dp(host, 22);
        LinearLayout box = new LinearLayout(host);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, Ui.dp(host, 8), pad, 0);
        TextView code = new TextView(host);
        code.setTextAppearance(R.style.T_Caption);
        code.setText(m.code + " · " + m.pidLabel());
        box.addView(code);
        value = new TextView(host);
        value.setTextAppearance(R.style.T_Value);
        value.setTextSize(44);
        value.setGravity(Gravity.START);
        box.addView(value);
        status = new TextView(host);
        status.setTextSize(12);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
        lp.topMargin = Ui.dp(host, 4);
        box.addView(status, lp);
        chart = new TrendChartView(host);
        chart.setWindow(120000);
        String lo = Ui.fmt(m.min, m.decimals), hi = Ui.fmt(m.max, m.decimals) + " " + m.unit;
        chart.setLines(new TrendChartView.Line(host.store().metric(m).history, host.getColor(m == Metrics.BOOST ? R.color.info : R.color.accent),
                m.min, m.max, lo, hi, m.min < 0));
        LinearLayout.LayoutParams cp = new LinearLayout.LayoutParams(-1, Ui.dp(host, 170));
        cp.topMargin = Ui.dp(host, 16);
        box.addView(chart, cp);
        stats = new TextView(host);
        stats.setTextAppearance(R.style.T_Body);
        LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(-1, -2);
        sp.topMargin = Ui.dp(host, 14);
        box.addView(stats, sp);
        info = new TextView(host);
        info.setTextAppearance(R.style.T_Muted);
        LinearLayout.LayoutParams ip = new LinearLayout.LayoutParams(-1, -2);
        ip.topMargin = Ui.dp(host, 10);
        box.addView(info, ip);
        dialog = new AlertDialog.Builder(host).setTitle(m.name).setView(box).setPositiveButton(R.string.close, null).create();
        dialog.setOnDismissListener(d -> host.store().removeListener(this));
    }

    private void open() {
        onTelemetry(host.store());
        host.store().addListener(this);
        dialog.show();
    }

    @Override public void onTelemetry(TelemetryStore s) {
        long now = SystemClock.elapsedRealtime();
        MetricState st = s.metric(m);
        boolean enabled = Plan.enabled(Plan.mask(host), m);
        int code = st.status(now, enabled);
        double v = st.current(now);
        int level = code == MetricState.LIVE ? m.level(v) : Metric.LEVEL_NORMAL;
        value.setText(Ui.value(m, v) + " " + m.unit);
        value.setTextColor(code == MetricState.LIVE ? Ui.levelColor(host, level) : host.getColor(R.color.text_dim));
        String text = level != Metric.LEVEL_NORMAL ? Ui.levelHint(host, m, level, v) : Ui.statusText(host, code, st.ageMs(now));
        Ui.chip(status, text, level != Metric.LEVEL_NORMAL ? Ui.levelColor(host, level) : Ui.statusColor(host, code));
        int pad = Ui.dp(host, 8);
        status.setPadding(pad, Ui.dp(host, 3), pad, Ui.dp(host, 3));
        stats.setText(host.getString(R.string.detail_stats, Ui.value(m, st.min), Ui.value(m, st.average()), Ui.value(m, st.max), st.count));
        info.setText(host.getString(R.string.detail_info, Ui.supportText(host, st.support), st.def.staleMs / 1000,
                host.getString(enabled ? R.string.detail_collected : R.string.detail_not_collected)));
        chart.invalidate();
    }
}
