#include "dashboard.hpp"
#include <cmath>
#include <cstdio>
#include <algorithm>
LV_FONT_DECLARE(gti_digits_84);
namespace {
constexpr uint32_t WHITE = 0xf4f5f5, MUTED = 0x858b91, DIM = 0x34393f, RED = 0xf33449,
                   BG = 0x040507;
lv_color_t color(uint32_t c) {
  return lv_color_hex(c);
}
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
  case gti::Support::Unsupported:
    return "NOT SUPPORTED";
  case gti::Support::Unknown:
    return "NOT VERIFIED";
  case gti::Support::Suppressed:
    return "NO RESPONSE";
  default:
    return "WAITING";
  }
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
  lv_obj_set_style_arc_color(arc_, color(RED), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc_, 5, LV_PART_INDICATOR);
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
  auto* p = pages_[0];
  gauge(p);
  logo(p, 184, 81, 0.60f, 0);
  status_[0] = text(p, "SEARCHING", 233, 128, &lv_font_montserrat_12, MUTED);
  rpm_ = text(p, "--", 233, 147, &gti_digits_84);
  text(p, "R P M", 233, 237, &lv_font_montserrat_12, MUTED);
  box(p, 114, 265, 238, 1, 0x22272d);
  text(p, "BOOST", 157, 282, &lv_font_montserrat_12, RED);
  text(p, "OIL TEMP", 309, 282, &lv_font_montserrat_12, RED);
  boost_ = text(p, "--", 157, 304, &lv_font_montserrat_40);
  oil_ = text(p, "--", 309, 304, &lv_font_montserrat_40);
  boostHint_ = text(p, "NOT VERIFIED", 157, 351, &lv_font_montserrat_12, MUTED);
  oilHint_ = text(p, "NOT VERIFIED", 309, 351, &lv_font_montserrat_12, MUTED);
  box(p, 233, 286, 1, 69, 0x22272d);
  speed_ = text(p, "-- km/h", 160, 386, &lv_font_montserrat_18);
  water_ = text(p, "-- °C", 305, 386, &lv_font_montserrat_18);
  text(p, "COOLANT", 305, 411, &lv_font_montserrat_12, MUTED);
  p = pages_[1];
  text(p, "GTI  /  TELEMETRY", 233, 69, &lv_font_montserrat_20);
  box(p, 166, 104, 134, 3, RED);
  status_[1] = text(p, "SEARCHING", 233, 119, &lv_font_montserrat_12, MUTED);
  const char* names[] = {"INTAKE °C", "MAP kPa", "BARO kPa", "THROTTLE %", "ECU VOLTS", "LOAD %"};
  for (int i = 0; i < 6; i++) {
    int x = i % 2 ? 317 : 149, y = 160 + (i / 2) * 79;
    text(p, names[i], x, y, &lv_font_montserrat_12, MUTED);
    extras_[i] = text(p, "--", x, y + 20, &lv_font_montserrat_32);
    if (i % 2 == 0 && i < 4)
      box(p, 104, y + 68, 258, 1, 0x22272d);
  }
  p = pages_[2];
  text(p, "GTI  /  CONNECTION", 233, 80, &lv_font_montserrat_20);
  box(p, 164, 115, 138, 3, RED);
  status_[2] = text(p, "SEARCHING", 233, 139, &lv_font_montserrat_16, RED);
  diag_ = text(p, "Waiting for iCar Pro 2S", 233, 185, &lv_font_montserrat_16, MUTED);
  lv_obj_set_style_text_line_space(diag_, 15, 0);
  retry_ = lv_button_create(p);
  lv_obj_set_pos(retry_, 137, 343);
  lv_obj_set_size(retry_, 192, 46);
  lv_obj_set_style_bg_color(retry_, color(RED), 0);
  lv_obj_set_style_radius(retry_, 8, 0);
  lv_obj_set_style_shadow_width(retry_, 0, 0);
  auto* label = lv_label_create(retry_);
  lv_label_set_text(label, "RECONNECT");
  lv_obj_center(label);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
  lv_obj_add_event_cb(retry_, retry, LV_EVENT_CLICKED, this);
  text(p, "READ ONLY  /  USB LOG", 233, 407, &lv_font_montserrat_12, MUTED);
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
  if (!self->bootDone_)
    return;
  int step = 1;
  if (lv_event_get_code(e) == LV_EVENT_GESTURE) {
    auto* d = lv_indev_active();
    if (!d)
      return;
    auto dir = lv_indev_get_gesture_dir(d);
    if (dir == LV_DIR_RIGHT)
      step = -1;
    else if (dir != LV_DIR_LEFT)
      return;
  }
  self->page(self->page_ + step);
}
void Dashboard::retry(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (self->retryFn_)
    self->retryFn_();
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
  const char* status = stale ? "DATA STALE" : gti::stateName(s.state);
  char state[64];
  snprintf(state, sizeof(state), "%s%s", demo_ ? "DEMO / " : "", status);
  for (auto* l : status_) {
    lv_label_set_text(l, state);
    lv_obj_set_style_text_color(l, color(s.state == gti::State::Live && !stale ? MUTED : RED), 0);
  }
  value(rpm_, s.metrics[gti::RPM]);
  value(oil_, s.metrics[gti::Oil]);
  value(boost_, s.boost, 2);
  lv_label_set_text(oilHint_, hint(s.metrics[gti::Oil], "°C"));
  lv_label_set_text(boostHint_, hint(s.boost, "bar"));
  lv_arc_set_value(arc_, s.metrics[gti::RPM].valid ? int(s.metrics[gti::RPM].value) : 0);
  char b[192];
  const auto& v = s.metrics[gti::Speed];
  snprintf(b, sizeof(b), v.valid ? "%.0f km/h" : "-- km/h", v.value);
  lv_label_set_text(speed_, b);
  const auto& w = s.metrics[gti::Coolant];
  snprintf(b, sizeof(b), w.valid ? "%.0f °C" : "-- °C", w.value);
  lv_label_set_text(water_, b);
  const gti::MetricId ids[] = {gti::Intake,   gti::MAP,     gti::Baro,
                               gti::Throttle, gti::Voltage, gti::Load};
  for (int i = 0; i < 6; i++)
    value(extras_[i], s.metrics[ids[i]], i == 4 ? 1 : 0);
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
