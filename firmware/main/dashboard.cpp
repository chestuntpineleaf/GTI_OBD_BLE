// Dashboard core: page ring + nav + global effects + update dispatch + focusMask.
// Per-page build/update code lives in dashboard_main (RPM), dashboard_pages (BOOST),
// dashboard_info (QUAD, ARCS) and dashboard_tpms (TPMS). Shared helpers in dashboard_internal.hpp.
#include "dashboard_internal.hpp"
using namespace dash_ui;

void Dashboard::buildDialLogo() {
  // Original line-drawn, slanted GTI lettering; no downloaded brand artwork.
  dialLogo_ = box(root_, 180, 74, 106, 44);
  lv_obj_set_style_bg_opa(dialLogo_, LV_OPA_TRANSP, 0);
  static const float pts[4][12] = {{65, 7, 20, 7, 5, 60, 52, 60, 60, 34, 39, 34},
                                   {86, 7, 143, 7},
                                   {116, 7, 102, 60},
                                   {166, 7, 152, 60}};
  static const int lens[] = {6, 2, 2, 2};
  constexpr float scale = 0.60f;
  for (int i = 0; i < 4; i++) {
    auto* l = lv_line_create(dialLogo_);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    for (int j = 0; j < lens[i]; j++)
      logoPoints_[i][j] = {lv_value_precise_t(pts[i][2 * j] * scale),
                           lv_value_precise_t(pts[i][2 * j + 1] * scale)};
    lv_line_set_points(l, logoPoints_[i], lens[i]);
    lv_obj_set_style_line_width(l, 6, 0);
    lv_obj_set_style_line_color(l, color(LOGO_DIAL), 0);
    lv_obj_set_style_line_rounded(l, false, 0);
  }
}

namespace {
constexpr int RIM_CENTER = 233, RIM_WIDTH = 3;
}

