#pragma once
#include "engine.hpp"
#include "lvgl.h"
// Round 466x466 dashboard. Five pages, each showing few values:
//   RPM   tachometer + speed + two small gap gauges (boost, oil; oil falls back to coolant)
//   BOOST big boost dial + session MAX + small coolant gauge
//   QUAD  oil / coolant / intake / boost in four cells + battery voltage
//   ARCS  three arc segments: throttle / pedal / engine load
//   TPMS source is retained but hidden until external BLE sensors are available.
//   SETUP pixel-art white Golf, link chain + state, RECONNECT, brightness, volume, version
// Data pages carry no status text; the outer ring shows link state, SETUP explains it.
class Dashboard {
public:
  static constexpr int PAGE_COUNT = 5; // Four data pages + SETUP; TPMS is a reserved hidden slot.
  static constexpr uint32_t BOOT_MS = 6100;
  enum Page : int { RPM = 0, BOOST = 1, QUAD = 2, ARCS = 3, SETUP = 4, TPMS = 5 };
  enum Face : int { FaceOff = -1, FaceIdle, FaceListening, FaceThinking, FaceSpeaking };
  void create(bool demo, void (*retryFn)());
  void update(const gti::Snapshot&, uint32_t bootMs);
  void setDemo(bool enabled);
  void setVoice(const char* status);
  void setAssistant(Face face, uint32_t ms, const uint8_t* bitmap = nullptr, uint32_t version = 0);
  void setThermalAlert(bool high, bool warm, int temperature);
  static constexpr int FaceImageSide = 200;
  bool booting() const { return !bootDone_; }
  void skipBoot() { bootSkipped_ = true; bootDone_ = true; }
  // Brightness in percent (10..100); fn applies and saves it. Called once at start.
  void setBrightness(int percent, void (*fn)(int));
  // Speaker volume in percent (0 = off, steps of 10); fn saves it and plays a beep.
  void setVolume(int percent, void (*fn)(int));
  void setPhoneLinked(bool linked) { phoneLinked_ = linked; }
  void attachInput(lv_indev_t* input);
  static int swipeDirection(int dx, int dy);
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
  lv_obj_t *root_ = nullptr, *pages_[PAGE_COUNT + 1]{}, *dots_[PAGE_COUNT]{};
  lv_obj_t *outerRing_ = nullptr, *edgeFlash_ = nullptr, *demoBadge_ = nullptr;
  lv_obj_t* dialLogo_ = nullptr;
  lv_obj_t *voicePanel_ = nullptr, *voiceText_ = nullptr;
  lv_obj_t *facePanel_ = nullptr, *eye_[2]{}, *faceImage_ = nullptr;
  lv_obj_t *thermalPanel_ = nullptr, *thermalText_ = nullptr;
  lv_image_dsc_t faceBitmap_{};
  uint32_t faceBitmapVersion_ = 0, faceTick_ = UINT32_MAX;
  Face face_ = FaceOff;
  lv_area_t ringAreas_[8]{};
  uint32_t ringColor_ = 0;
  lv_opa_t ringOpacity_ = LV_OPA_TRANSP;
  lv_obj_t *boot_ = nullptr, *logo_ = nullptr, *bootLine_ = nullptr, *bootCaption_ = nullptr;
  lv_obj_t *bootRing_ = nullptr, *bootRingInner_ = nullptr, *bootHead_ = nullptr;
  lv_obj_t *bootScan_ = nullptr, *bootTitle_ = nullptr, *bootSkip_ = nullptr;
  lv_obj_t *bootParts_[24]{}, *bootEyes_[2]{};
  lv_point_precise_t bootPoints_[24][8]{};
  uint8_t bootPartCount_ = 0;
  lv_obj_t *bootCarClips_[2]{}, *bootCars_[2]{};
  uint32_t bootFrame_ = UINT32_MAX;
  lv_point_precise_t logoPoints_[4][6]{};
  int page_ = 0;
  bool bootDone_ = false, bootSkipped_ = false, demo_ = false;
  gti::State lastState_ = gti::State::Stopped;
  void (*retryFn_)() = nullptr;

  // ---- RPM ----
  lv_obj_t *mainArc_ = nullptr, *shiftRing_ = nullptr;
  lv_obj_t *rpmNum_ = nullptr, *speedNum_ = nullptr;
  Gap boostGap_, oilGap_;
  lv_point_precise_t ticks_[65][2]{};

  // ---- BOOST ----
  lv_obj_t *bArc_ = nullptr, *bPeak_ = nullptr, *bMax_ = nullptr, *bHint_ = nullptr;
  lv_obj_t *bTitle_ = nullptr, *bUnit_ = nullptr, *bTickLabels_[6]{};
  bool bShowsLoad_ = false;
  lv_obj_t *bRow_ = nullptr, *bInt_ = nullptr, *bDot_ = nullptr, *bFrac_ = nullptr;  // big "1.32"
  Gap coolGap_;
  lv_point_precise_t bTicks_[21][2]{}, bPeakPts_[2]{};
  double boostPeakVal_ = 0;
  double boostPeakDrawn_ = -99;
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
  lv_obj_t *setState_ = nullptr, *brightLbl_ = nullptr, *volLbl_ = nullptr;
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

  // ---- helpers ----
  void buildDialLogo();
  void trackBoost(const gti::Snapshot&, uint32_t bootMs);
  void buildRpm();
  void buildBoost();
  void buildQuad();
  void buildArcs();
  void buildTpms();
  void buildSetup();
  void buildBoot();
  void updateBoot(uint32_t);
  void buildOuterRing();
  void updateRpm(const gti::Snapshot&, uint32_t);
  void updateBoost(const gti::Snapshot&, uint32_t);
  void updateQuad(const gti::Snapshot&, uint32_t);
  void updateArcs(const gti::Snapshot&, uint32_t);
  void updateTpms(const gti::Snapshot&, uint32_t);
  void updateSetup(const gti::Snapshot&, uint32_t);
  void updateOuterRing(const gti::Snapshot&, uint32_t);
  void updateEdgeFlash(const gti::Snapshot&, uint32_t);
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
