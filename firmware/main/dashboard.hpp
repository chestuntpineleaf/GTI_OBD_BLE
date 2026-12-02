#pragma once
#include "engine.hpp"
#include "lvgl.h"
// Round 466x466 dashboard. Five pages, each showing few values:
//   RPM   tachometer + speed + two small gap gauges (boost, oil; oil falls back to coolant)
//   BOOST big boost dial + session MAX + small coolant gauge
//   QUAD  oil / coolant / intake / boost in four cells + battery voltage
//   ARCS  three arc segments: throttle / pedal / engine load
//   TPMS  four tyres around a top-view car (needs external BLE sensors)
//   SETUP small GTI mark, link chain + state, RECONNECT, brightness, volume, version
// Data pages carry no status text; the outer ring shows link state, SETUP explains it.
class Dashboard {
public:
  static constexpr int PAGE_COUNT = 6;
  enum Page : int { RPM = 0, BOOST = 1, QUAD = 2, ARCS = 3, TPMS = 4, SETUP = 5 };
  void create(bool demo, void (*retryFn)());
  void update(const gti::Snapshot&, uint32_t bootMs);
  void setDemo(bool enabled);
  // Brightness in percent (10..100); fn applies and saves it. Called once at start.
  void setBrightness(int percent, void (*fn)(int));
  // Speaker volume in percent (0 = off, steps of 10); fn saves it and plays a beep.
  void setVolume(int percent, void (*fn)(int));
  void setPhoneLinked(bool linked) { phoneLinked_ = linked; }
  void attachInput(lv_indev_t* input);
  void page(int);
  int page() const { return page_; }
  // Bitmask of gti::MetricId bits for metrics visibly in use on the current page.
  // app_main.cpp forwards this to the engine so the ELM polling mask can focus.
  uint32_t focusMask() const;
  // Long-press on the BOOST page clears the session MAX.
  void resetPeaks(uint32_t bootMs);

  struct Gap {  // small arc gauge in the bottom opening of a dial
    lv_obj_t *arc = nullptr, *value = nullptr, *label = nullptr;
  };

private:
  // ---- common ----
  lv_obj_t *root_ = nullptr, *pages_[PAGE_COUNT]{}, *dots_[PAGE_COUNT]{};
  lv_obj_t *outerRing_ = nullptr, *edgeFlash_ = nullptr, *demoBadge_ = nullptr;
  lv_obj_t *boot_ = nullptr, *logo_ = nullptr, *bootLine_ = nullptr, *bootCaption_ = nullptr;
  lv_point_precise_t logoPoints_[16][6]{};  // 4 lines each: RPM 0, boot 4, BOOST 8, SETUP 12
  int page_ = 0;
  bool bootDone_ = false, demo_ = false;
  gti::State lastState_ = gti::State::Stopped;
  void (*retryFn_)() = nullptr;

  // ---- RPM ----
  lv_obj_t *mainArc_ = nullptr, *shiftRing_ = nullptr;
  lv_obj_t *rpmNum_ = nullptr, *speedNum_ = nullptr;
  Gap boostGap_, oilGap_;
  lv_point_precise_t ticks_[65][2]{};

  // ---- BOOST ----
  lv_obj_t *bArc_ = nullptr, *bPeak_ = nullptr, *bMax_ = nullptr, *bHint_ = nullptr;
  lv_obj_t *bRow_ = nullptr, *bInt_ = nullptr, *bDot_ = nullptr, *bFrac_ = nullptr;  // big "1.32"
  Gap coolGap_;
  lv_point_precise_t bTicks_[21][2]{}, bPeakPts_[2]{};
  double boostPeakVal_ = 0;
  bool boostPeakValid_ = false;
  uint32_t boostInvalidSince_ = 0;
  uint32_t boostEpoch_ = 0;

  // ---- QUAD ----
  struct Cell { lv_obj_t *label, *num, *unit; } cell_[5]{};  // oil, coolant, intake, boost, volt
  int thermalState_[3]{};  // 0 coolant 1 oil 2 intake; -1 cold / 0 normal / 1 warn / 2 alarm
  lv_point_precise_t quadLines_[3][2]{};

  // ---- ARCS ----
  struct Seg { lv_obj_t *arc, *label, *num; } seg_[3]{};  // throttle, pedal, load
  lv_point_precise_t yLines_[3][2]{};

  // ---- TPMS ----
  struct Wheel { lv_obj_t *num, *sub, *tyre; } wheel_[4]{};  // FL, FR, RL, RR
  lv_obj_t *tpmsStatus_ = nullptr, *tpmsHint_ = nullptr;
  lv_point_precise_t carPts_[8][2]{};

  // ---- SETUP ----
  lv_obj_t *setState_ = nullptr, *setDiag_ = nullptr, *brightLbl_ = nullptr, *volLbl_ = nullptr;
  lv_obj_t *chainDot_[4]{}, *chainLbl_[4]{}, *chainLink_[3]{};
  int brightness_ = 35;
  void (*brightFn_)(int) = nullptr;
  int volume_ = 50;
  void (*volFn_)(int) = nullptr;
  bool phoneLinked_ = false;

  // ---- global state ----
  double rpmShown_ = 0, rpmTarget_ = 0;
  bool rpmValid_ = false;
  uint32_t rpmTargetMs_ = 0;
  bool sweepActive_ = false;      // self-test sweep after a new link
  uint32_t sweepStartMs_ = 0;
  uint32_t lastEpochSeen_ = 0;
  bool wasLive_ = false;
  uint32_t pageAnimStart_ = 0;    // page transition
  int pageFrom_ = 0;
  int pageDir_ = 0;               // -1 new page from right, +1 from left

  // ---- helpers ----
  void logo(lv_obj_t*, int, int, float, int, uint32_t color);
  void trackBoost(const gti::Snapshot&, uint32_t bootMs);
  void buildRpm();
  void buildBoost();
  void buildQuad();
  void buildArcs();
  void buildTpms();
  void buildSetup();
  void buildBoot();
  void buildOuterRing();
  void updateRpm(const gti::Snapshot&, uint32_t);
  void updateBoost(const gti::Snapshot&, uint32_t);
  void updateQuad(const gti::Snapshot&, uint32_t);
  void updateArcs(const gti::Snapshot&, uint32_t);
  void updateTpms(const gti::Snapshot&, uint32_t);
  void updateSetup(const gti::Snapshot&, uint32_t);
  void updateOuterRing(const gti::Snapshot&, uint32_t);
  void updateEdgeFlash(const gti::Snapshot&, uint32_t);
  void updatePageAnim(uint32_t);
  bool focusStale(const gti::Snapshot&) const;
  // Thermal palette with 2 C hysteresis.
  int thermalLevel(int channel, double value);
  void pollInput();
  lv_indev_t* input_ = nullptr;
  bool fingerDown_ = false;
  lv_point_t touchStart_{};
  bool touchDown_ = false;
  static void retryCb(lv_event_t*);
  static void brightCb(lv_event_t*);
  static void volCb(lv_event_t*);
  static void peakLongCb(lv_event_t*);
};
