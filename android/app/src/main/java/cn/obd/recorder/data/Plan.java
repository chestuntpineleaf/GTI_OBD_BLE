package cn.obd.recorder.data;

import android.content.Context;
import android.content.SharedPreferences;

/**
 * Collection plan stored on the phone (same "companion" preference keys as 0.6.x, so saved plans survive the update).
 * The ESP32 only applies it after a write and a matching read-back.
 */
public final class Plan {
    public static final int[] INTERVALS = {1000, 500, 250, 100};
    public static final int CORE_MASK = 0x3ff, ALL_MASK = 0xffffff;
    private static final String PREFS = "companion";

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences(PREFS, 0); }

    public static int mask(Context c) { return sanitize(prefs(c).getInt("mask", ALL_MASK)); }
    public static int interval(Context c) { return sanitizeInterval(prefs(c).getInt("interval", cn.obd.recorder.CompanionProtocol.DEFAULT_INTERVAL)); }
    /** True while the phone has a plan the ESP32 has not confirmed yet. */
    public static boolean pending(Context c) { return prefs(c).getBoolean("pending", false); }
    public static boolean demo(Context c) { return prefs(c).getBoolean("demo", false); }

    public static void save(Context c, int mask, int interval) {
        prefs(c).edit().putInt("mask", sanitize(mask)).putInt("interval", sanitizeInterval(interval)).putBoolean("pending", true).apply();
    }
    public static void confirmed(Context c) { prefs(c).edit().putBoolean("pending", false).apply(); }
    /** Adopt the board's persisted plan when the phone has nothing pending. */
    public static void adopt(Context c, int mask, int interval) {
        if (!pending(c)) prefs(c).edit().putInt("mask", sanitize(mask)).putInt("interval", sanitizeInterval(interval)).apply();
    }
    public static void setDemo(Context c, boolean on) { prefs(c).edit().putBoolean("demo", on).apply(); }

    /** ESP32 board the phone connects to; null = the first GTI board found (the old behaviour). */
    public static String board(Context c) { return prefs(c).getString("board_address", null); }
    public static String boardName(Context c) { return prefs(c).getString("board_name", ""); }
    public static void setBoard(Context c, String address, String name) {
        SharedPreferences.Editor e = prefs(c).edit();
        if (address == null) e.remove("board_address").remove("board_name");
        else e.putString("board_address", address).putString("board_name", name == null ? "" : name);
        e.apply();
    }

    public static boolean enabled(int mask, Metric m) { return m.derived() ? true : (mask & (1 << m.index)) != 0; }
    static int sanitize(int mask) { return (mask | CORE_MASK) & ALL_MASK; }
    static int sanitizeInterval(int ms) {
        return Math.max(cn.obd.recorder.CompanionProtocol.MIN_INTERVAL, Math.min(cn.obd.recorder.CompanionProtocol.MAX_INTERVAL, ms));
    }

    private Plan() {}
}
