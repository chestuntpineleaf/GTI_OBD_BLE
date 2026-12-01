package cn.obd.recorder.ui.widget;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.View;
import cn.obd.recorder.R;
import cn.obd.recorder.ui.Ui;

/**
 * Boost gauge, -1.0 .. 1.5 bar on a 270° arc: vacuum drawn from zero leftwards in cyan, boost rightwards in red.
 * A peak marker holds the highest value and fades out 5 s after the live value drops below it.
 */
public final class BoostGaugeView extends View {
    private static final float MIN = -1f, MAX = 1.5f, START = 135, SWEEP = 270;
    private static final long HOLD_MS = 5000, FADE_MS = 800;
    private final Paint track = new Paint(Paint.ANTI_ALIAS_FLAG), arc = new Paint(Paint.ANTI_ALIAS_FLAG), tick = new Paint(Paint.ANTI_ALIAS_FLAG),
            label = new Paint(Paint.ANTI_ALIAS_FLAG), number = new Paint(Paint.ANTI_ALIAS_FLAG), caption = new Paint(Paint.ANTI_ALIAS_FLAG),
            peakPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF oval = new RectF();
    private final int cText, cMuted, cDim, cRed, cCyan;
    private float value = Float.NaN, shown, peak = Float.NaN;
    private long peakDropAt, lastFrame;
    private String sub = "";

    public BoostGaugeView(Context c) { this(c, null); }

    public BoostGaugeView(Context c, AttributeSet a) {
        super(c, a);
        cText = c.getColor(R.color.text); cMuted = c.getColor(R.color.text_muted); cDim = c.getColor(R.color.text_dim);
        cRed = c.getColor(R.color.accent); cCyan = c.getColor(R.color.info);
        for (Paint p : new Paint[]{track, arc, tick, peakPaint}) p.setStyle(Paint.Style.STROKE);
        track.setColor(c.getColor(R.color.track));
        arc.setStrokeCap(Paint.Cap.BUTT);
        peakPaint.setStrokeCap(Paint.Cap.ROUND);
        label.setTextAlign(Paint.Align.CENTER); label.setTypeface(Ui.numeric());
        number.setTextAlign(Paint.Align.CENTER); number.setTypeface(Ui.numeric()); number.setFontFeatureSettings("tnum");
        caption.setTextAlign(Paint.Align.CENTER); caption.setLetterSpacing(0.25f);
    }

    /** NaN shows the empty state; the peak resets when a new session starts (resetPeak). */
    public void set(double bar, String detail) {
        long now = SystemClock.uptimeMillis();
        value = Double.isNaN(bar) ? Float.NaN : (float) bar;
        sub = detail;
        if (!Float.isNaN(value)) {
            if (Float.isNaN(peak) || value >= peak) { peak = value; peakDropAt = 0; }
            else if (peakDropAt == 0) peakDropAt = now;
        }
        setContentDescription(getContext().getString(R.string.boost_desc, Float.isNaN(value) ? Ui.DASH : Ui.fmt(value, 2)));
        invalidate();
    }

    public void resetPeak() { peak = Float.NaN; peakDropAt = 0; invalidate(); }

    @Override protected void onMeasure(int w, int h) {
        int width = MeasureSpec.getSize(w);
        int height = MeasureSpec.getMode(h) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(h) : width;
        setMeasuredDimension(width, height);
    }

