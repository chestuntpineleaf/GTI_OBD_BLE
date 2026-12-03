package cn.obd.recorder;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.speech.tts.TextToSpeech;
import android.speech.tts.UtteranceProgressListener;
import android.util.Log;
import java.io.IOException;
import java.io.InputStream;
import java.io.ByteArrayOutputStream;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.IntConsumer;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

public final class VoiceAssistant {
    private static final int SPEAKING = 1, DONE = 2, NO_API = 3, API_ERROR = 4, LINK_ERROR = 5;
    private static volatile String status = "长按圆屏 BOOT 说话";
    private static volatile String source = "";
    private static volatile String lastAnswer = "";
    private static volatile boolean boardLinked;
    private static volatile byte[] lastClip;

    private final Context context;
    private final Handler worker;
    private final VoiceLocation location;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final BoardSpeech boardSpeech;
    private final ExecutorService network = Executors.newSingleThreadExecutor();
    private final VoicePacket clip = new VoicePacket();
    private volatile VoiceApi api;
    private volatile int generation;
    private TextToSpeech speech;
    private boolean ttsReady;
    private boolean closed;
    private Runnable pendingSpeech;

    VoiceAssistant(Context context, Handler worker, VoiceLocation location) {
        this.context = context.getApplicationContext();
        this.worker = worker;
        this.location = location;
        boardSpeech = new BoardSpeech(this.context, main);
    }

    public static String status() { return status; }
    public static String source() { return source; }
    public static String lastAnswer() { return lastAnswer; }
    public static boolean boardLinked() { return boardLinked; }
    public static boolean hasClip() { return lastClip != null; }
    void boardSpeaking() { status = "圆屏正在播报"; }

    void linked(boolean ready) {
        boardLinked = ready;
        status = ready ? "语音已连接，可以长按圆屏 BOOT" : "等待圆屏语音连接";
        if (ready && VoiceSettings.boardSpeaker(context) && "system".equals(VoiceSettings.assistantVoice(context))) boardSpeech.prepare();
        Log.i("GTI_VOICE", "link=" + ready);
    }

    void pairingNeeded() { status = "请点「连接语音」，并在系统弹窗中确认配对"; }

    void packet(byte[] packet, IntConsumer reply, BiConsumer<byte[], Consumer<Boolean>> playBoard) {
        if (packet.length < 2) return;
        int id = packet[1] & 255;
        if (packet[0] == 1 && clip.begin(packet)) {
            cancelRequest();
            source = "";
            lastAnswer = "";
            status = "正在接收语音";
        } else if (packet[0] == 2 && clip.append(packet)) {
            return;
        } else if (packet[0] == 3 && clip.complete(packet)) {
            byte[] samples = clip.samples;
            clip.reset();
            lastClip = samples;
            int request = generation;
            Log.i("GTI_VOICE", "clip received id=" + id + " samples=" + samples.length);
            try {
                if (!VoiceSettings.read(context).configured()) {
                    status = "已收到语音，可试听。联网问答需要配置 API。";
                    reply.accept(NO_API);
                    return;
                }
                status = "AI 正在回答";
                network.execute(() -> query(request, samples, reply, playBoard));
            } catch (RuntimeException e) { fail(request, "无法开始语音请求", reply); }
        } else if (clip.id != 0 || packet[0] == 3) {
            clip.reset();
            status = "语音传输中断，请再试一次";
            reply.accept(LINK_ERROR);
        }
    }

    private void query(int request, byte[] samples, IntConsumer reply, BiConsumer<byte[], Consumer<Boolean>> playBoard) {
        if (request != generation) return;
        try {
            VoiceSettings settings = VoiceSettings.readForRequest(context);
            VoiceApi client = new VoiceApi(settings, systemPrompt());
            api = client;
            if (request != generation) { client.cancel(); return; }
            VoiceApi.Answer answer = client.answer(samples, location::answer);
            if (request != generation) return;
            source = answer.source;
            lastAnswer = answer.text;
            if (VoiceSettings.boardSpeaker(context)) {
                sendBoard(request, answer.text, reply, playBoard, client);
            } else {
                phoneReply(request, answer.text, reply);
            }
        } catch (Exception e) {
            String detail = e instanceof IOException && e.getMessage() != null && e.getMessage().startsWith("API HTTP ")
                    ? e.getMessage() : "API 请求失败，请检查手机网络、模型和密钥";
            worker.post(() -> fail(request, detail, reply));
        } finally { api = null; }
    }

    private void sendBoard(int request, String text, IntConsumer reply,
                           BiConsumer<byte[], Consumer<Boolean>> playBoard, VoiceApi provider) {
        status = "正在生成圆屏语音";
        long start = SystemClock.elapsedRealtime();
        String spoken = VoicePacket.shortBoardText(text);
        final byte[] audio;
        try {
            audio = renderBoard(spoken, provider, provider != null ? VoiceSettings.assistantVoice(context) : "system");
            Log.i("GTI_VOICE", "board synthesis_ms=" + (SystemClock.elapsedRealtime() - start)
                    + " audio_ms=" + audio.length / 8);
        } catch (Exception e) {
            if (request == generation) {
                Log.w("GTI_VOICE", "board synthesis failed " + e.getClass().getSimpleName());
                worker.post(() -> fail(request, "圆屏音频合成失败，回答可在下方查看", reply));
            }
            return;
        }
        worker.post(() -> {
            if (request != generation) return;
            status = "正在发送至圆屏";
            playBoard.accept(audio, ok -> {
                if (request != generation) return;
                status = ok ? "已从圆屏播报" : "圆屏未完成播报，请检查连接和圆屏音量";
                Log.i("GTI_VOICE", "board output finished=" + ok);
                if (!ok) reply.accept(API_ERROR);
            });
        });
    }

