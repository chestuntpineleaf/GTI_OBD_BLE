package cn.obd.recorder;

import java.util.Locale;

final class VoiceContext {
    static boolean asksMarket(String question) {
        String q = question.toLowerCase(Locale.ROOT);
        return q.contains("股价") && !q.contains("什么是") && !q.contains("是什么意思")
                || q.contains("最新行情") || q.contains("股票现价") || q.contains("stock price");
    }

    static int side(String question) {
        if (question.contains("右边") || question.contains("右侧") || question.contains("右手边")) return 1;
        if (question.contains("左边") || question.contains("左侧") || question.contains("左手边")) return -1;
        return 0;
    }

    static boolean asksLocation(String question) {
        return side(question) != 0 || question.contains("附近") || question.contains("周边")
                || question.contains("我在哪") || question.contains("当前位置");
    }

    static int sideOf(double heading, double bearing) {
        double delta = (bearing - heading + 540) % 360 - 180;
        double angle = Math.abs(delta);
        return angle < 25 || angle > 150 ? 0 : delta > 0 ? 1 : -1;
    }
}
