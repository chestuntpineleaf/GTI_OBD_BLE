package cn.obd.recorder.ui.widget;

import android.content.Context;
import android.graphics.BlurMaskFilter;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.View;
import cn.obd.recorder.R;
import cn.obd.recorder.ui.Ui;

/**
 * Tachometer drawn like the ESP32 page: 270° arc, 0..7000 rpm, ticks every 125 rpm, red zone from 6000.
 * The arc eases toward the latest reading; the number always shows the latest reading itself, never an
 * interpolated value. Invalid data empties the arc and shows a dash.
 */
public final class GaugeView extends View {
    private static final float START = 135, SWEEP = 270, MAX = 7000, RED = 6000, AMBER = 5000, SHIFT = 6300;

    private final Paint disc = new Paint(Paint.ANTI_ALIAS_FLAG), track = new Paint(Paint.ANTI_ALIAS_FLAG),
            zone = new Paint(Paint.ANTI_ALIAS_FLAG), arc = new Paint(Paint.ANTI_ALIAS_FLAG), glow = new Paint(Paint.ANTI_ALIAS_FLAG),
            tick = new Paint(Paint.ANTI_ALIAS_FLAG), label = new Paint(Paint.ANTI_ALIAS_FLAG), number = new Paint(Paint.ANTI_ALIAS_FLAG),
            caption = new Paint(Paint.ANTI_ALIAS_FLAG), ring = new Paint(Paint.ANTI_ALIAS_FLAG), peakPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF oval = new RectF();
    private final int cText, cMuted, cDim, cRed, cAmber, cTrack, cSurface, cBg;
    private float target, shown, peak = Float.NaN;
    private boolean valid;
    private String speed = Ui.DASH, speedUnit = "km/h", caption1 = "×1000 r/min";
    private long lastFrame;
    private float glowRadius = -1, discKey = -1;

    public GaugeView(Context c) { this(c, null); }

    public GaugeView(Context c, AttributeSet a) {
        super(c, a);
        cText = c.getColor(R.color.text); cMuted = c.getColor(R.color.text_muted); cDim = c.getColor(R.color.text_dim);
        cRed = c.getColor(R.color.accent); cAmber = c.getColor(R.color.warn); cTrack = c.getColor(R.color.track);
        cSurface = c.getColor(R.color.surface); cBg = c.getColor(R.color.bg);
        for (Paint p : new Paint[]{track, zone, arc, glow, ring, tick, peakPaint}) p.setStyle(Paint.Style.STROKE);
        track.setColor(cTrack);
        zone.setColor((cRed & 0x00ffffff) | 0x59000000);
        arc.setStrokeCap(Paint.Cap.BUTT);
        tick.setStrokeCap(Paint.Cap.BUTT);
        label.setTextAlign(Paint.Align.CENTER);
        label.setTypeface(Ui.numeric());
        number.setTextAlign(Paint.Align.CENTER);
        number.setTypeface(Ui.numeric());
        number.setFontFeatureSettings("tnum");
        caption.setTextAlign(Paint.Align.CENTER);
        caption.setLetterSpacing(0.25f);
        peakPaint.setColor(cMuted);
        peakPaint.setStrokeCap(Paint.Cap.ROUND);
        setContentDescription(c.getString(R.string.gauge_desc));
    }

    /** rpm NaN or !valid shows the empty state. peak NaN hides the peak marker. */
    public void set(double rpm, boolean valid, double peak, String speed, String speedUnit) {
        this.valid = valid && !Double.isNaN(rpm);
        this.target = this.valid ? (float) Math.max(0, rpm) : 0;
        this.peak = Double.isNaN(peak) ? Float.NaN : (float) peak;
        this.speed = speed; this.speedUnit = speedUnit;
        setContentDescription(getContext().getString(R.string.gauge_desc_value, this.valid ? Math.round(rpm) + " rpm" : Ui.DASH, speed + " " + speedUnit));
        invalidate();
    }

    @Override protected void onMeasure(int w, int h) {
        int width = MeasureSpec.getSize(w), height = MeasureSpec.getSize(h);
        int size = MeasureSpec.getMode(h) == MeasureSpec.UNSPECIFIED ? width : Math.min(width, height);
        if (MeasureSpec.getMode(w) == MeasureSpec.UNSPECIFIED) size = height;
        setMeasuredDimension(MeasureSpec.getMode(w) == MeasureSpec.EXACTLY ? width : size,
                MeasureSpec.getMode(h) == MeasureSpec.EXACTLY ? height : size);
    }

    private int colorFor(float rpm) { return rpm >= RED ? cRed : rpm >= AMBER ? cAmber : cText; }
    private static float angle(float rpm) { return START + SWEEP * Math.max(0, Math.min(1, rpm / MAX)); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), s = Math.min(w, h), cx = w / 2, cy = h / 2;
        float r = s / 2 - s * 0.035f, stroke = s * 0.03f;
        long now = SystemClock.uptimeMillis();
        float dt = lastFrame == 0 ? 16 : Math.min(64, now - lastFrame);
        lastFrame = now;
        shown += (target - shown) * (float) (1 - Math.exp(-dt / 140.0));
        boolean animating = Math.abs(target - shown) > 2;
        if (!animating) shown = target;

