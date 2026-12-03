#pragma once
// Private helpers shared by dashboard.cpp and its page implementation files.
#include "dashboard.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
LV_FONT_DECLARE(gti_digits_84);
LV_FONT_DECLARE(gti_digits_96);
LV_FONT_DECLARE(gti_digits_48);
#ifndef GTI_FW_VERSION
#define GTI_FW_VERSION "0.5.0"
#endif

namespace dash_ui {
// Palette (BG/text/muted/dim + accents). Unchanged design language: black, white, GTI red.
inline constexpr uint32_t BG    = 0x040507;
inline constexpr uint32_t WHITE = 0xf4f5f5;
inline constexpr uint32_t MUTED = 0x858b91;
inline constexpr uint32_t DIM   = 0x34393f;
inline constexpr uint32_t TRACK = 0x181b21;
inline constexpr uint32_t LINE  = 0x22272d;
inline constexpr uint32_t RED   = 0xf33449;
inline constexpr uint32_t AMBER = 0xf2a63b;
inline constexpr uint32_t COLD  = 0x5fb8c7;
inline constexpr double PI = 3.141592653589793;
// GTI lettering: red on the dial pages, white on the boot screen (where it sits on a red line).
// Preview builds can override the dial colour to compare (-DGTI_LOGO_COLOR=0x...).
#ifndef GTI_LOGO_COLOR
#define GTI_LOGO_COLOR 0xf33449
#endif
inline constexpr uint32_t LOGO_DIAL = GTI_LOGO_COLOR;
inline constexpr uint32_t LOGO_BOOT = 0xf4f5f5;

// Thermal thresholds per channel {coolant, oil, intake}: {cold_up, warn_up, alarm_up}.
// Hysteresis of 2 C applied in Dashboard::thermalLevel when a value falls through a boundary.
inline constexpr double TH_COLD[3]  = { 70,  70,  -273 };   // intake has no cold band
inline constexpr double TH_WARN[3]  = { 110, 125, 55 };
inline constexpr double TH_ALARM[3] = { 118, 135, 70 };

inline lv_color_t color(uint32_t c) { return lv_color_hex(c); }

// ---- change-only setters --------------------------------------------------------------
// Any lv_obj_set_style_* call invalidates the WHOLE object, even when the value is the same
// (lv_obj_refresh_style). Several objects here are full-screen (outer ring, edge flash,
// 440 px arcs), so calling a setter every frame repainted the whole 466x466 panel each tick.
// These helpers read the current value first and only touch LVGL on a real change.
inline void setText(lv_obj_t* o, const char* s) {
  const char* cur = lv_label_get_text(o);
  if (!cur || std::strcmp(cur, s) != 0) lv_label_set_text(o, s);
}
inline void setTextColor(lv_obj_t* o, uint32_t c) {
  if (!lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), color(c)))
    lv_obj_set_style_text_color(o, color(c), 0);
}
inline void setBgColor(lv_obj_t* o, uint32_t c) {
  if (!lv_color_eq(lv_obj_get_style_bg_color(o, LV_PART_MAIN), color(c)))
    lv_obj_set_style_bg_color(o, color(c), 0);
}
inline void setArcColor(lv_obj_t* o, uint32_t c, lv_part_t part = LV_PART_INDICATOR) {
  if (!lv_color_eq(lv_obj_get_style_arc_color(o, part), color(c)))
    lv_obj_set_style_arc_color(o, color(c), part);
}
inline void setArcOpa(lv_obj_t* o, lv_opa_t v, lv_part_t part = LV_PART_INDICATOR) {
  if (lv_obj_get_style_arc_opa(o, part) != v) lv_obj_set_style_arc_opa(o, v, part);
}
inline void setArcAngles(lv_obj_t* o, int start, int end) {
  if (end > 360) end -= 360;
  if (lv_arc_get_angle_end(o) != end) lv_arc_set_end_angle(o, end);
  if (lv_arc_get_angle_start(o) != start) lv_arc_set_start_angle(o, start);
}
inline void setBorderOpa(lv_obj_t* o, lv_opa_t v) {
  if (lv_obj_get_style_border_opa(o, LV_PART_MAIN) != v) lv_obj_set_style_border_opa(o, v, 0);
}
inline void setOpa(lv_obj_t* o, lv_opa_t v) {
  if (lv_obj_get_style_opa(o, LV_PART_MAIN) != v) lv_obj_set_style_opa(o, v, 0);
}
inline void setHidden(lv_obj_t* o, bool hidden) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) return;
  if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

