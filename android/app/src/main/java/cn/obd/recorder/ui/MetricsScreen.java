package cn.obd.recorder.ui;

import android.view.LayoutInflater;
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
import cn.obd.recorder.ui.widget.SparklineView;
import java.util.ArrayList;

/** Every metric with value, 60 s trend and one status word; grouped so 25 rows stay scannable. */
public final class MetricsScreen extends Screen {
    private static final int[] GROUPS = {-1, Metric.GROUP_ENGINE, Metric.GROUP_AIR, Metric.GROUP_TEMP, Metric.GROUP_FUEL};
    private final LinearLayout list, groups;
    private final TextView summary;
    private final ArrayList<Row> rows = new ArrayList<>();
    private int group;

    private final class Row {
        final Metric m; final View root; final TextView value, unit, status; final SparklineView spark;
        Row(Metric m) {
            this.m = m;
            root = LayoutInflater.from(host).inflate(R.layout.item_metric, list, false);
            ((TextView) root.findViewById(R.id.m_name)).setText(m.name);
            ((TextView) root.findViewById(R.id.m_code)).setText(m.code + " · " + m.pidLabel());
            value = root.findViewById(R.id.m_value);
            unit = root.findViewById(R.id.m_unit);
            status = root.findViewById(R.id.m_status);
            spark = root.findViewById(R.id.m_spark);
            unit.setText(m.unit);
            root.setOnClickListener(v -> host.openMetric(m));
        }
        void bind(MetricState s, long now, boolean enabled) {
            int st = s.status(now, enabled);
            boolean live = st == MetricState.LIVE;
            double v = s.current(now);
            int level = live ? m.level(v) : Metric.LEVEL_NORMAL;
            value.setText(Ui.value(m, v));
            value.setTextColor(live ? Ui.levelColor(host, level) : host.getColor(R.color.text_dim));
            String text = live && level != Metric.LEVEL_NORMAL ? Ui.levelHint(host, m, level, v) : Ui.statusText(host, st, s.ageMs(now));
            int color = live && level != Metric.LEVEL_NORMAL ? Ui.levelColor(host, level) : Ui.statusColor(host, st);
            Ui.chip(status, text, color);
            int pad = Ui.dp(host, 7);
            status.setPadding(pad, Ui.dp(host, 2), pad, Ui.dp(host, 2));
            spark.bind(s.history, live ? host.getColor(m == Metrics.BOOST ? R.color.info : R.color.accent) : host.getColor(R.color.text_dim),
                    (m.max - m.min) * 0.05f, live);
            root.setAlpha(st == MetricState.DISABLED || st == MetricState.UNSUPPORTED ? 0.55f : 1f);
            root.setContentDescription(m.name + " " + Ui.value(m, v) + " " + m.unit + "，" + text);
        }
    }

    public MetricsScreen(MainActivity host) {
        super(host, R.layout.screen_metrics);
        list = find(R.id.metric_list);
        groups = find(R.id.groups);
        summary = find(R.id.metrics_summary);
        Segmented.fill(groups, host.getResources().getStringArray(R.array.metric_groups), 0, false, i -> { group = i; rebuild(); });
        rebuild();
    }

    private void rebuild() {
        list.removeAllViews();
        rows.clear();
        int g = GROUPS[group];
        if (g < 0 || g == Metrics.BOOST.group) rows.add(new Row(Metrics.BOOST));
        for (Metric m : Metrics.group(g)) rows.add(new Row(m));
        for (Row r : rows) list.addView(r.root);
        render(host.store(), android.os.SystemClock.elapsedRealtime());
    }

    @Override public int title() { return R.string.tab_metrics; }

    @Override public void render(TelemetryStore s, long now) {
        int mask = Plan.mask(host);
        int live = 0, stale = 0, unsupported = 0, disabled = 0;
        for (Metric m : Metrics.ALL) {
            int st = s.metric(m).status(now, Plan.enabled(mask, m));
            if (st == MetricState.LIVE) live++;
            else if (st == MetricState.STALE) stale++;
            else if (st == MetricState.UNSUPPORTED || st == MetricState.SUPPRESSED) unsupported++;
            else if (st == MetricState.DISABLED) disabled++;
        }
        summary.setText(host.getString(R.string.metrics_summary, live, Metrics.COUNT, stale, unsupported, disabled));
        for (Row r : rows) r.bind(s.metric(r.m), now, Plan.enabled(mask, r.m));
    }
}
