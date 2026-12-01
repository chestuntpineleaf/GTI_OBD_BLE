#pragma once
#include "engine.hpp"
#include "lvgl.h"
class Dashboard {
  lv_obj_t *root_ = nullptr, *pages_[3]{}, *dots_[3]{}, *arc_ = nullptr, *rpm_ = nullptr,
           *oil_ = nullptr, *boost_ = nullptr, *speed_ = nullptr, *water_ = nullptr,
           *oilHint_ = nullptr, *boostHint_ = nullptr;
  lv_obj_t *status_[3]{}, *extras_[6]{}, *diag_ = nullptr, *retry_ = nullptr, *boot_ = nullptr,
                                         *logo_ = nullptr, *bootLine_ = nullptr,
                                         *bootCaption_ = nullptr;
  lv_point_precise_t ticks_[57][2]{}, logoPoints_[8][6]{};
  int page_ = 0;
  bool bootDone_ = false, demo_ = false;
  void (*retryFn_)() = nullptr;
  static void touch(lv_event_t*);
  static void retry(lv_event_t*);
  void gauge(lv_obj_t*);
  void logo(lv_obj_t*, int, int, float, int);

public:
  void create(bool demo, void (*retryFn)());
  void update(const gti::Snapshot&, uint32_t bootMs);
  void page(int);
  int page() const {
    return page_;
  }
};
