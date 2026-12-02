package cn.obd.recorder.field;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Turns a {@link FieldSummary} into short lines that answer "can the Waveshare board do this?".
 * Each line compares what the phone measured with what the ESP32 firmware currently assumes.
 */
public final class FieldVerdict {
    public static final int OK = 0, WARN = 1, BAD = 2, INFO = 3;

    public static final class Line {
        public final int level;
        public final String text;
        Line(int level, String text) { this.level = level; this.text = text; }
        @Override public String toString() { return (level == OK ? "✓ " : level == WARN ? "! " : level == BAD ? "✗ " : "· ") + text; }
    }

    public static List<Line> judge(FieldSummary s) {
        List<Line> out = new ArrayList<>();
        if (!s.connected) {
            out.add(new Line(BAD, "没连上 2S。确认 2S 插好、已点火，微雪没在连着它（先拔微雪电源）。"));
            return out;
        }
        // Bluetooth identity: what the board scans for.
        String name = s.deviceName.isEmpty() ? "(无名字)" : s.deviceName;
        out.add(FieldSummary.firmwareKnowsName(s.deviceName)
                ? new Line(OK, "名字 " + name + "：微雪能认出")
                : new Line(BAD, "名字 " + name + " 不在微雪名单里，要改固件"));
        out.add(s.channelMatchesFirmware
                ? new Line(OK, "蓝牙服务 18F0 / 2AF0 / 2AF1：和微雪一致")
                : new Line(BAD, "蓝牙服务是 " + s.service + "，通知 " + s.notify + "，写 " + s.write + "；微雪按 18F0 找，要改固件"));
        out.add(s.maxChunk <= 20
                ? new Line(OK, "每包最多 " + s.maxChunk + " 字节：微雪的 MTU 23 够用")
                : new Line(INFO, "手机这边每包最多 " + s.maxChunk + " 字节（MTU " + s.mtu + "）；微雪 MTU 23 时要靠适配器拆包，上板再看"));

        // Adapter init: the board sends exactly these.
        if (s.initFailed.isEmpty() && s.init.size() == ElmText.FIRMWARE_INIT.length)
            out.add(new Line(OK, "微雪的 " + ElmText.FIRMWARE_INIT.length + " 条初始化命令全部通过"));
        else out.add(new Line(BAD, "初始化没过：" + String.join(" ", s.initFailed)));
        String dpn = s.info.containsKey("ATDPN") ? s.info.get("ATDPN") : "";
        if (dpn.contains("6")) out.add(new Line(OK, "协议 CAN 11 位 500k，和微雪的 ATSP6 一致"));
        else out.add(new Line(WARN, "协议：" + (s.info.containsKey("ATDP") ? s.info.get("ATDP") : "未知") + "（微雪固定用 ATSP6）"));

        if (!s.supportError.isEmpty()) {
            out.add(new Line(BAD, "车没回应 0100（" + s.supportError + "）：确认已点火，最好发动着车再测"));
            return out;
        }
        if (!s.ecus.isEmpty()) out.add(new Line(INFO, "回应的模块：" + String.join("、", s.ecus) + "（7E8 是发动机）"));

        // What the dashboard pages need.
        for (int pid : new int[]{0x0c, 0x0d, 0x05}) out.add(metric(s, pid, true));
        boolean map = s.values.containsKey(0x0b), baro = s.values.containsKey(0x33);
        if (map && baro)
            out.add(new Line(OK, String.format(Locale.ROOT, "增压可算：进气压力 %.0f kPa − 大气压 %.0f kPa = %.2f bar",
                    s.values.get(0x0b), s.values.get(0x33), (s.values.get(0x0b) - s.values.get(0x33)) / 100)));
        else if (map) out.add(new Line(WARN, "有进气压力，没有大气压：增压只能按 101 kPa 估"));
        else out.add(new Line(BAD, "标准 PID 没有进气压力（0B）：增压要走 VAG 专用数据"));
        out.add(s.values.containsKey(0x5c) ? metric(s, 0x5c, true)
                : new Line(BAD, "标准 PID 没有机油温度（5C）：油温要走 VAG 专用数据"));
        StringBuilder other = new StringBuilder("其他：");
        for (int pid : new int[]{0x0f, 0x11, 0x49, 0x04, 0x42})
            other.append(ElmText.name(pid)).append(s.values.containsKey(pid) ? " ✓  " : " ✗  ");
        out.add(new Line(INFO, other.toString().trim()));

        // Speed: the board asks one PID, waits for the reply, then waits for its interval.
        FieldSummary.Burst one = s.burst("single");
        if (one != null && one.requests > 0 && one.ok == 0)
            out.add(new Line(BAD, "测速时车一直没回数据（超时 " + one.timeouts + "，错误 " + one.errors + "）"));
        else if (one != null && one.requests > 0) {
            long p50 = one.p50(), p95 = one.p95();
            String base = String.format(Locale.ROOT, "一问一答 p50 %d ms、p95 %d ms，最快 %.1f 次/秒", p50, p95, one.requestsPerSecond());
            if (one.timeouts > 0) out.add(new Line(WARN, base + "，超时 " + one.timeouts + " 次"));
            out.add(p95 < 250 ? new Line(OK, "默认 4 次/秒够用（" + base + "）") : new Line(WARN, "4 次/秒偏紧（" + base + "）"));
            out.add(p95 < 100 ? new Line(OK, "10 次/秒也行")
                    : new Line(WARN, String.format(Locale.ROOT, "10 次/秒做不到，最多约 %.0f 次/秒", Math.min(one.requestsPerSecond(), 1000.0 / Math.max(1, p95)))));
            FieldSummary.Burst c1 = s.burst("count1");
            if (!s.count1Supported) out.add(new Line(INFO, "适配器不认末尾加 1（如 010C1），固件保持现状"));
            else if (c1 != null && c1.requests > 0 && c1.p50() < p50 * 0.8)
                out.add(new Line(OK, "末尾加 1（如 010C1）能提速：p50 " + p50 + " → " + c1.p50() + " ms，建议固件加上"));
            else if (c1 != null) out.add(new Line(INFO, "末尾加 1 可用，但没明显变快（p50 " + (c1.requests > 0 ? c1.p50() : -1) + " ms）"));
            FieldSummary.Burst m = s.burst("multi");
            if (s.multiPids >= 2 && m != null && m.requests > 0)
                out.add(new Line(OK, String.format(Locale.ROOT, "一次读 %d 个（%s）可行：每秒 %.1f 个读数，一次读一个是 %.1f 个",
                        s.multiPids, s.multiCmd, m.valuesPerSecond(), one.valuesPerSecond())));
            else out.add(new Line(INFO, "一次读多个 PID 不行，固件保持一次一个"));
            FieldSummary.Burst f = s.burst("fast");
            if (f != null && f.requests > 0 && f.p50() < p50 * 0.8)
                out.add(new Line(OK, "缩短蓝牙连接间隔能提速：p50 " + p50 + " → " + f.p50() + " ms（固件可以设）"));
            else if (f != null && f.requests > 0) out.add(new Line(INFO, "缩短蓝牙连接间隔没明显变快（p50 " + f.p50() + " ms）"));
        }
        return out;
    }

    private static Line metric(FieldSummary s, int pid, boolean required) {
        if (!s.values.containsKey(pid))
            return new Line(required ? BAD : WARN, ElmText.name(pid) + "（" + ElmText.hex2(pid) + "）：车不回应");
        double v = s.values.get(pid);
        int decimals = pid == 0x42 ? 1 : 0;
        return new Line(OK, ElmText.name(pid) + " " + String.format(Locale.ROOT, "%." + decimals + "f", v) + " " + ElmText.unit(pid));
    }

    private FieldVerdict() {}
}
