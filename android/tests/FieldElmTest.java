package cn.obd.recorder.field;

import java.util.*;

/** Host test for the direct 2S test: command allowlist, ELM text parsing, multi-PID split, verdict. */
public final class FieldElmTest {
    static void check(boolean b, String what) { if (!b) throw new AssertionError(what); }

    public static void main(String[] args) {
        // Only read-only commands can reach the car.
        for (String ok : new String[]{"ATZ", "ATE0", "ATSP6", "ATSH7DF", "ATSH7E0", "ATI", "ATRV", "ATDPN", "0100", "010C", "010C1", "010C0D", "010C0D0B110504"})
            check(ElmText.allowed(ok), "allowed " + ok);
        for (String no : new String[]{"04", "0902", "03", "22F40C", "ATPP", "ATSH7E1", "ATMA", "AT SP 6", "010", "010C0D0B1105040F", "010C0", "1001", "ATWS", "ATBRD23"})
            check(!ElmText.allowed(no), "blocked " + no);

        // Bitmap reply from two ECUs (ATH1 ATS1 ATCAF1 print the PCI byte).
        String bitmap = "7E8 06 41 00 BE 3E B8 11 \r7E9 06 41 00 98 18 00 01 \r\r";
        List<ElmText.Message> ms = ElmText.messages(bitmap);
        check(ms.size() == 2 && ms.get(0).header.equals("7E8") && ms.get(1).header.equals("7E9"), "two ECUs");
        List<Integer> s = ElmText.supported(0, Arrays.copyOfRange(ms.get(0).data, 2, 6));
        check(s.contains(0x01) && s.contains(0x0b) && s.contains(0x0c) && s.contains(0x0d) && s.contains(0x20), "supported set");
        check(!s.contains(0x02) && !s.contains(0x10) && !s.contains(0x1f), "unsupported set");

        // Multi-PID reply over two CAN frames: 0C 0D 0B 11.
        String multi = "7E8 10 0A 41 0C 1A F8 0D 32 \r7E8 21 0B 65 11 33 00 00 00 \r";
        Map<String, int[]> v = ElmText.values(multi);
        check(v.size() == 4, "four values");
        check(ElmText.decode(0x0c, v.get("7E8:0C")) == 1726, "rpm");
        check(ElmText.decode(0x0d, v.get("7E8:0D")) == 50, "speed");
        check(ElmText.decode(0x0b, v.get("7E8:0B")) == 101, "map");
        check(Math.abs(ElmText.decode(0x11, v.get("7E8:11")) - 20) < 0.01, "throttle");

        // Single PID, errors, init rule, formulas.
        check(ElmText.values("7E8 03 41 05 7B \r").containsKey("7E8:05"), "coolant frame");
        check(ElmText.decode(0x05, new int[]{0x7b}) == 83, "coolant");
        check(Math.abs(ElmText.decode(0x42, new int[]{0x37, 0x14}) - 14.1) < 1e-9, "ecu voltage");
        check(ElmText.error("NO DATA").equals("NO DATA") && ElmText.error("7E8 04 41 0C 0B 20").isEmpty(), "errors");
        check(ElmText.values("NO DATA\r").isEmpty() && ElmText.values("SEARCHING...\rUNABLE TO CONNECT\r").isEmpty(), "no values");
        check(ElmText.initOk("ATZ", "ATZ ELM327 v1.5") && ElmText.initOk("ATE0", "ATE0 OK") && !ElmText.initOk("ATSP6", "?"), "init rule");
        check(ElmText.percentile(new long[]{10, 20, 30, 40}, 50) == 20 && ElmText.percentile(new long[0], 50) == -1, "percentile");

        // Verdict: a 2S the board can find, car without MAP and oil temperature.
        FieldSummary f = new FieldSummary();
        f.connected = true;
        f.deviceName = "IOS-Vlink";
        f.channelMatchesFirmware = true;
        f.maxChunk = 20;
        for (String c : ElmText.FIRMWARE_INIT) f.init.put(c, "OK");
        f.info.put("ATDPN", "A6");
        f.ecus.add("7E8");
        f.values.put(0x0c, 812.0);
        f.values.put(0x0d, 0.0);
        f.values.put(0x05, 85.0);
        FieldSummary.Burst b = new FieldSummary.Burst("single", "一次读一个");
        for (long x = 60; x <= 80; x++) b.rtt.add(x);
        b.requests = b.ok = b.values = b.rtt.size();
        b.durationMs = 2000;
        f.bursts.add(b);
        List<FieldVerdict.Line> out = FieldVerdict.judge(f);
        String all = out.toString();
        check(all.contains("✓ 名字 IOS-Vlink"), "name ok: " + all);
        check(all.contains("✗ 标准 PID 没有进气压力") && all.contains("✗ 标准 PID 没有机油温度"), "boost and oil missing: " + all);
        check(all.contains("✓ 默认 4 次/秒够用") && all.contains("✓ 10 次/秒也行"), "speed: " + all);
        FieldSummary none = new FieldSummary();
        check(FieldVerdict.judge(none).size() == 1 && FieldVerdict.judge(none).get(0).level == FieldVerdict.BAD, "not connected");
        f.deviceName = "OBDII";
        check(FieldVerdict.judge(f).toString().contains("✗ 名字 OBDII 不在微雪名单里"), "unknown name");

        // Device list classification.
        check(Devices.board("GTI-COMPANION", new ArrayList<String>()), "board by name");
        check(Devices.board("", Arrays.asList("c0de0001-4754-4900-8000-000000000001")), "board by service");
        check(Devices.adapter("IOS-Vlink", new ArrayList<String>()) && Devices.adapter("", Arrays.asList("18F0")), "adapter");
        check(!Devices.adapter("Xiaomi Band", Arrays.asList("FE95")) && !Devices.board("Xiaomi Band", new ArrayList<String>()), "other");
        check(Devices.shortUuid("000018f0-0000-1000-8000-00805f9b34fb").equals("18F0"), "short uuid");

        System.out.println("PASS: field test allowlist, ELM frames (single, multi-frame, two ECUs), PID formulas, verdict, device list");
    }
}
