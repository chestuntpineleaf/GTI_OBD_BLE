// Host preview harness: creates a 466x466 XRGB8888 LVGL display, renders the real
// Dashboard class with scripted Snapshots, applies a circular mask (round glass) and
// writes PNGs via system zlib. Scenes cover the five pages plus fallback and link states.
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
#include <cassert>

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


// Run updates with a monotonic clock; values are re-stamped each step so they stay fresh.
static void run(Dashboard& dash, gti::Snapshot s, uint32_t from, uint32_t to) {
  if (g_tick_ms > from) from = g_tick_ms;
  for (uint32_t t = from; t <= to; t += 20) {
    s.now = t;
    for (int k = 0; k < gti::MetricCount; k++)
      if (s.metrics[k].valid) s.metrics[k].at = t;
    if (s.boost.valid) s.boost.at = t;
    if (s.lastValue) s.lastValue = t;
    dash.update(s, t);
    g_tick_ms = t;
    // Offline captures need a complete scene, including labels unchanged between frames.
    // This is not a hardware FPS benchmark; the board retains incremental repainting.
    lv_obj_invalidate(lv_screen_active());
    lv_timer_handler();
  }
}
static void shot(Dashboard& dash, int page, const gti::Snapshot& s, uint32_t& clock,
                 const std::string& dir, const std::string& name) {
  dash.page(page);
  run(dash, s, clock, clock + 400);   // Let gauge easing settle for the capture.
  clock += 420;
  if (page == Dashboard::QUAD) {
    // Check actual LVGL geometry, not just our layout constants. Covers values and long
    // unavailable/unknown statuses; 3 px clearance from every divider is required.
    auto* panel = lv_obj_get_child(lv_screen_active(), Dashboard::QUAD);
    lv_obj_update_layout(panel);
    for (unsigned i = 0; i < lv_obj_get_child_count(panel); ++i) {
      auto* a = lv_obj_get_child(panel, i);
      if (!lv_obj_check_type(a, &lv_label_class)) continue;
      lv_area_t r; lv_obj_get_coords(a, &r);
      for (unsigned j = 0; j < lv_obj_get_child_count(panel); ++j) {
        auto* b = lv_obj_get_child(panel, j);
        if (!lv_obj_check_type(b, &lv_line_class)) continue;
        lv_area_t l; lv_obj_get_coords(b, &l);
        const auto* pts = lv_line_get_points(b);
        assert(lv_line_get_point_count(b) == 2);
        l.x2 = l.x1 + int(std::max(pts[0].x, pts[1].x));
        l.y2 = l.y1 + int(std::max(pts[0].y, pts[1].y));
        l.x1 += int(std::min(pts[0].x, pts[1].x));
        l.y1 += int(std::min(pts[0].y, pts[1].y));
        bool separate = r.x2 + 3 < l.x1 || r.x1 - 3 > l.x2 ||
                        r.y2 + 3 < l.y1 || r.y1 - 3 > l.y2;
        if (!separate) std::fprintf(stderr, "divider overlap: %s\n", lv_label_get_text(a));
        assert(separate);
      }
    }
  }
  save_frame(dir + "/" + name);
}

struct Drive {
  double rpm, speed, map, baro, oil, coolant, intake, throttle, voltage, load, pedal, boost;
};
static gti::Snapshot asSnap(const Drive& d) {
  gti::Snapshot s = blank();
  setM(s, gti::RPM, d.rpm, 0);
  setM(s, gti::Speed, d.speed, 0);
  setM(s, gti::MAP, d.map, 0);
  setM(s, gti::Baro, d.baro, 0);
  setM(s, gti::Oil, d.oil, 0);
  setM(s, gti::Coolant, d.coolant, 0);
  setM(s, gti::Intake, d.intake, 0);
  setM(s, gti::Throttle, d.throttle, 0);
  setM(s, gti::Voltage, d.voltage, 0);
  setM(s, gti::Load, d.load, 0);
  setM(s, gti::PedalD, d.pedal, 0);
  setBoost(s, d.boost, 0);
  return s;
}
static const Drive CRUISE = {3250, 96, 170, 101, 102, 95, 42, 34.5, 14.1, 61, 52, 0.69};
static const Drive PULL   = {6420, 118, 233, 101, 121, 101, 47, 100, 13.9, 96, 88, 1.32};