        // Backdrop disc with a faint center light, like the AMOLED glass.
        if (discKey != w * 10000 + h) {
            discKey = w * 10000 + h;
            disc.setShader(new RadialGradient(cx, cy - s * 0.1f, r, 0xff111418, cBg, Shader.TileMode.CLAMP));
        }
        c.drawCircle(cx, cy, r + stroke, disc);

        float rr = r - stroke / 2;
        oval.set(cx - rr, cy - rr, cx + rr, cy + rr);
        track.setStrokeWidth(stroke);
        c.drawArc(oval, START, SWEEP, false, track);
        zone.setStrokeWidth(stroke);
        c.drawArc(oval, angle(RED), angle(MAX) - angle(RED), false, zone);

        // Ticks and labels.
        float outer = r - stroke - s * 0.025f;
        label.setTextSize(s * 0.048f);
        for (int i = 0; i <= 56; i++) {
            float rpm = i * 125f;
            double a = Math.toRadians(angle(rpm));
            boolean major = i % 8 == 0;
            float inner = outer - (major ? s * 0.045f : s * 0.022f);
            tick.setStrokeWidth(major ? s * 0.009f : s * 0.004f);
            tick.setColor(rpm >= RED ? cRed : major ? 0xffa1a6ab : cDim);
            float cos = (float) Math.cos(a), sin = (float) Math.sin(a);
            c.drawLine(cx + inner * cos, cy + inner * sin, cx + outer * cos, cy + outer * sin, tick);
            if (major) {
                float lr = outer - s * 0.095f;
                label.setColor(rpm >= RED ? cRed : cMuted);
                c.drawText(Integer.toString(i / 8), cx + lr * cos, cy + lr * sin + label.getTextSize() * 0.36f, label);
            }
        }

        // Value arc with glow.
        if (valid && shown > 1) {
            int col = colorFor(shown);
            float sweep = angle(shown) - START;
            if (glowRadius != s * 0.03f) { glowRadius = s * 0.03f; glow.setMaskFilter(new BlurMaskFilter(glowRadius, BlurMaskFilter.Blur.NORMAL)); }
            glow.setStrokeWidth(stroke * 1.8f);
            glow.setColor((col & 0x00ffffff) | 0x55000000);
            c.drawArc(oval, START, sweep, false, glow);
            arc.setStrokeWidth(stroke);
            arc.setColor(col);
            c.drawArc(oval, START, sweep, false, arc);
        }

        // Session peak marker across the track.
        if (!Float.isNaN(peak) && peak > 0) {
            double a = Math.toRadians(angle(peak));
            float cos = (float) Math.cos(a), sin = (float) Math.sin(a);
            peakPaint.setStrokeWidth(s * 0.008f);
            c.drawLine(cx + (rr - stroke) * cos, cy + (rr - stroke) * sin, cx + (rr + stroke) * cos, cy + (rr + stroke) * sin, peakPaint);
        }

        // Shift light: outer ring pulses at 4 Hz while at or above SHIFT rpm.
        boolean shift = valid && target >= SHIFT;
        if (shift) {
            float phase = (float) (0.5 + 0.5 * Math.sin(now / 1000.0 * Math.PI * 8));
            ring.setStrokeWidth(s * 0.012f);
            ring.setColor((cRed & 0x00ffffff) | ((int) (60 + 195 * phase) << 24));
            c.drawCircle(cx, cy, r + stroke * 0.6f, ring);
        }

        // Center readout.
        caption.setTextSize(s * 0.034f);
        caption.setColor(cMuted);
        c.drawText(caption1, cx, cy - s * 0.17f, caption);
        number.setTextSize(s * 0.25f);
        number.setColor(valid ? (target >= RED ? cRed : cText) : cDim);
        c.drawText(valid ? Integer.toString(Math.round(target)) : Ui.DASH, cx, cy + s * 0.07f, number);
        caption.setColor(cRed);
        caption.setTextSize(s * 0.036f);
        c.drawText("RPM", cx, cy + s * 0.135f, caption);

        // Speed in the bottom opening of the arc.
        number.setTextSize(s * 0.095f);
        number.setColor(Ui.DASH.equals(speed) ? cDim : cText);
        c.drawText(speed, cx, cy + r * 0.70f, number);
        caption.setColor(cMuted);
        caption.setTextSize(s * 0.03f);
        c.drawText(speedUnit, cx, cy + r * 0.70f + s * 0.05f, caption);

        if (animating || shift) postInvalidateOnAnimation();
        else lastFrame = 0;
    }
}
