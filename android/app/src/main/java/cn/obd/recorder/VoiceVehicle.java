package cn.obd.recorder;

import android.os.SystemClock;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.MetricState;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.data.TelemetryStore;
import java.util.Locale;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

/** Read only from vehicle telemetry; stale, previous-connection or demo values never enter a request. */
final class VoiceVehicle {
    private static final Metric[] DATA = {
        Metrics.ALL[Metrics.COOLANT], Metrics.ALL[Metrics.OIL], Metrics.ALL[Metrics.RPM], Metrics.ALL[Metrics.SPEED],
        Metrics.BOOST, Metrics.ALL[Metrics.ABS_LOAD], Metrics.ALL[Metrics.VOLTAGE], Metrics.ALL[Metrics.INTAKE],
        Metrics.ALL[Metrics.THROTTLE]
    };
    private static final String[][] NAMES = {
        {"水温", "冷却液"}, {"机油温度", "油温"}, {"转速"}, {"车速", "时速"},
        {"增压", "涡轮", "表压"}, {"绝对负荷", "绝对负载", "发动机负荷"}, {"电压", "电瓶"}, {"进气温度"}, {"节气门"}
    };
    final String local, context;
    private VoiceVehicle(String local, String context) { this.local = local; this.context = context; }

    static VoiceVehicle read(String question) {
        int selection = -1;
        int matched = 0;
        for (int i = 0; i < NAMES.length; i++) {
            for (String name : NAMES[i]) if (question.contains(name)) {
                matched++;
                selection = i;
                break;
            }
        }
        boolean driver = question.contains("拉高转") || question.contains("暖机好") || question.contains("热车好");
        boolean overview = question.contains("车况") || question.contains("车辆数据") || question.contains("发动机状态");
        boolean read = question.contains("多少") || question.contains("几度") || question.contains("几转");
        boolean current = question.contains("现在") || question.contains("当前") || question.contains("正常吗")
                || question.contains("我车") || question.contains("我的车") || question.contains("怎么样");
        if (!driver && !overview && (matched == 0 || (!read && !current))) return new VoiceVehicle("", "");
        final int selected = selection;
        final boolean direct = !driver && !overview && read && matched == 1;
        TelemetryStore store = TelemetryStore.live();
        FutureTask<VoiceVehicle> view = new FutureTask<>(() -> inspect(store, selected, direct, driver));
        store.post(view);
        try { return view.get(1400, TimeUnit.MILLISECONDS); }
        catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return new VoiceVehicle("暂时无法读取车况。", "");
        } catch (Exception e) {
            return new VoiceVehicle("暂时没有拿到实时车况。", "");
        }
    }

    private static VoiceVehicle inspect(TelemetryStore s, int selected, boolean direct, boolean driver) {
        long now = SystemClock.elapsedRealtime();
        if (!s.running || s.link != TelemetryStore.LINK_READY || !s.boardLinked
                || s.boardState != TelemetryStore.BOARD_LIVE || !s.boardFresh(now))
            return new VoiceVehicle("当前没有连上车辆的实时数据。", "");
        if (driver && (fresh(s, DATA[0], now) == null || fresh(s, DATA[1], now) == null))
            return new VoiceVehicle("水温和机油温度还没有都读到，不能仅凭水温判断是否适合提高负荷。", "");
        if (direct) {
            Metric m = DATA[selected];
            MetricState value = fresh(s, m, now);
            String label = m == Metrics.BOOST ? "增压表压" : m.name;
            if (value == null) return new VoiceVehicle("当前没有有效的" + label + "读数。", "");
            return new VoiceVehicle(label + "是" + value(m, value.value, true) + "。", "");
        }
        StringBuilder context = new StringBuilder("真实车况快照，来自当前 OBD 连接。未列有效读数的项目不能推测。\n");
        int n = 0;
        for (Metric item : DATA) {
            MetricState value = fresh(s, item, now);
            if (value == null) context.append(item.name).append("：不可用\n");
            else {
                ++n;
                context.append(item.name).append("：").append(value(item, value.value, false))
                        .append("，采样距今 ").append(now - value.at).append(" 毫秒");
                if (item == Metrics.BOOST) context.append("（进气歧管绝对压力减去大气压力）");
                context.append('\n');
            }
        }
        return n == 0 ? new VoiceVehicle("当前没有有效的实时车况。", "") : new VoiceVehicle("", context.toString());
    }

    private static MetricState fresh(TelemetryStore s, Metric metric, long now) {
        MetricState v = s.metric(metric);
        return v.epoch == s.boardEpoch && v.fresh(now) && v.at <= now && Double.isFinite(v.value) ? v : null;
    }

    private static String value(Metric m, double n, boolean spoken) {
        String unit = m.unit;
        if (spoken) {
            switch (unit) {
                case "°C": unit = "摄氏度"; break;
                case "km/h": unit = "公里每小时"; break;
                case "rpm": unit = "转每分钟"; break;
                case "V": unit = "伏"; break;
                case "bar": unit = "巴"; break;
            }
        }
        return String.format(Locale.ROOT, "%." + m.decimals + "f", n) + unit;
    }
}
