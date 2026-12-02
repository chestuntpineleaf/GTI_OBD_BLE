package cn.obd.recorder.ui;

import android.content.Intent;
import android.content.res.ColorStateList;
import android.net.Uri;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.R;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import java.util.ArrayList;

/**
 * Collection plan (rate + optional metrics), sync status with the ESP32, demo mode and about.
 * Edits stay local until "save"; the ESP32 applies a plan only after it reads back the same bytes.
 */
public final class SettingsScreen extends Screen {
    private final LinearLayout rate, metricList;
    private final TextView syncState, syncDetail;
    private final Button sync;
    private final Switch demo;
    private final ArrayList<Switch> switches = new ArrayList<>();
    private final ArrayList<Metric> optional = byGroup();
    private int mask, interval;

    public SettingsScreen(MainActivity host) {
        super(host, R.layout.screen_settings);
        rate = find(R.id.set_rate);
        metricList = find(R.id.set_metric_list);
        syncState = find(R.id.set_sync_state);
        syncDetail = find(R.id.set_sync_detail);
        sync = find(R.id.set_sync);
        demo = find(R.id.set_demo);
        tint(demo);
        mask = Plan.mask(host);
        interval = Plan.interval(host);
        Segmented.fill(rate, host.getResources().getStringArray(R.array.rates), rateIndex(interval), true, i -> { interval = Plan.INTERVALS[i]; refreshSync(); });
        buildMetricList();
        find(R.id.set_all).setOnClickListener(v -> setAll(true));
        find(R.id.set_none).setOnClickListener(v -> setAll(false));
        sync.setOnClickListener(v -> save());
        demo.setChecked(Plan.demo(host));
        demo.setOnCheckedChangeListener((b, on) -> host.setDemo(on));
        ((TextView) find(R.id.set_about)).setText(host.getString(R.string.set_about_text, MainActivity.version(host)));
        find(R.id.set_field).setOnClickListener(v -> host.startActivity(new Intent(host, cn.obd.recorder.FieldActivity.class)));
        find(R.id.set_perm).setOnClickListener(v -> host.startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                Uri.parse("package:" + host.getPackageName()))));
    }

    private static ArrayList<Metric> byGroup() {
        ArrayList<Metric> list = new ArrayList<>(Metrics.optional());
        java.util.Collections.sort(list, (a, b) -> a.group != b.group ? a.group - b.group : a.index - b.index);
        return list;
    }

    private static int rateIndex(int ms) {
        for (int i = 0; i < Plan.INTERVALS.length; i++) if (Plan.INTERVALS[i] == ms) return i;
        return 2;
    }

    private void tint(Switch s) {
        int on = host.getColor(R.color.accent), off = host.getColor(R.color.text_dim);
        int[][] states = {{android.R.attr.state_checked}, {}};
        s.setThumbTintList(new ColorStateList(states, new int[]{0xffffffff, 0xff9aa0a6}));
        s.setTrackTintList(new ColorStateList(states, new int[]{on, off}));
    }

    private void buildMetricList() {
        metricList.removeAllViews();
        switches.clear();
        String[] groups = host.getResources().getStringArray(R.array.metric_groups);
        int lastGroup = -1;
        for (Metric m : optional) {
            if (m.group != lastGroup) {
                lastGroup = m.group;
                TextView header = (TextView) LayoutInflater.from(host).inflate(R.layout.item_group_header, metricList, false);
                header.setText(groups[m.group + 1]);
                metricList.addView(header);
            }
            View row = LayoutInflater.from(host).inflate(R.layout.item_switch, metricList, false);
            ((TextView) row.findViewById(R.id.sw_title)).setText(m.name);
            ((TextView) row.findViewById(R.id.sw_sub)).setText(m.code + " · " + m.unit + " · " + m.pidLabel());
            final Switch s = row.findViewById(R.id.sw);
            tint(s);
            s.setChecked((mask & (1 << m.index)) != 0);
            row.setOnClickListener(v -> {
                s.setChecked(!s.isChecked());
                mask = s.isChecked() ? mask | (1 << m.index) : mask & ~(1 << m.index);
                refreshSync();
            });
            switches.add(s);
            metricList.addView(row);
        }
    }

    private void setAll(boolean on) {
        mask = on ? Plan.ALL_MASK : Plan.CORE_MASK;
        for (int i = 0; i < optional.size(); i++) switches.get(i).setChecked(on);
        refreshSync();
    }

    private boolean dirty() { return mask != Plan.mask(host) || interval != Plan.interval(host); }

    private void save() {
        Plan.save(host, mask, interval);
        boolean sent = host.syncConfig();
        Toast.makeText(host, sent ? R.string.set_saved_sending : R.string.set_saved_later, Toast.LENGTH_LONG).show();
        refreshSync();
    }

    private int enabledCount() {
        int n = 0;
        for (Metric m : Metrics.ALL) if ((mask & (1 << m.index)) != 0) n++;
        return n;
    }

    @Override public int title() { return R.string.tab_settings; }

    @Override public void onShow() {
        if (!dirty()) { // pick up a plan adopted from the ESP32 while this screen was hidden
            mask = Plan.mask(host); interval = Plan.interval(host);
            Segmented.select(rate, rateIndex(interval));
            for (int i = 0; i < optional.size(); i++) switches.get(i).setChecked((mask & (1 << optional.get(i).index)) != 0);
        }
        demo.setChecked(Plan.demo(host));
        refreshSync();
    }

    private void refreshSync() { render(host.store(), android.os.SystemClock.elapsedRealtime()); }

    @Override public void render(TelemetryStore s, long now) {
        boolean ready = s.link == TelemetryStore.LINK_READY;
        boolean pending = Plan.pending(host);
        int state, detail;
        int color = host.getColor(R.color.text);
        if (dirty()) { state = R.string.sync_dirty; detail = R.string.sync_dirty_d; color = host.getColor(R.color.warn); }
        else if (s.isDemo) { state = R.string.sync_demo; detail = R.string.sync_demo_d; }
        else if (s.config == TelemetryStore.CFG_WRITING) { state = R.string.sync_writing; detail = R.string.sync_writing_d; }
        else if (pending && s.config == TelemetryStore.CFG_REJECTED) { state = R.string.sync_rejected; detail = R.string.sync_rejected_d; color = host.getColor(R.color.alarm); }
        else if (pending) { state = R.string.sync_pending; detail = ready ? R.string.sync_pending_ready : R.string.sync_pending_later; color = host.getColor(R.color.warn); }
        else if (ready && (s.config == TelemetryStore.CFG_CONFIRMED || s.boardMask == Plan.mask(host) && s.boardInterval == Plan.interval(host))) {
            state = R.string.sync_ok; detail = R.string.sync_ok_d; color = host.getColor(R.color.ok);
        } else { state = R.string.sync_local; detail = R.string.sync_local_d; }
        syncState.setText(state);
        syncState.setTextColor(color);
        syncDetail.setText(host.getString(detail) + "\n" + host.getString(R.string.sync_summary, enabledCount(), Metrics.COUNT, 1000 / interval));
        sync.setEnabled(!s.isDemo && (dirty() || pending));
    }
}
