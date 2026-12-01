#include "dashboard.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
LV_FONT_DECLARE(gti_digits_84);
namespace {
constexpr uint32_t WHITE = 0xf4f5f5, MUTED = 0x858b91, DIM = 0x34393f, RED = 0xf33449,
                   BG = 0x040507;
// Thermal palette: cold cyan, normal white, warn amber, hot red.
constexpr uint32_t COLD = 0x5fb8c7, AMBER = 0xf2a63b;
inline lv_color_t color(uint32_t c) { return lv_color_hex(c); }
lv_obj_t* box(lv_obj_t* p, int x, int y, int w, int h, uint32_t c = BG) {
  auto* o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, color(c), 0);
  lv_obj_set_style_bg_opa(o, 255, 0);
  lv_obj_remove_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return o;
}
lv_obj_t* text(lv_obj_t* p, const char* s, int cx, int y, const lv_font_t* f, uint32_t c = WHITE) {
  auto* o = lv_label_create(p);
  lv_obj_set_style_text_font(o, f, 0);
  lv_obj_set_style_text_color(o, color(c), 0);
  lv_label_set_text(o, s);
  lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(o, LV_SIZE_CONTENT);
  lv_obj_align(o, LV_ALIGN_TOP_MID, cx - 233, y);
  return o;
}
void value(lv_obj_t* o, const gti::Metric& m, int decimals = 0) {
  char b[40];
  if (!m.valid)
    snprintf(b, sizeof(b), "--");
  else
    snprintf(b, sizeof(b), "%.*f", decimals, m.value);
  lv_label_set_text(o, b);
  lv_obj_set_style_text_color(o, color(m.valid ? WHITE : MUTED), 0);
}
const char* hint(const gti::Metric& m, const char* unit) {
  if (m.valid)
    return unit;
  switch (m.support) {
  case gti::Support::Unsupported: return "NOT SUPPORTED";
  case gti::Support::Unknown:     return "NOT VERIFIED";
  case gti::Support::Suppressed:  return "NO RESPONSE";
  default:                         return "WAITING";
  }
}
// Thermal color bucket: muted cold below 70, white normal, amber >= 115, red >= 125.
uint32_t thermalColor(double t) {
  if (t < 70) return COLD;
  if (t >= 125) return RED;
  if (t >= 115) return AMBER;
  return WHITE;
}
} // namespace
void Dashboard::logo(lv_obj_t* p, int x, int y, float scale, int base) {
  // Original line-drawn, slanted GTI lettering; no downloaded brand artwork.
  static const float pts[4][12] = {{65, 7, 20, 7, 5, 60, 52, 60, 60, 34, 39, 34},
                                   {86, 7, 143, 7},
                                   {116, 7, 102, 60},
                                   {166, 7, 152, 60}};
  static const int lens[] = {6, 2, 2, 2};
  for (int i = 0; i < 4; i++) {
    auto* l = lv_line_create(p);
    for (int j = 0; j < lens[i]; j++)
      logoPoints_[base + i][j] = {lv_value_precise_t(pts[i][2 * j] * scale),
                                  lv_value_precise_t(pts[i][2 * j + 1] * scale)};
    lv_line_set_points(l, logoPoints_[base + i], lens[i]);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_line_width(l, int(11 * scale), 0);
    lv_obj_set_style_line_color(l, color(WHITE), 0);
    lv_obj_set_style_line_rounded(l, false, 0);
  }
}
void Dashboard::gauge(lv_obj_t* p) {
  auto* rim = box(p, 2, 2, 462, 462);
  lv_obj_set_style_radius(rim, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(rim, 1, 0);
  lv_obj_set_style_border_color(rim, color(0x1a1e23), 0);
  // Outer shift-light ring: drawn outside the arc, invisible until RPM >= 6300.
  ring_ = lv_arc_create(p);
  lv_obj_set_pos(ring_, 4, 4);
  lv_obj_set_size(ring_, 458, 458);
  lv_arc_set_bg_angles(ring_, 135, 405);
  lv_arc_set_range(ring_, 0, 100);
  lv_arc_set_value(ring_, 100);
  lv_obj_remove_style(ring_, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(ring_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(ring_, color(BG), LV_PART_MAIN);
  lv_obj_set_style_arc_opa(ring_, 0, LV_PART_MAIN);
  lv_obj_set_style_arc_color(ring_, color(RED), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(ring_, 6, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(ring_, 0, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(ring_, false, LV_PART_INDICATOR);
  // Main RPM arc
  arc_ = lv_arc_create(p);
  lv_obj_set_pos(arc_, 13, 13);
  lv_obj_set_size(arc_, 440, 440);
  lv_arc_set_bg_angles(arc_, 135, 405);
  lv_arc_set_range(arc_, 0, 7000);
  lv_arc_set_value(arc_, 0);
  lv_obj_remove_style(arc_, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(arc_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(arc_, color(0x181b21), LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc_, 5, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc_, color(WHITE), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc_, 7, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(arc_, false, LV_PART_INDICATOR);
  for (int i = 0; i <= 56; i++) {
    double a = (135 + i * 270.0 / 56) * 3.141592653589793 / 180;
    bool major = i % 8 == 0;
    float outer = 207, inner = major ? 193 : 200;
    ticks_[i][0] = {lv_value_precise_t(233 + inner * cos(a)),
                    lv_value_precise_t(233 + inner * sin(a))};
    ticks_[i][1] = {lv_value_precise_t(233 + outer * cos(a)),
                    lv_value_precise_t(233 + outer * sin(a))};
    auto* l = lv_line_create(p);
    lv_line_set_points(l, ticks_[i], 2);
    lv_obj_set_style_line_width(l, major ? 3 : 1, 0);
    lv_obj_set_style_line_color(l, color(i >= 48 ? RED : (major ? 0xa1a6ab : DIM)), 0);
    if (major && i > 0 && i < 56) {
      char b[4];
      snprintf(b, sizeof(b), "%d", i / 8);
      text(p, b, int(233 + 178 * cos(a)), int(224 + 178 * sin(a)), &lv_font_montserrat_16,
           i >= 48 ? RED : MUTED);
    }
  }
}
void Dashboard::create(bool demo, void (*retryFn)()) {
  demo_ = demo;
  retryFn_ = retryFn;
  root_ = lv_screen_active();
  lv_obj_set_style_bg_color(root_, color(BG), 0);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  for (int i = 0; i < 3; i++) {
    pages_[i] = box(root_, 0, 0, 466, 466);
    lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(pages_[i], touch, LV_EVENT_GESTURE, this);
  }
  // ---- page 0: RPM arc + boost bar + oil/coolant + speed ----
  auto* p = pages_[0];
  gauge(p);
  logo(p, 184, 81, 0.60f, 0);
  status_[0] = text(p, "SEARCHING", 233, 128, &lv_font_montserrat_12, MUTED);
  rpm_ = text(p, "--", 233, 147, &gti_digits_84);
  text(p, "R P M", 233, 237, &lv_font_montserrat_12, MUTED);
  // Boost bar (slim, -1.0..+1.5 bar). Background track centred under the RPM number.
  constexpr int BAR_X = 95, BAR_Y = 272, BAR_W = 276, BAR_H = 8;
  boostTrack_ = box(p, BAR_X, BAR_Y, BAR_W, BAR_H, 0x181b21);
  lv_obj_set_style_radius(boostTrack_, 3, 0);
  // Fill child inside track (resized each frame).
  boostFill_ = box(boostTrack_, 0, 0, 0, BAR_H, RED);
  lv_obj_set_style_radius(boostFill_, 3, 0);
  lv_obj_set_pos(boostFill_, 0, 0);
  // Peak marker (short vertical tick) using lv_line
  {
    auto* l = lv_line_create(p);
    boostPeakPts_[0] = {lv_value_precise_t(BAR_X), lv_value_precise_t(BAR_Y - 3)};
    boostPeakPts_[1] = {lv_value_precise_t(BAR_X), lv_value_precise_t(BAR_Y + BAR_H + 3)};
    lv_line_set_points(l, boostPeakPts_, 2);
    lv_obj_set_style_line_width(l, 2, 0);
    lv_obj_set_style_line_color(l, color(AMBER), 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    boostPeak_ = l;
  }
  text(p, "BOOST", 157, 287, &lv_font_montserrat_12, RED);
  text(p, "OIL TEMP", 309, 287, &lv_font_montserrat_12, RED);
  boostNum_ = text(p, "--", 157, 307, &lv_font_montserrat_32);
  oil_ = text(p, "--", 309, 307, &lv_font_montserrat_32);
  boostPeakLbl_ = text(p, "PEAK --", 157, 342, &lv_font_montserrat_12, AMBER);
  oilHint_ = text(p, "NOT VERIFIED", 309, 342, &lv_font_montserrat_12, MUTED);
  boostHint_ = text(p, "bar", 157, 357, &lv_font_montserrat_12, MUTED);
  box(p, 233, 288, 1, 68, 0x22272d);
  speed_ = text(p, "--", 160, 385, &lv_font_montserrat_20);
  speedUnit_ = text(p, "km/h", 160, 410, &lv_font_montserrat_12, MUTED);
  water_ = text(p, "--", 305, 385, &lv_font_montserrat_20);
  coolUnit_ = text(p, "°C  COOLANT", 305, 410, &lv_font_montserrat_12, MUTED);
  coolHint_ = water_;  // reuse water label; status via color + text
  // ---- page 1: six-value grid with slim level bars ----
  p = pages_[1];
  text(p, "GTI  /  TELEMETRY", 233, 69, &lv_font_montserrat_20);
  box(p, 166, 104, 134, 3, RED);
  status_[1] = text(p, "SEARCHING", 233, 119, &lv_font_montserrat_12, MUTED);
  const char* names[] = {"INTAKE °C", "MAP kPa", "BARO kPa", "THROTTLE %", "ECU VOLTS", "LOAD %"};
  for (int i = 0; i < 6; i++) {
    int x = i % 2 ? 317 : 149, y = 160 + (i / 2) * 85;
    text(p, names[i], x, y, &lv_font_montserrat_12, MUTED);
    extras_[i] = text(p, "--", x, y + 18, &lv_font_montserrat_32);
    // slim level bar under each value
    auto* bg = box(p, x - 44, y + 62, 88, 3, 0x181b21);
    lv_obj_set_style_radius(bg, 1, 0);
    extraBars_[i] = box(bg, 0, 0, 0, 3, WHITE);
    lv_obj_set_style_radius(extraBars_[i], 1, 0);
    if (i % 2 == 0 && i < 4)
      box(p, 104, y + 76, 258, 1, 0x22272d);
  }
  // ---- page 2: connection with link chain ----
  p = pages_[2];
  text(p, "GTI  /  CONNECTION", 233, 70, &lv_font_montserrat_20);
  box(p, 164, 105, 138, 3, RED);
  status_[2] = text(p, "SEARCHING", 233, 129, &lv_font_montserrat_16, RED);
  diag_ = text(p, "Waiting for iCar Pro 2S", 233, 263, &lv_font_montserrat_14, MUTED);
  lv_obj_set_style_text_line_space(diag_, 6, 0);
  // Link chain: PHONE · ESP32 · 2S · ECU
  const char* legs[] = {"PHONE", "ESP32", "2S", "ECU"};
  constexpr int cy = 190;
  constexpr int xs[] = {118, 194, 269, 348};
  for (int i = 0; i < 4; i++) {
    chainDot_[i] = box(p, xs[i] - 9, cy - 9, 18, 18, DIM);
    lv_obj_set_style_radius(chainDot_[i], LV_RADIUS_CIRCLE, 0);
    chainLbl_[i] = text(p, legs[i], xs[i], cy + 14, &lv_font_montserrat_12, MUTED);
    if (i) {
      auto* l = box(p, xs[i - 1] + 10, cy - 1, xs[i] - xs[i - 1] - 20, 2, DIM);
      chainLink_[i - 1] = l;
    }
  }
  retry_ = lv_button_create(p);
  lv_obj_set_pos(retry_, 137, 353);
  lv_obj_set_size(retry_, 192, 46);
  lv_obj_set_style_bg_color(retry_, color(RED), 0);
  lv_obj_set_style_radius(retry_, 8, 0);
  lv_obj_set_style_shadow_width(retry_, 0, 0);
  auto* label = lv_label_create(retry_);
  lv_label_set_text(label, "RECONNECT");
  lv_obj_center(label);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
  lv_obj_add_event_cb(retry_, retry, LV_EVENT_CLICKED, this);
  text(p, "READ ONLY  /  USB LOG", 233, 412, &lv_font_montserrat_12, MUTED);
  // Page dots + swipe nav handler
  for (int i = 0; i < 3; i++) {
    dots_[i] = box(root_, 210 + i * 19, 439, 8, 4, i == 0 ? RED : DIM);
    lv_obj_set_style_radius(dots_[i], 2, 0);
  }
  auto* nav = box(root_, 169, 424, 128, 42);
  lv_obj_set_style_bg_opa(nav, 0, 0);
  lv_obj_add_flag(nav, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(nav, touch, LV_EVENT_SHORT_CLICKED, this);
  if (demo_)
    text(root_, "DEMO", 233, 18, &lv_font_montserrat_12, RED);
  // Boot animation
  boot_ = box(root_, 0, 0, 466, 466);
  logo_ = box(boot_, 128, 181, 212, 85);
  lv_obj_set_style_bg_opa(logo_, 0, 0);
  logo(logo_, 0, 0, 1.22f, 4);
  bootLine_ = box(boot_, 133, 275, 0, 3, RED);
  bootCaption_ = text(boot_, "G O L F   V I", 233, 299, &lv_font_montserrat_14, MUTED);
  text(boot_, demo_ ? "DESIGN PREVIEW  /  DEMO" : "DRIVER COMPANION", 233, 367,
       &lv_font_montserrat_12, MUTED);
  page(0);
}
void Dashboard::page(int p) {
  page_ = (p % 3 + 3) % 3;
  for (int i = 0; i < 3; i++) {
    if (i == page_)
      lv_obj_remove_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
    else
      lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(dots_[i], color(i == page_ ? RED : DIM), 0);
  }
}
void Dashboard::touch(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (!self->bootDone_) return;
  int step = 1;
  if (lv_event_get_code(e) == LV_EVENT_GESTURE) {
    auto* d = lv_indev_active();
    if (!d) return;
    auto dir = lv_indev_get_gesture_dir(d);
    if (dir == LV_DIR_RIGHT) step = -1;
    else if (dir != LV_DIR_LEFT) return;
  }
  self->page(self->page_ + step);
}
void Dashboard::retry(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (self->retryFn_) self->retryFn_();
}
void Dashboard::renderArc(const gti::Metric& m, uint32_t bootMs) {
  // Snap to zero when invalid: no stale ghost number, no eased decay from last value.
  if (!m.valid) {
    rpmShown_ = 0;
    rpmTarget_ = 0;
    rpmValid_ = false;
    lv_arc_set_value(arc_, 0);
    lv_obj_set_style_arc_opa(arc_, 90, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(ring_, 0, LV_PART_INDICATOR);
    lv_label_set_text(rpm_, "--");
    lv_obj_set_style_text_color(rpm_, color(MUTED), 0);
    return;
  }
  // Fresh sample detected (target changed): reset timer so easing spans 100 ms.
  if (!rpmValid_ || std::abs(m.value - rpmTarget_) > 0.5) {
    rpmTarget_ = m.value;
    rpmTargetMs_ = bootMs;
  }
  rpmValid_ = true;
  // Ease toward target over ~140ms using exponential smoothing so we catch 100ms ticks
  // smoothly without overshoot. k dt/(dt+tau).
  double dt = bootMs > rpmTargetMs_ ? double(bootMs - rpmTargetMs_) : 0;
  double k = std::min(1.0, dt / 140.0);
  rpmShown_ = rpmShown_ + (rpmTarget_ - rpmShown_) * (0.35 + 0.65 * k);
  int displayed = int(rpmShown_ + 0.5);
  displayed = std::clamp(displayed, 0, 7999);
  lv_obj_set_style_arc_opa(arc_, 255, LV_PART_INDICATOR);
  lv_arc_set_value(arc_, std::min(displayed, 7000));
  uint32_t ac = WHITE;
  if (displayed >= 6000) ac = RED;
  else if (displayed >= 5000) ac = AMBER;
  lv_obj_set_style_arc_color(arc_, color(ac), LV_PART_INDICATOR);
  // Shift-light outer ring pulse: visible >= 6300, breathing at ~3 Hz using triangle wave.
  if (displayed >= 6300) {
    pulsePhase_ = (pulsePhase_ + 1) & 0xffff;
    uint32_t ph = bootMs % 333;
    uint32_t amp = ph < 166 ? ph : 333 - ph;        // 0..166
    uint32_t opa = 80 + amp;                         // 80..246
    lv_obj_set_style_arc_opa(ring_, uint8_t(std::min<uint32_t>(opa, 255)), LV_PART_INDICATOR);
  } else {
    lv_obj_set_style_arc_opa(ring_, 0, LV_PART_INDICATOR);
  }
  lv_obj_set_style_text_color(rpm_, color(WHITE), 0);
  char b[12];
  snprintf(b, sizeof(b), "%d", displayed);
  lv_label_set_text(rpm_, b);
}
void Dashboard::renderBoost(const gti::Snapshot& s, uint32_t bootMs) {
  constexpr int BAR_W = 276;
  constexpr double LO = -1.0, HI = 1.5;
  if (s.epoch != boostEpoch_) {
    boostEpoch_ = s.epoch;
    boostPeakValid_ = false;
    boostPeak_val_ = 0;
    boostInvalidSince_ = bootMs;
  }
  if (s.boost.valid) {
    boostInvalidSince_ = 0;
    double v = std::clamp(s.boost.value, LO, HI);
    int w = int((v - LO) / (HI - LO) * BAR_W + 0.5);
    lv_obj_set_width(boostFill_, std::max(2, w));
    uint32_t fc = v >= 1.2 ? RED : v >= 0.6 ? AMBER : v >= 0 ? WHITE : COLD;
    lv_obj_set_style_bg_color(boostFill_, color(fc), 0);
    // peak-hold: only grow upward from 0.
    if (!boostPeakValid_ || s.boost.value > boostPeak_val_) {
      boostPeak_val_ = s.boost.value;
      boostPeakValid_ = true;
    }
    char b[24];
    snprintf(b, sizeof(b), "%+.2f", s.boost.value);
    lv_label_set_text(boostNum_, b);
    lv_obj_set_style_text_color(boostNum_, color(WHITE), 0);
    lv_label_set_text(boostHint_, "bar");
  } else {
    if (!boostInvalidSince_) boostInvalidSince_ = bootMs;
    if (bootMs - boostInvalidSince_ > 10000) {
      boostPeakValid_ = false;
      boostPeak_val_ = 0;
    }
    lv_obj_set_width(boostFill_, 0);
    lv_label_set_text(boostNum_, "--");
    lv_obj_set_style_text_color(boostNum_, color(MUTED), 0);
    lv_label_set_text(boostHint_, hint(s.boost, "bar"));
  }
  if (boostPeakValid_) {
    double p = std::clamp(boostPeak_val_, LO, HI);
    int px = 95 + int((p - LO) / (HI - LO) * BAR_W + 0.5);
    boostPeakPts_[0].x = lv_value_precise_t(px);
    boostPeakPts_[1].x = lv_value_precise_t(px);
    lv_line_set_points(boostPeak_, boostPeakPts_, 2);
    lv_obj_remove_flag(boostPeak_, LV_OBJ_FLAG_HIDDEN);
    char b[24];
    snprintf(b, sizeof(b), "PEAK %+.2f", boostPeak_val_);
    lv_label_set_text(boostPeakLbl_, b);
    lv_obj_set_style_text_color(boostPeakLbl_, color(AMBER), 0);
  } else {
    lv_obj_add_flag(boostPeak_, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(boostPeakLbl_, "PEAK --");
    lv_obj_set_style_text_color(boostPeakLbl_, color(MUTED), 0);
  }
}
void Dashboard::renderThermal(const gti::Metric& m, lv_obj_t* num, lv_obj_t* unit,
                              lv_obj_t* hintLbl) {
  char b[16];
  if (m.valid) {
    snprintf(b, sizeof(b), "%.0f", m.value);
    lv_label_set_text(num, b);
    uint32_t c = thermalColor(m.value);
    lv_obj_set_style_text_color(num, color(c), 0);
    if (hintLbl && hintLbl != num) lv_label_set_text(hintLbl, "°C");
  } else {
    lv_label_set_text(num, "--");
    lv_obj_set_style_text_color(num, color(MUTED), 0);
    if (hintLbl && hintLbl != num) lv_label_set_text(hintLbl, hint(m, "°C"));
  }
  (void)unit;
}
void Dashboard::update(const gti::Snapshot& s, uint32_t bootMs) {
  if (bootMs < 2000) {
    bootDone_ = false;
    lv_obj_remove_flag(boot_, LV_OBJ_FLAG_HIDDEN);
    int a = std::clamp(int(bootMs) - 150, 0, 600) * 255 / 600;
    lv_obj_set_style_opa(logo_, a, 0);
    lv_obj_set_width(bootLine_, std::min<uint32_t>(200, bootMs * 200 / 1200));
    lv_obj_set_style_opa(bootCaption_, std::clamp(int(bootMs) - 800, 0, 400) * 255 / 400, 0);
  } else {
    bootDone_ = true;
    lv_obj_add_flag(boot_, LV_OBJ_FLAG_HIDDEN);
  }
  const bool stale = s.state == gti::State::Live && !s.metrics[gti::RPM].valid;
  const char* statusText = stale ? "DATA STALE" : gti::stateName(s.state);
  char state[64];
  snprintf(state, sizeof(state), "%s%s", demo_ ? "DEMO / " : "", statusText);
  for (auto* l : status_) {
    lv_label_set_text(l, state);
    lv_obj_set_style_text_color(l, color(s.state == gti::State::Live && !stale ? MUTED : RED), 0);
  }
  renderArc(s.metrics[gti::RPM], bootMs);
  renderThermal(s.metrics[gti::Oil], oil_, nullptr, oilHint_);
  renderBoost(s, bootMs);
  // Speed
  if (s.metrics[gti::Speed].valid) {
    char b[16];
    snprintf(b, sizeof(b), "%.0f", s.metrics[gti::Speed].value);
    lv_label_set_text(speed_, b);
    lv_obj_set_style_text_color(speed_, color(WHITE), 0);
  } else {
    lv_label_set_text(speed_, "--");
    lv_obj_set_style_text_color(speed_, color(MUTED), 0);
  }
  (void)speedUnit_;
  // Coolant with thermal palette.
  renderThermal(s.metrics[gti::Coolant], water_, nullptr, coolHint_);
  if (coolUnit_) {
    // Hint if invalid gets rendered inside the number, but keep coolant row label stable.
    lv_label_set_text(coolUnit_,
                      s.metrics[gti::Coolant].valid ? "°C  COOLANT" : hint(s.metrics[gti::Coolant], "°C  COOLANT"));
  }
  // Page 1 extras
  const gti::MetricId ids[] = {gti::Intake,   gti::MAP,     gti::Baro,
                               gti::Throttle, gti::Voltage, gti::Load};
  const double levelHi[] = {120, 250, 110, 100, 15, 100};
  const double levelLo[] = {-20, 20, 70, 0, 10, 0};
  for (int i = 0; i < 6; i++) {
    value(extras_[i], s.metrics[ids[i]], i == 4 ? 1 : 0);
    if (s.metrics[ids[i]].valid) {
      double v = s.metrics[ids[i]].value;
      double r = std::clamp((v - levelLo[i]) / (levelHi[i] - levelLo[i]), 0.0, 1.0);
      lv_obj_set_width(extraBars_[i], int(88 * r + 0.5));
      lv_obj_set_style_bg_color(extraBars_[i], color(WHITE), 0);
    } else {
      lv_obj_set_width(extraBars_[i], 0);
    }
  }
  // Link chain: PHONE · ESP32 · 2S · ECU
  // link 0 PHONE: companion.cpp owns; we only know BLE host is up when linked.
  // ESP32 is the device itself (always up).
  // 2S: snap.linked (iCar Pro 2S attached)
  // ECU: last value within 5 s
  bool legOk[4] = {true, true, s.linked, s.lastValue != 0 && s.now - s.lastValue < 5000};
  if (s.state == gti::State::Attention) { legOk[2] = legOk[3] = false; }
  for (int i = 0; i < 4; i++) {
    lv_obj_set_style_bg_color(chainDot_[i], color(legOk[i] ? WHITE : RED), 0);
    lv_obj_set_style_text_color(chainLbl_[i], color(legOk[i] ? WHITE : MUTED), 0);
  }
  for (int i = 0; i < 3; i++) {
    bool ok = legOk[i] && legOk[i + 1];
    lv_obj_set_style_bg_color(chainLink_[i], color(ok ? WHITE : DIM), 0);
  }
  char b[192];
  if (s.rssi == -127)
    snprintf(b, sizeof(b),
             "BLE %s  /  RSSI --\nResponses %lu  /  Timeouts %lu\n%s\nRecovery cycles %lu",
             s.linked ? "UP" : "DOWN", static_cast<unsigned long>(s.values),
             static_cast<unsigned long>(s.timeouts),
             s.lastValue ? "Data freshness monitored" : "Waiting for vehicle data",
             static_cast<unsigned long>(s.recoveries));
  else
    snprintf(b, sizeof(b),
             "RSSI %d dBm  /  Session %lu\nResponses %lu  /  Timeouts %lu\nLast value %llu s "
             "ago\nRecovery cycles %lu",
             s.rssi, static_cast<unsigned long>(s.epoch), static_cast<unsigned long>(s.values),
             static_cast<unsigned long>(s.timeouts),
             static_cast<unsigned long long>((s.now - s.lastValue) / 1000),
             static_cast<unsigned long>(s.recoveries));
  lv_label_set_text(diag_, b);
}
