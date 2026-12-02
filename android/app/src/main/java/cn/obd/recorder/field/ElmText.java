package cn.obd.recorder.field;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;

/**
 * ELM327 text helpers for the phone's direct iCar 2S test. No Bluetooth or Android access, so it runs
 * in the host tests.
 *
 * Read-only by construction: {@link #allowed} admits only the firmware's own init commands, a few
 * adapter information queries and Mode 01 (current data) requests. No other OBD mode can be sent.
 */
public final class ElmText {
    /** Exactly the ESP32 firmware's init sequence (firmware/core/engine.cpp INIT). */
    public static final String[] FIRMWARE_INIT = {"ATZ", "ATE0", "ATL0", "ATS1", "ATH1", "ATD0", "ATSP6", "ATCAF1", "ATSH7DF"};
    /** Adapter information only: version, description, battery voltage at the OBD socket, protocol. */
    public static final String[] INFO = {"ATI", "AT@1", "ATRV", "ATDP", "ATDPN"};

    private static final Pattern MODE01 = Pattern.compile("01([0-9A-F]{2}){1,6}[1-9]?");

    public static boolean allowed(String cmd) {
        for (String c : FIRMWARE_INIT) if (c.equals(cmd)) return true;
        for (String c : INFO) if (c.equals(cmd)) return true;
        if (cmd.equals("ATSH7E0")) return true; // address the engine ECU only (ATSH7DF restores broadcast)
        return MODE01.matcher(cmd).matches();
    }

    /** Same acceptance rule as the firmware (firmware/core/elm.cpp elmInitOK). */
    public static boolean initOk(String cmd, String reply) {
        if (reply.contains("?") || reply.contains("ERROR")) return false;
        return cmd.equals("ATZ") ? reply.contains("ELM") || reply.contains("OBD") : reply.contains("OK");
    }

    // ---- response text ------------------------------------------------------------------------

    /** Error words the ELM prints instead of data, or "" when the text looks like data. */
    public static String error(String text) {
        String t = text.toUpperCase(Locale.ROOT);
        String[] words = {"NO DATA", "STOPPED", "CAN ERROR", "BUS INIT", "BUS BUSY", "BUFFER FULL", "UNABLE TO CONNECT",
                "DATA ERROR", "FB ERROR", "LV RESET", "ACT ALERT", "ERROR", "?"};
        for (String w : words) if (t.contains(w)) return w;
        return "";
    }

    /** One CAN frame line as printed with ATH1 ATS1 ATCAF1: "7E8 04 41 0C 0B 20". */
    public static final class Frame {
        public final String header;
        public final int[] bytes; // PCI byte first
        Frame(String header, int[] bytes) { this.header = header; this.bytes = bytes; }
    }

    public static List<Frame> frames(String text) {
        List<Frame> out = new ArrayList<>();
        for (String raw : text.replace('\r', '\n').split("\n")) {
            String s = raw.replace(" ", "").toUpperCase(Locale.ROOT);
            if (s.length() < 5 || (s.length() - 3) % 2 != 0 || !s.matches("[0-9A-F]+")) continue;
            int[] b = new int[(s.length() - 3) / 2];
            for (int i = 0; i < b.length; i++) b[i] = Integer.parseInt(s.substring(3 + 2 * i, 5 + 2 * i), 16);
            out.add(new Frame(s.substring(0, 3), b));
        }
        return out;
    }

    /** A complete ISO-TP message from one ECU, PCI removed: first byte is the service (0x41 for Mode 01). */
    public static final class Message {
        public final String header;
        public final int[] data;
        public final int frames;
        Message(String header, int[] data, int frames) { this.header = header; this.data = data; this.frames = frames; }
    }

