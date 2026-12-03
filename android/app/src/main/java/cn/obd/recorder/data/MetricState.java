package cn.obd.recorder.data;

/** Latest reading, support state, history and session statistics of one metric. Main thread only. */
public final class MetricState {
    /** Support values sent by the ESP32 (flags >> 1), mirroring gti::Support. */
    public static final int SUPPORT_OBSERVED = 0, SUPPORT_UNKNOWN = 1, SUPPORT_CONFIRMED = 2,
            SUPPORT_UNSUPPORTED = 3, SUPPORT_SUPPRESSED = 4;
    /** UI status, derived in one place so every screen applies the same freshness rule. */
    public static final int LIVE = 0, STALE = 1, WAITING = 2, UNSUPPORTED = 3, SUPPRESSED = 4, DISABLED = 5;
    /** About 2.5 min at the ~10 Hz fast lane, longer for slow metrics; 25 × 1500 × 12 B ≈ 450 KB. */
    public static final int HISTORY = 1500;

    public final Metric def;
    public double value = Double.NaN;
    /** Phone elapsedRealtime when the ESP32 sampled the value. */
    public long at;
    public long epoch = -1; // ESP32 OBD connection; negative for data not received from the board.
    public boolean valid, seen;
    public int support = SUPPORT_UNKNOWN;
    public final Series history = new Series(HISTORY);
    public double min = Double.NaN, max = Double.NaN, sum;
    public int count;

    public MetricState(Metric def) { this.def = def; }

    public boolean fresh(long now) { return valid && at > 0 && now - at <= def.staleMs; }

    public int status(long now, boolean enabled) {
        if (fresh(now)) return LIVE;
        if (!enabled) return DISABLED;
        if (support == SUPPORT_UNSUPPORTED) return UNSUPPORTED;
        if (support == SUPPORT_SUPPRESSED) return SUPPRESSED;
        return seen ? STALE : WAITING;
    }

    /** Value only while fresh; NaN otherwise, so an old number is never shown as current. */
    public double current(long now) { return fresh(now) ? value : Double.NaN; }

    public long ageMs(long now) { return at > 0 ? Math.max(0, now - at) : -1; }

    void accept(double v, long sampledAt, boolean isNew) {
        value = v; at = sampledAt; valid = true; seen = true;
        if (!isNew) return;
        history.add(sampledAt, (float) v);
        count++; sum += v;
        min = Double.isNaN(min) ? v : Math.min(min, v);
        max = Double.isNaN(max) ? v : Math.max(max, v);
    }

    void invalidate() { valid = false; }

    public double average() { return count == 0 ? Double.NaN : sum / count; }

    void reset() {
        value = Double.NaN; at = 0; epoch = -1; valid = seen = false; support = SUPPORT_UNKNOWN;
        history.clear(); min = max = Double.NaN; sum = 0; count = 0;
    }
}
