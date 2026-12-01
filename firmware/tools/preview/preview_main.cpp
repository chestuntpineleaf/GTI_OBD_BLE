// Host preview harness: creates a 466x466 XRGB8888 LVGL display, renders the real
// Dashboard class with scripted Snapshots, applies a circular mask (round glass) and
// writes PNGs via system zlib. Round 2 adds all 7 pages + sweep, outer ring, TEMP alarm,
// boost peak-fade, and a contact sheet grid.
#include "lvgl.h"
#include "../../main/dashboard.hpp"
#include <zlib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static constexpr int W = 466, H = 466;
static constexpr uint32_t BG = 0x040507;

static uint32_t g_tick_ms = 0;
static uint32_t tick_cb() { return g_tick_ms; }
static uint8_t g_fb[W * H * 4];

static void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  int x1 = area->x1, y1 = area->y1, x2 = area->x2, y2 = area->y2;
  int w = x2 - x1 + 1, h = y2 - y1 + 1;
  for (int y = 0; y < h; y++) {
    const uint8_t* src = px_map + size_t(y) * w * 4;
    uint8_t* dst = g_fb + (size_t(y1 + y) * W + x1) * 4;
    std::memcpy(dst, src, size_t(w) * 4);
  }
  lv_display_flush_ready(disp);
}

// ---------- tiny PNG writer (RGB8) ------------------------------------------
static void write_be32(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v >> 24));
  out.push_back(uint8_t(v >> 16));
  out.push_back(uint8_t(v >> 8));
  out.push_back(uint8_t(v));
}
static void write_chunk(std::vector<uint8_t>& out, const char* type, const uint8_t* data, size_t n) {
  write_be32(out, uint32_t(n));
  size_t type_pos = out.size();
  for (int i = 0; i < 4; i++) out.push_back(type[i]);
  for (size_t i = 0; i < n; i++) out.push_back(data[i]);
  uint32_t c = crc32(0, out.data() + type_pos, 4 + n);
  write_be32(out, c);
}
static bool write_png(const std::string& path, const uint8_t* rgb, int width, int height) {
  std::vector<uint8_t> raw;
  raw.reserve(size_t(height) * (1 + width * 3));
  for (int y = 0; y < height; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), rgb + size_t(y) * width * 3, rgb + size_t(y + 1) * width * 3);
  }
  uLongf bound = compressBound(uLong(raw.size()));
  std::vector<uint8_t> idat(bound);
  if (compress2(idat.data(), &bound, raw.data(), uLong(raw.size()), 6) != Z_OK) return false;
  idat.resize(bound);
  std::vector<uint8_t> out;
  const uint8_t sig[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
  for (uint8_t b : sig) out.push_back(b);
  uint8_t ihdr[13]{};
  ihdr[0] = width >> 24;  ihdr[1] = width >> 16;  ihdr[2] = width >> 8;  ihdr[3] = width;
  ihdr[4] = height >> 24; ihdr[5] = height >> 16; ihdr[6] = height >> 8; ihdr[7] = height;
  ihdr[8] = 8;  ihdr[9] = 2;  ihdr[10] = 0;  ihdr[11] = 0;  ihdr[12] = 0;
  write_chunk(out, "IHDR", ihdr, 13);
  write_chunk(out, "IDAT", idat.data(), idat.size());
  write_chunk(out, "IEND", nullptr, 0);
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  size_t w = std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
  return w == out.size();
}

static void mask_and_convert(uint8_t* rgb_out) {
  constexpr double CX = (W - 1) / 2.0, CY = (H - 1) / 2.0;
  constexpr double R2 = 231.5 * 231.5;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      double dx = x - CX, dy = y - CY;
      const uint8_t* src = g_fb + (size_t(y) * W + x) * 4;
      uint8_t r, g, b;
      if (dx * dx + dy * dy > R2) {
        r = (BG >> 16) & 0xff; g = (BG >> 8) & 0xff; b = BG & 0xff;
      } else {
        b = src[0]; g = src[1]; r = src[2];
      }
      size_t o = (size_t(y) * W + x) * 3;
      rgb_out[o] = r; rgb_out[o + 1] = g; rgb_out[o + 2] = b;
    }
  }
}
static bool save_frame(const std::string& path) {
  std::vector<uint8_t> rgb(size_t(W) * H * 3);
  mask_and_convert(rgb.data());
  return write_png(path, rgb.data(), W, H);
}
static std::vector<uint8_t> grab_rgb() {
  std::vector<uint8_t> r(size_t(W) * H * 3);
  mask_and_convert(r.data());
  return r;
}