    private byte[] renderBoard(String text, VoiceApi provider, String selected) throws Exception {
        if (provider != null && !"system".equals(selected)) {
            try { return provider.boardAudio(text, selected); }
            catch (Exception e) {
                if (e instanceof InterruptedException) throw e;
                Log.i("GTI_VOICE", "Selected provider voice unavailable; synthesizing locally");
            }
            return boardSpeech.render(text);
        }
        try {
            return boardSpeech.render(text);
        } catch (Exception e) {
            if (provider == null || e instanceof InterruptedException) throw e;
            Log.i("GTI_VOICE", "Android synthesis unavailable; trying provider for board audio");
            return provider.boardAudio(text, "stella");
        }
    }

    void testOutput(BiConsumer<byte[], Consumer<Boolean>> playBoard) {
        final int request = generation;
        if (!VoiceSettings.boardSpeaker(context)) {
            phoneReply(request, "这是手机播报测试。", ignored -> {});
            return;
        }
        if (!boardLinked) { status = "请先连接圆屏语音"; return; }
        network.execute(() -> sendBoard(request, "这是圆屏播报测试。", ignored -> {}, playBoard, null));
    }

    private String systemPrompt() throws IOException {
        try (InputStream in = context.getAssets().open("voice_system_prompt.txt")) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buffer = new byte[1024];
            int n;
            while ((n = in.read(buffer)) != -1) bytes.write(buffer, 0, n);
            return bytes.toString("UTF-8");
        }
    }

    private void phoneReply(int request, String answer, IntConsumer reply) {
        main.post(() -> { if (request == generation && !closed) speak(request, answer, reply); });
    }

    private void speak(int request, String answer, IntConsumer reply) {
        status = "正在用手机播报";
        Runnable play = () -> {
            if (request != generation || closed) return;
            if (!ttsReady) {
                worker.post(() -> fail(request, "手机语音引擎不可用。回答：" + answer, reply));
                return;
            }
            int language = speech.setLanguage(BoardSpeech.locale(answer));
            if (language < 0) {
                worker.post(() -> fail(request, "手机缺少对应的语音包。回答：" + answer, reply));
                return;
            }
            String utterance = "gti-" + request;
            speech.setOnUtteranceProgressListener(new UtteranceProgressListener() {
                @Override public void onStart(String id) {
                    worker.post(() -> { if (request == generation) reply.accept(SPEAKING); });
                }
                @Override public void onDone(String id) {
                    worker.post(() -> {
                        if (request != generation) return;
                        status = "已从手机播报";
                        reply.accept(DONE);
                    });
                }
                @Override public void onError(String id) {
                    worker.post(() -> fail(request, "手机播报失败。回答：" + answer, reply));
                }
            });
            if (speech.speak(answer, TextToSpeech.QUEUE_FLUSH, null, utterance) != TextToSpeech.SUCCESS)
                worker.post(() -> fail(request, "手机播报失败。回答：" + answer, reply));
        };
        if (speech != null && ttsReady) { play.run(); return; }
        if (speech != null) { speech.shutdown(); speech = null; }
        pendingSpeech = play;
        speech = new TextToSpeech(context, result -> main.post(() -> {
            if (closed) return;
            ttsReady = result == TextToSpeech.SUCCESS;
            Runnable pending = pendingSpeech;
            pendingSpeech = null;
            if (pending != null) pending.run();
        }));
    }

    private void fail(int request, String message, IntConsumer reply) {
        if (request != generation) return;
        status = message;
        reply.accept(API_ERROR);
    }

    private void cancelRequest() {
        generation++;
        VoiceApi active = api;
        if (active != null) active.cancel();
        main.post(() -> { pendingSpeech = null; if (speech != null) speech.stop(); });
    }

    void reset() { clip.reset(); cancelRequest(); }

    void close() {
        reset();
        network.shutdownNow();
        boardSpeech.close();
        main.post(() -> { closed = true; if (speech != null) { speech.shutdown(); speech = null; } });
    }

    /** Play the recent board microphone sample locally for setup, without a cloud request. */
    public static void playLastClip() {
        byte[] bytes = lastClip;
        if (bytes == null) return;
        new Thread(() -> {
            short[] pcm = new short[bytes.length];
            for (int i = 0; i < pcm.length; ++i) pcm[i] = VoicePacket.decode(bytes[i]);
            AudioTrack track = null;
            try {
                track = new AudioTrack.Builder()
                        .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build())
                        .setAudioFormat(new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                                .setChannelMask(AudioFormat.CHANNEL_OUT_MONO).setSampleRate(8000).build())
                        .setTransferMode(AudioTrack.MODE_STATIC).setBufferSizeInBytes(pcm.length * 2).build();
                if (track.write(pcm, 0, pcm.length) > 0) {
                    track.play();
                    Thread.sleep(pcm.length / 8 + 200);
                }
            } catch (RuntimeException | InterruptedException e) {
                status = "手机试听失败";
            } finally { if (track != null) track.release(); }
        }, "gti-voice-preview").start();
    }
}
