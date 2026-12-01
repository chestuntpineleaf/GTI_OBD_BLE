package cn.obd.recorder.ui.widget;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.util.AttributeSet;
import android.view.View;
import cn.obd.recorder.R;

/** Phone · ESP32 · iCar 2S · ECU, one colored segment per hop, so a stall shows where it breaks. */
public final class LinkChainView extends View {
    public static final int OFF = 0, PENDING = 1, OK = 2, ERROR = 3;
    private final String[] labels;
    private final int[] hops = new int[3];
    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG), dashed = new Paint(Paint.ANTI_ALIAS_FLAG),
            node = new Paint(Paint.ANTI_ALIAS_FLAG), ring = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int cOff, cPending, cOk, cError, cSurface, cText;
    private final float d;

    public LinkChainView(Context c) { this(c, null); }

    public LinkChainView(Context c, AttributeSet a) {
        super(c, a);
        d = c.getResources().getDisplayMetrics().density;
        labels = c.getResources().getStringArray(R.array.chain_labels);
        cOff = c.getColor(R.color.outline); cPending = c.getColor(R.color.warn); cOk = c.getColor(R.color.ok);
        cError = c.getColor(R.color.alarm); cSurface = c.getColor(R.color.surface_high); cText = c.getColor(R.color.text_muted);
        line.setStyle(Paint.Style.STROKE); line.setStrokeWidth(3 * d); line.setStrokeCap(Paint.Cap.ROUND);
        dashed.set(line); dashed.setPathEffect(new DashPathEffect(new float[]{4 * d, 5 * d}, 0));
        ring.setStyle(Paint.Style.STROKE); ring.setStrokeWidth(2 * d);
        text.setTextSize(11 * d); text.setTextAlign(Paint.Align.CENTER); text.setColor(cText);
    }

    public void set(int phoneEsp, int espAdapter, int adapterEcu) {
        hops[0] = phoneEsp; hops[1] = espAdapter; hops[2] = adapterEcu;
        setContentDescription(labels[0] + " " + labels[1] + " " + labels[2] + " " + labels[3]);
        invalidate();
    }

    private int color(int state) { return state == OK ? cOk : state == PENDING ? cPending : state == ERROR ? cError : cOff; }

    @Override protected void onMeasure(int w, int h) {
        setMeasuredDimension(MeasureSpec.getSize(w), resolveSize((int) (64 * d), h));
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), radius = 8 * d, y = 20 * d, margin = 34 * d;
        float step = (w - 2 * margin) / 3f;
        for (int i = 0; i < 3; i++) {
            float x0 = margin + step * i + radius + 4 * d, x1 = margin + step * (i + 1) - radius - 4 * d;
            Paint p = hops[i] == PENDING ? dashed : line;
            p.setColor(color(hops[i]));
            c.drawLine(x0, y, x1, y, p);
        }
        for (int i = 0; i < 4; i++) {
            float x = margin + step * i;
            // The phone is always "on"; every other node takes the color of the hop that reaches it.
            int state = i == 0 ? OK : hops[i - 1];
            node.setColor(cSurface);
            c.drawCircle(x, y, radius, node);
            ring.setColor(color(state));
            c.drawCircle(x, y, radius, ring);
            if (state == OK) { node.setColor(cOk); c.drawCircle(x, y, radius * 0.4f, node); }
            c.drawText(labels[i], x, y + radius + 18 * d, text);
        }
    }
}