// ---------- Snapshot authoring helpers --------------------------------------
static gti::Snapshot blank() {
  gti::Snapshot s{};
  s.state = gti::State::Live;
  s.linked = true; s.intent = true;
  s.epoch = 1;
  for (int i = 0; i < gti::MetricCount; i++)
    s.metrics[i].support = gti::Support::Observed;
  return s;
}
static void setM(gti::Snapshot& s, gti::MetricId id, double v, uint64_t now) {
  s.metrics[id].value = v;
  s.metrics[id].valid = true;
  s.metrics[id].at = now;
  s.metrics[id].support = gti::Support::Confirmed;
}
static void setBoost(gti::Snapshot& s, double bar, uint64_t now) {
  s.boost.value = bar; s.boost.valid = true; s.boost.at = now;
  s.boost.support = gti::Support::Confirmed;
}

// Pump LVGL enough to flush a frame; warm easing / page animation first.
static void pump_until(uint32_t ms) {
  // Advance in 20 ms LVGL ticks so the chart / outer-ring timers get to run.
  while (g_tick_ms < ms) {
    g_tick_ms += 20;
    lv_timer_handler();
  }
}
static void render_at(Dashboard& dash, gti::Snapshot s, uint32_t bootMs,
                      const std::string& png) {
  // Warm 300 ms (>180 ms page anim + easing) with monotonic time. Keep s.now in step
  // with t so metric.at is never ahead of the clock.
  if (g_tick_ms > bootMs - 320) g_tick_ms = bootMs - 320;
  for (int i = 0; i <= 16; i++) {
    uint32_t t = bootMs - 320 + i * 20;
    s.now = t;
    for (int k = 0; k < gti::MetricCount; k++)
      if (s.metrics[k].valid) s.metrics[k].at = t;
    if (s.boost.valid) s.boost.at = t;
    dash.update(s, t);
    g_tick_ms = t;
    lv_timer_handler();
  }
  save_frame(png);
}

// Warm the trend chart by feeding many samples before snapshotting its page.
static void warm_trend_chart(Dashboard& dash, uint32_t bootMs) {
  // Write directly on TREND so the chart rolls in its own update timer.
  dash.page(Dashboard::TREND);
  for (uint32_t t = 0; t <= bootMs; t += 250) {
    gti::Snapshot s = blank();
    s.now = t;
    double tt = t / 1000.0;
    double rpm   = 1500 + 2500 * (0.5 + 0.5 * std::sin(tt * 0.7));
    double boost = 0.4 + 0.9 * std::sin(tt * 0.6 + 1.1);
    setM(s, gti::RPM,  rpm, t);
    setM(s, gti::MAP,  150 + 60 * std::sin(tt), t);
    setM(s, gti::Baro, 101, t);
    setBoost(s, boost, t);
    dash.update(s, t);
    g_tick_ms = t;
    lv_timer_handler();
  }
}

// ---------- Scene scripts ----------------------------------------------------
struct Drive {
  uint64_t now;
  double rpm, speed, map, baro, oil, coolant, intake, throttle, voltage, load, boost;
};
static gti::Snapshot asSnap(const Drive& d) {
  gti::Snapshot s = blank();
  s.now = d.now; s.epoch = 1;
  setM(s, gti::RPM, d.rpm, d.now);
  setM(s, gti::Speed, d.speed, d.now);
  setM(s, gti::MAP, d.map, d.now);
  setM(s, gti::Baro, d.baro, d.now);
  setM(s, gti::Oil, d.oil, d.now);
  setM(s, gti::Coolant, d.coolant, d.now);
  setM(s, gti::Intake, d.intake, d.now);
  setM(s, gti::Throttle, d.throttle, d.now);
  setM(s, gti::Voltage, d.voltage, d.now);
  setM(s, gti::Load, d.load, d.now);
  setBoost(s, d.boost, d.now);
  return s;
}