static void tyres(gti::Snapshot& s, const double bar[4], const double c[4]) {
  s.tyreSensors = true;
  for (int i = 0; i < 4; i++) s.tyres[i] = {bar[i] * 100, c[i], 0, true};
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <tag> <outdir>\n", argv[0]);
    return 2;
  }
  std::string tag = argv[1], dir = argv[2];
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t* disp = lv_display_create(W, H);
  static uint8_t buf1[W * H * 4];
  // Mirror the panel's area flush contract; the framebuffer above preserves untouched pixels.
  lv_display_set_buffers(disp, buf1, nullptr, sizeof(buf1), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_flush_cb(disp, flush_cb);
  Dashboard dash;
  dash.create(false, nullptr);

  gti::Snapshot searching = blank();
  searching.state = gti::State::Connecting;
  for (auto& m : searching.metrics) { m.valid = false; m.support = gti::Support::Unknown; }
  searching.boost = {};
  // Full, directly rendered startup sequence at 25 fps for the shareable video.
  for (uint32_t t = 0; t <= Dashboard::BOOT_MS + 500; t += 40) {
    run(dash, searching, t, t);
    char name[64]; std::snprintf(name, sizeof(name), "/%s_intro_%03u.png", tag.c_str(), t / 40);
    save_frame(dir + name);
  }
  assert(!dash.booting());
  uint32_t clock = Dashboard::BOOT_MS + 520;
  shot(dash, Dashboard::RPM, searching, clock, dir, tag + "_link_searching.png");

  // Go live; let the 1.2 s self-test sweep finish before the first data capture.
  gti::Snapshot cruise = asSnap(CRUISE);
  run(dash, asSnap(PULL), clock, clock + 1500);   // also seeds the session boost MAX (1.32)
  clock += 1520;
  gti::Snapshot top = asSnap(PULL);
  top.boost.value = 1.45;
  run(dash, top, clock, clock + 200);
  clock += 220;
  shot(dash, Dashboard::RPM, cruise, clock, dir, tag + "_p0_rpm.png");
  // Rev limit: red arc, shift ring and edge flash (time chosen inside both blink phases).
  clock = (clock / 3330 + 1) * 3330 + 40;
  shot(dash, Dashboard::RPM, asSnap(PULL), clock, dir, tag + "_p0_rpm_redline.png");
  // Fallback: car does not answer the oil temperature PID.
  gti::Snapshot noOil = cruise;
  noOil.metrics[gti::Oil] = {0, 0, false, gti::Support::Unsupported};
  shot(dash, Dashboard::RPM, noOil, clock, dir, tag + "_p0_rpm_no_oil.png");

  gti::Snapshot boost = asSnap(PULL);
  boost.metrics[gti::Coolant].value = 93;
  shot(dash, Dashboard::BOOST, boost, clock, dir, tag + "_p1_boost.png");
  shot(dash, Dashboard::QUAD, cruise, clock, dir, tag + "_p2_quad.png");
  gti::Snapshot hot = cruise;
  hot.metrics[gti::Oil].value = 137;
  hot.metrics[gti::Coolant].value = 112;
  shot(dash, Dashboard::QUAD, hot, clock, dir, tag + "_p2_quad_hot.png");
  gti::Snapshot limits = cruise;
  limits.metrics[gti::RPM].value = 8000;
  limits.metrics[gti::Speed].value = 255;
  limits.metrics[gti::Oil].value = 150;
  limits.boost.value = -1.0;
  shot(dash, Dashboard::RPM, limits, clock, dir, tag + "_p0_limits.png");
  shot(dash, Dashboard::BOOST, limits, clock, dir, tag + "_p1_vacuum.png");
  noOil.boost = {0, 0, false, gti::Support::Unsupported};
  shot(dash, Dashboard::QUAD, noOil, clock, dir, tag + "_p2_unavailable.png");
  gti::Snapshot loadFallback = noOil;
  setM(loadFallback, gti::AbsoluteLoad, 56 * 100.0 / 255, 0); // From the real 7E8 PID 43 capture.
  shot(dash, Dashboard::RPM, loadFallback, clock, dir, tag + "_p0_load_fallback.png");
  shot(dash, Dashboard::BOOST, loadFallback, clock, dir, tag + "_p1_load_fallback.png");
  shot(dash, Dashboard::BOOST, boost, clock, dir, tag + "_p1_boost_restored.png");
  shot(dash, Dashboard::QUAD, loadFallback, clock, dir, tag + "_p2_load_fallback.png");
  shot(dash, Dashboard::QUAD, searching, clock, dir, tag + "_p2_waiting.png");
  gti::Snapshot negative = cruise;
  negative.metrics[gti::Oil].value = -40;
  negative.boost.value = -1.0;
  shot(dash, Dashboard::QUAD, negative, clock, dir, tag + "_p2_negative.png");
  shot(dash, Dashboard::ARCS, cruise, clock, dir, tag + "_p3_arcs.png");
  // Engine gave up after its retry budget: red ring, tap to retry.
  gti::Snapshot attention = searching;
  attention.state = gti::State::Attention;
  shot(dash, Dashboard::RPM, attention, clock, dir, tag + "_link_attention.png");
  shot(dash, Dashboard::SETUP, attention, clock, dir, tag + "_p4_setup_attention.png");
  gti::Snapshot linked = cruise;
  linked.rssi = -61; linked.epoch = 3; linked.timeouts = 1;
  linked.lastValue = 1;   // re-stamped by run(); only needs to be non-zero
  dash.setPhoneLinked(true);
  shot(dash, Dashboard::SETUP, linked, clock, dir, tag + "_p4_setup.png");

  const int actions[] = {1, -1, -1, 1, 1};
  const Dashboard::Page expected[] = {Dashboard::RPM, Dashboard::SETUP, Dashboard::ARCS,
                                      Dashboard::SETUP, Dashboard::RPM};
  for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i) {
    dash.page(dash.page() + actions[i]);
    assert(dash.page() == expected[i]);
    for (int j = 0; j < Dashboard::PAGE_COUNT; ++j) {
      auto* panel = lv_obj_get_child(lv_screen_active(), j);
      assert(lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN) == (j != dash.page()));
    }
  }
  assert(Dashboard::swipeDirection(-25, 6) == 1);
  assert(Dashboard::swipeDirection(25, -6) == -1);
  assert(Dashboard::swipeDirection(24, 0) == 0);
  assert(Dashboard::swipeDirection(30, 40) == 0);

  const char* faces[] = {"idle", "listening", "thinking", "speaking"};
  for (int i = 0; i < 4; ++i) {
    dash.setAssistant(Dashboard::Face(i), 1375);
    lv_refr_now(disp);
    assert(save_frame(dir + "/" + tag + "_face_" + faces[i] + ".png"));
  }
  dash.setAssistant(Dashboard::FaceOff, clock);

  // A pulse or turn-off must repaint the exact same pixels as a full refresh.
  clock = (clock / 2400 + 1) * 2400;
  run(dash, searching, clock, clock);
  for (unsigned i = 1; i <= 3; ++i) {
    g_tick_ms = clock + 400 * i;
    gti::Snapshot state = searching;
    if (i == 3) state.state = gti::State::Stopped;
    dash.update(state, g_tick_ms);
    lv_refr_now(disp);
    std::vector<uint8_t> partial(g_fb, g_fb + sizeof(g_fb));
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
    for (size_t j = 0; j < sizeof(g_fb); j += 4)
      assert(std::memcmp(&partial[j], &g_fb[j], 3) == 0);
  }
  std::printf("preview %s frames written to %s\n", tag.c_str(), dir.c_str());
  return 0;
}