void Dashboard::buildOuterRing() {
  outerRing_ = box(root_, 0, 0, 466, 466);
  lv_obj_set_style_bg_opa(outerRing_, LV_OPA_TRANSP, 0);
  for (int i = 0; i < 8; ++i) {
    auto& area = ringAreas_[i];
    lv_draw_arc_get_area(RIM_CENTER, RIM_CENTER, RIM_CENTER, i * 45, (i + 1) * 45,
                         RIM_WIDTH, false, &area);
    lv_area_increase(&area, 2, 2); // Include anti-aliased pixels at the edges.
  }
  lv_obj_add_event_cb(outerRing_, [](lv_event_t* e) {
    const auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = {RIM_CENTER, RIM_CENTER};
    arc.radius = RIM_CENTER;
    arc.width = RIM_WIDTH;
    arc.end_angle = 360;
    arc.color = color(self->ringColor_);
    arc.opa = self->ringOpacity_;
    lv_draw_arc(lv_event_get_layer(e), &arc);
  }, LV_EVENT_DRAW_MAIN, this);
  // Edge flash: full-screen transparent obj with a red border that pulses at rev-limit.
  edgeFlash_ = lv_obj_create(root_);
  lv_obj_remove_style_all(edgeFlash_);
  lv_obj_set_pos(edgeFlash_, 0, 0);
  lv_obj_set_size(edgeFlash_, 466, 466);
  lv_obj_set_style_radius(edgeFlash_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(edgeFlash_, 0, 0);
  lv_obj_set_style_border_width(edgeFlash_, 16, 0);
  lv_obj_set_style_border_color(edgeFlash_, color(RED), 0);
  lv_obj_set_style_border_opa(edgeFlash_, 0, 0);
  lv_obj_remove_flag(edgeFlash_, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
}

void Dashboard::create(bool demo, void (*retryFn)()) {
  demo_ = demo;
  retryFn_ = retryFn;
  root_ = lv_screen_active();
  lv_obj_set_style_bg_color(root_, color(BG), 0);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  for (int i = 0; i < PAGE_COUNT; i++) {
    pages_[i] = box(root_, 0, 0, 466, 466);
    lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_CLICKABLE);
    // LVGL otherwise bubbles gestures past the page to the screen.
    lv_obj_remove_flag(pages_[i], LV_OBJ_FLAG_GESTURE_BUBBLE);
  }
  buildRpm();
  buildBoost();
  buildQuad();
  buildArcs();
  // TPMS hidden until an external sensor is available.
  buildSetup();
  for (int i = 1; i < PAGE_COUNT; ++i) lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
  buildDialLogo();
  // Page dots; each has a larger invisible hit box that jumps straight to that page.
  constexpr int DOT_W = 10, DOT_GAP = 14, DOT_H = 3, STEP = DOT_W + DOT_GAP;
  const int startX = 233 - (PAGE_COUNT * DOT_W + (PAGE_COUNT - 1) * DOT_GAP) / 2;
  for (int i = 0; i < PAGE_COUNT; i++) {
    dots_[i] = box(root_, startX + i * STEP, 448, DOT_W, DOT_H, i == 0 ? RED : DIM);
    lv_obj_set_style_radius(dots_[i], 1, 0);
    auto* hit = box(root_, startX + i * STEP - 7, 426, 24, 36);
    lv_obj_set_style_bg_opa(hit, 0, 0);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, [](lv_event_t* e) {
      auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
      if (!self->bootDone_) return;
      const int first = 233 - (PAGE_COUNT * DOT_W + (PAGE_COUNT - 1) * DOT_GAP) / 2 - 7;
      int x = lv_obj_get_x(static_cast<lv_obj_t*>(lv_event_get_target(e)));
      self->page((x - first) / STEP);
      printf("GTI_UI selected page=%d\n", self->page_);
    }, LV_EVENT_SHORT_CLICKED, this);
  }
  demoBadge_ = text(root_, "DEMO", 233, 16, &lv_font_montserrat_16, RED);
  setHidden(demoBadge_, !demo_);
  buildOuterRing();
  voicePanel_ = box(root_, 112, 319, 242, 39, TRACK);
  lv_obj_set_style_radius(voicePanel_, 18, 0);
  lv_obj_set_style_border_color(voicePanel_, color(RED), 0);
  lv_obj_set_style_border_width(voicePanel_, 1, 0);
  voiceText_ = text(voicePanel_, "", 233, 7, &lv_font_montserrat_20, WHITE);
  setHidden(voicePanel_, true);
  facePanel_ = box(root_, 0, 0, 466, 466, 0x000000);
  for (auto& eye : eye_) eye = box(facePanel_, 0, 0, 1, 1, WHITE);
  faceImage_ = lv_image_create(facePanel_);
  lv_obj_center(faceImage_);
  setHidden(faceImage_, true);
  setHidden(facePanel_, true);
  thermalPanel_ = box(root_, 104, 365, 258, 38, TRACK);
  lv_obj_set_style_radius(thermalPanel_, 12, 0);
  thermalText_ = text(thermalPanel_, "", 233, 6, &lv_font_montserrat_20, WHITE);
  setHidden(thermalPanel_, true);
  buildBoot();
  page(RPM);
}

void Dashboard::setDemo(bool enabled) {
  demo_ = enabled;
  setHidden(demoBadge_, !enabled);
}

void Dashboard::setVoice(const char* status) {
  if (*status) {
    setText(voiceText_, status);
    const bool listening = std::strcmp(status, "LISTENING") == 0;
    setTextColor(voiceText_, listening ? COLD : WHITE);
  }
  setHidden(voicePanel_, !*status);
}