    /** Reassembles single and multi-frame (first + consecutive) ISO-TP messages per ECU header. */
    public static List<Message> messages(String text) {
        List<Message> out = new ArrayList<>();
        Map<String, int[]> partial = new LinkedHashMap<>();
        Map<String, int[]> fill = new LinkedHashMap<>(); // {filled, frames}
        for (Frame f : frames(text)) {
            if (f.bytes.length == 0) continue;
            int pci = f.bytes[0] >> 4;
            if (pci == 0) {
                int n = f.bytes[0] & 15;
                if (n < 1 || n > f.bytes.length - 1) continue;
                int[] d = new int[n];
                System.arraycopy(f.bytes, 1, d, 0, n);
                out.add(new Message(f.header, d, 1));
            } else if (pci == 1 && f.bytes.length >= 2) {
                int size = ((f.bytes[0] & 15) << 8) | f.bytes[1];
                if (size < 7 || size > 4095) continue;
                int[] d = new int[size];
                int n = Math.min(size, f.bytes.length - 2);
                System.arraycopy(f.bytes, 2, d, 0, n);
                partial.put(f.header, d);
                fill.put(f.header, new int[]{n, 1});
            } else if (pci == 2 && partial.containsKey(f.header)) {
                int[] d = partial.get(f.header), st = fill.get(f.header);
                int n = Math.min(d.length - st[0], f.bytes.length - 1);
                System.arraycopy(f.bytes, 1, d, st[0], n);
                st[0] += n;
                st[1]++;
                if (st[0] >= d.length) {
                    out.add(new Message(f.header, d, st[1]));
                    partial.remove(f.header);
                    fill.remove(f.header);
                }
            }
        }
        return out;
    }

    // ---- Mode 01 data ---------------------------------------------------------------------------

    public static boolean isBitmapPid(int pid) { return pid % 0x20 == 0 && pid <= 0xe0; }

    /** Data bytes for a Mode 01 PID (SAE J1979), 0 when unknown; needed to split multi-PID replies. */
    public static int size(int pid) {
        if (isBitmapPid(pid)) return 4;
        switch (pid) {
            case 0x01: case 0x41: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: case 0x29: case 0x2a: case 0x2b:
            case 0x34: case 0x35: case 0x36: case 0x37: case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x4f: case 0x50:
                return 4;
            case 0x02: case 0x03: case 0x0c: case 0x10: case 0x14: case 0x15: case 0x16: case 0x17: case 0x18: case 0x19:
            case 0x1a: case 0x1b: case 0x1f: case 0x21: case 0x22: case 0x23: case 0x31: case 0x32: case 0x3c: case 0x3d:
            case 0x3e: case 0x3f: case 0x42: case 0x43: case 0x44: case 0x4d: case 0x4e: case 0x53: case 0x54: case 0x55:
            case 0x56: case 0x57: case 0x58: case 0x59: case 0x5d: case 0x5e:
                return 2;
            case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0d: case 0x0e:
            case 0x0f: case 0x11: case 0x12: case 0x13: case 0x1c: case 0x1d: case 0x1e: case 0x2c: case 0x2d: case 0x2e:
            case 0x2f: case 0x30: case 0x33: case 0x45: case 0x46: case 0x47: case 0x48: case 0x49: case 0x4a: case 0x4b:
            case 0x4c: case 0x51: case 0x52: case 0x5a: case 0x5b: case 0x5c:
                return 1;
            default:
                return 0;
        }
    }

    /** Decoded value, NaN when the formula is not known here (the raw bytes are still logged). */
    public static double decode(int pid, int[] d) {
        if (d.length < Math.max(1, size(pid))) return Double.NaN;
        int a = d[0], ab = d.length > 1 ? a * 256 + d[1] : 0;
        switch (pid) {
            case 0x05: case 0x0f: case 0x46: case 0x5c: return a - 40;
            case 0x04: case 0x11: case 0x2c: case 0x2e: case 0x2f: case 0x45: case 0x47: case 0x48: case 0x49: case 0x4a:
            case 0x4b: case 0x4c: case 0x52: case 0x5a: case 0x5b: return a * 100.0 / 255;
            case 0x06: case 0x07: case 0x08: case 0x09: return (a - 128) * 100.0 / 128;
            case 0x0a: return a * 3;
            case 0x0b: case 0x0d: case 0x33: return a;
            case 0x0c: return ab / 4.0;
            case 0x0e: return a / 2.0 - 64;
            case 0x10: return ab / 100.0;
            case 0x1f: case 0x21: case 0x31: case 0x4d: case 0x4e: return ab;
            case 0x22: return ab * 0.079;
            case 0x23: return ab * 10.0;
            case 0x3c: case 0x3d: case 0x3e: case 0x3f: return ab / 10.0 - 40;
            case 0x42: return ab / 1000.0;
            case 0x43: return ab * 100.0 / 255;
            case 0x44: return ab / 32768.0;
            case 0x5d: return ab / 128.0 - 210;
            case 0x5e: return ab / 20.0;
            default: return Double.NaN;
        }
    }

