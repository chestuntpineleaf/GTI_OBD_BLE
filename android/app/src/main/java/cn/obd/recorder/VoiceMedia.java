package cn.obd.recorder;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.net.Uri;
import android.os.SystemClock;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

public final class VoiceMedia {
    public static final int FACE_IDLE = 0, FACE_LISTEN = 1, FACE_THINK = 2, FACE_SPEAK = 3;
    public static final int WARM = 4, HIGH = 5, LIMITS = 6;
    private static final int SIDE = 200, AUDIO_SECONDS = 8;

    private VoiceMedia() { }

    public static byte[] read(Context context, Uri uri, int slot) throws IOException {
        return slot <= FACE_SPEAK ? image(context, uri) : audio(context, uri);
    }

    private static byte[] image(Context context, Uri uri) throws IOException {
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        try (InputStream in = context.getContentResolver().openInputStream(uri)) {
            if (in == null) throw new IOException("无法打开图片");
            BitmapFactory.decodeStream(in, null, options);
        }
        if (options.outWidth < 1 || options.outHeight < 1) throw new IOException("请选择一张有效图片");
        int sample = 1;
        while (Math.max(options.outWidth, options.outHeight) / sample > 850) sample *= 2;
        options.inSampleSize = sample;
        options.inJustDecodeBounds = false;
        Bitmap raw;
        try (InputStream in = context.getContentResolver().openInputStream(uri)) {
            raw = BitmapFactory.decodeStream(in, null, options);
        }
        if (raw == null) throw new IOException("无法读取图片");
        Bitmap tile = Bitmap.createBitmap(SIDE, SIDE, Bitmap.Config.ARGB_8888);
        try {
            Canvas canvas = new Canvas(tile);
            canvas.drawColor(Color.BLACK);
            float scale = Math.min((float) SIDE / raw.getWidth(), (float) SIDE / raw.getHeight());
            float width = raw.getWidth() * scale, height = raw.getHeight() * scale;
            float left = (SIDE - width) / 2, top = (SIDE - height) / 2;
            canvas.drawBitmap(raw, null, new RectF(left, top, left + width, top + height), new Paint(Paint.FILTER_BITMAP_FLAG));
            int[] pixels = new int[SIDE * SIDE];
            tile.getPixels(pixels, 0, SIDE, 0, 0, SIDE, SIDE);
            ByteBuffer out = ByteBuffer.allocate(AssetTransfer.FACE_BYTES).order(ByteOrder.LITTLE_ENDIAN);
            for (int c : pixels) out.putShort((short) (((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)));
            return out.array();
        } finally { raw.recycle(); tile.recycle(); }
    }

    private static byte[] audio(Context context, Uri uri) throws IOException {
        MediaExtractor source = new MediaExtractor();
        MediaCodec decoder = null;
        try {
            source.setDataSource(context, uri, null);
            for (int i = 0; i < source.getTrackCount(); ++i) {
                MediaFormat format = source.getTrackFormat(i);
                String mime = format.getString(MediaFormat.KEY_MIME);
                if (mime == null || !mime.startsWith("audio/")) continue;
                source.selectTrack(i);
                decoder = MediaCodec.createDecoderByType(mime);
                decoder.configure(format, null, null, 0);
                decoder.start();
                return decode(source, decoder, format);
            }
            throw new IOException("文件没有可读取的音轨");
        } finally {
            if (decoder != null) decoder.release();
            source.release();
        }
    }

    private static byte[] decode(MediaExtractor source, MediaCodec decoder, MediaFormat input) throws IOException {
        MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
        boolean inputEnded = false, outputEnded = false;
        int rate = input.getInteger(MediaFormat.KEY_SAMPLE_RATE);
        int channels = input.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
        int encoding = AudioFormat.ENCODING_PCM_16BIT;
        validatePcm(rate, channels, encoding);
        short[] pcm = new short[96000 * AUDIO_SECONDS];
        int used = 0;
        long deadline = SystemClock.elapsedRealtime() + 10000;
        while (!outputEnded && used < rate * AUDIO_SECONDS && SystemClock.elapsedRealtime() < deadline) {
            if (!inputEnded) {
                int in = decoder.dequeueInputBuffer(1500);
                if (in >= 0) {
                    ByteBuffer payload = decoder.getInputBuffer(in);
                    if (payload == null) throw new IOException("音频输入缓冲不可用");
                    payload.clear();
                    int size = source.readSampleData(payload, 0);
                    if (size < 0) {
                        decoder.queueInputBuffer(in, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                        inputEnded = true;
                    } else {
                        decoder.queueInputBuffer(in, 0, size, source.getSampleTime(), 0);
                        source.advance();
                    }
                }
            }
            int idx = decoder.dequeueOutputBuffer(info, 5000);
            if (idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat format = decoder.getOutputFormat();
                rate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                channels = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                if (format.containsKey(MediaFormat.KEY_PCM_ENCODING)) encoding = format.getInteger(MediaFormat.KEY_PCM_ENCODING);
                validatePcm(rate, channels, encoding);
            } else if (idx >= 0) {
                try {
                    ByteBuffer data = decoder.getOutputBuffer(idx);
                    if (data == null) throw new IOException("音频解码没有输出");
                    data.order(ByteOrder.LITTLE_ENDIAN);
                    data.position(info.offset);
                    data.limit(info.offset + info.size);
                    boolean floats = encoding == AudioFormat.ENCODING_PCM_FLOAT;
                    int frame = channels * (floats ? 4 : 2);
                    while (data.remaining() >= frame && used < rate * AUDIO_SECONDS && used < pcm.length) {
                        int mix = 0;
                        for (int channel = 0; channel < channels; ++channel)
                            mix += floats ? (int) (32767 * Math.max(-1, Math.min(1, data.getFloat()))) : data.getShort();
                        pcm[used++] = (short) (mix / channels);
                    }
                } finally { decoder.releaseOutputBuffer(idx, false); }
                outputEnded = (info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
            }
        }
        if (used < rate / 100) throw new IOException("没有解码出可用的声音");
        return VoicePacket.recordedAsset(pcm, used, rate);
    }

    private static void validatePcm(int rate, int channels, int encoding) throws IOException {
        if (rate < 8000 || rate > 96000 || (channels != 1 && channels != 2) ||
                (encoding != AudioFormat.ENCODING_PCM_16BIT && encoding != AudioFormat.ENCODING_PCM_FLOAT))
            throw new IOException("请选择常见的单声道或立体声音频");
    }

    public static boolean custom(Context c, int slot) {
        return c.getSharedPreferences("voice-assets", Context.MODE_PRIVATE).getBoolean("asset_" + slot, false);
    }

    public static int getLimit(Context c, boolean high) {
        return c.getSharedPreferences("voice-assets", Context.MODE_PRIVATE).getInt(high ? "high" : "warm", high ? 110 : 85);
    }

    public static boolean limitsValid(int warm, int high) {
        return warm >= 75 && warm <= 95 && high >= 100 && high <= 115 && high >= warm + 8;
    }

    static void recordSaved(Context c, int slot, byte[] bytes) {
        android.content.SharedPreferences.Editor editor = c.getSharedPreferences("voice-assets", Context.MODE_PRIVATE).edit();
        if (slot == LIMITS) {
            if (bytes != null && bytes.length == 2) editor.putInt("warm", bytes[0] & 255).putInt("high", bytes[1] & 255);
            else editor.remove("warm").remove("high");
        } else editor.putBoolean("asset_" + slot, bytes != null && bytes.length > 0);
        editor.apply();
    }
}
