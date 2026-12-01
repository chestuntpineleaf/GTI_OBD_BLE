package cn.obd.recorder.ui.widget;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.util.AttributeSet;
import android.view.View;
import cn.obd.recorder.R;
import cn.obd.recorder.ui.Ui;

/**
 * "三段式": three stacked bands (label + unit left, large value right, level bar with warn/alarm ticks),
 * the same layout as the ESP32 TEMP page. Invalid rows show a dash and their status text.
 */
public final class BandsView extends View {
    public static final class Row {
        public String label = "", unit = "", value = Ui.DASH, hint = "";
        public int color, hintColor;
        public float fraction, warnAt = Float.NaN, alarmAt = Float.NaN;
        public boolean live;
    }

    public final Row[] rows = {new Row(), new Row(), new Row()};
    private final Paint label = new Paint(Paint.ANTI_ALIAS_FLAG), value = new Paint(Paint.ANTI_ALIAS_FLAG),
            unit = new Paint(Paint.ANTI_ALIAS_FLAG), hint = new Paint(Paint.ANTI_ALIAS_FLAG),
            track = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(Paint.ANTI_ALIAS_FLAG), tick = new Paint(Paint.ANTI_ALIAS_FLAG),
            divider = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private final float d;
    private final int cDim, cWarn, cAlarm;

    public BandsView(Context c) { this(c, null); }

    public BandsView(Context c, AttributeSet a) {
        super(c, a);
        d = c.getResources().getDisplayMetrics().density;
        label.setColor(c.getColor(R.color.text_muted));
        label.setTextSize(12 * d);
        label.setLetterSpacing(0.15f);
        label.setFakeBoldText(true);
        unit.setColor(c.getColor(R.color.text_dim));
        unit.setTextSize(12 * d);
        hint.setTextSize(11 * d);
        value.setTypeface(Ui.numeric());
        value.setTextAlign(Paint.Align.RIGHT);
        value.setFontFeatureSettings("tnum");
        track.setColor(c.getColor(R.color.track));
        divider.setColor(c.getColor(R.color.outline_soft));
        divider.setStrokeWidth(1 * d);
        tick.setStrokeWidth(2 * d);
        cDim = c.getColor(R.color.text_dim); cWarn = c.getColor(R.color.warn); cAlarm = c.getColor(R.color.alarm);
    }

    @Override protected void onMeasure(int w, int h) {
        int width = MeasureSpec.getSize(w);
        int height = MeasureSpec.getMode(h) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(h) : width;
        setMeasuredDimension(width, height);
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), pad = 20 * d, inset = h * 0.04f, band = (h - 2 * inset) / 3f;
        c.translate(0, inset);
        value.setTextSize(Math.min(band * 0.52f, w * 0.2f));
        for (int i = 0; i < 3; i++) {
            Row row = rows[i];
            float top = band * i, base = top + band * 0.62f;
            if (i > 0) c.drawLine(pad, top, w - pad, top, divider);
            c.drawText(row.label, pad, top + band * 0.30f, label);
            c.drawText(row.unit, pad, top + band * 0.30f + 17 * d, unit);
            hint.setColor(row.hintColor);
            c.drawText(row.hint, pad, base + 2 * d, hint);
            value.setColor(row.live ? row.color : cDim);
            c.drawText(row.value, w - pad, base, value);
            // Level bar with warn/alarm ticks.
            float by = top + band * 0.80f, bh = 5 * d, x0 = pad, x1 = w - pad;
            r.set(x0, by, x1, by + bh);
            c.drawRoundRect(r, bh / 2, bh / 2, track);
            if (row.live && row.fraction > 0) {
                fill.setColor(row.color);
                r.set(x0, by, x0 + (x1 - x0) * row.fraction, by + bh);
                c.drawRoundRect(r, bh / 2, bh / 2, fill);
            }
            if (!Float.isNaN(row.warnAt)) { tick.setColor(cWarn); float x = x0 + (x1 - x0) * row.warnAt; c.drawLine(x, by - 4 * d, x, by + bh + 4 * d, tick); }
            if (!Float.isNaN(row.alarmAt)) { tick.setColor(cAlarm); float x = x0 + (x1 - x0) * row.alarmAt; c.drawLine(x, by - 4 * d, x, by + bh + 4 * d, tick); }
        }
    }
}
