// Host preview harness for the GTI dashboard.
// Creates a 466x466 XRGB8888 LVGL display, renders the real Dashboard class with scripted
// Snapshots, applies a circular mask (round glass) and writes PNGs via system zlib.
#include "lvgl.h"
#include "../../main/dashboard.hpp"
#include <zlib.h>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <string>
#include <vector>

static constexpr int W = 466, H = 466;
static constexpr uint32_t BG = 0x040507;

// --- global ms clock used by both lv_tick_get and the Dashboard "bootMs" we drive manually
static uint32_t g_tick_ms = 0;
static uint32_t tick_cb() { return g_tick_ms; }

// --- framebuffer we copy flushed tiles into
static uint8_t g_fb[W * H * 4];  // BGRA little-endian for XRGB8888

static void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  int x1 = area->x1, y1 = area->y1, x2 = area->x2, y2 = area->y2;
  int w = x2 - x1 + 1;
  int h = y2 - y1 + 1;
  for (int y = 0; y < h; y++) {
    const uint8_t* src = px_map + size_t(y) * w * 4;
    uint8_t* dst = g_fb + (size_t(y1 + y) * W + x1) * 4;
    std::memcpy(dst, src, size_t(w) * 4);
  }
  lv_display_flush_ready(disp);
}

// --- tiny PNG writer (RGB8), using system zlib.
// Writes a solid-color-safe PNG; no filtering heuristics.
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
  // zlib-compress raw into idat
  uLongf bound = compressBound(uLong(raw.size()));
  std::vector<uint8_t> idat(bound);
  if (compress2(idat.data(), &bound, raw.data(), uLong(raw.size()), 6) != Z_OK) return false;
  idat.resize(bound);

  std::vector<uint8_t> out;
  const uint8_t sig[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
  for (uint8_t b : sig) out.push_back(b);
  uint8_t ihdr[13]{};
  ihdr[0] = width >> 24; ihdr[1] = width >> 16; ihdr[2] = width >> 8; ihdr[3] = width;
  ihdr[4] = height >> 24; ihdr[5] = height >> 16; ihdr[6] = height >> 8; ihdr[7] = height;
  ihdr[8] = 8;    // 8 bits per channel
  ihdr[9] = 2;    // color type 2 = RGB
  ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  write_chunk(out, "IHDR", ihdr, 13);
  write_chunk(out, "IDAT", idat.data(), idat.size());
  write_chunk(out, "IEND", nullptr, 0);
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  size_t w = std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
  return w == out.size();
}