void Dashboard::page(int p) {
  const int newPage = (p % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT;
  if (newPage == page_) return;
  // Moving two 466×466 panels produced several slow full-screen refreshes per gesture.
  // Keep the chrome fixed and replace the panel in a single refresh.
  setHidden(pages_[page_], true);
  setBgColor(dots_[page_], DIM);
  page_ = newPage;
  setHidden(pages_[page_], false);
  setBgColor(dots_[page_], RED);
  setHidden(dialLogo_, page_ != RPM && page_ != BOOST);
}

int Dashboard::swipeDirection(int dx, int dy) {
  const int travel = std::abs(dx);
  if (travel < 25 || 3 * travel <= 4 * std::abs(dy)) return 0;
  return dx < 0 ? 1 : -1;
}

void Dashboard::attachInput(lv_indev_t* input) {
  input_ = input;
  if (input) lv_indev_add_event_cb(input, [](lv_event_t* e) {
    auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
    // Capture the first sample immediately, before a busy frame can move the finger.
    lv_indev_get_point(self->input_, &self->touchStart_);
    self->fingerDown_ = true;
    self->touchDown_ = self->bootDone_;
  }, LV_EVENT_PRESSED, this);
}

void Dashboard::pollInput() {
  if (!input_) return;
  const bool down = lv_indev_get_state(input_) == LV_INDEV_STATE_PRESSED;
  lv_point_t point{};
  lv_indev_get_point(input_, &point);
  if (down && !fingerDown_) {
    touchStart_ = point;
    touchDown_ = bootDone_;
  } else if (down && touchDown_) {
    const int dx = point.x - touchStart_.x, dy = point.y - touchStart_.y;
    if (const int step = swipeDirection(dx, dy)) {
      touchDown_ = false;
      lv_indev_wait_release(input_); // Suppress click/long press after a swipe.
      page(page_ + step);
      printf("GTI_UI swipe page=%d dx=%d dy=%d\n", page_, dx, dy);
    }
  }
  if (!down) touchDown_ = false;
  fingerDown_ = down;
}

void Dashboard::peakLongCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  self->resetPeaks(0);
}

uint32_t Dashboard::focusMask() const {
  using namespace gti;
  switch (page_) {
  case RPM:   return (1u<<gti::RPM)|(1u<<Speed)|(1u<<MAP)|(1u<<Baro)|(1u<<Oil)|(1u<<Coolant)|(1u<<AbsoluteLoad);
  case BOOST: return (1u<<MAP)|(1u<<Baro)|(1u<<Coolant)|(1u<<AbsoluteLoad);
  case QUAD:  return (1u<<Oil)|(1u<<Coolant)|(1u<<Intake)|(1u<<MAP)|(1u<<Baro)|(1u<<Voltage)|(1u<<AbsoluteLoad);
  case ARCS:  return (1u<<Throttle)|(1u<<PedalD)|(1u<<Load);
  case TPMS:              // tyres come from BLE sensors, not OBD
  case SETUP:
  default:    return 0;
  }
}

int Dashboard::thermalLevel(int ch, double v) {
  // Apply 2 C hysteresis: must drop below (threshold - 2) to leave a higher state.
  int cur = thermalState_[ch];
  int next = cur;
  constexpr double HYST = 2.0;
  double tCold = TH_COLD[ch], tWarn = TH_WARN[ch], tAlarm = TH_ALARM[ch];
  if (cur <= 0 && v >= tAlarm)        next = 2;
  else if (cur <= 0 && v >= tWarn)    next = 1;
  else if (cur >= 0 && v < tCold)     next = -1;
  else if (cur == 1 && v >= tAlarm)   next = 2;
  else if (cur == 1 && v < tWarn - HYST)   next = (v < tCold ? -1 : 0);
  else if (cur == 2 && v < tAlarm - HYST)  next = (v < tWarn - HYST ? (v < tCold ? -1 : 0) : 1);
  else if (cur == -1 && v >= tCold + HYST) next = v >= tAlarm ? 2 : v >= tWarn ? 1 : 0;
  thermalState_[ch] = next;
  return next;
}

// Single owner of the session boost MAX; BOOST and RPM pages only read it.
void Dashboard::trackBoost(const gti::Snapshot& s, uint32_t bootMs) {
  if (s.epoch != boostEpoch_) {
    boostEpoch_ = s.epoch;
    boostPeakValid_ = false;
    boostPeakVal_ = 0;
    boostInvalidSince_ = bootMs;
  }
  if (s.boost.valid) {
    boostInvalidSince_ = 0;
    if (!boostPeakValid_ || s.boost.value > boostPeakVal_) {
      boostPeakVal_ = s.boost.value;
      boostPeakValid_ = true;
    }
  } else if (!boostInvalidSince_) {
    boostInvalidSince_ = bootMs;
  }
}

