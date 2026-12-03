package cn.obd.recorder;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.SystemClock;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/** Maintains one recent GNSS fix. Coordinates are only used after a location question. */
public final class VoiceLocation {
    private static final String ATTRIBUTION = "https://www.openstreetmap.org/copyright";
    private final Context context;
    private final LocationManager manager;
    private volatile Location latest;
    private boolean running;
    private final LocationListener positions = location -> latest = new Location(location);

    VoiceLocation(Context context) {
        this.context = context;
        manager = context.getSystemService(LocationManager.class);
    }

    public static boolean granted(Context context) {
        return context.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED;
    }

    public static boolean enabled(Context context) {
        return granted(context) && context.getSharedPreferences("voice", Context.MODE_PRIVATE).getBoolean("location", false);
    }

    public static void setEnabled(Context context, boolean enabled) {
        context.getSharedPreferences("voice", Context.MODE_PRIVATE).edit().putBoolean("location", enabled).apply();
    }

    void update(boolean active) {
        if (manager == null || running == active) return;
        if (active) {
            try {
                manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 2000, 0, context.getMainExecutor(), positions);
                latest = manager.getLastKnownLocation(LocationManager.GPS_PROVIDER);
                running = true;
            } catch (SecurityException | IllegalArgumentException ignored) { latest = null; }
        } else {
            running = false;
            manager.removeUpdates(positions);
            latest = null;
        }
    }

    VoiceApi.Answer answer(String question) {
        if (!VoiceContext.asksLocation(question)) return null;
        if (!enabled(context)) return message("请先在手机的语音助手设置里允许使用精确位置。");
        Location here = latest;
        if (here == null || !here.hasAccuracy() || here.getAccuracy() > 45 || ageMs(here) > 18000)
            return message("我还没有拿到足够准确的位置，等手机定位更新后再问我。");
        int side = VoiceContext.side(question);
        if (side != 0 && (!here.hasSpeed() || here.getSpeed() < 2.5f || !here.hasBearing()
                || !here.hasBearingAccuracy() || here.getBearingAccuracyDegrees() > 25
                || here.getAccuracy() > 22 || ageMs(here) > 6000))
            return message("我能定位，但当前行进方向不够可靠，没法判断左右。");
        try {
            String selector = question.contains("加油") ? "[amenity=fuel]" : question.contains("停车")
                    ? "[amenity=parking]" : question.contains("充电") ? "[amenity=charging_station]"
                    : question.contains("建筑") || question.contains("楼") ? "[building]" : "";
            JSONArray places = selector.startsWith("[amenity=")
                    ? nearby(here, selector) : closestMapObject(here, side, "[building]".equals(selector));
            String best = "";
            float nearest = Float.POSITIVE_INFINITY;
            float[] distanceAndBearing = new float[2];
            for (int i = 0; i < places.length(); i++) {
                JSONObject item = places.getJSONObject(i);
                JSONObject point = item.optJSONObject("center");
                if (point == null) point = item;
                JSONObject tags = item.optJSONObject("tags");
                double lat = point.optDouble("lat"), lon = point.optDouble("lon");
                if (tags == null || !Double.isFinite(lat) || !Double.isFinite(lon)) continue;
                String name = tags.optString("name:zh", tags.optString("name")).trim();
                if (name.isEmpty()) continue;
                Location.distanceBetween(here.getLatitude(), here.getLongitude(), lat, lon, distanceAndBearing);
                float distance = distanceAndBearing[0];
                if (side != 0 && (distance < here.getAccuracy() * 2
                        || VoiceContext.sideOf(here.getBearing(), distanceAndBearing[1]) != side)) continue;
                if (distance < nearest) { nearest = distance; best = name; }
            }
            Location newer = latest;
            if (side != 0 && (newer == null || newer.distanceTo(here) > 35))
                return message("车辆位置已经变化，刚才查到的左右方向现在可能不准确。");
            if (best.isEmpty()) return message("附近地图上暂时没有找到能确认名称的地点。");
            String prefix = side == 0 ? "你附近" : side > 0 ? "按刚才的行进方向，你右侧附近" : "按刚才的行进方向，你左侧附近";
            int m = Math.round(nearest / 10) * 10;
            String distance = m >= 10 ? "大约 " + m + " 米有" : "有";
            return new VoiceApi.Answer(prefix + distance + best + "。", ATTRIBUTION);
        } catch (Exception e) {
            return message("附近地图暂时没查到结果，稍后再试。");
        }
    }

    private static long ageMs(Location l) { return (SystemClock.elapsedRealtimeNanos() - l.getElapsedRealtimeNanos()) / 1000000; }
    private static VoiceApi.Answer message(String text) { return new VoiceApi.Answer(text, ""); }

    private static JSONArray closestMapObject(Location location, int side, boolean building) throws Exception {
        double latitude = location.getLatitude(), longitude = location.getLongitude();
        if (side != 0) {
            // Probe one point 45 m to the requested side. Check the result against the original fix again.
            double azimuth = Math.toRadians(location.getBearing() + side * 90);
            latitude += Math.cos(azimuth) * 45 / 111320;
            longitude += Math.sin(azimuth) * 45 / (111320 * Math.max(.05, Math.cos(Math.toRadians(latitude))));
        }
        String query = String.format(Locale.ROOT, "?lat=%.5f&lon=%.5f&format=jsonv2&zoom=18&namedetails=1",
                latitude, longitude);
        HttpURLConnection conn = (HttpURLConnection) new URL("https://nominatim.openstreetmap.org/reverse" + query).openConnection();
        try {
            configure(conn);
            JSONObject item = readMapResponse(conn);
            String category = item.optString("category");
            if (building && !("building".equals(category) || "historic".equals(category)
                    || "building".equals(item.optString("addresstype")))) return new JSONArray();
            if (item.optString("name").isEmpty()) return new JSONArray();
            return new JSONArray().put(new JSONObject().put("lat", item.optString("lat"))
                    .put("lon", item.optString("lon")).put("tags", item));
        } finally { conn.disconnect(); }
    }

    private static JSONArray nearby(Location location, String selector) throws Exception {
        String around = String.format(Locale.ROOT, "(around:180,%.5f,%.5f)", location.getLatitude(), location.getLongitude());
        String query = "[out:json][timeout:6];nwr" + around + "[name]" + selector + ";out center 80;";
        HttpURLConnection conn = (HttpURLConnection) new URL("https://overpass-api.de/api/interpreter").openConnection();
        try {
            configure(conn);
            conn.setRequestMethod("POST");
            conn.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
            conn.setDoOutput(true);
            byte[] body = ("data=" + URLEncoder.encode(query, "UTF-8")).getBytes(StandardCharsets.UTF_8);
            conn.setFixedLengthStreamingMode(body.length);
            try (OutputStream out = conn.getOutputStream()) { out.write(body); }
            return readMapResponse(conn).getJSONArray("elements");
        } finally { conn.disconnect(); }
    }

    private static void configure(HttpURLConnection conn) {
        conn.setConnectTimeout(3500);
        conn.setReadTimeout(7000);
        conn.setInstanceFollowRedirects(false);
        conn.setRequestProperty("User-Agent", "GTI-Companion/0.10 Android");
        conn.setRequestProperty("Accept", "application/json");
    }

    private static JSONObject readMapResponse(HttpURLConnection conn) throws Exception {
        if (conn.getResponseCode() != 200) throw new java.io.IOException("Map request failed");
        try (InputStream in = conn.getInputStream()) {
            byte[] buffer = new byte[4096];
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            int n;
            while ((n = in.read(buffer)) != -1) {
                if (n > 196608 - out.size()) throw new java.io.IOException("Map result too large");
                out.write(buffer, 0, n);
            }
            return new JSONObject(out.toString("UTF-8"));
        }
    }
}