    public static String unit(int pid) {
        switch (pid) {
            case 0x05: case 0x0f: case 0x46: case 0x5c: case 0x3c: case 0x3d: case 0x3e: case 0x3f: return "°C";
            case 0x0a: case 0x0b: case 0x23: case 0x33: case 0x22: return "kPa";
            case 0x0c: return "rpm";
            case 0x0d: return "km/h";
            case 0x0e: return "°";
            case 0x10: return "g/s";
            case 0x1f: return "s";
            case 0x21: case 0x31: return "km";
            case 0x42: return "V";
            case 0x44: return "λ";
            case 0x4d: case 0x4e: return "min";
            case 0x5d: return "°";
            case 0x5e: return "L/h";
            default: return Double.isNaN(decode(pid, new int[]{0, 0, 0, 0})) ? "" : "%";
        }
    }

    public static String name(int pid) {
        switch (pid) {
            case 0x04: return "发动机负荷";
            case 0x05: return "水温";
            case 0x06: return "短期燃油修正";
            case 0x07: return "长期燃油修正";
            case 0x0b: return "进气压力 MAP";
            case 0x0c: return "转速";
            case 0x0d: return "车速";
            case 0x0e: return "点火提前角";
            case 0x0f: return "进气温度";
            case 0x10: return "空气流量 MAF";
            case 0x11: return "节气门";
            case 0x1f: return "运行时间";
            case 0x23: return "燃油轨压";
            case 0x2f: return "油量";
            case 0x33: return "大气压";
            case 0x3c: return "催化器温度";
            case 0x42: return "ECU 电压";
            case 0x43: return "绝对负荷";
            case 0x44: return "目标空燃比";
            case 0x45: return "相对节气门";
            case 0x46: return "环境温度";
            case 0x49: return "油门踏板 D";
            case 0x4a: return "油门踏板 E";
            case 0x4c: return "节气门指令";
            case 0x5c: return "机油温度";
            case 0x5e: return "油耗";
            default: return "";
        }
    }

    /** Values from one Mode 01 message: 41 pid data [pid data ...]. Stops at a PID of unknown size. */
    public static Map<Integer, int[]> split(int[] m) {
        Map<Integer, int[]> out = new LinkedHashMap<>();
        if (m.length < 2 || m[0] != 0x41) return out;
        int i = 1;
        while (i < m.length) {
            int pid = m[i], n = size(pid);
            if (n == 0 || i + 1 + n > m.length) break;
            int[] d = new int[n];
            System.arraycopy(m, i + 1, d, 0, n);
            out.put(pid, d);
            i += 1 + n;
        }
        return out;
    }

    /** All Mode 01 values in a reply, keyed "7E8:0C". */
    public static Map<String, int[]> values(String text) {
        Map<String, int[]> out = new LinkedHashMap<>();
        for (Message msg : messages(text))
            for (Map.Entry<Integer, int[]> e : split(msg.data).entrySet())
                out.put(msg.header + ":" + hex2(e.getKey()), e.getValue());
        return out;
    }

    /** PIDs marked supported by a bitmap reply for base 0x00/0x20/...: bit 31 is base+1. */
    public static List<Integer> supported(int base, int[] bitmap) {
        List<Integer> out = new ArrayList<>();
        if (bitmap.length < 4) return out;
        long bits = ((long) bitmap[0] << 24) | (bitmap[1] << 16) | (bitmap[2] << 8) | bitmap[3];
        for (int i = 0; i < 32; i++) if ((bits & (1L << (31 - i))) != 0) out.add(base + i + 1);
        return out;
    }

    // ---- small utilities --------------------------------------------------------------------------

    public static String hex2(int v) { return String.format(Locale.ROOT, "%02X", v & 255); }

    public static String hex(int[] d) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < d.length; i++) { if (i > 0) b.append(' '); b.append(hex2(d[i])); }
        return b.toString();
    }

    /** Printable form of raw adapter text for logs: CR as "\r", prompt kept. */
    public static String visible(String s) { return s.replace("\r", "\\r").replace("\n", "\\n"); }

    /** Nearest-rank percentile of a sorted array; -1 when empty. */
    public static long percentile(long[] sorted, double p) {
        if (sorted.length == 0) return -1;
        int i = (int) Math.ceil(p / 100.0 * sorted.length) - 1;
        return sorted[Math.max(0, Math.min(sorted.length - 1, i))];
    }

    private ElmText() {}
}
