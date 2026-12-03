package cn.obd.recorder.data;

import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import java.util.ArrayList;

/**
 * Single source of truth for what the UI shows. Writers (CaptureService, DemoFeed) post to the main thread;
 * every mutation happens there, and listeners get at most one coalesced callback per {@link #FRAME_MS}.
 * Two instances exist: {@link #live()} fed by Bluetooth and {@link #demo()} fed by synthetic data.
 * The demo store is never written to session logs.
 */
public final class TelemetryStore {
    public interface Listener { void onTelemetry(TelemetryStore store); }

    /** Phone ↔ ESP32 link. */
    public static final int LINK_IDLE = 0, LINK_SCANNING = 1, LINK_CONNECTING = 2, LINK_READY = 3, LINK_RECOVERING = 4;
    /** ESP32 configuration round trip. */
    public static final int CFG_UNKNOWN = 0, CFG_WRITING = 1, CFG_CONFIRMED = 2, CFG_REJECTED = 3, CFG_LOADED = 4, CFG_UNREADABLE = 5;
    /** ESP32 ↔ OBD engine state, mirroring gti::State. */
    public static final int BOARD_STOPPED = 0, BOARD_CONNECTING = 1, BOARD_WAITING_ECU = 2, BOARD_LIVE = 3,
            BOARD_RECOVERING = 4, BOARD_PAUSED = 5, BOARD_ATTENTION = 6;
    public static final long FRAME_MS = 100;
    private static final int EVENT_LIMIT = 60;

    private static TelemetryStore live, demo;

    public static synchronized TelemetryStore live() { if (live == null) live = new TelemetryStore(false); return live; }
    public static synchronized TelemetryStore demo() { if (demo == null) demo = new TelemetryStore(true); return demo; }

    public final boolean isDemo;
    public final MetricState[] metrics = new MetricState[Metrics.COUNT];
    public final MetricState boost = new MetricState(Metrics.BOOST);

    // phone ↔ ESP32
    public boolean running;
    public int link = LINK_IDLE;
    public String linkDetail = "";
    public long linkSince;
    public int rssi = Integer.MIN_VALUE;
    // ESP32 ↔ OBD (status packet)
    public int boardState = -1, boardTimeouts, boardRecoveries;
    public boolean boardLinked;
    public long boardEpoch, boardUptime, boardAt;
    // session
    public String session = "";
    public long sessionStart, bytes, lastVehicle;
    public int saved, reconnects;
    // configuration
    public int config = CFG_UNKNOWN;
    public int boardMask = -1, boardInterval = -1;
    // diagnostics
    public final ArrayList<Event> events = new ArrayList<>();
    /** Increments on every event, so readers can skip re-rendering an unchanged list. */
    public int eventCount;

    public static final class Event {
        public final long at; public final String kind, detail;
        Event(long at, String kind, String detail) { this.at = at; this.kind = kind; this.detail = detail; }
    }

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ArrayList<Listener> listeners = new ArrayList<>();
    private boolean scheduled;
    private long lastDispatch;
    private final Runnable dispatch = new Runnable() {
        @Override public void run() {
            scheduled = false; lastDispatch = SystemClock.uptimeMillis();
            for (Listener l : new ArrayList<>(listeners)) l.onTelemetry(TelemetryStore.this);
        }
    };

    private TelemetryStore(boolean demo) {
        isDemo = demo;
        for (int i = 0; i < Metrics.COUNT; i++) metrics[i] = new MetricState(Metrics.ALL[i]);
    }

    /** Runs on the main thread: immediately when already there, otherwise queued. */
    public void post(Runnable r) { if (Looper.myLooper() == Looper.getMainLooper()) r.run(); else main.post(r); }

    public void addListener(Listener l) { if (!listeners.contains(l)) listeners.add(l); }
    public void removeListener(Listener l) { listeners.remove(l); }

    private void changed() {
        if (scheduled) return;
        scheduled = true;
        long wait = Math.max(0, lastDispatch + FRAME_MS - SystemClock.uptimeMillis());
        main.postDelayed(dispatch, wait);
    }