inline lv_obj_t* box(lv_obj_t* p, int x, int y, int w, int h, uint32_t c = BG) {
  auto* o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, color(c), 0);
  lv_obj_set_style_bg_opa(o, 255, 0);
  lv_obj_remove_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return o;
}
inline lv_obj_t* text(lv_obj_t* p, const char* s, int cx, int y, const lv_font_t* f,
                      uint32_t c = WHITE) {
  auto* o = lv_label_create(p);
  lv_obj_set_style_text_font(o, f, 0);
  lv_obj_set_style_text_color(o, color(c), 0);
  lv_label_set_text(o, s);
  lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(o, LV_SIZE_CONTENT);
  lv_obj_align(o, LV_ALIGN_TOP_MID, cx - 233, y);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}
// Concentric arc segment on the 466 px round panel (center 233,233).
inline lv_obj_t* ring(lv_obj_t* p, int radius, int a0, int a1, int width, uint32_t trackColor,
                      lv_opa_t trackOpa = LV_OPA_COVER) {
  auto* a = lv_arc_create(p);
  lv_obj_set_pos(a, 233 - radius, 233 - radius);
  lv_obj_set_size(a, radius * 2, radius * 2);
  lv_arc_set_bg_angles(a, a0, a1);
  lv_arc_set_range(a, 0, 1000);
  lv_arc_set_value(a, 0);
  lv_obj_remove_style(a, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(a, color(trackColor), LV_PART_MAIN);
  lv_obj_set_style_arc_opa(a, trackOpa, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, color(WHITE), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
  return a;
}
inline int ringX(double deg, double r) { return int(233 + r * std::cos(deg * PI / 180) + 0.5); }
inline int ringY(double deg, double r) { return int(233 + r * std::sin(deg * PI / 180) + 0.5); }
inline int arcValue(double v, double lo, double hi) {
  return int(std::clamp((v - lo) / (hi - lo), 0.0, 1.0) * 1000 + 0.5);
}

// ---- small gap gauges (the bottom opening of a 270 deg dial) ----------------------------
// Left side grows from the bottom toward 8 o'clock, right side toward 4 o'clock, so both
// read outward from the bottom centre. Kept clear of the page dots at the very bottom.
inline constexpr int GAP_R = 225, GAP_W = 5;
inline constexpr int GAP_L0 = 110, GAP_L1 = 134, GAP_R0 = 46, GAP_R1 = 70;
inline void buildGap(lv_obj_t* p, Dashboard::Gap& g, bool right, const char* label) {
  g.arc = ring(p, GAP_R, right ? GAP_R0 : GAP_L0, right ? GAP_R1 : GAP_L1, GAP_W, TRACK);
  if (right) lv_arc_set_mode(g.arc, LV_ARC_MODE_REVERSE);
  // Kept inward of the dial's end labels ("0" / "8", "-1.0" / "1.5") at about x 107 and 359.
  const int cx = right ? 294 : 172;
  g.value = text(p, "--", cx, 359, &gti_digits_48);
  g.label = text(p, label, cx, 396, &lv_font_montserrat_24, MUTED);
}
// fraction < 0 hides the fill. Text and colour only change when they differ.
inline void renderGap(Dashboard::Gap& g, const char* value, double fraction, uint32_t c,
                      const char* label, uint32_t labelColor = MUTED) {
  setText(g.value, value);
  setTextColor(g.value, fraction < 0 ? MUTED : WHITE);
  setText(g.label, label);
  setTextColor(g.label, labelColor);
  if (fraction < 0) setArcOpa(g.arc, 0);
  else {
    setArcOpa(g.arc, LV_OPA_COVER);
    setArcColor(g.arc, c);
    lv_arc_set_value(g.arc, int(std::clamp(fraction, 0.0, 1.0) * 1000 + 0.5));
  }
}

inline const char* hint(const gti::Metric& m, const char* unit) {
  if (m.valid) return unit;
  switch (m.support) {
  case gti::Support::Unsupported: return "NO STD PID";
  case gti::Support::Unknown:     return "UNVERIFIED";
  case gti::Support::Suppressed:  return "NO RESPONSE";
  default:                         return "WAITING";
  }
}
// The car said no, or stopped answering: a page may swap in another metric.
inline bool unavailable(const gti::Metric& m) {
  return m.support == gti::Support::Unsupported || m.support == gti::Support::Suppressed;
}
// Map a hysteresis level (-1 cold / 0 normal / 1 warn / 2 alarm) to the display color.
inline uint32_t levelColor(int level) {
  switch (level) {
    case -1: return COLD;
    case  1: return AMBER;
    case  2: return RED;
    default: return WHITE;
  }
}
// Normal boost reads white; amber and red only near and above the top of a stock tune.
inline uint32_t boostColor(double bar) {
  return bar >= 1.4 ? RED : bar >= 1.2 ? AMBER : bar >= 0 ? WHITE : COLD;
}

inline constexpr double ABS_LOAD_SCALE = 300.0;  // ISO absolute load can exceed 100% on turbo engines.
inline bool showAbsLoad(const gti::Snapshot& s) {
  return !s.boost.valid && s.metrics[gti::AbsoluteLoad].valid;
}
} // namespace dash_ui
