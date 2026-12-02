// Dashboard core: page ring + nav + global effects + update dispatch + focusMask.
// Per-page build/update code lives in dashboard_main (RPM), dashboard_pages (BOOST),
// dashboard_info (QUAD, ARCS) and dashboard_tpms (TPMS). Shared helpers in dashboard_internal.hpp.
#include "dashboard_internal.hpp"
using namespace dash_ui;

void Dashboard::logo(lv_obj_t* p, int x, int y, float scale, int base) {
  // Original line-drawn, slanted GTI lettering; no downloaded brand artwork.
  static const float pts[4][12] = {{65, 7, 20, 7, 5, 60, 52, 60, 60, 34, 39, 34},
                                   {86, 7, 143, 7},
                                   {116, 7, 102, 60},
                                   {166, 7, 152, 60}};
  static const int lens[] = {6, 2, 2, 2};
  for (int i = 0; i < 4; i++) {
    auto* l = lv_line_create(p);
    for (int j = 0; j < lens[i]; j++)
      logoPoints_[base + i][j] = {lv_value_precise_t(pts[i][2 * j] * scale),
                                  lv_value_precise_t(pts[i][2 * j + 1] * scale)};
    lv_line_set_points(l, logoPoints_[base + i], lens[i]);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_line_width(l, std::max(2, int(11 * scale)), 0);
    lv_obj_set_style_line_color(l, color(WHITE), 0);
    lv_obj_set_style_line_rounded(l, false, 0);
  }
}

void Dashboard::buildBoot() {
  boot_ = box(root_, 0, 0, 466, 466);
  logo_ = box(boot_, 128, 181, 212, 85);
  lv_obj_set_style_bg_opa(logo_, 0, 0);
  logo(logo_, 0, 0, 1.22f, 4);
  bootLine_ = box(boot_, 133, 275, 0, 3, RED);
  bootCaption_ = text(boot_, "G O L F   V I", 233, 299, &lv_font_montserrat_14, MUTED);
  text(boot_, demo_ ? "DESIGN PREVIEW  /  DEMO" : "DRIVER COMPANION", 233, 367,
       &lv_font_montserrat_12, MUTED);
}

void Dashboard::buildOuterRing() {
  // Thin full-ring status indicator painted just inside the glass rim on every page.
  outerRing_ = ring(root_, 233, 0, 360, 3, BG, 0);
  lv_arc_set_value(outerRing_, 1000);
  lv_obj_set_style_arc_color(outerRing_, color(BLUE), LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(outerRing_, 0, LV_PART_INDICATOR);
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
  // Link problems are one short line above the page dots, on every page.
  alert_ = text(root_, "", 233, 398, &lv_font_montserrat_20, AMBER);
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
    // A tap retries the link when the engine gave up (Attention); otherwise does nothing.
    lv_obj_add_event_cb(pages_[i], tapCb, LV_EVENT_SHORT_CLICKED, this);
  }
  buildRpm();
  buildBoost();
  buildQuad();
  buildArcs();
  buildTpms();
  for (int i = 1; i < PAGE_COUNT; ++i) lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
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
  buildBoot();
  page(RPM);
}

void Dashboard::setDemo(bool enabled) {
  demo_ = enabled;
  setHidden(demoBadge_, !enabled);
}

void Dashboard::page(int p) {
  int newPage = (p % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT;
  if (newPage == page_) return;
  pageFrom_ = page_;
  pageDir_ = (newPage > page_) ? -1 : +1;  // left swipe = new page from right
  int diff = newPage - page_;               // wrap-around: smallest step picks direction
  if (diff > PAGE_COUNT / 2) pageDir_ = +1;
  if (diff < -PAGE_COUNT / 2) pageDir_ = -1;
  page_ = newPage;
  pageAnimStart_ = 0;
  for (int i = 0; i < PAGE_COUNT; i++) {
    lv_obj_set_pos(pages_[i], i == page_ ? (pageDir_ > 0 ? -466 : 466) : 0, 0);
    setOpa(pages_[i], LV_OPA_COVER);
    setHidden(pages_[i], !(i == page_ || i == pageFrom_));
    setBgColor(dots_[i], i == page_ ? RED : DIM);
  }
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
    int dx = point.x - touchStart_.x, dy = point.y - touchStart_.y;
    // Position based: a deliberate 32 px horizontal drag works even when slow.
    if (std::abs(dx) >= 32 && std::abs(dx) > std::abs(dy) * 3 / 2) {
      touchDown_ = false;
      lv_indev_wait_release(input_); // Suppress click/long press after a swipe.
      page(page_ + (dx < 0 ? 1 : -1));
      printf("GTI_UI swipe page=%d dx=%d dy=%d\n", page_, dx, dy);
    }
  }
  if (!down) touchDown_ = false;
  fingerDown_ = down;
}

void Dashboard::tapCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (!self->bootDone_ || self->lastState_ != gti::State::Attention || !self->retryFn_) return;
  puts("GTI_UI tap_retry");
  self->retryFn_();
}
void Dashboard::peakLongCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  self->resetPeaks(0);
}