    // ---- writers (main thread) ----

    /** A sample notification. isNew is false for a re-sent board sample (same epoch and board time). */
    public void sample(int pid, float value, int flags, long sampledAt, boolean isNew) {
        sampleFromBoard(pid, value, flags, sampledAt, isNew, -1);
    }

    public void sampleFromBoard(int pid, float value, int flags, long sampledAt, boolean isNew, long epoch) {
        int i = Metrics.indexOfPid(pid);
        if (i < 0) return;
        MetricState m = metrics[i];
        m.epoch = epoch;
        m.support = flags >> 1;
        if ((flags & 1) == 0) m.invalidate();
        else {
            m.accept(value, sampledAt, isNew);
            if (isNew) { saved++; lastVehicle = Math.max(lastVehicle, sampledAt); }
        }
        if (i == Metrics.MAP || i == Metrics.BARO) deriveBoost(isNew && i == Metrics.MAP);
        changed();
    }

    private void deriveBoost(boolean addPoint) {
        MetricState map = metrics[Metrics.MAP], baro = metrics[Metrics.BARO];
        boost.support = map.support == MetricState.SUPPORT_UNSUPPORTED || baro.support == MetricState.SUPPORT_UNSUPPORTED
                ? MetricState.SUPPORT_UNSUPPORTED : MetricState.SUPPORT_CONFIRMED;
        // Both inputs must be valid and close in time; display freshness is checked against "now" by the reader.
        boolean paired = map.valid && baro.valid && map.epoch == baro.epoch && Math.abs(map.at - baro.at) <= Metrics.BOOST.staleMs;
        boost.epoch = paired ? map.epoch : -1;
        if (paired) boost.accept((map.value - baro.value) / 100.0, Math.min(map.at, baro.at), addPoint);
        else boost.invalidate();
    }

    public void board(int state, boolean linked, long epoch, long uptime, int timeouts, int recoveries) {
        if (epoch != boardEpoch && boardAt > 0) event("board_epoch", "ESP32 重新连接 2S · 第 " + epoch + " 次");
        boardState = state; boardLinked = linked; boardEpoch = epoch; boardUptime = uptime;
        boardTimeouts = timeouts; boardRecoveries = recoveries; boardAt = SystemClock.elapsedRealtime();
        changed();
    }

    public void link(int phase, String detail) {
        if (phase != link) linkSince = SystemClock.elapsedRealtime();
        link = phase; linkDetail = detail == null ? "" : detail;
        if (phase != LINK_READY) { rssi = Integer.MIN_VALUE; }
        changed();
    }

    public void running(boolean on) { running = on; if (!on) link(LINK_IDLE, ""); changed(); }

    public void rssi(int value) { rssi = value; changed(); }

    public void session(String id, long started) {
        session = id; sessionStart = started; saved = 0; reconnects = 0; bytes = 0; lastVehicle = 0;
        for (MetricState m : metrics) m.reset();
        boost.reset();
        boardState = -1; boardAt = 0; boardEpoch = 0;
        changed();
    }

    public void counters(long bytes, int reconnects) { this.bytes = bytes; this.reconnects = reconnects; changed(); }

    public void config(int state, int mask, int interval) {
        config = state;
        if (mask >= 0) { boardMask = mask; boardInterval = interval; }
        changed();
    }

    public void event(String kind, String detail) {
        eventCount++;
        events.add(new Event(SystemClock.elapsedRealtime(), kind, detail == null ? "" : detail));
        while (events.size() > EVENT_LIMIT) events.remove(0);
        changed();
    }

    // ---- derived reads ----

    public boolean boardFresh(long now) { return boardAt > 0 && now - boardAt < 5000; }
    public boolean vehicleFresh(long now) { return lastVehicle > 0 && now - lastVehicle < 10000; }
    public MetricState metric(Metric m) { return m.derived() ? boost : metrics[m.index]; }
}
