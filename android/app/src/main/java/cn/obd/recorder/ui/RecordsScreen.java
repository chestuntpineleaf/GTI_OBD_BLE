package cn.obd.recorder.ui;

import android.app.AlertDialog;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.R;
import cn.obd.recorder.SessionLog;
import cn.obd.recorder.data.TelemetryStore;
import cn.obd.recorder.ui.widget.LinkChainView;
import java.io.File;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Current session, the three-hop link, saved sessions (export) and recent diagnostic events. */
public final class RecordsScreen extends Screen {
    private static final int SESSION_LIMIT = 30, EVENT_LIMIT = 12;
    private final TextView headline, detail, saved, duration, size, reconnects, timeouts, recoveries, linkDetail;
    private final Button primary, stop;
    private final LinkChainView chain;
    private final LinearLayout sessions, events;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final SimpleDateFormat clock = new SimpleDateFormat("HH:mm:ss", Locale.ROOT);
    private int eventsShown = -1;

    public RecordsScreen(MainActivity host) {
        super(host, R.layout.screen_records);
        headline = find(R.id.rec_headline);
        detail = find(R.id.rec_detail);
        saved = find(R.id.rec_saved);
        duration = find(R.id.rec_duration);
        size = find(R.id.rec_size);
        reconnects = find(R.id.rec_reconnects);
        timeouts = find(R.id.rec_timeouts);
        recoveries = find(R.id.rec_recoveries);
        primary = find(R.id.rec_primary);
        stop = find(R.id.rec_stop);
        chain = find(R.id.rec_chain);
        linkDetail = find(R.id.rec_link_detail);
        sessions = find(R.id.rec_sessions);
        events = find(R.id.rec_events);
        find(R.id.rec_refresh).setOnClickListener(v -> loadSessions());
        stop.setOnClickListener(v -> new AlertDialog.Builder(host).setTitle(R.string.rec_stop_title).setMessage(R.string.rec_stop_message)
                .setPositiveButton(R.string.rec_stop, (d, w) -> host.stopCapture()).setNegativeButton(R.string.cancel, null).show());
        primary.setOnClickListener(v -> {
            TelemetryStore s = host.store();
            if (s.isDemo) host.setDemo(false);
            else if (host.issue() != null) host.resolveIssue();
            else if (s.running) host.retryCapture();
            else host.startCapture();
        });
    }

    @Override public int title() { return R.string.tab_records; }

    @Override public void onShow() { loadSessions(); eventsShown = -1; }

    @Override public void render(TelemetryStore s, long now) {
        boolean ready = s.link == TelemetryStore.LINK_READY, vehicle = s.vehicleFresh(now);
        int head, body;
        if (s.isDemo) { head = R.string.rec_h_demo; body = R.string.rec_d_demo; }
        else if (host.issue() != null) { head = R.string.rec_h_issue; body = 0; }
        else if (!s.running) { head = host.userStopped() ? R.string.rec_h_stopped : R.string.rec_h_idle; body = R.string.rec_d_idle; }
        else if (ready && vehicle) { head = R.string.rec_h_live; body = R.string.rec_d_live; }
        else if (ready) { head = R.string.rec_h_wait_vehicle; body = R.string.rec_d_wait_vehicle; }
        else if (s.link == TelemetryStore.LINK_RECOVERING) { head = R.string.rec_h_recovering; body = 0; }
        else { head = R.string.rec_h_searching; body = R.string.rec_d_searching; }
        headline.setText(head);
        MainActivity.Issue issue = host.issue();
        detail.setText(body != 0 ? host.getString(body) : issue != null ? issue.message
                : host.getString(R.string.rec_d_recovering, s.linkDetail));

        saved.setText(String.valueOf(s.saved));
        duration.setText(s.running && s.sessionStart > 0 ? Ui.duration(now - s.sessionStart) : Ui.DASH);
        size.setText(s.isDemo ? Ui.DASH : String.format(Locale.ROOT, "%.0f KB", s.bytes / 1024.0));
        reconnects.setText(String.valueOf(s.reconnects));
        timeouts.setText(s.boardAt > 0 ? String.valueOf(s.boardTimeouts) : Ui.DASH);
        recoveries.setText(s.boardAt > 0 ? String.valueOf(s.boardRecoveries) : Ui.DASH);
        primary.setText(s.isDemo ? R.string.banner_demo_off : issue != null ? R.string.rec_fix : s.running ? R.string.rec_retry : R.string.rec_start);
        stop.setVisibility(s.running && !s.isDemo ? View.VISIBLE : View.GONE);

        int h1 = ready ? LinkChainView.OK : s.running ? LinkChainView.PENDING : LinkChainView.OFF;
        boolean board = ready && s.boardFresh(now);
        int h2 = !board ? LinkChainView.OFF : s.boardLinked ? LinkChainView.OK
                : s.boardState == TelemetryStore.BOARD_ATTENTION ? LinkChainView.ERROR : LinkChainView.PENDING;
        int h3 = !board || !s.boardLinked ? LinkChainView.OFF : vehicle && s.boardState == TelemetryStore.BOARD_LIVE ? LinkChainView.OK
                : s.boardState == TelemetryStore.BOARD_ATTENTION ? LinkChainView.ERROR : LinkChainView.PENDING;
        chain.set(h1, h2, h3);
        String rssi = s.rssi == Integer.MIN_VALUE ? Ui.DASH : s.rssi + " dBm";
        linkDetail.setText(host.getString(R.string.rec_link_detail, rssi, boardName(s.boardState, board), board ? String.valueOf(s.boardEpoch) : Ui.DASH));

        if (eventsShown != s.eventCount) renderEvents(s, now);
    }

