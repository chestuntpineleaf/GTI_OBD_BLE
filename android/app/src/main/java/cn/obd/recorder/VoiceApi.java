package cn.obd.recorder;

import org.json.JSONArray;
import org.json.JSONObject;
import javax.net.ssl.HttpsURLConnection;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.time.ZonedDateTime;
import java.time.format.DateTimeFormatter;
import java.util.Locale;
import java.util.UUID;
import java.util.function.Function;

final class VoiceApi {
    private final VoiceSettings config;
    private final String systemPrompt;
    private volatile HttpsURLConnection current;
    private volatile boolean cancelled;

    VoiceApi(VoiceSettings config, String systemPrompt) { this.config = config; this.systemPrompt = systemPrompt; }

    static final class Answer {
        final String text, source;
        Answer(String text, String source) { this.text = text; this.source = source; }
    }

    Answer answer(byte[] samples, Function<String, Answer> localAnswer) throws Exception {
        VoiceProvider provider = VoiceProvider.fromBase(config.endpoint);
        String boundary = "GTI-" + UUID.randomUUID();
        byte[] audio = provider.speechBody(boundary, config.transcription, VoicePacket.wav(samples));
        String question = post(provider.asrPath, "multipart/form-data; boundary=" + boundary, audio)
                .optString("text").trim();
        if (question.isEmpty()) throw new IOException("没有识别到问题");
        if (cancelled) throw new IOException("请求已取消");
        Answer local = localAnswer.apply(question);
        if (local != null) return local;
        VoiceVehicle vehicle = VoiceVehicle.read(question);
        if (!vehicle.local.isEmpty()) return new Answer(vehicle.local, "");
        String localTime = ZonedDateTime.now().format(DateTimeFormatter.ofPattern("uuuu-MM-dd HH:mm VV", Locale.ROOT));
        JSONArray messages = new JSONArray()
                .put(new JSONObject().put("role", "system").put("content",
                        systemPrompt + "\n手机时间 " + localTime + "\n" + vehicle.context))
                .put(new JSONObject().put("role", "user").put("content", question));
        JSONObject chat = new JSONObject().put("model", config.chat).put("messages", messages);
        if (provider == VoiceProvider.DEEPSEEK) {
            chat.put("thinking", new JSONObject().put("type", "disabled"));
            if ("deepseek-flash".equals(config.chat)) chat.put("tools",
                    new JSONArray().put(new JSONObject().put("type", "deepseek_web_search")));
        }
        JSONObject message = post("/chat/completions", "application/json; charset=utf-8", chat.toString().getBytes(StandardCharsets.UTF_8))
                .getJSONArray("choices").getJSONObject(0).getJSONObject("message");
        String result = message.optString("content").trim();
        String source = sourceUrl(message);
        if (provider == VoiceProvider.DEEPSEEK && VoiceContext.asksMarket(question) && source.isEmpty())
            return new Answer("我这次没有找到可核实、带时间的股价。你可以再说一下股票代码和交易所。", "");
        if (result.isEmpty()) throw new IOException("API 返回了空回答");
        return new Answer(result.length() <= 800 ? result : result.substring(0, 800), source);
    }

    byte[] boardAudio(String text, String voice) throws Exception {
        if (VoiceProvider.fromBase(config.endpoint) != VoiceProvider.DEEPSEEK) throw new IOException("需要 DeepSeek 播报接口");
        byte[] request = new JSONObject().put("text", text).put("format", "pcm")
                .put("voice_id", "tide".equals(voice) ? "tide" : "stella")
                .toString().getBytes(StandardCharsets.UTF_8);
        return VoicePacket.boardAudio(postBytes("/v1/tools/tts", "application/json; charset=utf-8", request,
                VoicePacket.MAX_REPLY * 6, 12000));
    }

    private static String sourceUrl(JSONObject message) {
        JSONArray annotations = message.optJSONArray("annotations");
        if (annotations == null) return "";
        for (int i = 0; i < annotations.length(); i++) {
            JSONObject annotation = annotations.optJSONObject(i);
            JSONObject cite = annotation == null ? null : annotation.optJSONObject("url_citation");
            String uri = cite == null ? "" : cite.optString("url");
            if (uri.startsWith("https://") || uri.startsWith("http://")) return uri;
        }
        return "";
    }

    void cancel() {
        cancelled = true;
        HttpsURLConnection connection = current;
        if (connection != null) connection.disconnect();
    }

    private JSONObject post(String path, String contentType, byte[] body) throws Exception {
        return new JSONObject(new String(postBytes(path, contentType, body, 262144, 18000), StandardCharsets.UTF_8));
    }

    private byte[] postBytes(String path, String contentType, byte[] body, int limit, int readTimeout) throws Exception {
        HttpsURLConnection connection = (HttpsURLConnection) new URL(config.endpoint + path).openConnection();
        current = connection;
        try {
            if (cancelled) throw new IOException("请求已取消");
            connection.setConnectTimeout(6000);
            connection.setReadTimeout(readTimeout);
            connection.setInstanceFollowRedirects(false);
            connection.setRequestMethod("POST");
            connection.setDoOutput(true);
            connection.setRequestProperty("Content-Type", contentType);
            if (!config.token.isEmpty()) connection.setRequestProperty("Authorization", "Bearer " + config.token);
            connection.setFixedLengthStreamingMode(body.length);
            try (OutputStream out = connection.getOutputStream()) { out.write(body); }
            int status = connection.getResponseCode();
            if (status < 200 || status >= 300) throw new IOException("API HTTP " + status + " " + path);
            try (InputStream in = connection.getInputStream()) {
                byte[] buffer = new byte[4096];
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                int n;
                while ((n = in.read(buffer)) != -1) {
                    if (n > limit - out.size()) throw new IOException("API 响应过大");
                    out.write(buffer, 0, n);
                }
                return out.toByteArray();
            }
        } finally {
            connection.disconnect();
            current = null;
        }
    }
}
