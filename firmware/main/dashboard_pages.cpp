// Page BOOST: one big boost dial (-1.0 .. 1.5 bar, filled from 0 bar), session MAX with a
// marker on the dial, and a small coolant gauge in the bottom opening. Long-press clears MAX.
#include "dashboard_internal.hpp"
using namespace dash_ui;

namespace {
constexpr double LO = -1.0, HI = 1.5;
constexpr int START = 135, SWEEP = 270;
inline double angleOf(double bar) { return START + SWEEP * std::clamp((bar - LO) / (HI - LO), 0.0, 1.0); }
}

void Dashboard::buildBoost() {
  auto* p = pages_[BOOST];
  auto* background = box(p, 0, 0, 466, 466);
  // Ticks every 0.25 bar, labels every 0.5 bar; 1.0 bar and above in red.
  for (int i = 0; i <= 10; i++) {
    double v = LO + i * 0.25, a = angleOf(v) * PI / 180;
    bool major = i % 2 == 0;
    float outer = 207, inner = major ? 191 : 199;
    bTicks_[i][0] = {lv_value_precise_t(233 + inner * cos(a)), lv_value_precise_t(233 + inner * sin(a))};
    bTicks_[i][1] = {lv_value_precise_t(233 + outer * cos(a)), lv_value_precise_t(233 + outer * sin(a))};
    auto* l = lv_line_create(background);
    lv_line_set_points(l, bTicks_[i], 2);
    lv_obj_set_style_line_width(l, major ? 3 : 1, 0);
    lv_obj_set_style_line_color(l, color(v >= 1.0 ? RED : v == 0 ? WHITE : major ? 0xa1a6ab : DIM), 0);
    if (major) {
      char b[8];
      snprintf(b, sizeof(b), v == 0 ? "0" : "%.1f", v);
      text(background, b, int(233 + 168 * cos(a)), int(222 + 168 * sin(a)), &lv_font_montserrat_20,
           v >= 1.0 ? RED : MUTED);
    }
  }
#if LV_USE_SNAPSHOT
  if (auto* cached = lv_snapshot_take(background, LV_COLOR_FORMAT_RGB565)) {
    auto* image = lv_image_create(p);
    lv_image_set_src(image, cached);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(image, 0);
    lv_obj_delete(background);
  }
#endif
  bArc_ = ring(p, 220, START, START + SWEEP, 5, TRACK);
  lv_obj_set_style_arc_width(bArc_, 9, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(bArc_, 0, LV_PART_INDICATOR);
  // MAX marker: a short white line across the track at the session maximum.
  bPeak_ = lv_line_create(p);
  lv_line_set_points(bPeak_, bPeakPts_, 2);
  lv_obj_set_style_line_width(bPeak_, 4, 0);
  lv_obj_set_style_line_color(bPeak_, color(WHITE), 0);
  lv_obj_add_flag(bPeak_, LV_OBJ_FLAG_HIDDEN);
  logo(p, 184, 72, 0.60f, 8, LOGO_DIAL);
  text(p, "B O O S T", 233, 114, &lv_font_montserrat_16, RED);
  // Big number in the RPM digit font. That font has only 0-9 and '-', so the decimal point is
  // a small square between an integer label and a fraction label, laid out by a flex row.
  bRow_ = lv_obj_create(p);
  lv_obj_remove_style_all(bRow_);
  lv_obj_set_size(bRow_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(bRow_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bRow_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_remove_flag(bRow_, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_align(bRow_, LV_ALIGN_TOP_MID, 0, 146);
  bInt_ = lv_label_create(bRow_);
  lv_obj_set_style_text_font(bInt_, &gti_digits_84, 0);
  lv_obj_set_style_text_color(bInt_, color(MUTED), 0);
  lv_label_set_text(bInt_, "--");
  bDot_ = box(bRow_, 0, 0, 12, 12, WHITE);
  lv_obj_set_style_margin_left(bDot_, 6, 0);
  lv_obj_set_style_margin_right(bDot_, 6, 0);
  lv_obj_set_style_margin_bottom(bDot_, 14, 0);
  bFrac_ = lv_label_create(bRow_);
  lv_obj_set_style_text_font(bFrac_, &gti_digits_84, 0);
  lv_obj_set_style_text_color(bFrac_, color(WHITE), 0);
  lv_label_set_text(bFrac_, "");
  text(p, "bar", 233, 238, &lv_font_montserrat_20, MUTED);
  bMax_ = text(p, "--  MAX", 233, 266, &lv_font_montserrat_24, MUTED);
  bHint_ = text(p, "", 233, 300, &lv_font_montserrat_16, MUTED);
  buildGap(p, coolGap_, true, "WATER °C");
  lv_obj_add_event_cb(p, peakLongCb, LV_EVENT_LONG_PRESSED, this);
}

void Dashboard::updateBoost(const gti::Snapshot& s, uint32_t) {
  char b[24];
  if (s.boost.valid) {
    // Fill runs from 0 bar to the value: clockwise for boost, counter-clockwise for vacuum.
    const int zeroA = int(angleOf(0) + 0.5), valA = int(angleOf(s.boost.value) + 0.5);
    if (valA == zeroA) setArcOpa(bArc_, 0);
    else {
      setArcOpa(bArc_, LV_OPA_COVER);
      if (valA > zeroA) lv_arc_set_angles(bArc_, zeroA, valA);
      else lv_arc_set_angles(bArc_, valA, zeroA);
    }
    setArcColor(bArc_, boostColor(s.boost.value));
    snprintf(b, sizeof(b), "%.2f", s.boost.value);
    char* dot = std::strchr(b, '.');
    if (dot) *dot = 0;
    setText(bInt_, b);
    setText(bFrac_, dot ? dot + 1 : "");
    setTextColor(bInt_, WHITE);
    setHidden(bDot_, !dot);
    setText(bHint_, s.boost.value < 0 ? "VACUUM" : "");
  } else {
    setArcOpa(bArc_, 0);
    setText(bInt_, "--");
    setText(bFrac_, "");
    setTextColor(bInt_, MUTED);
    setHidden(bDot_, true);
    setText(bHint_, s.boost.support == gti::Support::Unsupported ? "MAP NOT SUPPORTED" : hint(s.boost, ""));
  }
  if (boostPeakValid_) {
    const double a = angleOf(boostPeakVal_) * PI / 180;
    bPeakPts_[0] = {lv_value_precise_t(233 + 210 * cos(a)), lv_value_precise_t(233 + 210 * sin(a))};
    bPeakPts_[1] = {lv_value_precise_t(233 + 230 * cos(a)), lv_value_precise_t(233 + 230 * sin(a))};
    static double drawnAt = -99;
    if (drawnAt != boostPeakVal_) { lv_line_set_points(bPeak_, bPeakPts_, 2); drawnAt = boostPeakVal_; }
    setHidden(bPeak_, false);
    snprintf(b, sizeof(b), "%.2f  MAX", boostPeakVal_);
    setText(bMax_, b);
  } else {
    setHidden(bPeak_, true);
    setText(bMax_, "--  MAX");
  }
  // Small gauge: coolant 40..130 C.
  const auto& c = s.metrics[gti::Coolant];
  if (c.valid) {
    int lv = thermalLevel(0, c.value);
    snprintf(b, sizeof(b), "%.0f", c.value);
    renderGap(coolGap_, b, (c.value - 40) / 90.0, levelColor(lv), "WATER °C", lv > 0 ? levelColor(lv) : MUTED);
    setTextColor(coolGap_.value, levelColor(lv));
  } else {
    renderGap(coolGap_, "--", -1, WHITE, "WATER °C");
  }
}
