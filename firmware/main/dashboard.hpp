#pragma once
#include "engine.hpp"
#include "lvgl.h"
class Dashboard {
  // page0 (gauge) widgets
  lv_obj_t *root_ = nullptr, *pages_[3]{}, *dots_[3]{};
  lv_obj_t *arc_ = nullptr, *ring_ = nullptr;
  lv_obj_t *rpm_ = nullptr, *oil_ = nullptr, *speed_ = nullptr, *water_ = nullptr;
  lv_obj_t *oilHint_ = nullptr, *coolHint_ = nullptr, *speedUnit_ = nullptr, *coolUnit_ = nullptr;
  // boost: track + fill + peak marker + numeric + hint
  lv_obj_t *boostTrack_ = nullptr, *boostFill_ = nullptr, *boostPeak_ = nullptr;
  lv_obj_t *boostNum_ = nullptr, *boostPeakLbl_ = nullptr, *boostHint_ = nullptr;
  lv_point_precise_t boostPeakPts_[2]{};
  // common
  lv_obj_t *status_[3]{}, *extras_[6]{}, *extraBars_[6]{}, *diag_ = nullptr, *retry_ = nullptr;
  lv_obj_t *boot_ = nullptr, *logo_ = nullptr, *bootLine_ = nullptr, *bootCaption_ = nullptr;
  // page2 link chain segments and dot states
  lv_obj_t *chainDot_[4]{}, *chainLbl_[4]{}, *chainLink_[3]{};
  lv_point_precise_t ticks_[57][2]{}, logoPoints_[8][6]{};
  int page_ = 0;
  bool bootDone_ = false, demo_ = false;
  // RPM easing state (updated per UI tick ~100ms; render interpolated at display refresh)
  double rpmShown_ = 0;          // currently displayed value (eased)
  double rpmTarget_ = 0;         // latest sampled value
  bool rpmValid_ = false;
  uint32_t rpmTargetMs_ = 0;     // bootMs when target was last set
  // Boost peak-hold
  double boostPeak_val_ = 0;
  bool boostPeakValid_ = false;
  uint32_t boostInvalidSince_ = 0;
  uint32_t boostEpoch_ = 0;
  // shift light pulse
  uint32_t pulsePhase_ = 0;
  void (*retryFn_)() = nullptr;
  static void touch(lv_event_t*);
  static void retry(lv_event_t*);
  void gauge(lv_obj_t*);
  void logo(lv_obj_t*, int, int, float, int);
  void renderArc(const gti::Metric& rpm, uint32_t bootMs);
  void renderBoost(const gti::Snapshot&, uint32_t bootMs);
  void renderThermal(const gti::Metric&, lv_obj_t* num, lv_obj_t* unit, lv_obj_t* hint);

public:
  void create(bool demo, void (*retryFn)());
  void update(const gti::Snapshot&, uint32_t bootMs);
  void page(int);
  int page() const { return page_; }
};
