package cn.obd.recorder.field;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeSet;

/** What one direct 2S test found. Plain data, filled by {@link FieldRun}, judged by {@link FieldVerdict}. */
public final class FieldSummary {
    /** Names the ESP32 firmware accepts when it scans (firmware/main/ble_link.cpp). */
    public static final String[] FIRMWARE_NAMES = {"IOS-Vlink", "V-LINK", "iCar Pro 2S", "Vgate iCar Pro 2S"};

    public String deviceName = "", address = "";
    public int rssi;
    public final List<String> advertisedServices = new ArrayList<>();

    public boolean connected;
    public String channel = "", service = "", notify = "", write = "", writeType = "";
    public boolean channelMatchesFirmware;
    public int mtu = 23, maxChunk, chunks;

    public final Map<String, String> init = new LinkedHashMap<>();   // command -> reply
    public final List<String> initFailed = new ArrayList<>();
    public final Map<String, String> info = new LinkedHashMap<>();   // ATI, AT@1, ATRV, ATDP, ATDPN
    public String voltageEnd = "";

    public String supportError = "";                                // 0100 failed: ignition off?
    public final Map<String, String> bitmaps = new LinkedHashMap<>(); // "7E8:00" -> hex
    public final TreeSet<String> ecus = new TreeSet<>();              // headers answering 0100
    public final TreeSet<Integer> supported = new TreeSet<>();        // engine ECU 7E8
    public final Map<Integer, Double> values = new LinkedHashMap<>(); // first good read per PID (7E8)
    public final Map<Integer, String> readErrors = new LinkedHashMap<>();
    public final List<Integer> fast = new ArrayList<>();              // PIDs used for the speed tests

    public boolean count1Supported;
    public String multiCmd = "";
    public int multiPids;
    public final List<Burst> bursts = new ArrayList<>();

    public static boolean firmwareKnowsName(String n) {
        for (String k : FIRMWARE_NAMES) if (k.equals(n)) return true;
        return false;
    }

    public Burst burst(String key) {
        for (Burst b : bursts) if (b.key.equals(key)) return b;
        return null;
    }

    /** Back-to-back requests for a fixed time: what one request costs on this phone link. */
    public static final class Burst {
        public final String key, label;
        public int requests, ok, timeouts, errors, values;
        public long durationMs;
        public final List<Long> rtt = new ArrayList<>();

        public Burst(String key, String label) { this.key = key; this.label = label; }

        public double requestsPerSecond() { return durationMs <= 0 ? 0 : requests * 1000.0 / durationMs; }
        public double valuesPerSecond() { return durationMs <= 0 ? 0 : values * 1000.0 / durationMs; }

        public long[] sorted() {
            long[] a = new long[rtt.size()];
            for (int i = 0; i < a.length; i++) a[i] = rtt.get(i);
            java.util.Arrays.sort(a);
            return a;
        }
        public long p50() { return ElmText.percentile(sorted(), 50); }
        public long p95() { return ElmText.percentile(sorted(), 95); }
        public long max() { long[] s = sorted(); return s.length == 0 ? -1 : s[s.length - 1]; }
    }
}
