package cn.obd.recorder.ui.widget;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.View;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Series;
import java.util.ArrayList;

/**
 * Time chart with one or two series, each on its own scale (first on the left axis, second on the right).
 * Gaps longer than 6 s break the line so missing data is visible.
 */
public final class TrendChartView extends View {
    private static final long GAP_MS = 6000;

    public static final class Line {
        final Series series; final int color; final float min, max; final String minLabel, maxLabel; final boolean zeroLine;
        public Line(Series s, int color, float min, float max, String minLabel, String maxLabel, boolean zeroLine) {
            this.series = s; this.color = color; this.min = min; this.max = max;
            this.minLabel = minLabel; this.maxLabel = maxLabel; this.zeroLine = zeroLine;
        }
    }

    private final ArrayList<Line> lines = new ArrayList<>();
    private final Paint grid = new Paint(Paint.ANTI_ALIAS_FLAG), path = new Paint(Paint.ANTI_ALIAS_FLAG),
            text = new Paint(Paint.ANTI_ALIAS_FLAG), zero = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path p = new Path();
    private long windowMs = 60000;
    private final float d;
    private final String nowLabel;

    public TrendChartView(Context c) { this(c, null); }

    public TrendChartView(Context c, AttributeSet a) {
        super(c, a);
        d = c.getResources().getDisplayMetrics().density;
        grid.setStyle(Paint.Style.STROKE);
        grid.setStrokeWidth(1 * d);
        grid.setColor(c.getColor(R.color.outline_soft));
        zero.setStyle(Paint.Style.STROKE);
        zero.setStrokeWidth(1 * d);
        zero.setPathEffect(new DashPathEffect(new float[]{4 * d, 4 * d}, 0));
        path.setStyle(Paint.Style.STROKE);
        path.setStrokeWidth(2 * d);
        path.setStrokeJoin(Paint.Join.ROUND);
        path.setStrokeCap(Paint.Cap.ROUND);
        text.setTextSize(10 * d);
        text.setColor(c.getColor(R.color.text_dim));
        nowLabel = c.getString(R.string.chart_now);
    }

    public void setLines(Line... ls) {
        lines.clear();
        for (Line l : ls) lines.add(l);
        invalidate();
    }

    public void setWindow(long ms) { windowMs = ms; invalidate(); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        float top = 14 * d, bottom = h - 18 * d, left = 0, right = w;
        for (int i = 0; i <= 3; i++) {
            float y = top + (bottom - top) * i / 3f;
            c.drawLine(left, y, right, y, grid);
        }
        // Time axis
        text.setTextAlign(Paint.Align.LEFT);
        c.drawText("-" + windowMs / 1000 + "s", left, h - 4 * d, text);
        text.setTextAlign(Paint.Align.CENTER);
        c.drawText("-" + windowMs / 2000 + "s", (left + right) / 2, h - 4 * d, text);
        text.setTextAlign(Paint.Align.RIGHT);
        c.drawText(nowLabel, right, h - 4 * d, text);

        long now = SystemClock.elapsedRealtime(), since = now - windowMs;
        for (int k = 0; k < lines.size(); k++) {
            Line l = lines.get(k);
            float span = l.max - l.min;
            // Axis labels in the series color, left for the first series, right for the second.
            text.setColor((l.color & 0x00ffffff) | 0xb0000000);
            text.setTextAlign(k == 0 ? Paint.Align.LEFT : Paint.Align.RIGHT);
            float x = k == 0 ? left : right;
            c.drawText(l.maxLabel, x, top - 4 * d, text);
            c.drawText(l.minLabel, x, bottom - 4 * d, text);
            if (l.zeroLine && l.min < 0 && l.max > 0) {
                float y = bottom - (bottom - top) * (0 - l.min) / span;
                zero.setColor((l.color & 0x00ffffff) | 0x55000000);
                c.drawLine(left, y, right, y, zero);
            }
            p.reset();
            boolean open = false;
            long prev = 0;
            for (int i = 0; i < l.series.size(); i++) {
                long t = l.series.timeAt(i);
                if (t < since) continue;
                float px = left + (right - left) * (t - since) / (float) windowMs;
                float v = Math.max(l.min, Math.min(l.max, l.series.valueAt(i)));
                float py = bottom - (bottom - top) * (v - l.min) / span;
                if (open && t - prev > GAP_MS) open = false;
                if (!open) { p.moveTo(px, py); open = true; } else p.lineTo(px, py);
                prev = t;
            }
            path.setColor(l.color);
            c.drawPath(p, path);
        }
        text.setColor(getContext().getColor(R.color.text_dim));
    }
}
