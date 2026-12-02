// Page 0 (MAIN): RPM arc + shift-light ring + slim boost bar + oil/coolant + speed.
// Also owns the self-test sweep (cosmetic, driven by Dashboard::sweepActive_).
#include "dashboard_internal.hpp"
using namespace dash_ui;

static void drawGauge(Dashboard* /*self*/, lv_obj_t* p, lv_obj_t*& arc_out,
                      lv_obj_t*& ring_out, lv_point_precise_t ticks[65][2]) {
  auto* background = box(p, 0, 0, 466, 466);
  auto* rim = box(background, 2, 2, 462, 462);
  lv_obj_set_style_radius(rim, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(rim, 1, 0);
  lv_obj_set_style_border_color(rim, color(0x1a1e23), 0);
  // Outer shift-light ring (hidden until >= 6300)
  ring_out = lv_arc_create(p);
  lv_obj_set_pos(ring_out, 4, 4);
  lv_obj_set_size(ring_out, 458, 458);
  lv_arc_set_bg_angles(ring_out, 135, 405);
  lv_arc_set_range(ring_out, 0, 100);
  lv_arc_set_value(ring_out, 100);
  lv_obj_remove_style(ring_out, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(ring_out, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(ring_out, color(BG), LV_PART_MAIN);
  lv_obj_set_style_arc_opa(ring_out, 0, LV_PART_MAIN);
  lv_obj_set_style_arc_color(ring_out, color(RED), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(ring_out, 6, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(ring_out, 0, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(ring_out, false, LV_PART_INDICATOR);
  // Main arc
  arc_out = lv_arc_create(p);
  lv_obj_set_pos(arc_out, 13, 13);
  lv_obj_set_size(arc_out, 440, 440);
  lv_arc_set_bg_angles(arc_out, 135, 405);
  lv_arc_set_range(arc_out, 0, 8000);
  lv_arc_set_value(arc_out, 0);
  lv_obj_remove_style(arc_out, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(arc_out, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(arc_out, color(0x181b21), LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc_out, 5, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc_out, color(WHITE), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc_out, 7, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(arc_out, false, LV_PART_INDICATOR);
  for (int i = 0; i <= 64; i++) {
    double a = (135 + i * 270.0 / 64) * 3.141592653589793 / 180;
    bool major = i % 8 == 0;
    float outer = 207, inner = major ? 193 : 200;
    ticks[i][0] = {lv_value_precise_t(233 + inner * cos(a)),
                   lv_value_precise_t(233 + inner * sin(a))};
    ticks[i][1] = {lv_value_precise_t(233 + outer * cos(a)),
                   lv_value_precise_t(233 + outer * sin(a))};
    auto* l = lv_line_create(background);
    lv_line_set_points(l, ticks[i], 2);
    lv_obj_set_style_line_width(l, major ? 3 : 1, 0);
    lv_obj_set_style_line_color(l, color(i >= 48 ? RED : (major ? 0xa1a6ab : DIM)), 0);
    if (major) {
      char b[4];
      snprintf(b, sizeof(b), "%d", i / 8);
      text(background, b, int(233 + 178 * cos(a)), int(224 + 178 * sin(a)), &lv_font_montserrat_16,
           i >= 48 ? RED : MUTED);
    }
  }
#if LV_USE_SNAPSHOT
  // Flatten the static dial once; avoid repainting 57 vector tick objects on each RPM frame.
  auto* cached = lv_snapshot_take(background, LV_COLOR_FORMAT_RGB565);
  if (cached) {
    auto* image = lv_image_create(p);
    lv_image_set_src(image, cached);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(image, 0);
    lv_obj_delete(background);
    // The image and its buffer live for the lifetime of this single dashboard.
  }
#endif
}

void Dashboard::buildMain() {
  auto* p = pages_[MAIN];
  drawGauge(this, p, mainArc_, shiftRing_, ticks_);
  logo(p, 184, 81, 0.60f, 0);
  statusMain_ = text(p, "SEARCHING", 233, 128, &lv_font_montserrat_12, MUTED);
  rpmNum_ = text(p, "--", 233, 147, &gti_digits_84);
  rpmLbl_ = text(p, "R P M", 233, 237, &lv_font_montserrat_12, MUTED);
  // Boost bar
  constexpr int BAR_X = 95, BAR_Y = 272, BAR_W = 276, BAR_H = 8;
  boostTrack_ = box(p, BAR_X, BAR_Y, BAR_W, BAR_H, 0x181b21);
  lv_obj_set_style_radius(boostTrack_, 3, 0);
  boostFill_ = box(boostTrack_, 0, 0, 0, BAR_H, RED);
  lv_obj_set_style_radius(boostFill_, 3, 0);
  auto* pk = lv_line_create(p);
  boostPeakPts_[0] = {lv_value_precise_t(BAR_X), lv_value_precise_t(BAR_Y - 3)};
  boostPeakPts_[1] = {lv_value_precise_t(BAR_X), lv_value_precise_t(BAR_Y + BAR_H + 3)};
  lv_line_set_points(pk, boostPeakPts_, 2);
  lv_obj_set_style_line_width(pk, 2, 0);
  lv_obj_set_style_line_color(pk, color(AMBER), 0);
  lv_obj_add_flag(pk, LV_OBJ_FLAG_HIDDEN);
  boostPeak_ = pk;
  text(p, "BOOST", 157, 287, &lv_font_montserrat_12, RED);
  text(p, "OIL TEMP", 309, 287, &lv_font_montserrat_12, RED);
  boostNumMain_ = text(p, "--", 157, 307, &lv_font_montserrat_32);
  oilMain_ = text(p, "--", 309, 307, &lv_font_montserrat_32);
  boostPeakLbl_ = text(p, "PEAK --", 157, 342, &lv_font_montserrat_12, AMBER);
  oilHintMain_ = text(p, "NOT VERIFIED", 309, 342, &lv_font_montserrat_12, MUTED);
  boostHintMain_ = text(p, "bar", 157, 357, &lv_font_montserrat_12, MUTED);
  box(p, 233, 288, 1, 68, 0x22272d);
  speedNum_ = text(p, "--", 160, 385, &lv_font_montserrat_20);
  speedLbl_ = text(p, "km/h", 160, 410, &lv_font_montserrat_12, MUTED);
  coolMain_ = text(p, "--", 305, 385, &lv_font_montserrat_20);
  coolHintMain_ = text(p, "°C  COOLANT", 305, 410, &lv_font_montserrat_12, MUTED);
}

// RPM arc + number: easing, colour thresholds, shift-light pulse, self-test sweep.
static void renderMainArc(Dashboard* self, const gti::Metric& m, uint32_t bootMs,
                          lv_obj_t* arc, lv_obj_t* ring, lv_obj_t* numLbl,
                          double& shown, double& target, bool& validFlag, uint32_t& targetMs,
                          bool sweepActive, uint32_t sweepStart) {
  (void)self;
  if (sweepActive) {
    // Cosmetic 0->8000->0 in 1.2 s; blank the number.
    uint32_t dt = bootMs - sweepStart;
    int v;
    if (dt < 600) v = int(dt * 8000 / 600);
    else if (dt < 1200) v = int((1200 - dt) * 8000 / 600);
    else v = 0;
    lv_obj_set_style_arc_opa(arc, 255, LV_PART_INDICATOR);
    lv_arc_set_value(arc, v);
    lv_obj_set_style_arc_color(arc, color(v >= 6000 ? RED : v >= 5000 ? AMBER : WHITE),
                                LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(ring, 0, LV_PART_INDICATOR);
    lv_label_set_text(numLbl, "");
    return;
  }
  if (!m.valid) {
    shown = 0; target = 0; validFlag = false;
    lv_arc_set_value(arc, 0);
    lv_obj_set_style_arc_opa(arc, 90, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(ring, 0, LV_PART_INDICATOR);
    lv_label_set_text(numLbl, "--");
    lv_obj_set_style_text_color(numLbl, color(MUTED), 0);
    return;
  }
  if (!validFlag || std::abs(m.value - target) > 0.5) {
    target = m.value; targetMs = bootMs;
  }
  validFlag = true;
  double dt = bootMs > targetMs ? double(bootMs - targetMs) : 0;
  double k = std::min(1.0, dt / 140.0);
  shown = shown + (target - shown) * (0.35 + 0.65 * k);
  int displayed = std::clamp(int(shown + 0.5), 0, 8000);
  lv_obj_set_style_arc_opa(arc, 255, LV_PART_INDICATOR);
  lv_arc_set_value(arc, std::min(displayed, 8000));
  uint32_t ac = WHITE;
  if (displayed >= 6000) ac = RED;
  else if (displayed >= 5000) ac = AMBER;
  lv_obj_set_style_arc_color(arc, color(ac), LV_PART_INDICATOR);
  if (displayed >= 6300) {
    uint32_t ph = bootMs % 333;
    uint32_t amp = ph < 166 ? ph : 333 - ph;
    uint32_t opa = 80 + amp;
    lv_obj_set_style_arc_opa(ring, uint8_t(std::min<uint32_t>(opa, 255)), LV_PART_INDICATOR);
  } else {
    lv_obj_set_style_arc_opa(ring, 0, LV_PART_INDICATOR);
  }
  lv_obj_set_style_text_color(numLbl, color(WHITE), 0);
  char b[12];
  snprintf(b, sizeof(b), "%d", displayed);
  lv_label_set_text(numLbl, b);
}

static void renderMainBoost(Dashboard* /*self*/, const gti::Snapshot& s, uint32_t /*bootMs*/,
                            lv_obj_t* fill, lv_obj_t* peak, lv_obj_t* num, lv_obj_t* lbl,
                            lv_obj_t* hintLbl, lv_point_precise_t pts[2],
                            double peakVal, bool peakValid) {
  constexpr int BAR_W = 276, BAR_X = 95;
  constexpr double LO = -1.0, HI = 1.5;
  if (s.boost.valid) {
    double v = std::clamp(s.boost.value, LO, HI);
    int w = int((v - LO) / (HI - LO) * BAR_W + 0.5);
    lv_obj_set_width(fill, std::max(2, w));
    uint32_t fc = v >= 1.2 ? RED : v >= 0.6 ? AMBER : v >= 0 ? WHITE : COLD;
    lv_obj_set_style_bg_color(fill, color(fc), 0);
    char b[24];
    snprintf(b, sizeof(b), "%+.2f", s.boost.value);
    lv_label_set_text(num, b);
    lv_obj_set_style_text_color(num, color(WHITE), 0);
    lv_label_set_text(hintLbl, "bar");
  } else {
    lv_obj_set_width(fill, 0);
    lv_label_set_text(num, "--");
    lv_obj_set_style_text_color(num, color(MUTED), 0);
    lv_label_set_text(hintLbl, hint(s.boost, "bar"));
  }
  if (peakValid) {
    double pv = std::clamp(peakVal, LO, HI);
    int px = BAR_X + int((pv - LO) / (HI - LO) * BAR_W + 0.5);
    pts[0].x = lv_value_precise_t(px);
    pts[1].x = lv_value_precise_t(px);
    lv_line_set_points(peak, pts, 2);
    lv_obj_remove_flag(peak, LV_OBJ_FLAG_HIDDEN);
    char b[24];
    snprintf(b, sizeof(b), "PEAK %+.2f", peakVal);
    lv_label_set_text(lbl, b);
    lv_obj_set_style_text_color(lbl, color(AMBER), 0);
  } else {
    lv_obj_add_flag(peak, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lbl, "PEAK --");
    lv_obj_set_style_text_color(lbl, color(MUTED), 0);
  }
}

void Dashboard::updateMain(const gti::Snapshot& s, uint32_t bootMs) {
  const bool stale = s.state == gti::State::Live && !s.metrics[gti::RPM].valid;
  const char* statusText = stale ? "DATA STALE" : gti::stateName(s.state);
  char buf[64];
  snprintf(buf, sizeof(buf), "%s%s", demo_ ? "DEMO / " : "", statusText);
  lv_label_set_text(statusMain_, buf);
  lv_obj_set_style_text_color(statusMain_, color(s.state == gti::State::Live && !stale ? MUTED : RED), 0);
  renderMainArc(this, s.metrics[gti::RPM], bootMs, mainArc_, shiftRing_, rpmNum_,
                rpmShown_, rpmTarget_, rpmValid_, rpmTargetMs_, sweepActive_, sweepStartMs_);
  // Oil / coolant: use hysteresis thermalLevel so the palette matches TEMP page.
  const auto& oi = s.metrics[gti::Oil];
  const auto& co = s.metrics[gti::Coolant];
  if (oi.valid) {
    int lv = thermalLevel(1, oi.value);
    char b[16]; snprintf(b, sizeof(b), "%.0f", oi.value);
    lv_label_set_text(oilMain_, b);
    lv_obj_set_style_text_color(oilMain_, color(levelColor(lv)), 0);
    lv_label_set_text(oilHintMain_, "°C");
    lv_obj_set_style_text_color(oilHintMain_, color(MUTED), 0);
  } else {
    lv_label_set_text(oilMain_, "--");
    lv_obj_set_style_text_color(oilMain_, color(MUTED), 0);
    lv_label_set_text(oilHintMain_, hint(oi, "°C"));
  }
  if (co.valid) {
    int lv = thermalLevel(0, co.value);
    char b[16]; snprintf(b, sizeof(b), "%.0f", co.value);
    lv_label_set_text(coolMain_, b);
    lv_obj_set_style_text_color(coolMain_, color(levelColor(lv)), 0);
    lv_label_set_text(coolHintMain_, "°C  COOLANT");
  } else {
    lv_label_set_text(coolMain_, "--");
    lv_obj_set_style_text_color(coolMain_, color(MUTED), 0);
    lv_label_set_text(coolHintMain_, hint(co, "°C  COOLANT"));
  }
  renderMainBoost(this, s, bootMs, boostFill_, boostPeak_, boostNumMain_, boostPeakLbl_,
                  boostHintMain_, boostPeakPts_, boostPeakVal_, boostPeakValid_);
  if (s.metrics[gti::Speed].valid) {
    char b[16]; snprintf(b, sizeof(b), "%.0f", s.metrics[gti::Speed].value);
    lv_label_set_text(speedNum_, b);
    lv_obj_set_style_text_color(speedNum_, color(WHITE), 0);
  } else {
    lv_label_set_text(speedNum_, "--");
    lv_obj_set_style_text_color(speedNum_, color(MUTED), 0);
  }
  (void)speedLbl_;
}
