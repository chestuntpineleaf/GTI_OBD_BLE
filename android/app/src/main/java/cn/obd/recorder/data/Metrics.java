package cn.obd.recorder.data;

import cn.obd.recorder.CompanionProtocol;
import java.util.ArrayList;
import java.util.List;

/**
 * Single registry for the 24 companion slots plus the derived boost value.
 * PID, name, unit and staleness come from {@link CompanionProtocol} so the wire schema stays the only source.
 */
public final class Metrics {
    public static final int RPM = 0, SPEED = 1, COOLANT = 2, OIL = 3, MAP = 4, BARO = 5, INTAKE = 6, THROTTLE = 7,
            VOLTAGE = 8, LOAD = 9, MAF = 10, TIMING = 11, STFT = 12, LTFT = 13, RAIL = 14, CATALYST = 15,
            ABS_LOAD = 16, LAMBDA = 17, AMBIENT = 18, PEDAL_D = 19, PEDAL_E = 20, REL_THROTTLE = 21,
            CMD_THROTTLE = 22, FUEL_RATE = 23;
    public static final int COUNT = 24;
    private static final float N = Float.NaN;

    private static final String[] CODES = {"RPM", "SPEED", "COOLANT", "OIL", "MAP", "BARO", "IAT", "TPS", "VOLT", "LOAD",
            "MAF", "TIMING", "STFT", "LTFT", "RAIL", "CAT", "ABS LOAD", "λ CMD", "AMBIENT", "PEDAL D", "PEDAL E",
            "REL TPS", "CMD TPS", "FUEL"};
    // group, decimals, min, max, coldBelow, warnBelow, warnAbove, alarmAbove
    // Temperature thresholds match firmware/main/dashboard.cpp (COOLANT 70/110/118, OIL 70/125/135, IAT 55/70).
    private static final float[][] SPEC = {
            {Metric.GROUP_ENGINE, 0, 0, 7000, N, N, 6000, 6500},
            {Metric.GROUP_ENGINE, 0, 0, 240, N, N, N, N},
            {Metric.GROUP_TEMP, 0, 40, 130, 70, N, 110, 118},
            {Metric.GROUP_TEMP, 0, 40, 150, 70, N, 125, 135},
            {Metric.GROUP_AIR, 0, 0, 255, N, N, N, N},
            {Metric.GROUP_AIR, 0, 70, 110, N, N, N, N},
            {Metric.GROUP_TEMP, 0, -20, 80, N, N, 55, 70},
            {Metric.GROUP_AIR, 0, 0, 100, N, N, N, N},
            {Metric.GROUP_FUEL, 1, 10, 16, N, 12.2f, 15.2f, N},
            {Metric.GROUP_ENGINE, 0, 0, 100, N, N, N, N},
            {Metric.GROUP_AIR, 1, 0, 250, N, N, N, N},
            {Metric.GROUP_ENGINE, 1, -10, 40, N, N, N, N},
            {Metric.GROUP_FUEL, 1, -25, 25, N, -15, 15, N},
            {Metric.GROUP_FUEL, 1, -25, 25, N, -10, 10, N},
            {Metric.GROUP_FUEL, 0, 0, 20000, N, N, N, N},
            {Metric.GROUP_TEMP, 0, 0, 1000, N, N, 850, 950},
            {Metric.GROUP_ENGINE, 0, 0, 200, N, N, N, N},
            {Metric.GROUP_FUEL, 2, 0.7f, 1.3f, N, N, N, N},
            {Metric.GROUP_TEMP, 0, -20, 50, N, N, N, N},
            {Metric.GROUP_AIR, 0, 0, 100, N, N, N, N},
            {Metric.GROUP_AIR, 0, 0, 100, N, N, N, N},
            {Metric.GROUP_AIR, 0, 0, 100, N, N, N, N},
            {Metric.GROUP_AIR, 0, 0, 100, N, N, N, N},
            {Metric.GROUP_FUEL, 1, 0, 30, N, N, N, N},
    };

    public static final Metric[] ALL = new Metric[COUNT];
    /** Boost gauge pressure (MAP − BARO); fuel rail pressure is never treated as boost. */
    public static final Metric BOOST;

    static {
        for (int i = 0; i < COUNT; i++) {
            float[] s = SPEC[i];
            ALL[i] = new Metric(i, CompanionProtocol.PIDS[i], CompanionProtocol.NAMES[i], CODES[i], CompanionProtocol.UNITS[i],
                    (int) s[0], (int) s[1], s[2], s[3], s[4], s[5], s[6], s[7], CompanionProtocol.STALE[i]);
        }
        BOOST = new Metric(-1, -1, "增压表压", "BOOST", "bar", Metric.GROUP_AIR, 2, -1f, 1.5f, N, N, 1.6f, N,
                Math.min(CompanionProtocol.STALE[MAP], CompanionProtocol.STALE[BARO]));
    }

    public static int indexOfPid(int pid) {
        for (int i = 0; i < COUNT; i++) if (CompanionProtocol.PIDS[i] == pid) return i;
        return -1;
    }

    public static List<Metric> group(int group) {
        ArrayList<Metric> out = new ArrayList<>();
        for (Metric m : ALL) if (group < 0 || m.group == group) out.add(m);
        return out;
    }

    /** Optional slots (10..23) the user may switch on or off; the first ten always stay enabled. */
    public static List<Metric> optional() {
        ArrayList<Metric> out = new ArrayList<>();
        for (Metric m : ALL) if (!m.core) out.add(m);
        return out;
    }

    private Metrics() {}
}
