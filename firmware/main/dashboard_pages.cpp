// Pages TEMP (三段式) and BOOST (big arc with fading peak marker).
#include "dashboard_internal.hpp"
using namespace dash_ui;

namespace {
// Per-band geometry on the TEMP page (three horizontal bands stacked inside the glass).
constexpr int BAND_Y[3] = {110, 215, 320};
constexpr int BAND_LBL_X = 125, BAND_NUM_X = 345;
constexpr int BAND_BAR_X = 108, BAND_BAR_Y_OFF = 54, BAND_BAR_W = 250, BAND_BAR_H = 4;
// Visible level bar range per band:
constexpr double BAND_LO[3] = { 20,  40,  0 };   // coolant / oil / intake
constexpr double BAND_HI[3] = {130, 150, 90 };

void placeTick(lv_obj_t* parent, int x, int y, int h, uint32_t clr, lv_point_precise_t pts[2]) {
  pts[0] = {lv_value_precise_t(x), lv_value_precise_t(y - h)};
  pts[1] = {lv_value_precise_t(x), lv_value_precise_t(y + h)};
  auto* l = lv_line_create(parent);
  lv_line_set_points(l, pts, 2);
  lv_obj_set_style_line_width(l, 2, 0);
  lv_obj_set_style_line_color(l, color(clr), 0);
}
} // namespace

void Dashboard::buildTemp() {
  auto* p = pages_[TEMP];
  text(p, "GTI  /  TEMPERATURE", 233, 65, &lv_font_montserrat_16);
  box(p, 180, 94, 106, 2, RED);
  const char* names[3] = {"COOLANT", "OIL", "INTAKE"};
  const char* units[3] = {"°C", "°C", "°C"};
  for (int i = 0; i < 3; i++) {
    band_[i].label = text(p, names[i], BAND_LBL_X, BAND_Y[i], &lv_font_montserrat_14, MUTED);
    band_[i].num   = text(p, "--", BAND_NUM_X, BAND_Y[i] - 6, &lv_font_montserrat_40);
    band_[i].unit  = text(p, units[i], BAND_NUM_X, BAND_Y[i] + 38, &lv_font_montserrat_12, MUTED);
    band_[i].hint  = text(p, "", BAND_LBL_X, BAND_Y[i] + 22, &lv_font_montserrat_12, MUTED);
    // level bar
    int y = BAND_Y[i] + BAND_BAR_Y_OFF;
    band_[i].track = box(p, BAND_BAR_X, y, BAND_BAR_W, BAND_BAR_H, 0x181b21);
    lv_obj_set_style_radius(band_[i].track, 2, 0);
    band_[i].fill = box(band_[i].track, 0, 0, 0, BAND_BAR_H, WHITE);
    lv_obj_set_style_radius(band_[i].fill, 2, 0);
    double tWarn = TH_WARN[i], tAlarm = TH_ALARM[i];
    double lo = BAND_LO[i], hi = BAND_HI[i];
    int wx = BAND_BAR_X + int((tWarn - lo) / (hi - lo) * BAND_BAR_W + 0.5);
    int ax = BAND_BAR_X + int((tAlarm - lo) / (hi - lo) * BAND_BAR_W + 0.5);
    placeTick(p, wx, y + BAND_BAR_H / 2, 5, AMBER, band_[i].wPts);
    placeTick(p, ax, y + BAND_BAR_H / 2, 5, RED,   band_[i].aPts);
  }
}

static int bandChannelFor(int i) { return i; }  // 0->coolant,1->oil,2->intake
static gti::MetricId bandMetricFor(int i) {
  switch (i) {
    case 0: return gti::Coolant;
    case 1: return gti::Oil;
    default: return gti::Intake;
  }
}

