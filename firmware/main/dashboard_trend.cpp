// Pages TREND (RPM + boost chart, 30 s rolling window) and PEAK (session maxima).
#include "dashboard_internal.hpp"
#include <cstring>
using namespace dash_ui;

namespace {
constexpr uint32_t TREND_SAMPLE_MS = 250;
constexpr uint32_t TREND_WINDOW_S  = 30;
constexpr uint32_t TREND_POINTS    = (TREND_WINDOW_S * 1000) / TREND_SAMPLE_MS;   // 120
// Chart Y axes: primary = RPM 0..8000 (int32 as RPM). Secondary = boost,
// stored as centi-bar (-100..+150) so it fits int32 w/o losing resolution.
constexpr int32_t BOOST_SCALE = 100;
}

void Dashboard::buildTrend() {
  auto* p = pages_[TREND];
  text(p, "GTI  /  TREND", 233, 60, &lv_font_montserrat_16);
  box(p, 198, 90, 70, 2, RED);
  chart_ = lv_chart_create(p);
  // Keep the chart inside the 466 round safe area (effective visible width ~ 380 px).
  lv_obj_set_pos(chart_, 84, 130);
  lv_obj_set_size(chart_, 298, 210);
  lv_chart_set_type(chart_, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(chart_, TREND_POINTS);
  lv_chart_set_axis_range(chart_, LV_CHART_AXIS_PRIMARY_Y, 0, 8000);
  lv_chart_set_axis_range(chart_, LV_CHART_AXIS_SECONDARY_Y, -BOOST_SCALE, int32_t(1.5 * BOOST_SCALE));
  lv_chart_set_div_line_count(chart_, 4, 4);
  lv_obj_set_style_bg_color(chart_, color(BG), 0);
  lv_obj_set_style_bg_opa(chart_, 255, 0);
  lv_obj_set_style_border_width(chart_, 0, 0);
  lv_obj_set_style_line_color(chart_, color(DIM), LV_PART_MAIN);
  lv_obj_set_style_line_width(chart_, 1, LV_PART_MAIN);
  // Hide data point markers (LVGL 9: size 0).
  lv_obj_set_style_width(chart_, 0, LV_PART_INDICATOR);
  lv_obj_set_style_height(chart_, 0, LV_PART_INDICATOR);
  chRpm_   = lv_chart_add_series(chart_, color(WHITE), LV_CHART_AXIS_PRIMARY_Y);
  chBoost_ = lv_chart_add_series(chart_, color(AMBER), LV_CHART_AXIS_SECONDARY_Y);
  // Seed with gaps so the chart doesn't draw a baseline before data arrives.
  for (uint32_t i = 0; i < TREND_POINTS; i++) {
    lv_chart_set_next_value(chart_, chRpm_,   LV_CHART_POINT_NONE);
    lv_chart_set_next_value(chart_, chBoost_, LV_CHART_POINT_NONE);
  }
  // Legend as two centred rows (clear from the circular mask).
  // Row 1: white swatch + text
  auto* r1Sw = box(p, 148, 360, 18, 3, WHITE);
  lv_obj_set_style_radius(r1Sw, 1, 0);
  (void)r1Sw;
  text(p, "RPM 0-8000", 230, 353, &lv_font_montserrat_12, WHITE);
  // Row 2: amber swatch + text
  auto* r2Sw = box(p, 148, 382, 18, 3, AMBER);
  lv_obj_set_style_radius(r2Sw, 1, 0);
  (void)r2Sw;
  text(p, "BOOST -1.0..+1.5", 242, 375, &lv_font_montserrat_12, AMBER);
  // Y-axis labels placed inside the chart edge so the glass doesn't crop them.
  text(p, "7k",   100, 124, &lv_font_montserrat_12, WHITE);
  text(p, "0",    100, 332, &lv_font_montserrat_12, WHITE);
  text(p, "+1.5", 370, 124, &lv_font_montserrat_12, AMBER);
  text(p, "-1.0", 370, 332, &lv_font_montserrat_12, AMBER);
}

void Dashboard::updateTrend(const gti::Snapshot& s, uint32_t bootMs) {
  if (bootMs - trendLastSample_ < TREND_SAMPLE_MS && trendLastSample_ != 0) return;
  trendLastSample_ = bootMs;
  const auto& r = s.metrics[gti::RPM];
  int32_t rv = r.valid ? std::clamp<int32_t>(int32_t(r.value + 0.5), 0, 8000)
                       : LV_CHART_POINT_NONE;
  int32_t bv;
  if (s.boost.valid) {
    double v = std::clamp(s.boost.value, -1.0, 1.5);
    bv = int32_t(v * BOOST_SCALE);
  } else {
    bv = LV_CHART_POINT_NONE;
  }
  lv_chart_set_next_value(chart_, chRpm_,   rv);
  lv_chart_set_next_value(chart_, chBoost_, bv);
}

// ----- PEAK page -----------------------------------------------------------
// 0 RPM, 1 Boost (bar), 2 Speed, 3 Oil, 4 Coolant, 5 Intake, 6 Voltage MIN
void Dashboard::buildPeak() {
  auto* p = pages_[PEAK];
  text(p, "GTI  /  SESSION PEAKS", 233, 60, &lv_font_montserrat_16);
  box(p, 162, 90, 142, 2, RED);
  const char* names[7] = {"RPM", "BOOST bar", "SPEED km/h", "OIL °C", "COOL °C", "INTAKE °C", "V MIN"};
  // Two-column grid (4 rows).
  for (int i = 0; i < 7; i++) {
    int col = i % 2;
    int row = i / 2;
    int x = col ? 310 : 156;
    int y = 118 + row * 68;
    peakLabel_[i] = text(p, names[i], x, y, &lv_font_montserrat_12, MUTED);
    peakVal_[i]   = text(p, "--",     x, y + 16, &lv_font_montserrat_32);
  }
  peakHint_ = text(p, "LONG-PRESS TO RESET", 233, 410, &lv_font_montserrat_12, MUTED);
  lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(p, peakLongCb, LV_EVENT_LONG_PRESSED, this);
}

namespace {
double peakSample(const gti::Snapshot& s, int i, bool& have) {
  switch (i) {
    case 0: have = s.metrics[gti::RPM].valid;     return s.metrics[gti::RPM].value;
    case 1: have = s.boost.valid;                 return s.boost.value;
    case 2: have = s.metrics[gti::Speed].valid;   return s.metrics[gti::Speed].value;
    case 3: have = s.metrics[gti::Oil].valid;     return s.metrics[gti::Oil].value;
    case 4: have = s.metrics[gti::Coolant].valid; return s.metrics[gti::Coolant].value;
    case 5: have = s.metrics[gti::Intake].valid;  return s.metrics[gti::Intake].value;
    case 6: have = s.metrics[gti::Voltage].valid; return s.metrics[gti::Voltage].value;
  }
  have = false; return 0;
}
inline bool isMin(int i) { return i == 6; }       // only Voltage is a minimum
inline int decimalsFor(int i) {
  return (i == 1 ? 2 : i == 6 ? 1 : 0);
}
}

void Dashboard::updatePeak(const gti::Snapshot& s, uint32_t /*bootMs*/) {
  if (s.epoch != peakEpoch_) {
    peakEpoch_ = s.epoch;
    resetPeaks(0);
  }
  for (int i = 0; i < 7; i++) {
    bool have = false;
    double v = peakSample(s, i, have);
    if (have) {
      if (!peakValHave_[i]) { peakVal_val_[i] = v; peakValHave_[i] = true; }
      else {
        if (isMin(i)) { if (v < peakVal_val_[i]) peakVal_val_[i] = v; }
        else           { if (v > peakVal_val_[i]) peakVal_val_[i] = v; }
      }
    }
    char buf[20];
    if (peakValHave_[i]) snprintf(buf, sizeof(buf), "%.*f", decimalsFor(i), peakVal_val_[i]);
    else                 snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(peakVal_[i], buf);
    lv_obj_set_style_text_color(peakVal_[i], color(peakValHave_[i] ? WHITE : MUTED), 0);
  }
  (void)peakHint_;
}
