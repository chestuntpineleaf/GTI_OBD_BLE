package cn.obd.recorder.ui.widget;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.View;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Series;

/** Compact trend of the last {@link #windowMs}. Gaps longer than 6 s break the line instead of bridging them. */
public final class SparklineView extends View {
    private static final long GAP_MS = 6000;
    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(Paint.ANTI_ALIAS_FLAG),
            dot = new Paint(Paint.ANTI_ALIAS_FLAG), base = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path stroke = new Path(), area = new Path();
    private final float[] range = new float[2];
    private Series series;
    private int color;
    private float minSpan = 1;
    private boolean live;
    private long windowMs = 60000;
    private int shaderColor, shaderHeight;

    public SparklineView(Context c) { this(c, null); }

    public SparklineView(Context c, AttributeSet a) {
        super(c, a);
        float d = c.getResources().getDisplayMetrics().density;
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeWidth(1.6f * d);
        line.setStrokeJoin(Paint.Join.ROUND);
        line.setStrokeCap(Paint.Cap.ROUND);
        base.setStyle(Paint.Style.STROKE);
        base.setStrokeWidth(1 * d);
        base.setColor(c.getColor(R.color.outline));
        base.setPathEffect(new DashPathEffect(new float[]{3 * d, 4 * d}, 0));
        color = c.getColor(R.color.text_muted);
    }

    /** minSpan keeps sensor noise from filling the whole height. */
    public void bind(Series s, int color, float minSpan, boolean live) {
        this.series = s; this.color = color; this.minSpan = Math.max(1e-3f, minSpan); this.live = live;
        invalidate();
    }

    public void setWindow(long ms) { windowMs = ms; }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), pad = h * 0.12f;
        long now = SystemClock.elapsedRealtime(), since = now - windowMs;
        if (series == null || !series.range(since, range)) { c.drawLine(0, h / 2, w, h / 2, base); return; }
        float lo = range[0], hi = range[1];
        if (hi - lo < minSpan) { float mid = (hi + lo) / 2; lo = mid - minSpan / 2; hi = mid + minSpan / 2; }
        stroke.reset(); area.reset();
        boolean open = false;
        long prev = 0;
        float lastX = 0, lastY = 0, startX = 0;
        int alpha = live ? 255 : 110;
        for (int i = 0; i < series.size(); i++) {
            long t = series.timeAt(i);
            if (t < since) continue;
            float x = w * (t - since) / (float) windowMs;
            float y = h - pad - (h - 2 * pad) * (series.valueAt(i) - lo) / (hi - lo);
            if (open && t - prev > GAP_MS) { closeArea(lastX, startX, h); open = false; }
            if (!open) { stroke.moveTo(x, y); area.moveTo(x, h); area.lineTo(x, y); startX = x; open = true; }
            else { stroke.lineTo(x, y); area.lineTo(x, y); }
            prev = t; lastX = x; lastY = y;
        }
        if (open) closeArea(lastX, startX, h);
        if (shaderColor != color || shaderHeight != (int) h) {
            shaderColor = color; shaderHeight = (int) h;
            fill.setShader(new LinearGradient(0, 0, 0, h, (color & 0x00ffffff) | 0x40000000, color & 0x00ffffff, Shader.TileMode.CLAMP));
        }
        fill.setAlpha(alpha);
        c.drawPath(area, fill);
        line.setColor(color);
        line.setAlpha(alpha);
        c.drawPath(stroke, line);
        if (live && now - series.lastTime() < GAP_MS) {
            dot.setColor(color);
            c.drawCircle(lastX, lastY, line.getStrokeWidth() * 1.6f, dot);
        }
    }

    private void closeArea(float lastX, float startX, float h) { area.lineTo(lastX, h); area.lineTo(startX, h); area.close(); }
}