// --- framebuffer → RGB24 with circular mask around the center
static void mask_and_convert(uint8_t* rgb_out) {
  constexpr double CX = (W - 1) / 2.0, CY = (H - 1) / 2.0;
  constexpr double R2 = 231.5 * 231.5;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      double dx = x - CX, dy = y - CY;
      const uint8_t* src = g_fb + (size_t(y) * W + x) * 4;
      uint8_t r, g, b;
      if (dx * dx + dy * dy > R2) {
        // outside glass: BG
        r = (BG >> 16) & 0xff; g = (BG >> 8) & 0xff; b = BG & 0xff;
      } else {
        // LVGL XRGB8888 flushes in BGRA byte order on little-endian hosts.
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

static bool save_side_by_side(const std::string& before, const std::string& after,
                              const std::string& out) {
  // Read two frames back? Simpler: rerender both sides into one RGB buffer.
  // We instead keep the current snapshot's two frames in memory while rendering.
  (void)before; (void)after; (void)out;
  return true;
}

// --- Snapshot authoring helpers ---------------------------------------------
static gti::Snapshot blank() {
  gti::Snapshot s{};
  s.state = gti::State::Live;
  s.linked = true; s.intent = true;
  s.epoch = 1;
  for (int i = 0; i < gti::MetricCount; i++) {
    s.metrics[i].support = gti::Support::Observed;
  }
  return s;
}
static void setMetric(gti::Snapshot& s, gti::MetricId id, double v, uint64_t now) {
  s.metrics[id].value = v;
  s.metrics[id].valid = true;
  s.metrics[id].at = now;
  s.metrics[id].support = gti::Support::Confirmed;
}
static void setBoost(gti::Snapshot& s, double bar, uint64_t now) {
  s.boost.value = bar;
  s.boost.valid = true;
  s.boost.at = now;
  s.boost.support = gti::Support::Confirmed;
}

// Render a snapshot, pump LVGL enough times to flush a frame, and save PNG.
// Warm the display by calling update() several times at increasing bootMs so the
// RPM easing converges on the scripted target before we snapshot the framebuffer.
static void render_frame(Dashboard& dash, gti::Snapshot s, uint32_t bootMs,
                         const std::string& png) {
  for (int i = 0; i < 10; i++) {
    uint32_t t = bootMs - 180 + i * 20;
    s.now = t;
    dash.update(s, t);
    g_tick_ms = t;
    lv_timer_handler();
  }
  s.now = bootMs;
  dash.update(s, bootMs);
  g_tick_ms = bootMs;
  lv_timer_handler();
  g_tick_ms = bootMs + 10;
  lv_timer_handler();
  save_frame(png);
}

// Scripted scenes -----------------------------------------------------------
struct Scene { const char* name; };
static void scene_boot(Dashboard& dash, const std::string& dir, const char* tag) {
  gti::Snapshot s = blank();
  s.state = gti::State::Connecting;
  // mid-animation at 1000 ms
  render_frame(dash, s, 1000, dir + "/" + tag + "_boot.png");
}
static void scene_page0_idle(Dashboard& dash, const std::string& dir, const char* tag) {
  gti::Snapshot s = blank();
  uint64_t now = 3000;
  setMetric(s, gti::RPM, 850, now);
  setMetric(s, gti::Speed, 0, now);
  setMetric(s, gti::Coolant, 82, now);
  setMetric(s, gti::Oil, 85, now);
  setMetric(s, gti::MAP, 32, now);
  setMetric(s, gti::Baro, 101, now);
  setBoost(s, -0.69, now);
  render_frame(dash, s, uint32_t(now), dir + "/" + tag + "_page0_idle.png");
}
static void scene_page0_high(Dashboard& dash, const std::string& dir, const char* tag) {
  gti::Snapshot s = blank();
  uint64_t now = 5000;
  setMetric(s, gti::RPM, 6200, now);
  setMetric(s, gti::Speed, 134, now);
  setMetric(s, gti::Coolant, 97, now);
  setMetric(s, gti::Oil, 118, now);   // amber-hot
  setMetric(s, gti::MAP, 230, now);
  setMetric(s, gti::Baro, 101, now);
  setBoost(s, 1.30, now);
  render_frame(dash, s, uint32_t(now), dir + "/" + tag + "_page0_high.png");
}
static void scene_page1(Dashboard& dash, const std::string& dir, const char* tag) {
  dash.page(1);
  gti::Snapshot s = blank();
  uint64_t now = 7000;
  setMetric(s, gti::RPM, 2800, now);
  setMetric(s, gti::Speed, 68, now);
  setMetric(s, gti::Coolant, 90, now);
  setMetric(s, gti::Oil, 94, now);
  setMetric(s, gti::Intake, 48, now);
  setMetric(s, gti::MAP, 185, now);
  setMetric(s, gti::Baro, 101, now);
  setMetric(s, gti::Throttle, 62, now);
  setMetric(s, gti::Voltage, 14.3, now);
  setMetric(s, gti::Load, 73, now);
  render_frame(dash, s, uint32_t(now), dir + "/" + tag + "_page1.png");
}
static void scene_page2(Dashboard& dash, const std::string& dir, const char* tag) {
  dash.page(2);
  gti::Snapshot s = blank();
  uint64_t now = 9000;
  setMetric(s, gti::RPM, 1500, now);
  setMetric(s, gti::Speed, 42, now);
  s.linked = true;
  s.rssi = -58; s.epoch = 3; s.values = 412; s.timeouts = 1; s.recoveries = 0;
  s.lastValue = now - 300;
  render_frame(dash, s, uint32_t(now), dir + "/" + tag + "_page2.png");
}
static void scene_stale(Dashboard& dash, const std::string& dir, const char* tag) {
  dash.page(0);
  gti::Snapshot s = blank();
  uint64_t now = 11000;
  // RPM invalid (never arrived), Oil unsupported, Coolant pending.
  s.state = gti::State::Recovering;
  s.linked = true;
  s.metrics[gti::Oil].support = gti::Support::Unsupported;
  s.metrics[gti::Coolant].support = gti::Support::Unknown;
  // boost auto-invalid because MAP/Baro both invalid
  render_frame(dash, s, uint32_t(now), dir + "/" + tag + "_stale.png");
}

// --- Side-by-side PNG composer: compose two already-written RGB images horizontally.
// We re-read each PNG by decoding with system zlib — but to keep this tiny and avoid a
// decoder, we instead re-render BOTH versions straight into the raw framebuffer and keep
// their RGB buffers in memory, then write a wide PNG. For the caller, the before PNGs
// have already been produced; we re-run the RENDER for each and keep rgb copies.
// Simpler route: just concatenate two already-written RGB buffers side by side by
// re-rendering through the same pipeline into a separate buffer (framebuffer is a
// single global, so we do before, grab RGB, then after, grab RGB, then combine).

struct Combined {
  std::vector<uint8_t> left, right;
};

static std::vector<uint8_t> last_rgb() {
  std::vector<uint8_t> r(size_t(W) * H * 3);
  mask_and_convert(r.data());
  return r;
}
static bool write_pair_png(const std::string& path,
                           const std::vector<uint8_t>& left,
                           const std::vector<uint8_t>& right) {
  // 2*W wide with 8 px separator strip.
  const int SEP = 8;
  int W2 = W * 2 + SEP;
  std::vector<uint8_t> rgb(size_t(W2) * H * 3);
  uint8_t sepR = 0x1a, sepG = 0x1e, sepB = 0x23;
  for (int y = 0; y < H; y++) {
    uint8_t* row = rgb.data() + size_t(y) * W2 * 3;
    std::memcpy(row, left.data() + size_t(y) * W * 3, W * 3);
    uint8_t* sep = row + W * 3;
    for (int x = 0; x < SEP; x++) { sep[x * 3] = sepR; sep[x * 3 + 1] = sepG; sep[x * 3 + 2] = sepB; }
    std::memcpy(row + (W + SEP) * 3, right.data() + size_t(y) * W * 3, W * 3);
  }
  return write_png(path, rgb.data(), W2, H);
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <mode:before|after> <outdir>\n", argv[0]);
    return 2;
  }
  std::string mode = argv[1];
  std::string outdir = argv[2];

  lv_init();
  lv_tick_set_cb(tick_cb);

  lv_display_t* disp = lv_display_create(W, H);
  static uint8_t buf1[W * H * 4];
  static uint8_t buf2[W * H * 4];
  lv_display_set_buffers(disp, buf1, buf2, sizeof(buf1), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_flush_cb(disp, flush_cb);

  Dashboard dash;
  dash.create(true, nullptr);

  // Boot screen captured mid-animation.
  scene_boot(dash, outdir, mode.c_str());
  scene_page0_idle(dash, outdir, mode.c_str());
  scene_page0_high(dash, outdir, mode.c_str());
  scene_page1(dash, outdir, mode.c_str());
  scene_page2(dash, outdir, mode.c_str());
  scene_stale(dash, outdir, mode.c_str());
  std::printf("preview %s frames written to %s\n", mode.c_str(), outdir.c_str());
  return 0;
}