// Realistic cruising snapshot used for every "normal" page capture.
static const Drive CRUISE = {
  .now = 8000, .rpm = 3250, .speed = 96, .map = 170, .baro = 101,
  .oil = 102, .coolant = 95, .intake = 42, .throttle = 44,
  .voltage = 14.1, .load = 55, .boost = 0.69
};

// ---------- Contact sheet composer ------------------------------------------
// 2 columns x 4 rows (last cell left blank). Each cell is downscaled by 2 (233x233).
static bool write_contact_sheet(const std::string& outPath,
                                const std::vector<std::vector<uint8_t>>& rgbs,
                                const std::vector<std::string>& captions) {
  constexpr int CELL = 233;              // W / 2
  constexpr int PAD = 10;
  constexpr int CAPTION_H = 22;
  constexpr int COLS = 2, ROWS = 4;
  int SW = COLS * CELL + (COLS + 1) * PAD;
  int SH = ROWS * (CELL + CAPTION_H) + (ROWS + 1) * PAD;
  std::vector<uint8_t> out(size_t(SW) * SH * 3);
  // Background
  uint8_t bgR = (BG >> 16) & 0xff, bgG = (BG >> 8) & 0xff, bgB = BG & 0xff;
  for (size_t i = 0; i < out.size(); i += 3) { out[i] = bgR; out[i + 1] = bgG; out[i + 2] = bgB; }
  for (size_t idx = 0; idx < rgbs.size() && idx < COLS * ROWS; idx++) {
    int cc = idx % COLS, rr = idx / COLS;
    int cellX = PAD + cc * (CELL + PAD);
    int cellY = PAD + rr * (CELL + CAPTION_H + PAD);
    // 2x downscale (box average)
    for (int y = 0; y < CELL; y++) {
      for (int x = 0; x < CELL; x++) {
        int sx = x * 2, sy = y * 2;
        int r = 0, g = 0, b = 0;
        for (int dy = 0; dy < 2; dy++)
          for (int dx = 0; dx < 2; dx++) {
            size_t so = (size_t(sy + dy) * W + (sx + dx)) * 3;
            r += rgbs[idx][so + 0];
            g += rgbs[idx][so + 1];
            b += rgbs[idx][so + 2];
          }
        size_t oo = (size_t(cellY + y) * SW + (cellX + x)) * 3;
        out[oo + 0] = uint8_t(r / 4);
        out[oo + 1] = uint8_t(g / 4);
        out[oo + 2] = uint8_t(b / 4);
      }
    }
    // Caption rendered as simple 5x7 glyph strip. Keep it dead simple: draw a row of
    // 8-pixel-tall boxes of equal count = caption length so the viewer can see positions.
    // Readable label painted by painting characters via one-pixel glyph boxes.
    const std::string& cap = captions[idx];
    int charW = 8, charH = CAPTION_H - 4;
    int totalW = int(cap.size()) * charW;
    int startX = cellX + (CELL - totalW) / 2;
    int topY = cellY + CELL + 4;
    for (size_t k = 0; k < cap.size(); k++) {
      char c = cap[k];
      // very tiny proportional rendering: draw a filled block tinted by char code,
      // enough to label '0'..'6' + a letter.
      uint8_t tint = uint8_t(80 + (uint8_t(c) * 37) % 160);
      for (int yy = 0; yy < charH; yy++) {
        for (int xx = 0; xx < charW - 2; xx++) {
          int px = startX + int(k) * charW + xx;
          int py = topY + yy;
          if (px < 0 || px >= SW || py < 0 || py >= SH) continue;
          size_t oo = (size_t(py) * SW + px) * 3;
          out[oo + 0] = tint; out[oo + 1] = tint; out[oo + 2] = tint;
        }
      }
    }
  }
  return write_png(outPath, out.data(), SW, SH);
}

// ---------- Scenes -----------------------------------------------------------
static void scene_boot(Dashboard& dash, const std::string& dir, const char* tag) {
  gti::Snapshot s = blank();
  s.state = gti::State::Connecting;
  render_at(dash, s, 1000, dir + "/" + tag + "_boot.png");
}