uint32_t Dashboard::focusMask() const {
  using namespace gti;
  switch (page_) {
  case RPM:   return (1u<<gti::RPM)|(1u<<Speed)|(1u<<MAP)|(1u<<Baro)|(1u<<Oil)|(1u<<Coolant);
  case BOOST: return (1u<<MAP)|(1u<<Baro)|(1u<<Coolant);
  case QUAD:  return (1u<<Oil)|(1u<<Coolant)|(1u<<Intake)|(1u<<MAP)|(1u<<Baro)|(1u<<Voltage);
  case ARCS:  return (1u<<Throttle)|(1u<<PedalD)|(1u<<Load);
  case TPMS:
  default:    return 0;   // tyres come from BLE sensors, not OBD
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
  for (int i = 0; i < gti::MetricCount; i++)
    if ((m & (1u << i)) && !s.metrics[i].valid && !unavailable(s.metrics[i])) return true;
  return false;
}

// --- one status line for link problems --------------------------------------
void Dashboard::updateAlert(const gti::Snapshot& s, uint32_t) {
  const char* msg = "";
  uint32_t c = AMBER;
  switch (s.state) {
  case gti::State::Live:       msg = focusStale(s) ? "DATA STALE" : ""; break;
  case gti::State::Connecting: msg = "SEARCHING OBD"; break;
  case gti::State::WaitingECU: msg = "WAITING FOR ECU"; break;
  case gti::State::Recovering: msg = "RECONNECTING"; break;
  case gti::State::Paused:     msg = "PAUSED"; c = MUTED; break;
  case gti::State::Attention:  msg = "TAP TO RETRY"; c = RED; break;
  default:                     msg = "STOPPED"; c = MUTED; break;
  }
  setText(alert_, msg);
  setTextColor(alert_, c);
}

// --- outer status ring --------------------------------------------------------
void Dashboard::updateOuterRing(const gti::Snapshot& s, uint32_t bootMs) {
  // Red (Attention), amber (focused metric stale), blue breathing (connecting), off (Live).
  uint32_t rc = BLUE, opa = 0;
  if (s.state == gti::State::Attention) { rc = RED; opa = 230; }
  else if (s.state == gti::State::Connecting || s.state == gti::State::WaitingECU ||
           s.state == gti::State::Recovering) {
    // 1.8 s breathing, quantised to 8 steps so the full-screen ring repaints ~9 times/s, not every frame.
    uint32_t ph = bootMs % 1800, amp = ph < 900 ? ph : 1800 - ph;
    opa = 40 + (amp / 113) * 24;
  } else if (focusStale(s)) { rc = AMBER; opa = 170; }
  setArcColor(outerRing_, rc);
  setArcOpa(outerRing_, lv_opa_t(std::min<uint32_t>(opa, 230)));
}

// --- full-screen red edge flash at rev-limit ---------------------------------
void Dashboard::updateEdgeFlash(const gti::Snapshot& s, uint32_t bootMs) {
  const auto& r = s.metrics[gti::RPM];
  if (!r.valid || r.value < 6500) { setBorderOpa(edgeFlash_, 0); return; }
  // ~4.5 Hz on/off pulse: two levels only, so it repaints twice per cycle.
  setBorderOpa(edgeFlash_, (bootMs % 220) < 110 ? 220 : 90);
}

// --- ease-out slide between pages ---------------------------------------------
void Dashboard::updatePageAnim(uint32_t bootMs) {
  if (pageAnimStart_ == 0) {
    if (page_ != pageFrom_) pageAnimStart_ = bootMs;
    else return;
  }
  uint32_t dt = bootMs - pageAnimStart_;
  constexpr uint32_t DUR = 240;
  if (dt >= DUR) {
    lv_obj_set_pos(pages_[page_], 0, 0);
    if (pageFrom_ != page_) {
      setHidden(pages_[pageFrom_], true);
      lv_obj_set_pos(pages_[pageFrom_], 0, 0);
    }
    pageFrom_ = page_;
    pageAnimStart_ = 0;
    return;
  }
  double t = dt / double(DUR);
  double k = 1 - (1 - t) * (1 - t) * (1 - t);   // ease-out cubic
  int travel = int(466 * k);
  lv_obj_set_pos(pages_[page_], pageDir_ > 0 ? (-466 + travel) : (466 - travel), 0);
  lv_obj_set_pos(pages_[pageFrom_], pageDir_ > 0 ? travel : -travel, 0);
}

// --- top-level per-frame tick ------------------------------------------------
void Dashboard::update(const gti::Snapshot& s, uint32_t bootMs) {
  // Read device coordinates directly: widget hit-testing must not gate page navigation.
  pollInput();
  if (bootMs < 2000) {
    bootDone_ = false;
    setHidden(boot_, false);
    setOpa(logo_, lv_opa_t(std::clamp(int(bootMs) - 150, 0, 600) * 255 / 600));
    lv_obj_set_width(bootLine_, std::min<uint32_t>(200, bootMs * 200 / 1200));
    setOpa(bootCaption_, lv_opa_t(std::clamp(int(bootMs) - 800, 0, 400) * 255 / 400));
  } else {
    bootDone_ = true;
    setHidden(boot_, true);
  }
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
  auto visible = [this](int p) { return p == page_ || p == pageFrom_; };
  if (visible(RPM)) updateRpm(s, bootMs);
  if (visible(BOOST)) updateBoost(s, bootMs);
  if (visible(QUAD)) updateQuad(s, bootMs);
  if (visible(ARCS)) updateArcs(s, bootMs);
  if (visible(TPMS)) updateTpms(s, bootMs);
  updateAlert(s, bootMs);
  updateOuterRing(s, bootMs);
  updateEdgeFlash(s, bootMs);
  updatePageAnim(bootMs);
}
