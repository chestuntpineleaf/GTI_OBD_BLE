// Pages TELEMETRY (old page1 grid) and CONNECTION (old page2 link chain + diag).
#include "dashboard_internal.hpp"
using namespace dash_ui;

void Dashboard::buildTelemetry() {
  auto* p = pages_[TELEMETRY];
  text(p, "GTI  /  TELEMETRY", 233, 69, &lv_font_montserrat_20);
  box(p, 166, 104, 134, 3, RED);
  telStatus_ = text(p, "SEARCHING", 233, 119, &lv_font_montserrat_12, MUTED);
  const char* names[] = {"INTAKE °C", "MAP kPa", "BARO kPa", "THROTTLE %", "ECU VOLTS", "LOAD %"};
  for (int i = 0; i < 6; i++) {
    int x = i % 2 ? 317 : 149, y = 160 + (i / 2) * 85;
    text(p, names[i], x, y, &lv_font_montserrat_12, MUTED);
    extras_[i] = text(p, "--", x, y + 18, &lv_font_montserrat_32);
    auto* bg = box(p, x - 44, y + 62, 88, 3, 0x181b21);
    lv_obj_set_style_radius(bg, 1, 0);
    extraBars_[i] = box(bg, 0, 0, 0, 3, WHITE);
    lv_obj_set_style_radius(extraBars_[i], 1, 0);
    if (i % 2 == 0 && i < 4) box(p, 104, y + 76, 258, 1, 0x22272d);
  }
}

void Dashboard::updateTelemetry(const gti::Snapshot& s, uint32_t /*bootMs*/) {
  const bool stale = s.state == gti::State::Live && !s.metrics[gti::RPM].valid;
  const char* statusText = stale ? "DATA STALE" : gti::stateName(s.state);
  char state[64];
  snprintf(state, sizeof(state), "%s%s", demo_ ? "DEMO / " : "", statusText);
  lv_label_set_text(telStatus_, state);
  lv_obj_set_style_text_color(telStatus_,
                              color(s.state == gti::State::Live && !stale ? MUTED : RED), 0);
  const gti::MetricId ids[] = {gti::Intake,   gti::MAP,     gti::Baro,
                               gti::Throttle, gti::Voltage, gti::Load};
  const double levelHi[] = {120, 250, 110, 100, 15, 100};
  const double levelLo[] = {-20, 20,  70,  0,   10, 0};
  for (int i = 0; i < 6; i++) {
    setValueText(extras_[i], s.metrics[ids[i]], i == 4 ? 1 : 0);
    if (s.metrics[ids[i]].valid) {
      double v = s.metrics[ids[i]].value;
      double r = std::clamp((v - levelLo[i]) / (levelHi[i] - levelLo[i]), 0.0, 1.0);
      lv_obj_set_width(extraBars_[i], int(88 * r + 0.5));
      lv_obj_set_style_bg_color(extraBars_[i], color(WHITE), 0);
    } else {
      lv_obj_set_width(extraBars_[i], 0);
    }
  }
}

// ----- CONNECTION ---------------------------------------------------------
void Dashboard::buildConnection() {
  auto* p = pages_[CONNECTION];
  text(p, "GTI  /  CONNECTION", 233, 70, &lv_font_montserrat_20);
  box(p, 164, 105, 138, 3, RED);
  conStatus_ = text(p, "SEARCHING", 233, 129, &lv_font_montserrat_16, RED);
  diag_ = text(p, "Waiting for iCar Pro 2S", 233, 263, &lv_font_montserrat_14, MUTED);
  lv_obj_set_style_text_line_space(diag_, 6, 0);
  const char* legs[] = {"PHONE", "ESP32", "2S", "ECU"};
  constexpr int cy = 190;
  constexpr int xs[] = {118, 194, 269, 348};
  for (int i = 0; i < 4; i++) {
    chainDot_[i] = box(p, xs[i] - 9, cy - 9, 18, 18, DIM);
    lv_obj_set_style_radius(chainDot_[i], LV_RADIUS_CIRCLE, 0);
    chainLbl_[i] = text(p, legs[i], xs[i], cy + 14, &lv_font_montserrat_12, MUTED);
    if (i) {
      chainLink_[i - 1] = box(p, xs[i - 1] + 10, cy - 1, xs[i] - xs[i - 1] - 20, 2, DIM);
    }
  }
  retry_ = lv_button_create(p);
  lv_obj_set_pos(retry_, 137, 353);
  lv_obj_set_size(retry_, 192, 46);
  lv_obj_set_style_bg_color(retry_, color(RED), 0);
  lv_obj_set_style_radius(retry_, 8, 0);
  lv_obj_set_style_shadow_width(retry_, 0, 0);
  auto* label = lv_label_create(retry_);
  lv_label_set_text(label, "RECONNECT");
  lv_obj_center(label);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
  lv_obj_add_event_cb(retry_, retryCb, LV_EVENT_CLICKED, this);
  text(p, "READ ONLY  /  USB LOG", 233, 412, &lv_font_montserrat_12, MUTED);
}

void Dashboard::updateConnection(const gti::Snapshot& s, uint32_t /*bootMs*/) {
  const bool stale = s.state == gti::State::Live && !s.metrics[gti::RPM].valid;
  const char* statusText = stale ? "DATA STALE" : gti::stateName(s.state);
  char state[64];
  snprintf(state, sizeof(state), "%s%s", demo_ ? "DEMO / " : "", statusText);
  lv_label_set_text(conStatus_, state);
  bool legOk[4] = {true, true, s.linked, s.lastValue != 0 && s.now - s.lastValue < 5000};
  // Red only for a real fault (Attention); a hop that is still coming up stays dim.
  const bool fault = s.state == gti::State::Attention;
  if (fault) { legOk[2] = legOk[3] = false; }
  for (int i = 0; i < 4; i++) {
    lv_obj_set_style_bg_color(chainDot_[i], color(legOk[i] ? WHITE : fault && i >= 2 ? RED : DIM), 0);
    lv_obj_set_style_text_color(chainLbl_[i], color(legOk[i] ? WHITE : MUTED), 0);
  }
  for (int i = 0; i < 3; i++) {
    bool ok = legOk[i] && legOk[i + 1];
    lv_obj_set_style_bg_color(chainLink_[i], color(ok ? WHITE : DIM), 0);
  }
  char b[192];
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
