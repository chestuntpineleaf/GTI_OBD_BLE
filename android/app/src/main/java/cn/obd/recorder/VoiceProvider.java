package cn.obd.recorder;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.net.URI;
import java.nio.charset.StandardCharsets;

enum VoiceProvider {
    COMPATIBLE("/audio/transcriptions"), DEEPSEEK("/v1/tools/asr");

    static final String DEEPSEEK_BASE = "https://api.deepseek.com";
    static final String DEEPSEEK_MODEL = "deepseek-flash";
    final String asrPath;

    VoiceProvider(String asrPath) { this.asrPath = asrPath; }

    static String normalizeBase(String entered) throws IllegalArgumentException {
        String base = entered.trim().replaceAll("/+$", "");
        URI uri = URI.create(base);
        if (!"https".equalsIgnoreCase(uri.getScheme()) || uri.getHost() == null || uri.getUserInfo() != null
                || uri.getQuery() != null || uri.getFragment() != null)
            throw new IllegalArgumentException("请填写 HTTPS API 基础地址");
        if (!"api.deepseek.com".equalsIgnoreCase(uri.getHost())) return base;
        if ((uri.getPort() != -1 && uri.getPort() != 443)
                || (!uri.getRawPath().isEmpty() && !"/v1".equals(uri.getRawPath())))
            throw new IllegalArgumentException("DeepSeek 地址填 https://api.deepseek.com");
        return DEEPSEEK_BASE;
    }

    static VoiceProvider fromBase(String entered) {
        try {
            return DEEPSEEK_BASE.equals(normalizeBase(entered)) ? DEEPSEEK : COMPATIBLE;
        } catch (IllegalArgumentException e) {
            return COMPATIBLE;
        }
    }

    byte[] speechBody(String boundary, String model, byte[] wav) throws IOException {
        ByteArrayOutputStream audio = new ByteArrayOutputStream(wav.length + 256);
        if (this == COMPATIBLE) {
            audio.write(("--" + boundary + "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n"
                    + model + "\r\n").getBytes(StandardCharsets.UTF_8));
        }
        audio.write(("--" + boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"question.wav\"\r\n"
                + "Content-Type: audio/wav\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        audio.write(wav);
        audio.write(("\r\n--" + boundary + "--\r\n").getBytes(StandardCharsets.US_ASCII));
        return audio.toByteArray();
    }
}
