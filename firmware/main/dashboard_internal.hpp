#pragma once
// Private helpers shared by dashboard.cpp and its page implementation files.
#include "dashboard.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
LV_FONT_DECLARE(gti_digits_84);

namespace dash_ui {
// Palette (BG/text/muted/dim + accents).
inline constexpr uint32_t BG    = 0x040507;
inline constexpr uint32_t WHITE = 0xf4f5f5;
inline constexpr uint32_t MUTED = 0x858b91;
inline constexpr uint32_t DIM   = 0x34393f;
inline constexpr uint32_t RED   = 0xf33449;
inline constexpr uint32_t AMBER = 0xf2a63b;
inline constexpr uint32_t COLD  = 0x5fb8c7;
inline constexpr uint32_t BLUE  = 0x3a7bd5;

// Thermal thresholds: {cold_up, warn_up, alarm_up}.
// Hysteresis of 2 C applied in Dashboard::thermalLevel when a value falls through a boundary.
inline constexpr double TH_COLD[3]  = { 70,  70,  -273 };   // intake has no cold band
inline constexpr double TH_WARN[3]  = { 110, 125, 55 };
inline constexpr double TH_ALARM[3] = { 118, 135, 70 };

inline lv_color_t color(uint32_t c) { return lv_color_hex(c); }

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
  return o;
}
inline void setValueText(lv_obj_t* o, const gti::Metric& m, int decimals = 0) {
  char b[32];
  if (!m.valid) snprintf(b, sizeof(b), "--");
  else          snprintf(b, sizeof(b), "%.*f", decimals, m.value);
  lv_label_set_text(o, b);
  lv_obj_set_style_text_color(o, color(m.valid ? WHITE : MUTED), 0);
}
inline const char* hint(const gti::Metric& m, const char* unit) {
  if (m.valid) return unit;
  switch (m.support) {
  case gti::Support::Unsupported: return "NOT SUPPORTED";
  case gti::Support::Unknown:     return "NOT VERIFIED";
  case gti::Support::Suppressed:  return "NO RESPONSE";
  default:                         return "WAITING";
  }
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
} // namespace dash_ui
