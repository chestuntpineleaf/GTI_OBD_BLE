package cn.obd.recorder.ui;

import android.content.Intent;
import android.app.AlertDialog;
import android.content.res.ColorStateList;
import android.net.Uri;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.CaptureService;
import cn.obd.recorder.R;
import cn.obd.recorder.VoiceAssistant;
import cn.obd.recorder.VoiceLocation;
import cn.obd.recorder.VoiceMedia;
import cn.obd.recorder.VoiceSettings;
import cn.obd.recorder.data.Metric;
import cn.obd.recorder.data.Metrics;
import cn.obd.recorder.data.Plan;
import cn.obd.recorder.data.TelemetryStore;
import java.util.ArrayList;

/**
 * Collection plan (rate + optional metrics), sync status with the ESP32, demo mode and about.
 * Edits stay local until "save"; the ESP32 applies a plan only after it reads back the same bytes.
 */
public final class SettingsScreen extends Screen {
    private final LinearLayout rate, metricList;
    private final TextView syncState, syncDetail;
    private final Button sync;
    private final Button voiceTest, voiceSource;
    private final TextView voiceStatus, voiceLink, voiceAnswer;
    private final View voiceHistory;
    private final Switch demo;
    private final ArrayList<Switch> switches = new ArrayList<>();
    private final ArrayList<Metric> optional = byGroup();
    private int mask, interval;

