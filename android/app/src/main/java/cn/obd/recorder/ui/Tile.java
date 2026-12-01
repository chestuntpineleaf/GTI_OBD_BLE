package cn.obd.recorder.ui;

import android.content.Context;
import android.view.View;
import android.widget.TextView;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.MetricState;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.ui.widget.SparklineView;

/** Binds one metric to an included view_tile layout. */
final class Tile {
    final View root;
    private final TextView label, value, unit, hint;
    private final SparklineView spark;
    private final Metric metric;

    Tile(View root, Metric metric, boolean compact) {
        this.root = root; this.metric = metric;
        label = root.findViewById(R.id.tile_label);
        value = root.findViewById(R.id.tile_value);
        unit = root.findViewById(R.id.tile_unit);
        hint = root.findViewById(R.id.tile_hint);
        spark = root.findViewById(R.id.tile_spark);
        label.setText(metric.code);
        unit.setText(metric.unit);
        if (compact) value.setTextSize(24);
        root.setContentDescription(metric.name);
    }

    void bind(MetricState s, long now, boolean enabled) {
        Context c = root.getContext();
        int status = s.status(now, enabled);
        boolean live = status == MetricState.LIVE;
        double v = s.current(now);
        int level = live ? metric.level(v) : Metric.LEVEL_NORMAL;
        value.setText(Ui.value(metric, v));
        value.setTextColor(live ? Ui.levelColor(c, level) : c.getColor(R.color.text_dim));
        int accent = metric == Metrics.BOOST ? c.getColor(R.color.info) : live && level != Metric.LEVEL_NORMAL ? Ui.levelColor(c, level) : c.getColor(R.color.text_muted);
        spark.bind(s.history, accent, (metric.max - metric.min) * 0.08f, live);
        String text;
        int color = c.getColor(R.color.text_muted);
        if (!live) { text = Ui.statusText(c, status, s.ageMs(now)); color = Ui.statusColor(c, status); }
        else if (level != Metric.LEVEL_NORMAL) { text = Ui.levelHint(c, metric, level, v); color = Ui.levelColor(c, level); }
        else if (!Double.isNaN(s.max)) text = c.getString(R.string.tile_peak, Ui.value(metric, s.max), metric.unit);
        else text = c.getString(R.string.status_live);
        hint.setText(text);
        hint.setTextColor(color);
        root.setContentDescription(metric.name + " " + Ui.value(metric, v) + " " + metric.unit + "，" + text);
    }
}
