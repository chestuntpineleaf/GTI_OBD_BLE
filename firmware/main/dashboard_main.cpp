// Page RPM: tachometer (kept as designed) + speed + two small gauges in the dial's bottom
// opening: boost on the left, oil temperature on the right. If the car does not answer the
// oil temperature PID, the right gauge shows coolant instead and says so (WATER).
// Also owns the self-test sweep (cosmetic, driven by Dashboard::sweepActive_).
#include "dashboard_internal.hpp"
using namespace dash_ui;

static void drawTach(lv_obj_t* p, lv_obj_t*& arc_out, lv_obj_t*& ring_out,
                     lv_point_precise_t ticks[65][2]) {
  auto* background = box(p, 0, 0, 466, 466);
  auto* rim = box(background, 2, 2, 462, 462);
  lv_obj_set_style_radius(rim, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(rim, 1, 0);
  lv_obj_set_style_border_color(rim, color(0x1a1e23), 0);
  // Outer shift-light ring (hidden until >= 6300)
  ring_out = ring(p, 229, 135, 405, 6, BG, 0);
  lv_arc_set_value(ring_out, 1000);
  lv_obj_set_style_arc_color(ring_out, color(RED), LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(ring_out, 0, LV_PART_INDICATOR);
  // Main arc 0..8000 rpm
  arc_out = ring(p, 220, 135, 405, 5, TRACK);
  lv_arc_set_range(arc_out, 0, 8000);
  lv_obj_set_style_arc_width(arc_out, 7, LV_PART_INDICATOR);
  for (int i = 0; i <= 64; i++) {
    double a = (135 + i * 270.0 / 64) * PI / 180;
    bool major = i % 8 == 0;
    float outer = 207, inner = major ? 193 : 200;
    ticks[i][0] = {lv_value_precise_t(233 + inner * cos(a)), lv_value_precise_t(233 + inner * sin(a))};
    ticks[i][1] = {lv_value_precise_t(233 + outer * cos(a)), lv_value_precise_t(233 + outer * sin(a))};
    auto* l = lv_line_create(background);
    lv_line_set_points(l, ticks[i], 2);
    lv_obj_set_style_line_width(l, major ? 3 : 1, 0);
    lv_obj_set_style_line_color(l, color(i >= 48 ? RED : (major ? 0xa1a6ab : DIM)), 0);
    if (major) {
      char b[4];
      snprintf(b, sizeof(b), "%d", i / 8);
      text(background, b, int(233 + 176 * cos(a)), int(222 + 176 * sin(a)), &lv_font_montserrat_20,
           i >= 48 ? RED : MUTED);
    }
  }
#if LV_USE_SNAPSHOT
  // Flatten the static dial once; avoid repainting 65 vector tick objects on each RPM frame.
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

void Dashboard::buildRpm() {
  auto* p = pages_[RPM];
  drawTach(p, mainArc_, shiftRing_, ticks_);
  rpmNum_ = text(p, "--", 233, 143, &gti_digits_96);
  text(p, "RPM", 233, 225, &lv_font_montserrat_28, MUTED);
  speedNum_ = text(p, "--", 233, 270, &gti_digits_48);
  text(p, "km/h", 233, 313, &lv_font_montserrat_24, MUTED);
  buildGap(p, boostGap_, false, "BOOST");
  buildGap(p, oilGap_, true, "OIL °C");
}

// RPM arc + number: easing, colour thresholds, shift-light pulse, self-test sweep.
static void renderTach(const gti::Metric& m, uint32_t bootMs, lv_obj_t* arc, lv_obj_t* ring,
                       lv_obj_t* numLbl, double& shown, double& target, bool& validFlag,
                       uint32_t& targetMs, bool sweepActive, uint32_t sweepStart) {
  if (sweepActive) {
    // Cosmetic 0->8000->0 in 1.2 s; blank the number.
    uint32_t dt = bootMs - sweepStart;
    int v = dt < 600 ? int(dt * 8000 / 600) : dt < 1200 ? int((1200 - dt) * 8000 / 600) : 0;
    setArcOpa(arc, 255);
    lv_arc_set_value(arc, v);
    setArcColor(arc, v >= 6000 ? RED : v >= 5000 ? AMBER : WHITE);
    setArcOpa(ring, 0);
    setText(numLbl, "");
    return;
  }
  if (!m.valid) {
    shown = 0; target = 0; validFlag = false;
    lv_arc_set_value(arc, 0);
    setArcOpa(arc, 90);
    setArcOpa(ring, 0);
    setText(numLbl, "--");
    setTextColor(numLbl, MUTED);
    return;
  }
  if (!validFlag || std::abs(m.value - target) > 0.5) { target = m.value; targetMs = bootMs; }
  validFlag = true;
  double dt = bootMs > targetMs ? double(bootMs - targetMs) : 0;
  double k = std::min(1.0, dt / 140.0);
  shown = shown + (target - shown) * (0.35 + 0.65 * k);
  int displayed = std::clamp(int(shown + 0.5), 0, 8000);
  setArcOpa(arc, 255);
  lv_arc_set_value(arc, displayed);
  setArcColor(arc, displayed >= 6000 ? RED : displayed >= 5000 ? AMBER : WHITE);
  // Shift light: two-level blink (~3 Hz) instead of a per-frame fade of a 458 px ring.
  setArcOpa(ring, displayed >= 6300 ? ((bootMs % 333) < 166 ? 255 : 80) : 0);
  setTextColor(numLbl, WHITE);
  char b[12];
  // Round the shown number to 10 rpm: the label changes less often, the arc stays smooth.
  snprintf(b, sizeof(b), "%d", (displayed + 5) / 10 * 10);
  setText(numLbl, b);
}

void Dashboard::updateRpm(const gti::Snapshot& s, uint32_t bootMs) {
  renderTach(s.metrics[gti::RPM], bootMs, mainArc_, shiftRing_, rpmNum_, rpmShown_, rpmTarget_,
             rpmValid_, rpmTargetMs_, sweepActive_, sweepStartMs_);
  char b[24];
  const auto& sp = s.metrics[gti::Speed];
  if (sp.valid) snprintf(b, sizeof(b), "%.0f", sp.value); else snprintf(b, sizeof(b), "--");
  setText(speedNum_, b);
  setTextColor(speedNum_, sp.valid ? WHITE : MUTED);
  // Left gap: boost, -1.0 .. 1.5 bar.
  if (s.boost.valid) {
    snprintf(b, sizeof(b), "%.2f", s.boost.value);   // bar; a minus sign marks vacuum
    renderGap(boostGap_, b, (s.boost.value + 1.0) / 2.5, boostColor(s.boost.value), "BOOST");
  } else if (showAbsLoad(s)) {
    const double load = s.metrics[gti::AbsoluteLoad].value;
    snprintf(b, sizeof(b), "%.0f", load);
    renderGap(boostGap_, b, load / ABS_LOAD_SCALE, COLD, "LOAD %");
  } else {
    renderGap(boostGap_, "--", -1, WHITE, s.boost.support == gti::Support::Unsupported ? "NO MAP" : "BOOST");
  }
  // Right gap: oil 40..150 C; coolant when the car does not report oil temperature.
  const bool noOil = unavailable(s.metrics[gti::Oil]);
  const auto& t = s.metrics[noOil ? gti::Coolant : gti::Oil];
  const int ch = noOil ? 0 : 1;
  const char* label = noOil ? "WATER °C" : "OIL °C";
  if (t.valid) {
    int lv = thermalLevel(ch, t.value);
    snprintf(b, sizeof(b), "%.0f", t.value);
    renderGap(oilGap_, b, (t.value - 40) / 110.0, levelColor(lv), label, lv > 0 ? levelColor(lv) : MUTED);
    setTextColor(oilGap_.value, levelColor(lv));
  } else {
    renderGap(oilGap_, "--", -1, WHITE, label);
  }
}
