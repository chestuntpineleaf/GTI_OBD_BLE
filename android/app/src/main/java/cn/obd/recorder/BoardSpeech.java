package cn.obd.recorder;

import android.content.Context;
import android.os.Handler;
import android.speech.tts.TextToSpeech;
import android.speech.tts.UtteranceProgressListener;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;

/** Use Android's speech engine as a synthesizer without routing it to a phone speaker. */
final class BoardSpeech {
    private final Context context;
    private final Handler main;
    private final AtomicLong sequence = new AtomicLong();
    private Session current;
    private boolean closed;

    private static final class Session {
        final CountDownLatch initialized = new CountDownLatch(1);
        TextToSpeech engine;
        volatile boolean ready;
    }

    BoardSpeech(Context context, Handler main) { this.context = context; this.main = main; }

    synchronized Session prepare() {
        if (closed) return null;
        if (current != null && (current.initialized.getCount() > 0 || current.ready)) return current;
        Session previous = current;
        Session session = new Session();
        current = session;
        main.post(() -> {
            if (previous != null && previous.engine != null) previous.engine.shutdown();
            synchronized (this) {
                if (closed || current != session) { session.initialized.countDown(); return; }
            }
            try {
                session.engine = new TextToSpeech(context, result -> main.post(() -> {
                    session.ready = result == TextToSpeech.SUCCESS;
                    session.initialized.countDown();
                }));
            } catch (RuntimeException e) { session.initialized.countDown(); }
        });
        return session;
    }

    synchronized void close() {
        closed = true;
        Session old = current;
        current = null;
        if (old != null) main.post(() -> { if (old.engine != null) old.engine.shutdown(); });
    }

    byte[] render(String text) throws Exception {
        Session session = prepare();
        if (session == null || !session.initialized.await(5500, TimeUnit.MILLISECONDS) || !session.ready)
            throw new IOException("手机语音引擎未就绪");
        File wav = File.createTempFile("gti-voice-", ".wav", context.getCacheDir());
        CountDownLatch finished = new CountDownLatch(1);
        AtomicBoolean stopped = new AtomicBoolean(false);
        AtomicBoolean rendered = new AtomicBoolean(false);
        String utterance = "gti-board-" + sequence.incrementAndGet();
        main.post(() -> {
            if (stopped.get()) return;
            try {
                TextToSpeech tts = session.engine;
                if (tts == null || tts.setLanguage(locale(text)) < 0) { finished.countDown(); return; }
                tts.setOnUtteranceProgressListener(new UtteranceProgressListener() {
                    @Override public void onStart(String id) { }
                    @Override public void onDone(String id) {
                        if (utterance.equals(id)) { rendered.set(true); finished.countDown(); }
                    }
                    @Override public void onError(String id) { if (utterance.equals(id)) finished.countDown(); }
                    @Override public void onStop(String id, boolean interrupted) { if (utterance.equals(id)) finished.countDown(); }
                });
                if (tts.synthesizeToFile(text, null, wav, utterance) != TextToSpeech.SUCCESS) finished.countDown();
            } catch (RuntimeException e) { finished.countDown(); }
        });
        try {
            if (!finished.await(9000, TimeUnit.MILLISECONDS) || !rendered.get())
                throw new IOException("手机语音引擎未生成音频");
            try (FileInputStream in = new FileInputStream(wav); ByteArrayOutputStream bytes = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[8192];
                int n;
                while ((n = in.read(buffer)) != -1) {
                    if (n > 4 * 1024 * 1024 - bytes.size()) throw new IOException("播报音频过长");
                    bytes.write(buffer, 0, n);
                }
                return VoicePacket.wavToBoard(bytes.toByteArray());
            }
        } finally {
            stopped.set(true);
            main.post(() -> {
                if (!rendered.get() && session.engine != null) session.engine.stop();
                wav.delete();
            });
        }
    }

    static Locale locale(String text) {
        return text.codePoints().anyMatch(c -> Character.UnicodeScript.of(c) == Character.UnicodeScript.HAN)
                ? Locale.SIMPLIFIED_CHINESE : Locale.US;
    }
}
