package cn.obd.recorder.ui;

import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;
import cn.obd.recorder.R;

/** Segmented control on a plain LinearLayout (no AndroidX). */
public final class Segmented {
    public interface OnPick { void pick(int index); }

    public static void fill(LinearLayout group, String[] labels, int selected, boolean stretch, OnPick cb) {
        group.removeAllViews();
        group.setBackgroundResource(R.drawable.bg_seg_group);
        int pad = Ui.dp(group.getContext(), 3);
        group.setPadding(pad, pad, pad, pad);
        for (int i = 0; i < labels.length; i++) {
            final int index = i;
            TextView t = new TextView(group.getContext());
            t.setText(labels[i]);
            t.setTextSize(14);
            t.setGravity(Gravity.CENTER);
            t.setTextColor(group.getContext().getColorStateList(R.color.seg_text));
            t.setBackgroundResource(R.drawable.seg);
            int h = Ui.dp(group.getContext(), 14);
            t.setPadding(h, 0, h, 0);
            t.setSelected(i == selected);
            t.setOnClickListener(v -> { select(group, index); cb.pick(index); });
            LinearLayout.LayoutParams lp = stretch
                    ? new LinearLayout.LayoutParams(0, Ui.dp(group.getContext(), 38), 1)
                    : new LinearLayout.LayoutParams(-2, Ui.dp(group.getContext(), 38));
            group.addView(t, lp);
        }
    }

    public static void select(LinearLayout group, int index) {
        for (int i = 0; i < group.getChildCount(); i++) group.getChildAt(i).setSelected(i == index);
    }

    private Segmented() {}
}