void Dashboard::resetPeaks(uint32_t) {
  boostPeakValid_ = false;
  boostPeakVal_ = 0;
}

bool Dashboard::focusStale(const gti::Snapshot& s) const {
  if (s.state != gti::State::Live) return false;
  const uint32_t m = focusMask();
  for (int i = 0; i < gti::MetricCount; i++) {
    // Pressure and load are alternatives in these panels, not simultaneous requirements.
    if (s.boost.valid && i == gti::AbsoluteLoad) continue;
    if (showAbsLoad(s) && (i == gti::MAP || i == gti::Baro)) continue;
    if ((m & (1u << i)) && !s.metrics[i].valid && !unavailable(s.metrics[i])) return true;
  }
  return false;
}

// --- outer status ring --------------------------------------------------------
void Dashboard::updateOuterRing(const gti::Snapshot& s, uint32_t bootMs) {
  constexpr uint32_t HALF_CYCLE_MS = 1200;
  const uint32_t phase = bootMs % (2 * HALF_CYCLE_MS);
  // Use six brightness steps per half cycle to limit full-ring redraws.
  const uint32_t step = std::min(phase, 2 * HALF_CYCLE_MS - phase) / 200;
  uint32_t ringColor = AMBER;
  uint32_t opacity = 0;
  switch (s.state) {
    case gti::State::Live:
      if (focusStale(s)) {
        opacity = 170;
      } else {
        ringColor = RED;
        opacity = 42 + 15 * step;
      }
      break;
    case gti::State::Connecting:
    case gti::State::WaitingECU:
    case gti::State::Recovering:
      opacity = 38 + 22 * step;
      break;
    case gti::State::Attention:
      opacity = 195;
      break;
    default:
      break;
  }
  if (opacity == ringOpacity_ && (!opacity || ringColor == ringColor_)) return;
  ringColor_ = ringColor;
  ringOpacity_ = lv_opa_t(opacity);
  // Only these regions can change when the ring pulses. The middle of the dial stays cached.
  for (const auto& area : ringAreas_) lv_obj_invalidate_area(outerRing_, &area);
}

// --- full-screen red edge flash at rev-limit ---------------------------------
void Dashboard::updateEdgeFlash(const gti::Snapshot& s, uint32_t bootMs) {
  const auto& r = s.metrics[gti::RPM];
  if (!r.valid || r.value < 6500) { setBorderOpa(edgeFlash_, 0); return; }
  // ~4.5 Hz on/off pulse: two levels only, so it repaints twice per cycle.
  setBorderOpa(edgeFlash_, (bootMs % 220) < 110 ? 220 : 90);
}

// --- top-level per-frame tick ------------------------------------------------
void Dashboard::update(const gti::Snapshot& s, uint32_t bootMs) {
  // Read device coordinates directly: widget hit-testing must not gate page navigation.
  pollInput();
  updateBoot(bootMs);
  lastState_ = s.state;
  bool live = (s.state == gti::State::Live);
  if (s.epoch != lastEpochSeen_) {
    // New OBD connection: forget hysteresis states so an old alarm colour cannot stick.
    for (int& t : thermalState_) t = 0;
  }
  // Self-test sweep when a new link goes live, at most once per 10 s.
  if (live && (!wasLive_ || s.epoch != lastEpochSeen_) && (sweepStartMs_ == 0 || bootMs - sweepStartMs_ > 10000)) {
    sweepActive_ = true;
    sweepStartMs_ = bootMs ? bootMs : 1;
  }
  if (sweepActive_ && bootMs - sweepStartMs_ >= 1200) sweepActive_ = false;
  wasLive_ = live;
  lastEpochSeen_ = s.epoch;
  trackBoost(s, bootMs);
  switch (page_) {
    case RPM:   updateRpm(s, bootMs); break;
    case BOOST: updateBoost(s, bootMs); break;
    case QUAD:  updateQuad(s, bootMs); break;
    case ARCS:  updateArcs(s, bootMs); break;
    case SETUP: updateSetup(s, bootMs); break;
  }
  updateOuterRing(s, bootMs);
  updateEdgeFlash(s, bootMs);
}
