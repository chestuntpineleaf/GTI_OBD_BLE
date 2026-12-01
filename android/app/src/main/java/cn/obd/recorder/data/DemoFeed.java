package cn.obd.recorder.data;

import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;

/**
 * Synthetic drive cycle for the demo store only. It mimics the ESP32 notify cadence (one packet per 40 ms)
 * so the UI exercises the same data path. Every screen labels demo data; nothing here reaches a session log.
 */
public final class DemoFeed {
    private static final long SLOT_MS = 40;
    private static final float CYCLE_S = 40f;
    // time s, rpm, speed km/h, throttle %
    private static final float[][] KEYS = {
            {0, 850, 0, 0}, {3, 900, 0, 2}, {4, 2200, 8, 60}, {6.5f, 6100, 45, 100}, {7, 4300, 46, 20},
            {9.5f, 6350, 88, 100}, {10, 4600, 89, 25}, {13, 5800, 120, 85}, {15, 2600, 118, 12},
            {22, 2400, 110, 18}, {26, 3200, 120, 45}, {30, 1500, 70, 0}, {35, 900, 20, 0}, {38, 850, 0, 0}, {40, 850, 0, 0}};
    /** Slots the demo reports as unsupported, to show that state honestly. */
    private static final int UNSUPPORTED = Metrics.FUEL_RATE;

    private final TelemetryStore store = TelemetryStore.demo();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private long started, epoch = 1;
    private int slot, seq;
    private boolean on;

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (!on) return;
            step();
            handler.postDelayed(this, SLOT_MS);
        }
    };

    public void start() {
        if (on) return;
        on = true;
        started = SystemClock.elapsedRealtime() - 2000; // start just before the first pull so the chart is not empty
        store.running(true);
        store.session("DEMO", started);
        store.link(TelemetryStore.LINK_READY, "演示数据");
        store.rssi(-58);
        store.config(TelemetryStore.CFG_CONFIRMED, Plan.ALL_MASK, 500);
        store.event("connected", "演示 · 已连接 GTI 仪表");
        store.event("config", "演示 · 采集方案已回读确认");
        store.event("unsupported", "演示 · 燃油流量 车辆报告不支持");
        // Pre-fill 60 s of history so the trend chart has a shape on first open.
        long now = SystemClock.elapsedRealtime();
        for (long t = now - 60000; t < now; t += 250) {
            float s = seconds(t);
            for (int i : new int[]{Metrics.RPM, Metrics.SPEED, Metrics.BARO, Metrics.MAP, Metrics.OIL, Metrics.COOLANT, Metrics.INTAKE, Metrics.VOLTAGE, Metrics.THROTTLE})
                store.sample(Metrics.ALL[i].pid, value(i, s), 1 | (MetricState.SUPPORT_CONFIRMED << 1), t, true);
        }
        handler.post(tick);
    }

    public void stop() {
        on = false;
        handler.removeCallbacks(tick);
        store.running(false);
    }

    public boolean running() { return on; }

    private float seconds(long t) { return (t - started) / 1000f; }

    private void step() {
        long now = SystemClock.elapsedRealtime();
        if (slot == Metrics.COUNT) {
            store.board(TelemetryStore.BOARD_LIVE, true, epoch, now - started, 2, 0);
            slot = 0;
            return;
        }
        int i = slot++;
        // ESP32 sends every slot round robin; fast metrics refresh more often after the firmware scheduler change.
        if (i == UNSUPPORTED) { store.sample(Metrics.ALL[i].pid, 0, MetricState.SUPPORT_UNSUPPORTED << 1, now, false); return; }
        long at = now - 30;
        store.sample(Metrics.ALL[i].pid, value(i, seconds(at)), 1 | (MetricState.SUPPORT_CONFIRMED << 1), at, true);
        // Fast lane: RPM, speed, MAP and throttle again in the same slot, like the firmware fast lane.
        int fast = new int[]{Metrics.RPM, Metrics.MAP, Metrics.SPEED, Metrics.THROTTLE}[seq++ % 4];
        store.sample(Metrics.ALL[fast].pid, value(fast, seconds(at)), 1 | (MetricState.SUPPORT_CONFIRMED << 1), at, true);
    }

    private static float noise(float s, float k) { return (float) (Math.sin(s * 7.3 * k) * 0.6 + Math.sin(s * 2.1 * k + 1.7) * 0.4); }

    private static float[] drive(float s) {
        float c = s % CYCLE_S;
        if (c < 0) c += CYCLE_S;
        for (int k = 1; k < KEYS.length; k++) {
            if (c <= KEYS[k][0]) {
                float[] a = KEYS[k - 1], b = KEYS[k];
                float f = (c - a[0]) / Math.max(0.001f, b[0] - a[0]);
                f = (float) (0.5 - 0.5 * Math.cos(Math.PI * f));
                return new float[]{a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f, a[3] + (b[3] - a[3]) * f};
            }
        }
        return new float[]{850, 0, 0};
    }

    static float value(int i, float s) {
        float[] d = drive(s);
        float rpm = d[0] + 12 * noise(s, 1), speed = Math.max(0, d[1]), throttle = Math.max(0, Math.min(100, d[2]));
        float spool = Math.max(0, Math.min(1, (rpm - 2200) / 2000f)) * Math.max(0, (throttle - 40) / 60f);
        float baro = 101.3f, map = spool > 0 ? baro + 132 * spool : 30 + throttle * 0.7f;
        float boost = (map - baro) / 100f;
        switch (i) {
            case Metrics.RPM: return Math.max(0, rpm);
            case Metrics.SPEED: return Math.round(speed);
            case Metrics.COOLANT: return 90 + noise(s, 0.05f);
            case Metrics.OIL: return 96 + 3 * (float) Math.sin(s / 90) + 2 * spool;
            case Metrics.MAP: return Math.round(map);
            case Metrics.BARO: return 101;
            case Metrics.INTAKE: return 31 + 9 * Math.max(0, boost) + noise(s, 0.2f);
            case Metrics.THROTTLE: return throttle;
            case Metrics.VOLTAGE: return 14.1f + 0.05f * noise(s, 0.3f);
            case Metrics.LOAD: return Math.min(100, 14 + throttle * 0.85f);
            case Metrics.MAF: return Math.min(250, rpm / 60f * (map / 101.3f) * 1.08f);
            case Metrics.TIMING: return 10 + 14 * (1 - throttle / 100f) - 3 * Math.max(0, boost) + noise(s, 1.3f);
            case Metrics.STFT: return 1.5f * noise(s, 0.8f);
            case Metrics.LTFT: return 1.6f;
            case Metrics.RAIL: return Math.round(4200 + throttle * 118);
            case Metrics.CATALYST: return 560 + throttle * 2.4f;
            case Metrics.ABS_LOAD: return map / 101.3f * 86;
            case Metrics.LAMBDA: return throttle > 90 ? 0.86f : 1.0f;
            case Metrics.AMBIENT: return 18;
            case Metrics.PEDAL_D: return 15 + throttle * 0.67f;
            case Metrics.PEDAL_E: return 7.5f + throttle * 0.335f;
            case Metrics.REL_THROTTLE: return throttle * 0.9f;
            case Metrics.CMD_THROTTLE: return throttle;
            default: return 0;
        }
    }
}
