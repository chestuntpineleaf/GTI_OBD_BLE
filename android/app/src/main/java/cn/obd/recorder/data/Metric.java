package cn.obd.recorder.data;

/** Display definition of one metric. Pure data; the vehicle value lives in {@link MetricState}. */
public final class Metric {
    public static final int GROUP_ENGINE = 0, GROUP_AIR = 1, GROUP_TEMP = 2, GROUP_FUEL = 3;
    public static final int LEVEL_NORMAL = 0, LEVEL_COLD = 1, LEVEL_WARN = 2, LEVEL_ALARM = 3;

    /** Slot in {@link cn.obd.recorder.CompanionProtocol} arrays, or -1 for a derived value. */
    public final int index;
    /** OBD Mode 01 PID, or -1 for a derived value. */
    public final int pid;
    public final String name, code, unit;
    public final int group, decimals;
    /** Display range used by charts and level bars; never used to clamp a reading. */
    public final float min, max;
    /** Thresholds; NaN disables a threshold. */
    public final float coldBelow, warnBelow, warnAbove, alarmAbove;
    /** A reading older than this is shown as stale, never as current. */
    public final long staleMs;
    /** The first ten slots are always collected by the ESP32 (config mask bits 0..9). */
    public final boolean core;

    Metric(int index, int pid, String name, String code, String unit, int group, int decimals,
           float min, float max, float coldBelow, float warnBelow, float warnAbove, float alarmAbove, long staleMs) {
        this.index = index; this.pid = pid; this.name = name; this.code = code; this.unit = unit;
        this.group = group; this.decimals = decimals; this.min = min; this.max = max;
        this.coldBelow = coldBelow; this.warnBelow = warnBelow; this.warnAbove = warnAbove; this.alarmAbove = alarmAbove;
        this.staleMs = staleMs; this.core = index >= 0 && index < 10;
    }

    public int level(double v) {
        if (Double.isNaN(v)) return LEVEL_NORMAL;
        if (!Float.isNaN(alarmAbove) && v >= alarmAbove) return LEVEL_ALARM;
        if (!Float.isNaN(warnAbove) && v >= warnAbove) return LEVEL_WARN;
        if (!Float.isNaN(warnBelow) && v <= warnBelow) return LEVEL_WARN;
        if (!Float.isNaN(coldBelow) && v < coldBelow) return LEVEL_COLD;
        return LEVEL_NORMAL;
    }

    /** Position of v inside the display range, 0..1. */
    public float fraction(double v) {
        if (Double.isNaN(v) || max <= min) return 0;
        return (float) Math.max(0, Math.min(1, (v - min) / (max - min)));
    }

    public boolean derived() { return index < 0; }

    public String pidLabel() { return pid < 0 ? "MAP − BARO" : String.format(java.util.Locale.ROOT, "PID %02X", pid); }
}