    public SettingsScreen(MainActivity host) {
        super(host, R.layout.screen_settings);
        rate = find(R.id.set_rate);
        metricList = find(R.id.set_metric_list);
        syncState = find(R.id.set_sync_state);
        syncDetail = find(R.id.set_sync_detail);
        sync = find(R.id.set_sync);
        voiceStatus = find(R.id.set_voice_status);
        voiceLink = find(R.id.set_voice_link);
        voiceAnswer = find(R.id.set_voice_answer);
        voiceHistory = find(R.id.set_voice_history);
        voiceTest = find(R.id.set_voice_test);
        voiceSource = find(R.id.set_voice_source);
        Segmented.fill(find(R.id.set_voice_out), new String[]{"圆屏喇叭", "手机音频"}, VoiceSettings.boardSpeaker(host) ? 0 : 1,
                true, index -> { VoiceSettings.setBoardSpeaker(host, index == 0); refreshSync(); });
        voiceTest.setOnClickListener(v -> host.startService(new Intent(host, CaptureService.class).setAction(CaptureService.VOICE_TEST)));
        find(R.id.set_voice_manage).setOnClickListener(v -> showVoiceActions());
        voiceAnswer.setOnClickListener(v -> new AlertDialog.Builder(host).setTitle("最近回答")
                .setMessage(VoiceAssistant.lastAnswer()).setPositiveButton("关闭", null).show());
        voiceSource.setOnClickListener(v -> {
            String url = VoiceAssistant.source();
            if (!url.isEmpty()) {
                try { host.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url))); }
                catch (android.content.ActivityNotFoundException ignored) { }
            }
        });
        demo = find(R.id.set_demo);
        tint(demo);
        mask = Plan.mask(host);
        interval = Plan.interval(host);
        Segmented.fill(rate, host.getResources().getStringArray(R.array.rates), rateIndex(interval), true, i -> { interval = Plan.INTERVALS[i]; refreshSync(); });
        buildMetricList();
        find(R.id.set_all).setOnClickListener(v -> setAll(true));
        find(R.id.set_none).setOnClickListener(v -> setAll(false));
        sync.setOnClickListener(v -> save());
        demo.setChecked(Plan.demo(host));
        demo.setOnCheckedChangeListener((b, on) -> host.setDemo(on));
        ((TextView) find(R.id.set_about)).setText(host.getString(R.string.set_about_text, MainActivity.version(host)));
        find(R.id.set_perm).setOnClickListener(v -> host.startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                Uri.parse("package:" + host.getPackageName()))));
    }

    private void showVoiceActions() {
        ArrayList<String> labels = new ArrayList<>();
        ArrayList<Runnable> actions = new ArrayList<>();
        if (!VoiceAssistant.boardLinked()) {
            labels.add("连接圆屏语音");
            actions.add(() -> {
                if (host.store().link != TelemetryStore.LINK_READY) {
                    Toast.makeText(host, "等仪表连上后再配对", Toast.LENGTH_SHORT).show();
                } else {
                    host.startService(new Intent(host, CaptureService.class).setAction(CaptureService.VOICE_PAIR));
                }
            });
        }
        labels.add("配置 API");
        actions.add(this::showVoiceSettings);
        labels.add("圆屏音色");
        actions.add(this::chooseAssistantVoice);
        labels.add("上传状态图片");
        actions.add(this::chooseFaceState);
        labels.add("水温提醒");
        actions.add(this::chooseThermal);
        labels.add(VoiceLocation.enabled(host) ? "关闭位置访问" : "允许使用位置");
        actions.add(host::toggleVoiceLocation);
        if (VoiceAssistant.hasClip()) {
            labels.add("用手机听原录音");
            actions.add(VoiceAssistant::playLastClip);
        }
        new AlertDialog.Builder(host).setTitle("语音设置").setItems(labels.toArray(new String[0]),
                (d, index) -> actions.get(index).run()).setNegativeButton(R.string.cancel, null).show();
    }

    private void chooseAssistantVoice() {
        String[] ids = {"system", "stella", "tide"};
        String selected = VoiceSettings.assistantVoice(host);
        int index = "stella".equals(selected) ? 1 : "tide".equals(selected) ? 2 : 0;
        new AlertDialog.Builder(host).setTitle("圆屏音色").setSingleChoiceItems(
                new String[]{"手机系统音色（合成更快）", "DeepSeek Stella", "DeepSeek Tide"}, index, (d, choice) -> {
                    if (choice > 0 && !VoiceSettings.isDeepSeek(VoiceSettings.read(host).endpoint)) {
                        Toast.makeText(host, "请先配置 DeepSeek 接口", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    VoiceSettings.setAssistantVoice(host, ids[choice]);
                    d.dismiss();
                }).setNegativeButton(R.string.cancel, null).show();
    }

    private void chooseFaceState() {
        String[] labels = {"待机", "聆听", "思考", "播报"};
        String[] rows = labels.clone();
        for (int i = 0; i < rows.length; i++) if (VoiceMedia.custom(host, i)) rows[i] += " · 自定义";
        new AlertDialog.Builder(host).setTitle("上传状态图片").setItems(rows, (d, index) ->
                changeMedia(index, labels[index] + "表情", false)).setNegativeButton(R.string.cancel, null).show();
    }

    private void chooseThermal() {
        String warm = "水温达标提示音";
        String high = "水温偏高提示音";
        String[] rows = {warm + (VoiceMedia.custom(host, VoiceMedia.WARM) ? " · 自定义" : ""),
                high + (VoiceMedia.custom(host, VoiceMedia.HIGH) ? " · 自定义" : ""),
                "温度阈值 · " + VoiceMedia.getLimit(host, false) + " / " + VoiceMedia.getLimit(host, true) + " °C"};
        new AlertDialog.Builder(host).setTitle("水温提醒").setItems(rows, (d, index) -> {
            if (index < 2) changeMedia(index == 0 ? VoiceMedia.WARM : VoiceMedia.HIGH, index == 0 ? warm : high, true);
            else thermalLimits();
        }).setNegativeButton(R.string.cancel, null).show();
    }

    private void changeMedia(int slot, String heading, boolean audio) {
        AlertDialog.Builder dialog = new AlertDialog.Builder(host).setTitle(heading).setNegativeButton(R.string.cancel, null)
                .setMessage(audio ? "上传音频文件，圆屏保存前 8 秒。" : "上传一张图片，圆屏居中显示。")
                .setPositiveButton(audio ? "选择音频" : "选择图片", (d, w) -> host.pickVoiceMedia(slot));
        if (audio) dialog.setNeutralButton("圆屏试听", (d, w) -> host.sendVoiceMedia(slot, null, true));
        // The list action keeps reset available for audio as well as images, without replacing the file picker.
        if (VoiceMedia.custom(host, slot)) {
            String[] labels = audio ? new String[]{"选择音频", "圆屏试听", "恢复默认音频"}
                    : new String[]{"选择图片", "恢复默认双眼"};
            new AlertDialog.Builder(host).setTitle(heading).setItems(labels, (d, index) -> {
                if (index == 0) host.pickVoiceMedia(slot);
                else if (audio && index == 1) host.sendVoiceMedia(slot, null, true);
                else host.sendVoiceMedia(slot, new byte[0], false);
            }).setNegativeButton(R.string.cancel, null).show();
        } else dialog.show();
    }

    private void thermalLimits() {
        LinearLayout fields = new LinearLayout(host);
        fields.setOrientation(LinearLayout.VERTICAL);
        int inset = Math.round(24 * host.getResources().getDisplayMetrics().density);
        fields.setPadding(inset, 0, inset, 0);
        EditText warm = field(fields, "水温达标（°C）", String.valueOf(VoiceMedia.getLimit(host, false)),
                android.text.InputType.TYPE_CLASS_NUMBER);
        EditText high = field(fields, "水温偏高（°C）", String.valueOf(VoiceMedia.getLimit(host, true)),
                android.text.InputType.TYPE_CLASS_NUMBER);
        TextView label = new TextView(host);
        label.setText("水温到设定值后还需确认机油温度。");
        fields.addView(label);
        AlertDialog d = new AlertDialog.Builder(host).setTitle("温度阈值").setView(fields)
                .setNegativeButton(R.string.cancel, null).setPositiveButton("同步到圆屏", null).create();
        d.show();
        d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            try {
                int a = Integer.parseInt(warm.getText().toString()), b = Integer.parseInt(high.getText().toString());
                if (!VoiceMedia.limitsValid(a, b)) throw new IllegalArgumentException();
                host.sendVoiceMedia(VoiceMedia.LIMITS, new byte[]{(byte) a, (byte) b}, false);
                d.dismiss();
            } catch (IllegalArgumentException e) { high.setError("达标 75–95°C，偏高 100–115°C"); }
        });
    }

    private void showVoiceSettings() {
        VoiceSettings config = VoiceSettings.read(host);
        LinearLayout fields = new LinearLayout(host);
        fields.setOrientation(LinearLayout.VERTICAL);
        int inset = Math.round(24 * host.getResources().getDisplayMetrics().density);
        fields.setPadding(inset, 0, inset, inset / 2);
        Button preset = new Button(host);
        preset.setText("使用 DeepSeek");
        fields.addView(preset);
        EditText endpoint = field(fields, "API 基础地址", config.endpoint,
                android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_VARIATION_URI);
        EditText transcription = field(fields, "转录模型", config.transcription, android.text.InputType.TYPE_CLASS_TEXT);
        EditText chat = field(fields, "对话模型", config.chat, android.text.InputType.TYPE_CLASS_TEXT);
        EditText key = field(fields, "API 密钥（留空保留同地址密钥）", "",
                android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD);
        TextView info = new TextView(host);
        Runnable updateProvider = () -> {
            boolean deepseek = VoiceSettings.isDeepSeek(endpoint.getText().toString());
            transcription.setVisibility(deepseek ? View.GONE : View.VISIBLE);
            info.setText(deepseek ? "DeepSeek 官方语音转录和对话共用一个 API 密钥。"
                    : "自定义地址需支持 audio/transcriptions 和 chat/completions。");
        };
        endpoint.addTextChangedListener(new android.text.TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) { }
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) { updateProvider.run(); }
            @Override public void afterTextChanged(android.text.Editable s) { }
        });
        preset.setOnClickListener(v -> {
            if (!VoiceSettings.isDeepSeek(endpoint.getText().toString())) key.setText("");
            endpoint.setText(VoiceSettings.DEEPSEEK_ENDPOINT);
            chat.setText(VoiceSettings.DEEPSEEK_MODEL);
            endpoint.setError(null);
            key.requestFocus();
        });
        updateProvider.run();
        fields.addView(info);
        ScrollView scroll = new ScrollView(host);
        scroll.addView(fields);
        AlertDialog dialog = new AlertDialog.Builder(host).setTitle("语音助手 API")
                .setView(scroll).setNegativeButton(R.string.cancel, null).setPositiveButton("保存", null)
                .setNeutralButton("清除", (d, w) -> VoiceSettings.clear(host)).create();
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            try {
                VoiceSettings.save(host, endpoint.getText().toString(), transcription.getText().toString(),
                        chat.getText().toString(), key.getText().toString());
                Toast.makeText(host, "语音 API 已保存", Toast.LENGTH_SHORT).show();
                dialog.dismiss();
            } catch (IllegalArgumentException e) {
                Toast.makeText(host, e.getMessage(), Toast.LENGTH_LONG).show();
            } catch (Exception e) {
                Toast.makeText(host, "保存失败，请检查手机密钥存储后重试", Toast.LENGTH_LONG).show();
            }
        });
    }

    private EditText field(LinearLayout fields, String hint, String value, int inputType) {
        EditText edit = new EditText(host);
        edit.setSingleLine();
        edit.setInputType(inputType);
        edit.setHint(hint);
        edit.setText(value);
        fields.addView(edit);
        return edit;
    }

    private static ArrayList<Metric> byGroup() {
        ArrayList<Metric> list = new ArrayList<>(Metrics.optional());
        java.util.Collections.sort(list, (a, b) -> a.group != b.group ? a.group - b.group : a.index - b.index);
        return list;
    }

    private static int rateIndex(int ms) {
        for (int i = 0; i < Plan.INTERVALS.length; i++) if (Plan.INTERVALS[i] == ms) return i;
        return 2;
    }

    private void tint(Switch s) {
        int on = host.getColor(R.color.accent), off = host.getColor(R.color.text_dim);
        int[][] states = {{android.R.attr.state_checked}, {}};
        s.setThumbTintList(new ColorStateList(states, new int[]{0xffffffff, 0xff9aa0a6}));
        s.setTrackTintList(new ColorStateList(states, new int[]{on, off}));
    }

    private void buildMetricList() {
        metricList.removeAllViews();
        switches.clear();
        String[] groups = host.getResources().getStringArray(R.array.metric_groups);
        int lastGroup = -1;
        for (Metric m : optional) {
            if (m.group != lastGroup) {
                lastGroup = m.group;
                TextView header = (TextView) LayoutInflater.from(host).inflate(R.layout.item_group_header, metricList, false);
                header.setText(groups[m.group + 1]);
                metricList.addView(header);
            }
            View row = LayoutInflater.from(host).inflate(R.layout.item_switch, metricList, false);
            ((TextView) row.findViewById(R.id.sw_title)).setText(m.name);
            ((TextView) row.findViewById(R.id.sw_sub)).setText(m.code + " · " + m.unit + " · " + m.pidLabel());
            final Switch s = row.findViewById(R.id.sw);
            tint(s);
            s.setChecked((mask & (1 << m.index)) != 0);
            row.setOnClickListener(v -> {
                s.setChecked(!s.isChecked());
                mask = s.isChecked() ? mask | (1 << m.index) : mask & ~(1 << m.index);
                refreshSync();
            });
            switches.add(s);
            metricList.addView(row);
        }
    }

    private void setAll(boolean on) {
        mask = on ? Plan.ALL_MASK : Plan.CORE_MASK;
        for (int i = 0; i < optional.size(); i++) switches.get(i).setChecked(on);
        refreshSync();
    }

    private boolean dirty() { return mask != Plan.mask(host) || interval != Plan.interval(host); }

    private void save() {
        Plan.save(host, mask, interval);
        boolean sent = host.syncConfig();
        Toast.makeText(host, sent ? R.string.set_saved_sending : R.string.set_saved_later, Toast.LENGTH_LONG).show();
        refreshSync();
    }

    private int enabledCount() {
        int n = 0;
        for (Metric m : Metrics.ALL) if ((mask & (1 << m.index)) != 0) n++;
        return n;
    }

    @Override public int title() { return R.string.tab_settings; }

    @Override public void onShow() {
        if (!dirty()) { // pick up a plan adopted from the ESP32 while this screen was hidden
            mask = Plan.mask(host); interval = Plan.interval(host);
            Segmented.select(rate, rateIndex(interval));
            for (int i = 0; i < optional.size(); i++) switches.get(i).setChecked((mask & (1 << optional.get(i).index)) != 0);
        }
        demo.setChecked(Plan.demo(host));
        refreshSync();
    }

    private void refreshSync() { render(host.store(), android.os.SystemClock.elapsedRealtime()); }

    @Override public void render(TelemetryStore s, long now) {
        String voice = VoiceAssistant.status();
        if (!voice.contentEquals(voiceStatus.getText())) voiceStatus.setText(voice);
        boolean linked = VoiceAssistant.boardLinked();
        String link = linked ? "已连接" : "未连接";
        if (!link.contentEquals(voiceLink.getText())) {
            voiceLink.setText(link);
            voiceLink.setTextColor(host.getColor(linked ? R.color.ok : R.color.text_muted));
        }
        voiceTest.setEnabled(CaptureService.isRunning() && (!VoiceSettings.boardSpeaker(host) || linked));
        String answer = VoiceAssistant.lastAnswer();
        if (!answer.contentEquals(voiceAnswer.getText())) voiceAnswer.setText(answer);
        voiceHistory.setVisibility(answer.isEmpty() ? View.GONE : View.VISIBLE);
        voiceSource.setVisibility(VoiceAssistant.source().isEmpty() ? View.GONE : View.VISIBLE);
        boolean ready = s.link == TelemetryStore.LINK_READY;
        boolean pending = Plan.pending(host);
        int state, detail;
        int color = host.getColor(R.color.text);
        if (dirty()) { state = R.string.sync_dirty; detail = R.string.sync_dirty_d; color = host.getColor(R.color.warn); }
        else if (s.isDemo) { state = R.string.sync_demo; detail = R.string.sync_demo_d; }
        else if (s.config == TelemetryStore.CFG_WRITING) { state = R.string.sync_writing; detail = R.string.sync_writing_d; }
        else if (pending && s.config == TelemetryStore.CFG_REJECTED) { state = R.string.sync_rejected; detail = R.string.sync_rejected_d; color = host.getColor(R.color.alarm); }
        else if (pending) { state = R.string.sync_pending; detail = ready ? R.string.sync_pending_ready : R.string.sync_pending_later; color = host.getColor(R.color.warn); }
        else if (ready && (s.config == TelemetryStore.CFG_CONFIRMED || s.boardMask == Plan.mask(host) && s.boardInterval == Plan.interval(host))) {
            state = R.string.sync_ok; detail = R.string.sync_ok_d; color = host.getColor(R.color.ok);
        } else { state = R.string.sync_local; detail = R.string.sync_local_d; }
        syncState.setText(state);
        syncState.setTextColor(color);
        syncDetail.setText(host.getString(detail) + "\n" + host.getString(R.string.sync_summary, enabledCount(), Metrics.COUNT, 1000 / interval));
        sync.setEnabled(!s.isDemo && (dirty() || pending));
    }
}