    private static float angle(float v) { return START + SWEEP * Math.max(0, Math.min(1, (v - MIN) / (MAX - MIN))); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), s = Math.min(w, h), cx = w / 2, cy = h / 2;
        float r = s / 2 - s * 0.06f, stroke = s * 0.05f;
        long now = SystemClock.uptimeMillis();
        float dt = lastFrame == 0 ? 16 : Math.min(64, now - lastFrame);
        lastFrame = now;
        float target = Float.isNaN(value) ? 0 : value;
        shown += (target - shown) * (float) (1 - Math.exp(-dt / 120.0));
        boolean animating = Math.abs(target - shown) > 0.005f;
        oval.set(cx - r, cy - r, cx + r, cy + r);
        track.setStrokeWidth(stroke);
        c.drawArc(oval, START, SWEEP, false, track);
        // Ticks every 0.25 bar, labels every 0.5.
        label.setTextSize(s * 0.05f);
        for (int i = 0; i <= 10; i++) {
            float v = MIN + i * 0.25f;
            double a = Math.toRadians(angle(v));
            boolean major = i % 2 == 0;
            float outer = r - stroke * 0.8f, inner = outer - (major ? s * 0.04f : s * 0.02f);
            tick.setStrokeWidth(major ? s * 0.008f : s * 0.004f);
            tick.setColor(v > 0.001f ? cRed : v < -0.001f ? cCyan : cText);
            float cos = (float) Math.cos(a), sin = (float) Math.sin(a);
            c.drawLine(cx + inner * cos, cy + inner * sin, cx + outer * cos, cy + outer * sin, tick);
            if (major) {
                float lr = inner - s * 0.065f;
                label.setColor(cMuted);
                c.drawText(Ui.fmt(v, 1), cx + lr * cos, cy + lr * sin + label.getTextSize() * 0.36f, label);
            }
        }
        if (!Float.isNaN(value)) {
            float zero = angle(0), at = angle(shown);
            arc.setStrokeWidth(stroke);
            arc.setColor(shown >= 0 ? cRed : cCyan);
            c.drawArc(oval, Math.min(zero, at), Math.abs(at - zero), false, arc);
        }
        // Peak marker: holds, then fades 5 s after the value drops below it.
        if (!Float.isNaN(peak)) {
            int alpha = 255;
            if (peakDropAt > 0) {
                long since = now - peakDropAt;
                if (since > HOLD_MS + FADE_MS) { peak = Float.NaN; peakDropAt = 0; alpha = 0; }
                else if (since > HOLD_MS) alpha = (int) (255 * (1 - (since - HOLD_MS) / (float) FADE_MS));
                animating = true;
            }
            if (alpha > 0 && !Float.isNaN(peak)) {
                double a = Math.toRadians(angle(peak));
                float cos = (float) Math.cos(a), sin = (float) Math.sin(a);
                peakPaint.setStrokeWidth(s * 0.012f);
                peakPaint.setColor((cText & 0x00ffffff) | (alpha << 24));
                c.drawLine(cx + (r - stroke) * cos, cy + (r - stroke) * sin, cx + (r + stroke) * cos, cy + (r + stroke) * sin, peakPaint);
                caption.setTextSize(s * 0.036f);
                caption.setColor((cMuted & 0x00ffffff) | (alpha << 24));
                c.drawText("PEAK " + Ui.fmt(peak, 2), cx, cy + s * 0.22f, caption);
            }
        }
        caption.setTextSize(s * 0.04f);
        caption.setColor(Float.isNaN(value) ? cDim : value >= 0 ? cRed : cCyan);
        c.drawText(Float.isNaN(value) ? "BOOST" : value >= 0 ? "BOOST" : "VACUUM", cx, cy - s * 0.15f, caption);
        number.setTextSize(s * 0.19f);
        number.setColor(Float.isNaN(value) ? cDim : cText);
        c.drawText(Float.isNaN(value) ? Ui.DASH : (value > 0 ? "+" : "") + Ui.fmt(value, 2), cx, cy + s * 0.08f, number);
        caption.setColor(cMuted);
        caption.setTextSize(s * 0.04f);
        c.drawText("bar", cx, cy + s * 0.15f, caption);
        caption.setTextSize(s * 0.032f);
        caption.setColor(cMuted);
        c.drawText(sub, cx, cy + r * 0.80f, caption);
        if (animating) postInvalidateOnAnimation(); else lastFrame = 0;
    }
}
