// Page SETUP: where the link stands (PHONE - ESP32 - 2S - ECU), RECONNECT, screen brightness.
// Data pages show no status text; this page explains what the outer ring colour means.
#include "dashboard_internal.hpp"
#include <cstdint>
using namespace dash_ui;

namespace {
constexpr int CHAIN_Y = 158;
constexpr int CHAIN_X[4] = {110, 192, 274, 356};
lv_obj_t* button(lv_obj_t* p, int x, int y, int w, int h, uint32_t bg, const char* label,
                 const lv_font_t* f) {
  auto* b = box(p, x, y, w, h, bg);
  lv_obj_set_style_radius(b, 12, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
  auto* t = lv_label_create(b);
  lv_obj_set_style_text_font(t, f, 0);
  lv_obj_set_style_text_color(t, color(WHITE), 0);
  lv_label_set_text(t, label);
  lv_obj_center(t);
  return b;
}
}

void Dashboard::buildSetup() {
  auto* p = pages_[SETUP];
  text(p, "GTI  /  SETUP", 233, 56, &lv_font_montserrat_20);
  box(p, 198, 86, 70, 3, RED);
  setState_ = text(p, "SEARCHING OBD", 233, 100, &lv_font_montserrat_24, AMBER);
  const char* legs[4] = {"PHONE", "ESP32", "2S", "ECU"};
  for (int i = 0; i < 4; i++) {
    if (i) chainLink_[i - 1] = box(p, CHAIN_X[i - 1] + 11, CHAIN_Y - 1, CHAIN_X[i] - CHAIN_X[i - 1] - 22, 3, DIM);
    chainDot_[i] = box(p, CHAIN_X[i] - 9, CHAIN_Y - 9, 18, 18, DIM);
    lv_obj_set_style_radius(chainDot_[i], LV_RADIUS_CIRCLE, 0);
    chainLbl_[i] = text(p, legs[i], CHAIN_X[i], CHAIN_Y + 14, &lv_font_montserrat_14, MUTED);
  }
  setDiag_ = text(p, "", 233, 202, &lv_font_montserrat_16, MUTED);
  lv_obj_set_style_text_line_space(setDiag_, 6, 0);
  auto* retry = button(p, 133, 254, 200, 52, RED, "RECONNECT", &lv_font_montserrat_20);
  lv_obj_add_event_cb(retry, retryCb, LV_EVENT_SHORT_CLICKED, this);
  auto* minus = button(p, 104, 324, 64, 50, TRACK, "-", &lv_font_montserrat_32);
  auto* plus = button(p, 298, 324, 64, 50, TRACK, "+", &lv_font_montserrat_32);
  lv_obj_set_user_data(minus, reinterpret_cast<void*>(intptr_t(-10)));
  lv_obj_set_user_data(plus, reinterpret_cast<void*>(intptr_t(10)));
  lv_obj_add_event_cb(minus, brightCb, LV_EVENT_SHORT_CLICKED, this);
  lv_obj_add_event_cb(plus, brightCb, LV_EVENT_SHORT_CLICKED, this);
  brightLbl_ = text(p, "", 233, 326, &lv_font_montserrat_20);
  text(p, "BRIGHTNESS", 233, 352, &lv_font_montserrat_12, MUTED);
  char v[48];
  snprintf(v, sizeof(v), "FW %s  /  READ ONLY", GTI_FW_VERSION);
  text(p, v, 233, 394, &lv_font_montserrat_14, MUTED);
}

void Dashboard::retryCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (!self->bootDone_ || !self->retryFn_) return;
  puts("GTI_UI reconnect");
  self->retryFn_();
}

void Dashboard::brightCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  const int step = int(reinterpret_cast<intptr_t>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e)))));
  self->brightness_ = std::clamp(self->brightness_ + step, 10, 100);
  if (self->brightFn_) self->brightFn_(self->brightness_);
  printf("GTI_UI brightness=%d\n", self->brightness_);
}

void Dashboard::setBrightness(int percent, void (*fn)(int)) {
  brightness_ = std::clamp(percent, 10, 100);
  brightFn_ = fn;
}

void Dashboard::updateSetup(const gti::Snapshot& s, uint32_t) {
  const char* state = "STOPPED";
  uint32_t c = MUTED;
  switch (s.state) {
  case gti::State::Live:       state = focusStale(s) ? "DATA STALE" : "LIVE"; c = focusStale(s) ? AMBER : COLD; break;
  case gti::State::Connecting: state = "SEARCHING OBD"; c = AMBER; break;
  case gti::State::WaitingECU: state = "WAITING FOR ECU"; c = AMBER; break;
  case gti::State::Recovering: state = "RECONNECTING"; c = AMBER; break;
  case gti::State::Paused:     state = "PAUSED"; break;
  case gti::State::Attention:  state = "RETRY FAILED"; c = RED; break;
  default: break;
  }
  setText(setState_, state);
  setTextColor(setState_, c);
  const bool fault = s.state == gti::State::Attention;
  const bool ok[4] = {phoneLinked_, true, s.linked && !fault,
                      !fault && s.lastValue != 0 && s.now - s.lastValue < 5000};
  for (int i = 0; i < 4; i++) {
    setBgColor(chainDot_[i], ok[i] ? WHITE : fault && i >= 2 ? RED : DIM);
    setTextColor(chainLbl_[i], ok[i] ? WHITE : MUTED);
    if (i) setBgColor(chainLink_[i - 1], ok[i - 1] && ok[i] ? WHITE : DIM);
  }
  char b[160];
  char rssi[16];
  if (s.rssi == -127) snprintf(rssi, sizeof(rssi), "--"); else snprintf(rssi, sizeof(rssi), "%d dBm", s.rssi);
  snprintf(b, sizeof(b), "RSSI %s  /  LINK %lu\nTIMEOUTS %lu  /  RECOVERIES %lu", rssi,
           static_cast<unsigned long>(s.epoch), static_cast<unsigned long>(s.timeouts),
           static_cast<unsigned long>(s.recoveries));
  setText(setDiag_, b);
  snprintf(b, sizeof(b), "%d%%", brightness_);
  setText(brightLbl_, b);
}
