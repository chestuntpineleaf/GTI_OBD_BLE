package cn.obd.recorder;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

public final class VoicePacketTest {
    private static void check(boolean result) {
        if (!result) throw new AssertionError("voice packet check failed");
    }

    public static void main(String[] args) throws Exception {
        VoicePacket clip = new VoicePacket();
        check(!clip.begin(new byte[]{1, 0, (byte) 160, 0}));
        check(!clip.begin(new byte[]{1, 7, (byte) 0xff, (byte) 0xff}));
        check(clip.begin(new byte[]{1, 7, (byte) 160, 0}));
        check(!clip.append(new byte[]{2, 7, 1, 0, 0}));
        check(!clip.append(new byte[]{2, 8, 0, 0, 0}));
        check(!clip.complete(new byte[]{3, 7}));
        byte[] frame = new byte[164];
        frame[0] = 2;
        frame[1] = 7;
        frame[4] = (byte) 0xff; // zero in μ-law
        check(clip.append(frame));
        check(!clip.append(frame));
        check(clip.complete(new byte[]{3, 7}));
        byte[] wave = VoicePacket.wav(clip.samples);
        ByteBuffer b = ByteBuffer.wrap(wave).order(ByteOrder.LITTLE_ENDIAN);
        check(wave.length == 684 && b.getInt(0) == 0x46464952 && b.getInt(24) == 16000);
        check(b.getInt(40) == 640 && b.getShort(44) == 0 && b.getShort(46) < 0);
        check(VoicePacket.decode((byte) 0x80) == 32124 && VoicePacket.decode((byte) 0) == -32124);
        clip.reset();
        check(!clip.complete(new byte[]{3, 7}));
        check(VoiceProvider.normalizeBase("https://api.deepseek.com/v1/").equals("https://api.deepseek.com"));
        check(VoiceProvider.fromBase("https://api.deepseek.com/v1") == VoiceProvider.DEEPSEEK);
        check(VoiceProvider.fromBase("https://api.deepseek.com.example.test/v1") == VoiceProvider.COMPATIBLE);
        try {
            VoiceProvider.normalizeBase("https://api.deepseek.com/v1/tools/asr");
            throw new AssertionError("accepted an API method instead of a base");
        } catch (IllegalArgumentException expected) { }
        check(VoiceProvider.DEEPSEEK.asrPath.equals("/v1/tools/asr"));
        check(VoiceProvider.COMPATIBLE.asrPath.equals("/audio/transcriptions"));
        String deepseek = new String(VoiceProvider.DEEPSEEK.speechBody("test", "unused", wave), StandardCharsets.ISO_8859_1);
        String generic = new String(VoiceProvider.COMPATIBLE.speechBody("test", "voice-model", wave), StandardCharsets.ISO_8859_1);
        check(deepseek.startsWith("--test\r\nContent-Disposition: form-data; name=\"file\""));
        check(!deepseek.contains("name=\"model\"") && deepseek.contains("RIFF") && deepseek.endsWith("\r\n--test--\r\n"));
        check(generic.contains("name=\"model\"\r\n\r\nvoice-model\r\n--test\r\n") && generic.contains("RIFF"));
        byte[] tone = VoicePacket.boardAudio(new byte[6 * 970]);
        check(tone.length == 970 && VoicePacket.decode(tone[0]) == 0);
        byte[] waveSilence = VoicePacket.wav(new byte[]{(byte) 255, (byte) 255, (byte) 255, (byte) 255});
        byte[] nativeTtsAudio = VoicePacket.wavToBoard(waveSilence);
        check(nativeTtsAudio.length == 4 && VoicePacket.decode(nativeTtsAudio[0]) == 0);
        byte[] paddedWave = new byte[waveSilence.length + 10];
        System.arraycopy(waveSilence, 0, paddedWave, 0, 36);
        ByteBuffer padded = ByteBuffer.wrap(paddedWave).order(ByteOrder.LITTLE_ENDIAN);
        padded.putInt(4, paddedWave.length - 8).putInt(36, 0x4b4e554a).putInt(40, 1);
        System.arraycopy(waveSilence, 36, paddedWave, 46, waveSilence.length - 36);
        check(java.util.Arrays.equals(nativeTtsAudio, VoicePacket.wavToBoard(paddedWave)));
        VoicePlayback smoke = new VoicePlayback(0, nativeTtsAudio, 247);
        check(smoke.next()[1] == 0 && smoke.next()[0] == 5 && smoke.next()[0] == 6);
        check(VoicePacket.shortBoardText("圆屏").equals("圆屏"));
        byte[] longTone = new byte[70000];
        VoicePlayback playback = new VoicePlayback(9, longTone, 247);
        byte[] start = playback.next();
        check(start[0] == 4 && (start[4] & 255) == 1);
        int n = 0;
        byte[] data;
        while ((data = playback.next())[0] == 5) {
            check(data.length <= 244 && (data[1] & 255) == 9);
            check(((data[2] & 255) | ((data[3] & 255) << 8) | ((data[4] & 255) << 16)) == n);
            n += data.length - 5;
        }
        check(n == 70000 && data[0] == 6 && playback.next() == null);
        VoicePlayback streamed = new VoicePlayback(9, nativeTtsAudio, 247, true);
        check(streamed.next()[0] == 8 && streamed.next()[0] == 5 && streamed.next()[0] == 6);
        check(streamed.next() == null);
        byte[] thresholds = {85, 110};
        AssetTransfer asset = new AssetTransfer(17, 6, thresholds, 67);
        byte[] assetHeader = asset.next();
        java.util.zip.CRC32 crc = new java.util.zip.CRC32();
        crc.update(thresholds);
        check(assetHeader[0] == 9 && assetHeader[1] == 17 && assetHeader[2] == 6 && assetHeader[3] == 2);
        check(ByteBuffer.wrap(assetHeader).order(ByteOrder.LITTLE_ENDIAN).getInt(6) == (int) crc.getValue());
        check(java.util.Arrays.equals(asset.next(), new byte[]{10, 17, 0, 0, 0, 85, 110}));
        check(java.util.Arrays.equals(asset.next(), new byte[]{11, 17}) && asset.next() == null);
        check(java.util.Arrays.equals(new AssetTransfer(19, 5, new byte[0], 67, true).next(),
                new byte[]{12, 19, 5}));
        check(VoiceContext.sideOf(0, 90) == 1 && VoiceContext.sideOf(0, 270) == -1);
        check(VoiceContext.sideOf(350, 10) == 0 && VoiceContext.sideOf(90, 270) == 0);
        check(VoiceContext.asksMarket("现在比亚迪股价多少") && !VoiceContext.asksMarket("什么是股价"));
        check(VoiceContext.asksLocation("右边是什么建筑") && !VoiceContext.asksLocation("解释发动机"));
        System.out.println("Voice BLE framing and WAV conversion passed");
        System.out.println("DeepSeek and compatible transcription requests passed");
    }
}