    private String boardName(int state, boolean known) {
        if (!known || state < 0) return Ui.DASH;
        String[] names = host.getResources().getStringArray(R.array.board_states);
        return state < names.length ? names[state] : String.valueOf(state);
    }

    private void renderEvents(TelemetryStore s, long now) {
        eventsShown = s.eventCount;
        events.removeAllViews();
        long wallOffset = System.currentTimeMillis() - now;
        int n = 0;
        for (int i = s.events.size() - 1; i >= 0 && n < EVENT_LIMIT; i--, n++) {
            TelemetryStore.Event e = s.events.get(i);
            TextView t = new TextView(host);
            t.setTextAppearance(R.style.T_Muted);
            t.setText(clock.format(new Date(e.at + wallOffset)) + "   " + e.detail);
            t.setPadding(0, Ui.dp(host, 3), 0, Ui.dp(host, 3));
            events.addView(t);
        }
        if (n == 0) {
            TextView t = new TextView(host);
            t.setTextAppearance(R.style.T_Muted);
            t.setText(R.string.rec_no_events);
            events.addView(t);
        }
    }

    private void loadSessions() {
        worker.execute(() -> {
            final ArrayList<File> dirs = new ArrayList<>();
            final ArrayList<String[]> labels = new ArrayList<>();
            for (File dir : SessionLog.sessions(host)) {
                if (dirs.size() >= SESSION_LIMIT) break;
                try {
                    SessionLog.Summary s = SessionLog.summarize(dir);
                    if (s.selfTest) continue;
                    String when = s.start == 0 ? dir.getName() : new SimpleDateFormat("MM-dd HH:mm", Locale.ROOT).format(new Date(s.start));
                    long kb = new File(dir, "events.jsonl").length() / 1024;
                    String span = s.end > s.start ? Ui.duration(s.end - s.start) : Ui.DASH;
                    dirs.add(dir);
                    labels.add(new String[]{when + " · " + span, s.status + " · " + kb + " KB"});
                } catch (Exception e) {
                    dirs.add(dir);
                    labels.add(new String[]{dir.getName(), host.getString(R.string.rec_raw_only)});
                }
            }
            host.runOnUiThread(() -> {
                if (host.isDestroyed()) return;
                sessions.removeAllViews();
                if (dirs.isEmpty()) {
                    TextView t = new TextView(host);
                    t.setTextAppearance(R.style.T_Muted);
                    t.setText(R.string.rec_no_sessions);
                    t.setPadding(0, Ui.dp(host, 8), 0, 0);
                    sessions.addView(t);
                    return;
                }
                for (int i = 0; i < dirs.size(); i++) {
                    final File dir = dirs.get(i);
                    View row = LayoutInflater.from(host).inflate(R.layout.item_session, sessions, false);
                    ((TextView) row.findViewById(R.id.s_title)).setText(labels.get(i)[0]);
                    ((TextView) row.findViewById(R.id.s_sub)).setText(labels.get(i)[1]);
                    row.findViewById(R.id.s_export).setOnClickListener(v -> host.export(dir));
                    sessions.addView(row);
                }
            });
        });
    }

    public void shutdown() { worker.shutdown(); }
}
