// Dashboard core: page ring + nav + global effects + update dispatch + focusMask.
// Per-page build/update code lives in dashboard_main / dashboard_pages / dashboard_trend /
// dashboard_info. Shared helpers in dashboard_internal.hpp.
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
    lv_obj_set_style_line_width(l, int(11 * scale), 0);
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
  outerRing_ = lv_arc_create(root_);
  lv_obj_set_pos(outerRing_, 0, 0);
  lv_obj_set_size(outerRing_, 466, 466);
  lv_arc_set_bg_angles(outerRing_, 0, 360);
  lv_arc_set_range(outerRing_, 0, 100);
  lv_arc_set_value(outerRing_, 100);
  lv_obj_remove_style(outerRing_, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(outerRing_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(outerRing_, color(BG), LV_PART_MAIN);
  lv_obj_set_style_arc_opa(outerRing_, 0, LV_PART_MAIN);
  lv_obj_set_style_arc_color(outerRing_, color(BLUE), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(outerRing_, 3, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(outerRing_, 0, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(outerRing_, false, LV_PART_INDICATOR);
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
  buildMain();
  buildTemp();
  buildBoost();
  buildTrend();
  buildPeak();
  buildTelemetry();
  buildConnection();
  for (int i = 1; i < PAGE_COUNT; ++i) lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
  // Page dots (7 of them).
  constexpr int DOT_W = 10, DOT_GAP = 14, DOT_H = 3;
  int totalW = PAGE_COUNT * DOT_W + (PAGE_COUNT - 1) * DOT_GAP;
  int startX = 233 - totalW / 2;
  for (int i = 0; i < PAGE_COUNT; i++) {
    dots_[i] = box(root_, startX + i * (DOT_W + DOT_GAP), 448, DOT_W, DOT_H,
                   i == 0 ? RED : DIM);
    lv_obj_set_style_radius(dots_[i], 1, 0);
    auto* hit = box(root_, startX + i * (DOT_W + DOT_GAP) - 7, 426, 24, 36);
    lv_obj_set_style_bg_opa(hit, 0, 0);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, [](lv_event_t* e) {
      auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
      if (!self->bootDone_) return;
      int x = lv_obj_get_x(static_cast<lv_obj_t*>(lv_event_get_target(e)));
      const int first = 233 - (PAGE_COUNT * 24 - 14) / 2 - 7;
      self->page((x - first) / 24);
      printf("GTI_UI selected page=%d\n", self->page_);
    }, LV_EVENT_SHORT_CLICKED, this);
  }
  // Swipe nav strip (bottom).
  if (demo_) demoBadge_ = text(root_, "DEMO", 233, 18, &lv_font_montserrat_12, RED);
  buildOuterRing();
  buildBoot();
  page(MAIN);
}

void Dashboard::setDemo(bool enabled) {
  demo_ = enabled;
  if (!demoBadge_) demoBadge_ = text(root_, "DEMO", 233, 18, &lv_font_montserrat_12, RED);
  if (enabled) lv_obj_remove_flag(demoBadge_, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(demoBadge_, LV_OBJ_FLAG_HIDDEN);
}

void Dashboard::page(int p) {
  int newPage = (p % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT;
  if (newPage == page_) return;
  pageFrom_ = page_;
  pageDir_ = (newPage > page_) ? -1 : +1;  // left swipe = new page from right
  // Wrap-around: smallest step picks direction.
  int diff = newPage - page_;
  if (diff > PAGE_COUNT / 2) pageDir_ = +1;
  if (diff < -PAGE_COUNT / 2) pageDir_ = -1;
  page_ = newPage;
  pageAnimStart_ = 0;
  for (int i = 0; i < PAGE_COUNT; i++) {
    lv_obj_set_pos(pages_[i], i == page_ ? (pageDir_ > 0 ? -466 : 466) : 0, 0);
    lv_obj_set_style_opa(pages_[i], LV_OPA_COVER, 0);
    bool visible = (i == page_ || i == pageFrom_);
    if (visible) lv_obj_remove_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
    else         lv_obj_add_flag(pages_[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(dots_[i], color(i == page_ ? RED : DIM), 0);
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

void Dashboard::touchCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (!self->bootDone_) return;
  int step = 1;
  if (lv_event_get_code(e) == LV_EVENT_GESTURE) {
    auto* d = lv_indev_active();
    if (!d) return;
    auto dir = lv_indev_get_gesture_dir(d);
    if (dir == LV_DIR_RIGHT) step = -1;
    else if (dir != LV_DIR_LEFT) return;
  }
  self->page(self->page_ + step);
  printf("GTI_UI page=%d gesture=%d\n", self->page_, int(lv_event_get_code(e)));
}
void Dashboard::retryCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  if (self->retryFn_) self->retryFn_();
}
void Dashboard::peakLongCb(lv_event_t* e) {
  auto* self = static_cast<Dashboard*>(lv_event_get_user_data(e));
  self->resetPeaks(0);
}

uint32_t Dashboard::focusMask() const {
  using namespace gti;
  switch (page_) {
  case MAIN:
    return (1u<<RPM)|(1u<<Speed)|(1u<<MAP)|(1u<<Baro)|(1u<<Oil)|(1u<<Coolant);
  case TEMP:
    return (1u<<Coolant)|(1u<<Oil)|(1u<<Intake);
  case BOOST:
    return (1u<<MAP)|(1u<<Baro)|(1u<<RPM);
  case TREND:
    return (1u<<RPM)|(1u<<MAP)|(1u<<Baro);
  case PEAK:
    return (1u<<RPM)|(1u<<MAP)|(1u<<Baro)|(1u<<Speed)|(1u<<Oil)|(1u<<Coolant)|(1u<<Intake)|(1u<<Voltage);
  case TELEMETRY:
    return (1u<<Intake)|(1u<<MAP)|(1u<<Baro)|(1u<<Throttle)|(1u<<Voltage)|(1u<<Load);
  case CONNECTION:
  default:
    return 0;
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
  else if (cur == 1 && v < tWarn - HYST)   next = (v < tCold ? -1 : 0);
  else if (cur == 2 && v < tAlarm - HYST)  next = (v < tWarn - HYST ? (v < tCold ? -1 : 0) : 1);
  else if (cur == -1 && v >= tCold + HYST) next = 0;
  thermalState_[ch] = next;
  return next;
}

// Single owner of (boostEpoch_, boostPeakVal_, boostPeakValid_, boostPeakDropAt_,
// boostInvalidSince_). Both MAIN and BOOST pages just READ these values.
void Dashboard::trackBoost(const gti::Snapshot& s, uint32_t bootMs) {
  if (s.epoch != boostEpoch_) {
    boostEpoch_ = s.epoch;
    boostPeakValid_ = false;
    boostPeakVal_ = 0;
    boostPeakDropAt_ = 0;
    boostInvalidSince_ = bootMs;
  }
  if (s.boost.valid) {
    boostInvalidSince_ = 0;
    if (!boostPeakValid_ || s.boost.value > boostPeakVal_) {
      boostPeakVal_ = s.boost.value;
      boostPeakValid_ = true;
      boostPeakDropAt_ = 0;
    } else if (!boostPeakDropAt_ && s.boost.value < boostPeakVal_ - 0.02) {
      boostPeakDropAt_ = bootMs;
    }
  } else {
    if (!boostInvalidSince_) boostInvalidSince_ = bootMs;
    if (bootMs - boostInvalidSince_ > 10000) {
      boostPeakValid_ = false;
      boostPeakVal_ = 0;
      boostPeakDropAt_ = 0;
    }
  }
}

void Dashboard::resetPeaks(uint32_t) {
  for (int i = 0; i < 7; i++) {
    peakValHave_[i] = false;
    peakVal_val_[i] = 0;
  }
}

// --- outer status ring --------------------------------------------------------
void Dashboard::updateOuterRing(const gti::Snapshot& s, uint32_t bootMs) {
  // Decide ring state: red (Attention), amber (any focused metric stale), blue breathing
  // (connecting / recovering), or off (Live & fresh).
  uint32_t rc = BLUE;
  uint32_t opa = 0;
  bool breathe = false;
  bool stale = false;
  // 'stale' = any metric in focusMask() is invalid while Engine says Live.
  uint32_t m = focusMask();
  if (s.state == gti::State::Live) {
    for (int i = 0; i < gti::MetricCount; i++)
      if ((m & (1u << i)) && !s.metrics[i].valid) { stale = true; break; }
  }
  if (s.state == gti::State::Attention)                        { rc = RED;   opa = 230; }
  else if (s.state == gti::State::Connecting ||
           s.state == gti::State::WaitingECU ||
           s.state == gti::State::Recovering)                  { rc = BLUE;  breathe = true; }
  else if (stale)                                              { rc = AMBER; opa = 170; }
  else                                                          { opa = 0; }   // Live, all fresh
  if (breathe) {
    uint32_t ph = bootMs % 1800;
    uint32_t amp = ph < 900 ? ph : 1800 - ph;   // 0..900
    opa = 40 + amp / 4;                         // 40..264
    if (opa > 230) opa = 230;
  }
  lv_obj_set_style_arc_color(outerRing_, color(rc), LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(outerRing_, uint8_t(opa), LV_PART_INDICATOR);
}

// --- full-screen red edge flash at rev-limit ---------------------------------
void Dashboard::updateEdgeFlash(const gti::Snapshot& s, uint32_t bootMs) {
  const auto& r = s.metrics[gti::RPM];
  if (!r.valid || r.value < 6500) {
    lv_obj_set_style_border_opa(edgeFlash_, 0, 0);
    return;
  }
  uint32_t ph = bootMs % 220;     // ~4.5 Hz pulse
  uint32_t amp = ph < 110 ? ph : 220 - ph;   // 0..110
  uint32_t opa = 110 + amp;        // 110..220
  lv_obj_set_style_border_opa(edgeFlash_, uint8_t(opa), 0);
}

// --- 180 ms ease-out slide + fade between pages ------------------------------
void Dashboard::updatePageAnim(uint32_t bootMs) {
  if (pageAnimStart_ == 0) {
    // Lazily start when a switch was requested (page_ != pageFrom_ and no anim).
    if (page_ != pageFrom_) pageAnimStart_ = bootMs;
    else return;
  }
  uint32_t dt = bootMs - pageAnimStart_;
  constexpr uint32_t DUR = 240;
  if (dt >= DUR) {
    // End of anim: parked.
    lv_obj_set_pos(pages_[page_], 0, 0);
    lv_obj_set_style_opa(pages_[page_], 255, 0);
    if (pageFrom_ != page_) {
      lv_obj_add_flag(pages_[pageFrom_], LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(pages_[pageFrom_], 0, 0);
      lv_obj_set_style_opa(pages_[pageFrom_], 255, 0);
    }
    pageFrom_ = page_;
    pageAnimStart_ = 0;
    return;
  }
  // Ease-out cubic.
  double t = dt / double(DUR);
  double k = 1 - (1 - t) * (1 - t) * (1 - t);
  int travel = int(466 * k);
  int toPos  = pageDir_ > 0 ? (-466 + travel) : (466 - travel);     // new page
  int fromPos = pageDir_ > 0 ? travel : -travel;                     // old page
  lv_obj_set_pos(pages_[page_], toPos, 0);
  lv_obj_set_pos(pages_[pageFrom_], fromPos, 0);
  // Opaque sliding avoids two full-screen alpha layers and a black dip mid-swipe.
}

// --- top-level per-frame tick ------------------------------------------------
void Dashboard::update(const gti::Snapshot& s, uint32_t bootMs) {
  // Read device coordinates directly: widget hit-testing must not gate page navigation.
  // LVGL 9 does not forward PRESSING to indev event callbacks.
  pollInput();
  if (bootMs < 2000) {
    bootDone_ = false;
    lv_obj_remove_flag(boot_, LV_OBJ_FLAG_HIDDEN);
    int a = std::clamp(int(bootMs) - 150, 0, 600) * 255 / 600;
    lv_obj_set_style_opa(logo_, a, 0);
    lv_obj_set_width(bootLine_, std::min<uint32_t>(200, bootMs * 200 / 1200));
    lv_obj_set_style_opa(bootCaption_, std::clamp(int(bootMs) - 800, 0, 400) * 255 / 400, 0);
  } else {
    bootDone_ = true;
    lv_obj_add_flag(boot_, LV_OBJ_FLAG_HIDDEN);
  }
  // Detect LIVE transition on a new epoch → start self-test sweep (page 0 only, cosmetic).
  bool live = (s.state == gti::State::Live);
  if (s.epoch != lastEpochSeen_) {
    // New 2S connection: forget hysteresis states so an old alarm colour cannot stick.
    for (int& t : thermalState_) t = 0;
  }
  // At most one sweep per 10 s, so a quick reconnect does not replay it.
  if (live && (!wasLive_ || s.epoch != lastEpochSeen_) && (sweepStartMs_ == 0 || bootMs - sweepStartMs_ > 10000)) {
    sweepActive_ = true;
    sweepStartMs_ = bootMs ? bootMs : 1;
  }
  if (sweepActive_ && bootMs - sweepStartMs_ >= 1200) sweepActive_ = false;
  wasLive_ = live;
  lastEpochSeen_ = s.epoch;
  trackBoost(s, bootMs);
  auto visible = [this](int p) { return p == page_ || p == pageFrom_; };
  if (visible(MAIN)) updateMain(s, bootMs);
  if (visible(TEMP)) updateTemp(s, bootMs);
  if (visible(BOOST)) updateBoost(s, bootMs);
  updateTrend(s, bootMs);
  updatePeak(s, bootMs);
  if (visible(TELEMETRY)) updateTelemetry(s, bootMs);
  if (visible(CONNECTION)) updateConnection(s, bootMs);
  updateOuterRing(s, bootMs);
  updateEdgeFlash(s, bootMs);
  updatePageAnim(bootMs);
}
