#pragma once
#include "engine.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <atomic>
class Recorder {
  struct Row {
    char text[1024];
    bool fault;
  };
  QueueHandle_t queue_ = nullptr;
  std::atomic<uint32_t> dropped_{0};
  std::atomic<bool> export_{false};
  uint32_t boot_ = 0;
  static void run(void*);
  void worker();
  void push(Row&);

public:
  bool init();
  void event(const char*, uint32_t = 0, uint32_t = 0, bool fault = false);
  void bytes(const char*, const uint8_t*, size_t, uint32_t seq = 0, uint32_t pid = 0);
  void snapshot(const gti::Snapshot&);
  void requestExport() {
    export_ = true;
  }
  uint32_t dropped() const {
    return dropped_;
  }
};
