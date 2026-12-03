package cn.obd.recorder;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/** One bounded, ordered μ-law clip from a physical microphone session on the board. */
final class VoicePacket {
    static final int MAX_SAMPLES = 40000;
    static final int MAX_REPLY = 8000 * 18;
    byte[] samples;
    int id, received;

    void reset() { samples = null; id = 0; received = 0; }

    boolean begin(byte[] packet) {
        if (packet.length != 4 || (packet[1] & 255) == 0) return false;
        int length = u16(packet, 2);
        if (length < 160 || length > MAX_SAMPLES) return false;
        id = packet[1] & 255;
        samples = new byte[length];
        received = 0;
        return true;
    }

    boolean append(byte[] packet) {
        if (samples == null || packet.length < 5 || (packet[1] & 255) != id) return false;
        int n = packet.length - 4;
        if (u16(packet, 2) != received || n > samples.length - received) return false;
        System.arraycopy(packet, 4, samples, received, n);
        received += n;
        return true;
    }

    boolean complete(byte[] packet) {
        return samples != null && packet.length == 2 && (packet[1] & 255) == id && received == samples.length;
    }

    private static int u16(byte[] b, int at) { return (b[at] & 255) | ((b[at + 1] & 255) << 8); }

    static short decode(byte code) {
        int b = ~code & 255;
        int value = (((b & 15) << 3) + 132) << ((b >> 4) & 7);
        return (short) ((b & 128) == 0 ? value - 132 : 132 - value);
    }

    static byte[] wav(byte[] mulaw) {
        // Use 16 kHz signed PCM for the transcriber. Interpolate from the 8 kHz link samples.
        int length = mulaw.length * 4;
        ByteBuffer out = ByteBuffer.allocate(44 + length).order(ByteOrder.LITTLE_ENDIAN);
        out.putInt(0x46464952).putInt(36 + length).putInt(0x45564157);
        out.putInt(0x20746d66).putInt(16).putShort((short) 1).putShort((short) 1);
        out.putInt(16000).putInt(32000).putShort((short) 2).putShort((short) 16);
        out.putInt(0x61746164).putInt(length);
        for (int i = 0; i < mulaw.length; ++i) {
            short current = decode(mulaw[i]);
            short next = i + 1 < mulaw.length ? decode(mulaw[i + 1]) : current;
            out.putShort(current).putShort((short) ((current + next) / 2));
        }
        return out.array();
    }

    private static byte encode(int value) {
        int biased = Math.min(Math.abs(value), 32635) + 132;
        int exponent = 7;
        while (exponent > 0 && (biased & (0x80 << exponent)) == 0) --exponent;
        return (byte) ~((value < 0 ? 128 : 0) | (exponent << 4) | ((biased >> (exponent + 3)) & 15));
    }

    static byte[] boardAudio(byte[] pcm) {
        // DeepSeek returns signed little-endian PCM at 24 kHz. Average three frames for the 8 kHz link.
        if ((pcm.length & 1) != 0 || pcm.length < 6 || pcm.length / 6 > MAX_REPLY)
            throw new IllegalArgumentException("播报音频的长度异常");
        ByteBuffer in = ByteBuffer.wrap(pcm).order(ByteOrder.LITTLE_ENDIAN);
        byte[] result = new byte[pcm.length / 6];
        for (int i = 0; i < result.length; ++i)
            result[i] = encode((in.getShort() + in.getShort() + in.getShort()) / 3);
        return result;
    }

    static byte[] wavToBoard(byte[] wav) {
        ByteBuffer frame = ByteBuffer.wrap(wav).order(ByteOrder.LITTLE_ENDIAN);
        if (wav.length < 44 || frame.getInt(0) != 0x46464952 || frame.getInt(8) != 0x45564157)
            throw new IllegalArgumentException("无法读取合成音频");
        int format = 0, channels = 0, rate = 0, bits = 0, start = 0, bytes = 0;
        for (int i = 12; i <= wav.length - 8;) {
            int type = frame.getInt(i), size = frame.getInt(i + 4), body = i + 8;
            if (size < 0 || size > wav.length - body) throw new IllegalArgumentException("合成音频不完整");
            if (type == 0x20746d66 && size >= 16) {
                format = frame.getShort(body) & 65535;
                channels = frame.getShort(body + 2) & 65535;
                rate = frame.getInt(body + 4);
                bits = frame.getShort(body + 14) & 65535;
            }
            if (type == 0x61746164) { start = body; bytes = size; }
            i = body + size + (size & 1);
        }
        if ((channels != 1 && channels != 2) || rate < 8000 || rate > 48000
                || !(format == 1 && (bits == 8 || bits == 16) || format == 3 && bits == 32))
            throw new IllegalArgumentException("合成音频格式不支持");
        int sampleBytes = bits / 8;
        int stride = sampleBytes * channels, count = bytes / stride;
        int resultLength = (int) ((long) count * 8000 / rate);
        if (resultLength < 1 || resultLength > MAX_REPLY) throw new IllegalArgumentException("播报音频长度不支持");
        byte[] result = new byte[resultLength];
        for (int i = 0; i < resultLength; i++) {
            int from = i * rate / 8000, to = (i + 1) * rate / 8000, total = 0;
            for (int j = from; j < to; j++) {
                for (int channel = 0; channel < channels; channel++) {
                    int at = start + j * stride + channel * sampleBytes;
                    if (bits == 16) total += frame.getShort(at);
                    else if (bits == 8) total += ((wav[at] & 255) - 128) << 8;
                    else total += (int) (32767 * Math.max(-1, Math.min(1, frame.getFloat(at))));
                }
            }
            result[i] = encode(total / ((to - from) * channels));
        }
        return result;
    }

    static byte[] recordedAsset(short[] pcm, int count, int rate) {
        int n = (int) Math.min(64000, (long) count * 8000 / rate);
        byte[] output = new byte[n];
        for (int i = 0; i < n; ++i) {
            int start = i * rate / 8000, end = (i + 1) * rate / 8000, sum = 0;
            for (int j = start; j < end; ++j) sum += pcm[j];
            output[i] = encode(sum / (end - start));
        }
        return output;
    }

    static String shortBoardText(String text) {
        final int max = 72;
        if (text.codePointCount(0, text.length()) <= max) return text;
        String prefix = text.substring(0, text.offsetByCodePoints(0, max));
        for (int i = prefix.length() - 1; i >= 24; --i)
            if ("。！？；，!?;\n".indexOf(prefix.charAt(i)) >= 0) return prefix.substring(0, i + 1);
        return prefix + "…";
    }
}
