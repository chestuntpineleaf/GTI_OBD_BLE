package cn.obd.recorder;

import android.content.Context;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

public final class VoiceSettings {
    private static final String ALIAS = "gti_voice_api";
    public static final String DEEPSEEK_ENDPOINT = VoiceProvider.DEEPSEEK_BASE;
    public static final String DEEPSEEK_MODEL = VoiceProvider.DEEPSEEK_MODEL;
    public final String endpoint, transcription, chat;
    final String token;

    private VoiceSettings(String endpoint, String transcription, String chat, String token) {
        this.endpoint = endpoint;
        this.transcription = transcription;
        this.chat = chat;
        this.token = token;
    }

    public static VoiceSettings read(Context c) {
        return new VoiceSettings(c.getSharedPreferences("voice", Context.MODE_PRIVATE).getString("endpoint", ""),
                c.getSharedPreferences("voice", Context.MODE_PRIVATE).getString("transcription", ""),
                c.getSharedPreferences("voice", Context.MODE_PRIVATE).getString("chat", ""), "");
    }

    static VoiceSettings readForRequest(Context c) throws Exception {
        VoiceSettings config = read(c);
        String endpoint = VoiceProvider.normalizeBase(config.endpoint);
        String stored = c.getSharedPreferences("voice", Context.MODE_PRIVATE).getString("token", "");
        String token = "";
        if (!stored.isEmpty()) {
            String[] parts = stored.split(":", 2);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, key(), new GCMParameterSpec(128, Base64.decode(parts[0], Base64.NO_WRAP)));
            token = new String(cipher.doFinal(Base64.decode(parts[1], Base64.NO_WRAP)), StandardCharsets.UTF_8);
        }
        return new VoiceSettings(endpoint, config.transcription, config.chat, token);
    }

    public static boolean isDeepSeek(String entered) { return VoiceProvider.fromBase(entered) == VoiceProvider.DEEPSEEK; }

    public static boolean boardSpeaker(Context c) {
        return c.getSharedPreferences("voice", Context.MODE_PRIVATE).getBoolean("board_speaker", isDeepSeek(read(c).endpoint));
    }

    public static void setBoardSpeaker(Context c, boolean board) {
        c.getSharedPreferences("voice", Context.MODE_PRIVATE).edit().putBoolean("board_speaker", board).apply();
    }

    public static String assistantVoice(Context c) {
        return c.getSharedPreferences("voice", Context.MODE_PRIVATE).getString("speaker_voice", "system");
    }

    public static void setAssistantVoice(Context c, String name) {
        c.getSharedPreferences("voice", Context.MODE_PRIVATE).edit().putString("speaker_voice", name).apply();
    }

    public boolean configured() {
        return !endpoint.isEmpty() && !chat.isEmpty() && (isDeepSeek(endpoint) || !transcription.isEmpty());
    }

    public static void save(Context c, String endpoint, String transcription, String chat, String token) throws Exception {
        endpoint = VoiceProvider.normalizeBase(endpoint);
        transcription = transcription.trim();
        chat = chat.trim();
        boolean deepseek = isDeepSeek(endpoint);
        if (deepseek) {
            transcription = "";
            if (chat.isEmpty()) chat = DEEPSEEK_MODEL;
        }
        if ((!deepseek && !transcription.matches("[a-zA-Z0-9_./:-]{1,100}")) || !chat.matches("[a-zA-Z0-9_./:-]{1,100}"))
            throw new IllegalArgumentException(deepseek ? "请检查 DeepSeek 对话模型名" : "请检查转录和对话模型名");
        android.content.SharedPreferences prefs = c.getSharedPreferences("voice", Context.MODE_PRIVATE);
        String oldEndpoint = prefs.getString("endpoint", "");
        boolean sameEndpoint = endpoint.equals(oldEndpoint) || (deepseek && isDeepSeek(oldEndpoint));
        token = token.trim();
        if (deepseek && token.isEmpty() && (!sameEndpoint || prefs.getString("token", "").isEmpty()))
            throw new IllegalArgumentException("请填写 DeepSeek API 密钥");
        android.content.SharedPreferences.Editor editor = prefs.edit().putString("endpoint", endpoint)
                .putString("transcription", transcription).putString("chat", chat);
        if (!token.isEmpty()) {
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, key());
            String iv = Base64.encodeToString(cipher.getIV(), Base64.NO_WRAP);
            String data = Base64.encodeToString(cipher.doFinal(token.getBytes(StandardCharsets.UTF_8)), Base64.NO_WRAP);
            editor.putString("token", iv + ":" + data);
        } else if (!sameEndpoint) {
            editor.remove("token");
        }
        editor.apply();
    }

    public static void clear(Context c) { c.getSharedPreferences("voice", Context.MODE_PRIVATE).edit().clear().apply(); }

    private static synchronized SecretKey key() throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        if (store.containsAlias(ALIAS)) return (SecretKey) store.getKey(ALIAS, null);
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return generator.generateKey();
    }
}
