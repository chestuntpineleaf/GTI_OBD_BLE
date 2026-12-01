package cn.obd.recorder.ui;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.widget.TextView;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.MetricState;
import cn.obd.recorder.data.Metrics;
import java.util.Locale;

/** Small shared helpers: units, colors, status text. One place so every screen words things the same way. */
public final class Ui {
    public static final String DASH = "—";
    private static Typeface numeric;

    public static int dp(Context c, float v) { return Math.round(v * c.getResources().getDisplayMetrics().density); }
    public static int color(Context c, int res) { return c.getColor(res); }

    public static Typeface numeric() {
        if (numeric == null) numeric = Typeface.create("sans-serif-condensed", Typeface.BOLD);
        return numeric;
    }

    public static String fmt(double v, int decimals) {
        if (Double.isNaN(v) || Double.isInfinite(v)) return DASH;
        return String.format(Locale.ROOT, "%." + decimals + "f", v);
    }

    public static String value(Metric m, double v) { return fmt(v, m.decimals); }

    public static int levelColor(Context c, int level) {
        switch (level) {
            case Metric.LEVEL_COLD: return color(c, R.color.info);
            case Metric.LEVEL_WARN: return color(c, R.color.warn);
            case Metric.LEVEL_ALARM: return color(c, R.color.alarm);
            default: return color(c, R.color.text);
        }
    }

    /** Hint for a live value that crosses a threshold; empty when normal. */
    public static String levelHint(Context c, Metric m, int level, double v) {
        if (level == Metric.LEVEL_NORMAL) return "";
        boolean temp = m.group == Metric.GROUP_TEMP;
        if (level == Metric.LEVEL_COLD) return c.getString(R.string.level_cold);
        if (m.index == Metrics.VOLTAGE) return c.getString(v <= m.warnBelow ? R.string.level_volt_low : R.string.level_volt_high);
        if (!Float.isNaN(m.warnBelow) && v <= m.warnBelow) return c.getString(R.string.level_low);
        if (level == Metric.LEVEL_ALARM) return c.getString(temp ? R.string.level_temp_alarm : R.string.level_alarm);
        return c.getString(temp ? R.string.level_temp_warn : R.string.level_high);
    }

    public static int statusColor(Context c, int status) {
        switch (status) {
            case MetricState.LIVE: return color(c, R.color.ok);
            case MetricState.STALE: return color(c, R.color.warn);
            case MetricState.UNSUPPORTED: case MetricState.SUPPRESSED: return color(c, R.color.text_dim);
            default: return color(c, R.color.text_muted);
        }
    }

    public static String statusText(Context c, int status, long ageMs) {
        switch (status) {
            case MetricState.LIVE: return c.getString(R.string.status_live);
            case MetricState.STALE: return c.getString(R.string.status_stale, age(c, ageMs));
            case MetricState.UNSUPPORTED: return c.getString(R.string.status_unsupported);
            case MetricState.SUPPRESSED: return c.getString(R.string.status_suppressed);
            case MetricState.DISABLED: return c.getString(R.string.status_disabled);
            default: return c.getString(R.string.status_waiting);
        }
    }

    public static String supportText(Context c, int support) {
        switch (support) {
            case MetricState.SUPPORT_OBSERVED: return c.getString(R.string.support_observed);
            case MetricState.SUPPORT_CONFIRMED: return c.getString(R.string.support_confirmed);
            case MetricState.SUPPORT_UNSUPPORTED: return c.getString(R.string.support_unsupported);
            case MetricState.SUPPORT_SUPPRESSED: return c.getString(R.string.support_suppressed);
            default: return c.getString(R.string.support_unknown);
        }
    }

    public static String age(Context c, long ms) {
        if (ms < 0) return DASH;
        long s = ms / 1000;
        if (s < 60) return c.getString(R.string.age_seconds, s);
        if (s < 3600) return c.getString(R.string.age_minutes, s / 60);
        return c.getString(R.string.age_hours, s / 3600);
    }

    public static String duration(long ms) {
        long s = Math.max(0, ms / 1000);
        return s >= 3600 ? String.format(Locale.ROOT, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60)
                : String.format(Locale.ROOT, "%02d:%02d", s / 60, s % 60);
    }

    /** Rounded pill: tinted background, colored text, leading dot. */
    public static void chip(TextView t, String text, int color) {
        SpannableStringBuilder b = new SpannableStringBuilder("● ").append(text);
        b.setSpan(new ForegroundColorSpan(color), 0, 1, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        t.setText(b);
        t.setTextColor(color);
        GradientDrawable d = new GradientDrawable();
        d.setCornerRadius(dp(t.getContext(), 999));
        d.setColor((color & 0x00ffffff) | 0x1f000000);
        t.setBackground(d);
    }

    /** "● label value" legend entries in their series colors. */
    public static CharSequence legend(String[] labels, int[] colors) {
        SpannableStringBuilder b = new SpannableStringBuilder();
        for (int i = 0; i < labels.length; i++) {
            if (i > 0) b.append("   ");
            int start = b.length();
            b.append("● ");
            b.setSpan(new ForegroundColorSpan(colors[i]), start, start + 1, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            b.append(labels[i]);
        }
        return b;
    }

    private Ui() {}
}
