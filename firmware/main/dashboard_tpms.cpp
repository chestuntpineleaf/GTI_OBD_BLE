// Page TPMS: four tyres around a line-drawn top view of the car.
// Standard OBD has no tyre pressure, and the Golf 6 system (where fitted) is either indirect
// (wheel speed only, no pressure values) or behind a VW-only module. Values here therefore come
// from external BLE TPMS sensors via Snapshot::tyres; without sensors the page says so.
#include "dashboard_internal.hpp"
using namespace dash_ui;

namespace {
constexpr double LOW_WARN = 1.9, LOW_ALARM = 1.6, HIGH_WARN = 3.2, HOT = 80;  // bar, C
struct WheelGeo { int cx, y, tx, ty; };
// Value position, and the tyre block on the car body.
constexpr WheelGeo WHEELS[4] = {{110, 146, 186, 168}, {356, 146, 270, 168},
                                {110, 252, 186, 268}, {356, 252, 270, 268}};
const char* const NAMES[4] = {"FL", "FR", "RL", "RR"};
uint32_t tyreLevel(const gti::Tyre& t) {
  const double bar = t.kpa / 100.0;
  if (bar < LOW_ALARM) return RED;
  if (bar < LOW_WARN || bar > HIGH_WARN || t.celsius > HOT) return AMBER;
  return WHITE;
}
}

void Dashboard::buildTpms() {
  auto* p = pages_[TPMS];
  text(p, "T P M S", 233, 66, &lv_font_montserrat_20);
  tpmsStatus_ = text(p, "NO SENSOR", 233, 94, &lv_font_montserrat_16, MUTED);
  // Car top view (own line drawing): body outline, glass, roof.
  auto* body = box(p, 196, 146, 74, 176, BG);
  lv_obj_set_style_radius(body, 30, 0);
  lv_obj_set_style_border_width(body, 2, 0);
  lv_obj_set_style_border_color(body, color(MUTED), 0);
  auto* glass = box(p, 206, 192, 54, 24, 0x111418);
  lv_obj_set_style_radius(glass, 6, 0);
  auto* roof = box(p, 208, 220, 50, 54, 0x0b0d10);
  lv_obj_set_style_radius(roof, 6, 0);
  lv_obj_set_style_border_width(roof, 1, 0);
  lv_obj_set_style_border_color(roof, color(DIM), 0);
  auto* rear = box(p, 210, 280, 46, 16, 0x111418);
  lv_obj_set_style_radius(rear, 5, 0);
  auto* stripe = box(p, 231, 152, 4, 34, RED);   // single GTI-red nose stripe
  lv_obj_set_style_radius(stripe, 2, 0);
  for (int i = 0; i < 4; i++) {
    const auto& g = WHEELS[i];
    wheel_[i].tyre = box(p, g.tx, g.ty, 10, 32, DIM);
    lv_obj_set_style_radius(wheel_[i].tyre, 3, 0);
    // Short leader line from the value toward the tyre.
    const bool left = i % 2 == 0;
    carPts_[i][0] = {lv_value_precise_t(left ? 156 : 310), lv_value_precise_t(g.ty + 16)};
    carPts_[i][1] = {lv_value_precise_t(left ? 180 : 286), lv_value_precise_t(g.ty + 16)};
    auto* l = lv_line_create(p);
    lv_line_set_points(l, carPts_[i], 2);
    lv_obj_set_style_line_width(l, 1, 0);
    lv_obj_set_style_line_color(l, color(DIM), 0);
    text(p, NAMES[i], g.cx, g.y - 22, &lv_font_montserrat_16, RED);
    wheel_[i].num = text(p, "--", g.cx, g.y, &lv_font_montserrat_48, MUTED);
    wheel_[i].sub = text(p, "bar", g.cx, g.y + 52, &lv_font_montserrat_16, MUTED);
  }
  tpmsHint_ = text(p, "NEEDS BLE TPMS SENSORS", 233, 346, &lv_font_montserrat_16, MUTED);
}

void Dashboard::updateTpms(const gti::Snapshot& s, uint32_t) {
  int bad = -1, live = 0;
  uint32_t worst = WHITE;
  for (int i = 0; i < 4; i++) {
    const auto& t = s.tyres[i];
    char b[24];
    if (t.valid) {
      live++;
      const uint32_t c = tyreLevel(t);
      if (c != WHITE && (worst == WHITE || c == RED)) { worst = c; bad = i; }
      snprintf(b, sizeof(b), "%.1f", t.kpa / 100.0);
      setText(wheel_[i].num, b);
      setTextColor(wheel_[i].num, c);
      snprintf(b, sizeof(b), "bar  %.0f°C", t.celsius);
      setText(wheel_[i].sub, b);
      setBgColor(wheel_[i].tyre, c == WHITE ? MUTED : c);
    } else {
      setText(wheel_[i].num, "--");
      setTextColor(wheel_[i].num, MUTED);
      setText(wheel_[i].sub, s.tyreSensors ? "NO SIGNAL" : "bar");
      setBgColor(wheel_[i].tyre, DIM);
    }
  }
  char st[24];
  if (!s.tyreSensors) { snprintf(st, sizeof(st), "NO SENSOR"); worst = MUTED; }
  else if (bad >= 0) snprintf(st, sizeof(st), "CHECK %s", NAMES[bad]);
  else if (live < 4) { snprintf(st, sizeof(st), "%d / 4 SENSORS", live); worst = MUTED; }
  else { snprintf(st, sizeof(st), "ALL GOOD"); worst = COLD; }
  setHidden(tpmsHint_, s.tyreSensors);
  setText(tpmsStatus_, st);
  setTextColor(tpmsStatus_, worst);
}