void Dashboard::updateTemp(const gti::Snapshot& s, uint32_t /*bootMs*/) {
  for (int i = 0; i < 3; i++) {
    const auto& m = s.metrics[bandMetricFor(i)];
    if (m.valid) {
      int lv = thermalLevel(bandChannelFor(i), m.value);
      char buf[16];
      snprintf(buf, sizeof(buf), "%.0f", m.value);
      lv_label_set_text(band_[i].num, buf);
      lv_obj_set_style_text_color(band_[i].num, color(levelColor(lv)), 0);
      lv_label_set_text(band_[i].hint,
                        lv == 2 ? "ALARM" : lv == 1 ? "HOT" : lv == -1 ? "COLD" : "NORMAL");
      lv_obj_set_style_text_color(band_[i].hint, color(levelColor(lv)), 0);
      double lo = BAND_LO[i], hi = BAND_HI[i];
      double r = std::clamp((m.value - lo) / (hi - lo), 0.0, 1.0);
      lv_obj_set_width(band_[i].fill, int(BAND_BAR_W * r + 0.5));
      lv_obj_set_style_bg_color(band_[i].fill, color(levelColor(lv)), 0);
    } else {
      lv_label_set_text(band_[i].num, "--");
      lv_obj_set_style_text_color(band_[i].num, color(MUTED), 0);
      lv_label_set_text(band_[i].hint, hint(m, ""));
      lv_obj_set_width(band_[i].fill, 0);
    }
  }
}