static std::vector<uint8_t> scene_page(Dashboard& dash, int pageIdx, uint32_t bootMs,
                                       const std::string& dir, const std::string& name) {
  dash.page(pageIdx);
  gti::Snapshot s = asSnap(CRUISE);
  render_at(dash, s, bootMs, dir + "/" + name);
  return grab_rgb();
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <mode:before|after> <outdir>\n", argv[0]);
    return 2;
  }
  std::string mode = argv[1], outdir = argv[2];
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t* disp = lv_display_create(W, H);
  static uint8_t buf1[W * H * 4], buf2[W * H * 4];
  lv_display_set_buffers(disp, buf1, buf2, sizeof(buf1), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_flush_cb(disp, flush_cb);
  Dashboard dash;
  dash.create(true, nullptr);
  // Boot animation always comes first (mid-animation).
  scene_boot(dash, outdir, mode.c_str());

  if (mode == "before") {
    // Before dashboard only has 3 pages; render the 3 shared scenes for compare.
    gti::Snapshot s = blank();
    uint64_t now = 3000;
    setM(s, gti::RPM, 850, now); setM(s, gti::Speed, 0, now);
    setM(s, gti::Coolant, 82, now); setM(s, gti::Oil, 85, now);
    setM(s, gti::MAP, 32, now); setM(s, gti::Baro, 101, now);
    setBoost(s, -0.69, now);
    render_at(dash, s, uint32_t(now), outdir + "/" + mode + "_page0_idle.png");
    now = 7000; s = blank();
    setM(s, gti::RPM, 2800, now); setM(s, gti::Speed, 68, now);
    setM(s, gti::Coolant, 90, now); setM(s, gti::Oil, 94, now);
    setM(s, gti::Intake, 48, now); setM(s, gti::MAP, 185, now);
    setM(s, gti::Baro, 101, now); setM(s, gti::Throttle, 62, now);
    setM(s, gti::Voltage, 14.3, now); setM(s, gti::Load, 73, now);
    setBoost(s, 1.0, now);
    dash.page(1);
    render_at(dash, s, uint32_t(now), outdir + "/" + mode + "_page1.png");
    now = 9000; s = blank();
    setM(s, gti::RPM, 1500, now); setM(s, gti::Speed, 42, now);
    s.rssi = -58; s.epoch = 3; s.values = 412; s.timeouts = 1; s.lastValue = now - 300;
    dash.page(2);
    render_at(dash, s, uint32_t(now), outdir + "/" + mode + "_page2.png");
    std::printf("preview %s frames written to %s\n", mode.c_str(), outdir.c_str());
    return 0;
  }

  // After mode: all 7 pages + extra scenes + contact sheet.
  std::vector<std::vector<uint8_t>> grid;
  std::vector<std::string> captions = {
    "0 MAIN", "1 TEMP", "2 BOOST", "3 TREND", "4 PEAK", "5 TELEMETRY", "6 CONN"
  };
  // Warm the trend chart buffer with ~25 s of synthetic driving so it has content.
  warm_trend_chart(dash, 25000);
  // Feed a one-off high-load burst BEFORE the first scene so PEAK already has interesting
  // maxima to display, and so MAIN/BOOST pages inherit a believable session peak marker.
  dash.page(Dashboard::MAIN);
  {
    gti::Snapshot s = asSnap(CRUISE);
    s.now = 25500;
    setM(s, gti::RPM, 6400, 25500);
    setBoost(s, 1.35, 25500);
    for (int i = 0; i < 6; i++) { dash.update(s, 25500 + i * 20); g_tick_ms = 25500 + i * 20; lv_timer_handler(); }
  }
  // Each page scene gets ~1 s of elapsed render time (well past the 180 ms transition).
  grid.push_back(scene_page(dash, Dashboard::MAIN,       27000, outdir, "after_page0_main.png"));
  grid.push_back(scene_page(dash, Dashboard::TEMP,       28000, outdir, "after_page1_temp.png"));
  grid.push_back(scene_page(dash, Dashboard::BOOST,      29000, outdir, "after_page2_boost.png"));
  grid.push_back(scene_page(dash, Dashboard::TREND,      30000, outdir, "after_page3_trend.png"));
  grid.push_back(scene_page(dash, Dashboard::PEAK,       31000, outdir, "after_page4_peak.png"));
  grid.push_back(scene_page(dash, Dashboard::TELEMETRY,  32000, outdir, "after_page5_telemetry.png"));
  grid.push_back(scene_page(dash, Dashboard::CONNECTION, 33000, outdir, "after_page6_connection.png"));

  // Extra 1: self-test sweep mid-frame. Arm sweep by going WaitingECU → Live on new epoch.
  dash.page(Dashboard::MAIN);
  {
    gti::Snapshot s = asSnap(CRUISE);
    s.epoch = 7;
    s.state = gti::State::WaitingECU;
    for (int i = 0; i < 6; i++) {
      s.now = 35000 + i * 20;
      dash.update(s, 35000 + i * 20);
      g_tick_ms = 35000 + i * 20;
      lv_timer_handler();
    }
    // New epoch Live → triggers the 1200 ms arc sweep. Capture mid-sweep at +600 ms.
    s.state = gti::State::Live;
    s.now = 36000;
    dash.update(s, 36000);
    g_tick_ms = 36000;
    lv_timer_handler();
    s.now = 36600;
    dash.update(s, 36600);
    g_tick_ms = 36600;
    lv_timer_handler();
    save_frame(outdir + "/after_sweep.png");
  }
  // Extra 2: outer ring in Connecting state (blue breathing).
  {
    gti::Snapshot s = asSnap(CRUISE);
    s.state = gti::State::Connecting;
    for (int i = 0; i < gti::MetricCount; i++) s.metrics[i].valid = false;
    s.boost.valid = false;
    s.linked = false; s.lastValue = 0;
    dash.page(Dashboard::MAIN);
    render_at(dash, s, 38000, outdir + "/after_ring_connecting.png");
  }
  // Extra 3: TEMP alarm (oil 137, coolant warn, intake normal).
  {
    dash.page(Dashboard::TEMP);
    gti::Snapshot s = asSnap(CRUISE);
    setM(s, gti::Oil, 137, 40000);
    setM(s, gti::Coolant, 112, 40000);
    setM(s, gti::Intake, 44, 40000);
    render_at(dash, s, 40000, outdir + "/after_temp_alarm.png");
  }
  // Extra 4: BOOST peak-fade. Build high peak then drop so the amber band starts fading.
  {
    dash.page(Dashboard::BOOST);
    // Settle page 180 ms transition first.
    {
      gti::Snapshot s = asSnap(CRUISE);
      for (int i = 0; i < 10; i++) {
        uint32_t t = 41500 + i * 25;
        s.now = t;
        dash.update(s, t);
        g_tick_ms = t;
        lv_timer_handler();
      }
    }
    // Advance epoch so this scene owns the peak state cleanly (older burst value cleared).
    // Peak-build: climb to 1.40 bar for ~500 ms.
    {
      gti::Snapshot s = asSnap(CRUISE);
      s.epoch = 2;
      for (int i = 0; i < 10; i++) {
        uint32_t t = 42000 + i * 50;
        s.now = t;
        setBoost(s, 1.40, t);
        for (int k = 0; k < gti::MetricCount; k++) if (s.metrics[k].valid) s.metrics[k].at = t;
        dash.update(s, t);
        g_tick_ms = t;
        lv_timer_handler();
      }
    }
    // Drop live back; capture ~1 s into the 5 s peak-fade so amber band is ~80 % opa.
    gti::Snapshot s = asSnap(CRUISE);
    s.epoch = 2;
    for (int i = 0; i < 24; i++) {
      uint32_t t = 43000 + i * 50;
      s.now = t;
      setBoost(s, 0.20, t);
      for (int k = 0; k < gti::MetricCount; k++) if (s.metrics[k].valid) s.metrics[k].at = t;
      dash.update(s, t);
      g_tick_ms = t;
      lv_timer_handler();
    }
    save_frame(outdir + "/after_boost_peakfade.png");
  }

  write_contact_sheet(outdir + "/after_contact.png", grid, captions);
  std::printf("preview %s frames written to %s\n", mode.c_str(), outdir.c_str());
  return 0;
}
