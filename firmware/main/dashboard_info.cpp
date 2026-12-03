// Page QUAD: four cells (oil, coolant, intake, boost) + battery voltage, big numbers only.
// Page ARCS: three arc segments around the rim (throttle, pedal, engine load) split by a "Y".
#include "dashboard_internal.hpp"
using namespace dash_ui;

namespace {
struct CellGeo { int cx, y; const char* label; const char* unit; };
constexpr CellGeo CELLS[5] = {
  {148, 88, "OIL", "°C"}, {318, 88, "WATER", "°C"},
  {148, 210, "INTAKE", "°C"}, {318, 210, "BOOST", "bar"},
  {233, 336, "BATTERY", "V"},
};
}

void Dashboard::buildQuad() {
  auto* p = pages_[QUAD];
  box(p, 213, 66, 40, 3, RED);
  quadLines_[0][0] = {233, 88};  quadLines_[0][1] = {233, 308};
  quadLines_[1][0] = {52, 198};  quadLines_[1][1] = {414, 198};
  quadLines_[2][0] = {84, 322};  quadLines_[2][1] = {382, 322};
  for (auto& pts : quadLines_) {
    auto* l = lv_line_create(p);
    lv_line_set_points(l, pts, 2);
    lv_obj_set_style_line_width(l, 1, 0);
    lv_obj_set_style_line_color(l, color(LINE), 0);
  }
  for (int i = 0; i < 5; i++) {
    const auto& g = CELLS[i];
    cell_[i].label = text(p, g.label, g.cx, g.y, &lv_font_montserrat_24, RED);
    cell_[i].num = text(p, "--", g.cx, g.y + 34, &gti_digits_48, MUTED);
    cell_[i].unit = text(p, g.unit, g.cx, g.y + 74, &lv_font_montserrat_20, MUTED);
    // Keep every value/status inside its cell, including absent-PID and negative-boost text.
    for (auto* label : {cell_[i].label, cell_[i].num, cell_[i].unit}) {
      lv_obj_set_width(label, i == 4 ? 240 : 152);
      lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);
    }
  }
}

static void renderCell(Dashboard* self, lv_obj_t* num, lv_obj_t* unit, const gti::Metric& m,
                       int decimals, uint32_t c, const char* unitText) {
  (void)self;
  char b[16];
  if (m.valid) snprintf(b, sizeof(b), "%.*f", decimals, m.value); else snprintf(b, sizeof(b), "--");
  setText(num, b);
  setTextColor(num, m.valid ? c : MUTED);
  setText(unit, m.valid ? unitText : hint(m, unitText));
}

void Dashboard::updateQuad(const gti::Snapshot& s, uint32_t) {
  const gti::MetricId temps[3] = {gti::Oil, gti::Coolant, gti::Intake};
  const int channel[3] = {1, 0, 2};
  for (int i = 0; i < 3; i++) {
    const auto& m = s.metrics[temps[i]];
    uint32_t c = m.valid ? levelColor(thermalLevel(channel[i], m.value)) : MUTED;
    renderCell(this, cell_[i].num, cell_[i].unit, m, 0, c, "°C");
  }
  if (showAbsLoad(s)) {
    setText(cell_[3].label, "ABS LOAD");
    renderCell(this, cell_[3].num, cell_[3].unit, s.metrics[gti::AbsoluteLoad], 0, COLD, "%");
  } else {
    setText(cell_[3].label, "BOOST");
    renderCell(this, cell_[3].num, cell_[3].unit, s.boost, 2,
               s.boost.valid ? boostColor(s.boost.value) : MUTED, "bar");
  }
  const auto& v = s.metrics[gti::Voltage];
  uint32_t vc = !v.valid ? MUTED : (v.value < 12.2 || v.value > 15.2) ? AMBER : WHITE;
  renderCell(this, cell_[4].num, cell_[4].unit, v, 1, vc, "V");
}

// ---------------------------------------------------------------------------------------
namespace {
struct SegGeo { int a0, a1, cx, y; const char* label; uint32_t c; gti::MetricId id; };
// Upper left, upper right, bottom. All fill clockwise.
constexpr SegGeo SEGS[3] = {
  {165, 255, 140, 148, "THROTTLE", WHITE, gti::Throttle},
  {285, 375, 326, 148, "PEDAL", RED, gti::PedalD},
  {45, 135, 233, 290, "LOAD", COLD, gti::Load},
};
constexpr int Y_ARMS[3] = {270, 30, 150};
}

void Dashboard::buildArcs() {
  auto* p = pages_[ARCS];
  for (int i = 0; i < 3; i++) {
    const double a = Y_ARMS[i] * PI / 180;
    yLines_[i][0] = {lv_value_precise_t(233 + 46 * cos(a)), lv_value_precise_t(233 + 46 * sin(a))};
    yLines_[i][1] = {lv_value_precise_t(233 + 192 * cos(a)), lv_value_precise_t(233 + 192 * sin(a))};
    auto* l = lv_line_create(p);
    lv_line_set_points(l, yLines_[i], 2);
    lv_obj_set_style_line_width(l, 2, 0);
    lv_obj_set_style_line_color(l, color(LINE), 0);
  }
  auto* dot = box(p, 228, 228, 10, 10, RED);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  for (int i = 0; i < 3; i++) {
    const auto& g = SEGS[i];
    seg_[i].arc = ring(p, 212, g.a0, g.a1, 10, TRACK);
    lv_obj_set_style_arc_color(seg_[i].arc, color(g.c), LV_PART_INDICATOR);
    seg_[i].label = text(p, g.label, g.cx, g.y, &lv_font_montserrat_24, MUTED);
    seg_[i].num = text(p, "--", g.cx, g.y + 36, &gti_digits_48, MUTED);
  }
}

void Dashboard::updateArcs(const gti::Snapshot& s, uint32_t) {
  for (int i = 0; i < 3; i++) {
    const auto& g = SEGS[i];
    const auto& m = s.metrics[g.id];
    char b[16];
    if (m.valid) {
      snprintf(b, sizeof(b), "%.0f%%", m.value);
      setArcOpa(seg_[i].arc, LV_OPA_COVER);
      lv_arc_set_value(seg_[i].arc, arcValue(m.value, 0, 100));
      setText(seg_[i].label, g.label);
    } else {
      snprintf(b, sizeof(b), "--");
      setArcOpa(seg_[i].arc, 0);
      setText(seg_[i].label, unavailable(m) ? "NO STD PID" : g.label);
    }
    setText(seg_[i].num, b);
    setTextColor(seg_[i].num, m.valid ? WHITE : MUTED);
  }
}