// ----- BOOST page -----------------------------------------------------------
void Dashboard::buildBoost() {
  auto* p = pages_[BOOST];
  // Title sits inside the arc: the arc's top edge (y = 73) would cross a title at the usual y = 62.
  text(p, "GTI  /  BOOST", 233, 118, &lv_font_montserrat_16);
  box(p, 198, 142, 70, 2, RED);
  bStatus_ = text(p, "", 233, 152, &lv_font_montserrat_12, MUTED);
  // Big 270 deg arc: use 0..2500 int range mapped from -1.0..1.5 bar (0.001 resolution).
  bArc_ = lv_arc_create(p);
  lv_obj_set_pos(bArc_, 33, 73);
  lv_obj_set_size(bArc_, 400, 400);
  lv_arc_set_bg_angles(bArc_, 135, 405);
  lv_arc_set_range(bArc_, 0, 2500);
  lv_arc_set_value(bArc_, 1000);     // center at 0 bar (=> 1000/2500)
  lv_obj_remove_style(bArc_, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(bArc_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(bArc_, color(0x181b21), LV_PART_MAIN);
  lv_obj_set_style_arc_width(bArc_, 10, LV_PART_MAIN);
  lv_obj_set_style_arc_color(bArc_, color(WHITE), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(bArc_, 12, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(bArc_, false, LV_PART_INDICATOR);
  // Zero-bar tick on the track (243 deg), so boost and vacuum read from a visible origin.
  {
    static lv_point_precise_t zeroTick[2];
    const double a = 243 * 3.141592653589793 / 180;
    zeroTick[0] = {lv_value_precise_t(233 + 186 * cos(a)), lv_value_precise_t(273 + 186 * sin(a))};
    zeroTick[1] = {lv_value_precise_t(233 + 210 * cos(a)), lv_value_precise_t(273 + 210 * sin(a))};
    auto* z = lv_line_create(p);
    lv_line_set_points(z, zeroTick, 2);
    lv_obj_set_style_line_width(z, 3, 0);
    lv_obj_set_style_line_color(z, color(WHITE), 0);
  }
  // Peak band drawn via the arc's BG part so the angles can be set directly and the
  // indicator stays unused (safer than crossing the 360 wraparound with the indicator).
  bPeakArc_ = lv_arc_create(p);
  lv_obj_set_pos(bPeakArc_, 27, 67);
  lv_obj_set_size(bPeakArc_, 412, 412);
  lv_arc_set_bg_angles(bPeakArc_, 135, 135);
  lv_obj_remove_style(bPeakArc_, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(bPeakArc_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(bPeakArc_, color(AMBER), LV_PART_MAIN);
  lv_obj_set_style_arc_width(bPeakArc_, 5, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(bPeakArc_, 0, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(bPeakArc_, false, LV_PART_MAIN);
  // Indicator not used; keep it transparent.
  lv_obj_set_style_arc_opa(bPeakArc_, 0, LV_PART_INDICATOR);
  // Use Montserrat 40 because gti_digits_84 only contains 0-9 and '-' (no '+' or '.').
  bNum_  = text(p, "--",   233, 207, &lv_font_montserrat_40);
  bUnit_ = text(p, "bar",  233, 265, &lv_font_montserrat_14, MUTED);
  bHint_ = text(p, "WAITING", 233, 288, &lv_font_montserrat_12, MUTED);
  bMap_  = text(p, "MAP --", 160, 316, &lv_font_montserrat_12, MUTED);
  bBaro_ = text(p, "BARO --", 306, 316, &lv_font_montserrat_12, MUTED);
}

namespace {
// Map -1..1.5 bar to arc value 0..2500.
inline int32_t boostArcVal(double bar) {
  double v = std::clamp(bar, -1.0, 1.5);
  return int32_t((v + 1.0) / 2.5 * 2500 + 0.5);
}
}

void Dashboard::updateBoost(const gti::Snapshot& s, uint32_t bootMs) {
  // trackBoost() owns the peak/drop state; here we only RENDER the arc + text.
  if (s.boost.valid) {
    // Indicator runs from 0 bar to the value: clockwise for boost, counter-clockwise for vacuum.
    const int32_t zeroA = 135 + 1000 * 270 / 2500, valA = 135 + boostArcVal(s.boost.value) * 270 / 2500;
    if (valA == zeroA) lv_obj_set_style_arc_opa(bArc_, 0, LV_PART_INDICATOR);
    else {
      lv_obj_set_style_arc_opa(bArc_, LV_OPA_COVER, LV_PART_INDICATOR);
      if (valA > zeroA) lv_arc_set_angles(bArc_, zeroA, valA);
      else lv_arc_set_angles(bArc_, valA, zeroA);
    }
    uint32_t clr = s.boost.value >= 1.2 ? RED
                   : s.boost.value >= 0.6 ? AMBER
                   : s.boost.value >= 0   ? WHITE
                   : COLD;
    lv_obj_set_style_arc_color(bArc_, color(clr), LV_PART_INDICATOR);
    char buf[16];
    snprintf(buf, sizeof(buf), "%+.2f", s.boost.value);
    lv_label_set_text(bNum_, buf);
    lv_obj_set_style_text_color(bNum_, color(WHITE), 0);
    lv_label_set_text(bHint_, "LIVE");
    lv_obj_set_style_text_color(bHint_, color(MUTED), 0);
  } else {
    lv_obj_set_style_arc_opa(bArc_, 0, LV_PART_INDICATOR);
    lv_label_set_text(bNum_, "--");
    lv_obj_set_style_text_color(bNum_, color(MUTED), 0);
    lv_label_set_text(bHint_, hint(s.boost, "bar"));
  }
  // Peak band (amber): angle range [cur..pk], fades out 5 s after boost drops.
  if (boostPeakValid_) {
    int32_t cur = s.boost.valid ? boostArcVal(s.boost.value) : 1000;
    int32_t pk = boostArcVal(boostPeakVal_);
    if (pk > cur + 10) {
      uint16_t startA = uint16_t(135 + cur * 270 / 2500);
      uint16_t endA   = uint16_t(135 + pk  * 270 / 2500);
      lv_arc_set_bg_angles(bPeakArc_, startA, endA);
      uint8_t opa = 230;
      if (boostPeakDropAt_) {
        uint32_t dt = bootMs - boostPeakDropAt_;
        if (dt >= 5000) opa = 0;
        else             opa = uint8_t(230 - dt * 230 / 5000);
      }
      lv_obj_set_style_arc_opa(bPeakArc_, opa, LV_PART_MAIN);
    } else {
      lv_obj_set_style_arc_opa(bPeakArc_, 0, LV_PART_MAIN);
    }
  } else {
    lv_obj_set_style_arc_opa(bPeakArc_, 0, LV_PART_MAIN);
  }
  (void)bUnit_;
  // MAP / BARO small text under arc.
  const auto& mp = s.metrics[gti::MAP];
  const auto& br = s.metrics[gti::Baro];
  char b[32];
  if (mp.valid) snprintf(b, sizeof(b), "MAP %.0f", mp.value); else snprintf(b, sizeof(b), "MAP --");
  lv_label_set_text(bMap_, b);
  lv_obj_set_style_text_color(bMap_, color(mp.valid ? WHITE : MUTED), 0);
  if (br.valid) snprintf(b, sizeof(b), "BARO %.0f", br.value); else snprintf(b, sizeof(b), "BARO --");
  lv_label_set_text(bBaro_, b);
  lv_obj_set_style_text_color(bBaro_, color(br.valid ? WHITE : MUTED), 0);
  // Page status line mirrors engine state so the user knows why the arc is dim.
  const char* st = gti::stateName(s.state);
  snprintf(b, sizeof(b), "%s%s", demo_ ? "DEMO / " : "", st);
  lv_label_set_text(bStatus_, b);
}
