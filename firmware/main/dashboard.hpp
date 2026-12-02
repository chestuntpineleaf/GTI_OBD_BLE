#pragma once
#include "engine.hpp"
#include "lvgl.h"
class Dashboard {
public:
  static constexpr int PAGE_COUNT = 7;
  enum Page : int {
    MAIN = 0, TEMP = 1, BOOST = 2, TREND = 3, PEAK = 4, TELEMETRY = 5, CONNECTION = 6
  };
  void create(bool demo, void (*retryFn)());
  void update(const gti::Snapshot&, uint32_t bootMs);
  void setDemo(bool enabled);
  void attachInput(lv_indev_t* input);
  void page(int);
  int page() const { return page_; }
  // Bitmask of gti::MetricId bits for metrics visibly in use on the current page.
  // app_main.cpp forwards this to the engine so the ELM polling mask can focus.
  uint32_t focusMask() const;
  // Long-press any widget on PEAK page or external call to reset session maxima.
  void resetPeaks(uint32_t bootMs);

private:
  // ---- common ----
  lv_obj_t *root_ = nullptr, *pages_[PAGE_COUNT]{}, *dots_[PAGE_COUNT]{};
  lv_obj_t *outerRing_ = nullptr, *edgeFlash_ = nullptr, *demoBadge_ = nullptr;
  lv_obj_t *boot_ = nullptr, *logo_ = nullptr, *bootLine_ = nullptr, *bootCaption_ = nullptr;
  lv_point_precise_t logoPoints_[8][6]{};
  int page_ = 0;
  bool bootDone_ = false, demo_ = false;
  void (*retryFn_)() = nullptr;

  // ---- MAIN ----
  lv_obj_t *mainArc_ = nullptr, *shiftRing_ = nullptr;
  lv_obj_t *rpmNum_ = nullptr, *rpmLbl_ = nullptr, *statusMain_ = nullptr;
  lv_obj_t *speedNum_ = nullptr, *speedLbl_ = nullptr;
  lv_obj_t *oilMain_ = nullptr, *oilHintMain_ = nullptr;
  lv_obj_t *coolMain_ = nullptr, *coolHintMain_ = nullptr;
  lv_obj_t *boostTrack_ = nullptr, *boostFill_ = nullptr, *boostPeak_ = nullptr;
  lv_obj_t *boostNumMain_ = nullptr, *boostPeakLbl_ = nullptr, *boostHintMain_ = nullptr;
  lv_point_precise_t boostPeakPts_[2]{};
  lv_point_precise_t ticks_[65][2]{};

  // ---- TEMP (three bands) ----
  struct Band {
    lv_obj_t *label, *num, *unit, *hint, *track, *fill;
    lv_point_precise_t wPts[2], aPts[2];
  } band_[3]{};
  int thermalState_[3]{};  // 0 cool 1 oil 2 intake; -1 cold / 0 normal / 1 warn / 2 alarm

  // ---- BOOST (big arc) ----
  lv_obj_t *bArc_ = nullptr, *bPeakArc_ = nullptr, *bNum_ = nullptr, *bUnit_ = nullptr;
  lv_obj_t *bHint_ = nullptr, *bMap_ = nullptr, *bBaro_ = nullptr, *bStatus_ = nullptr;
  double boostPeakVal_ = 0;
  bool boostPeakValid_ = false;
  uint32_t boostInvalidSince_ = 0;
  uint32_t boostPeakDropAt_ = 0;   // bootMs when live boost first fell below peak (fade start)
  uint32_t boostEpoch_ = 0;

  // ---- TREND (chart) ----
  lv_obj_t *chart_ = nullptr;
  lv_chart_series_t *chRpm_ = nullptr, *chBoost_ = nullptr;
  uint32_t trendLastSample_ = 0;
  // ---- PEAK ----
  lv_obj_t *peakVal_[7]{}, *peakLabel_[7]{};   // 0 RPM, 1 Boost, 2 Speed, 3 Oil, 4 Cool, 5 Int, 6 Vmin
  double peakVal_val_[7]{};
  bool peakValHave_[7]{};
  uint32_t peakEpoch_ = 0;
  lv_obj_t *peakHint_ = nullptr;

  // ---- TELEMETRY (old page1) ----
  lv_obj_t *telStatus_ = nullptr;
  lv_obj_t *extras_[6]{}, *extraBars_[6]{};
  // ---- CONNECTION (old page2) ----
  lv_obj_t *conStatus_ = nullptr, *diag_ = nullptr, *retry_ = nullptr;
  lv_obj_t *chainDot_[4]{}, *chainLbl_[4]{}, *chainLink_[3]{};

  // ---- global state ----
  double rpmShown_ = 0, rpmTarget_ = 0;
  bool rpmValid_ = false;
  uint32_t rpmTargetMs_ = 0;
  // Self-test sweep
  bool sweepActive_ = false;
  uint32_t sweepStartMs_ = 0;
  uint32_t lastEpochSeen_ = 0;
  bool wasLive_ = false;
  // Page transition
  uint32_t pageAnimStart_ = 0;
  int pageFrom_ = 0;
  int pageDir_ = 0;  // -1 left (new page from right), +1 right (new page from left)

  // ---- helpers ----
  void logo(lv_obj_t*, int, int, float, int);
  // Keep boost peak & peak-drop timer in one place so MAIN and BOOST agree.
  void trackBoost(const gti::Snapshot&, uint32_t bootMs);
  void buildMain();
  void buildTemp();
  void buildBoost();
  void buildTrend();
  void buildPeak();
  void buildTelemetry();
  void buildConnection();
  void buildBoot();
  void buildOuterRing();
  void updateMain(const gti::Snapshot&, uint32_t);
  void updateTemp(const gti::Snapshot&, uint32_t);
  void updateBoost(const gti::Snapshot&, uint32_t);
  void updateTrend(const gti::Snapshot&, uint32_t);
  void updatePeak(const gti::Snapshot&, uint32_t);
  void updateTelemetry(const gti::Snapshot&, uint32_t);
  void updateConnection(const gti::Snapshot&, uint32_t);
  void updateOuterRing(const gti::Snapshot&, uint32_t);
  void updateEdgeFlash(const gti::Snapshot&, uint32_t);
  void updatePageAnim(uint32_t);
  // Thermal palette with 2 C hysteresis.
  int thermalLevel(int channel, double value);
  static void touchCb(lv_event_t*);
  void pollInput();
  lv_indev_t* input_ = nullptr;
  bool fingerDown_ = false;
  lv_point_t touchStart_{};
  bool touchDown_ = false;
  static void retryCb(lv_event_t*);
  static void peakLongCb(lv_event_t*);
};
