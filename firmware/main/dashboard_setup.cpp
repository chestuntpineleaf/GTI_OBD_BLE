// Page SETUP: small GTI mark, where the link stands (PHONE - ESP32 - 2S - ECU), RECONNECT,
// screen brightness, speaker volume (0 = off), firmware version.
// Data pages show no status text; this page explains what the outer ring colour means.
#include "dashboard_internal.hpp"
#include <cstdint>
using namespace dash_ui;

namespace {
constexpr int CHAIN_Y = 146;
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

// A "-  value  +" row: two buttons on fixed columns with the value and its caption between.
lv_obj_t* stepper(lv_obj_t* p, int y, const char* caption, lv_event_cb_t cb, void* self) {
  constexpr int W = 64, H = 44, LEFT_X = 126, RIGHT_X = 276;
  auto* minus = button(p, LEFT_X, y, W, H, TRACK, "-", &lv_font_montserrat_32);
  auto* plus = button(p, RIGHT_X, y, W, H, TRACK, "+", &lv_font_montserrat_32);
  lv_obj_set_user_data(minus, reinterpret_cast<void*>(intptr_t(-10)));
  lv_obj_set_user_data(plus, reinterpret_cast<void*>(intptr_t(10)));
  lv_obj_add_event_cb(minus, cb, LV_EVENT_SHORT_CLICKED, self);
  lv_obj_add_event_cb(plus, cb, LV_EVENT_SHORT_CLICKED, self);
  text(p, caption, 233, y + 26, &lv_font_montserrat_12, MUTED);
  return text(p, "", 233, y + 2, &lv_font_montserrat_20);
}
int stepOf(lv_event_t* e) {
  return int(reinterpret_cast<intptr_t>(
      lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e)))));
}
}

void Dashboard::buildSetup() {
  auto* p = pages_[SETUP];
  // Small red GTI lettering centred at the top, the same mark as the dial pages.
  logo(p, 195, 40, 0.45f, 12, LOGO_DIAL);
  text(p, "S E T U P", 233, 74, &lv_font_montserrat_14, MUTED);
  setState_ = text(p, "SEARCHING OBD", 233, 96, &lv_font_montserrat_24, AMBER);
  const char* legs[4] = {"PHONE", "ESP32", "2S", "ECU"};
  for (int i = 0; i < 4; i++) {
    if (i) chainLink_[i - 1] = box(p, CHAIN_X[i - 1] + 11, CHAIN_Y - 1, CHAIN_X[i] - CHAIN_X[i - 1] - 22, 3, DIM);
    chainDot_[i] = box(p, CHAIN_X[i] - 9, CHAIN_Y - 9, 18, 18, DIM);
    lv_obj_set_style_radius(chainDot_[i], LV_RADIUS_CIRCLE, 0);
    chainLbl_[i] = text(p, legs[i], CHAIN_X[i], CHAIN_Y + 14, &lv_font_montserrat_14, MUTED);
  }
  setDiag_ = text(p, "", 233, 190, &lv_font_montserrat_16, MUTED);
  lv_obj_set_style_text_line_space(setDiag_, 6, 0);
  auto* retry = button(p, 133, 242, 200, 46, RED, "RECONNECT", &lv_font_montserrat_20);
  lv_obj_add_event_cb(retry, retryCb, LV_EVENT_SHORT_CLICKED, this);
  brightLbl_ = stepper(p, 300, "BRIGHTNESS", brightCb, this);
  volLbl_ = stepper(p, 354, "VOLUME", volCb, this);
  char v[48];
  snprintf(v, sizeof(v), "FW %s  /  READ ONLY", GTI_FW_VERSION);
  text(p, v, 233, 408, &lv_font_montserrat_12, MUTED);
}

void Dashboard::retryCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (!self->bootDone_ || !self->retryFn_) return;
  puts("GTI_UI reconnect");
  self->retryFn_();
}

void Dashboard::brightCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  self->brightness_ = std::clamp(self->brightness_ + stepOf(e), 10, 100);
  if (self->brightFn_) self->brightFn_(self->brightness_);
  printf("GTI_UI brightness=%d\n", self->brightness_);
}

void Dashboard::setBrightness(int percent, void (*fn)(int)) {
  brightness_ = std::clamp(percent, 10, 100);
  brightFn_ = fn;
}

void Dashboard::volCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  self->volume_ = std::clamp(self->volume_ + stepOf(e), 0, 100);
  if (self->volFn_) self->volFn_(self->volume_);  // saves it and plays a short beep
  printf("GTI_UI volume=%d\n", self->volume_);
}

void Dashboard::setVolume(int percent, void (*fn)(int)) {
  volume_ = std::clamp(percent, 0, 100);
  volFn_ = fn;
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
  if (volume_ > 0) snprintf(b, sizeof(b), "%d%%", volume_);
  else snprintf(b, sizeof(b), "OFF");
  setText(volLbl_, b);
  setTextColor(volLbl_, volume_ > 0 ? WHITE : MUTED);
}
