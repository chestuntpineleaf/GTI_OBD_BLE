#pragma once
#include "engine.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <atomic>
class Recorder {
  struct Row {
    char text[1024];   // JSON line, or a binary trip row when trip is true
    bool fault;
    bool trip;
    bool diagnostic;
  };
  QueueHandle_t queue_ = nullptr;
  std::atomic<uint32_t> dropped_{0};
  std::atomic<bool> export_{false};
  uint32_t boot_ = 0;
  uint32_t lastDay_ = 0;          // last calendar day seen from a phone time sync (NVS)
  std::atomic<uint32_t> tripRows_{0}, tripSkippedPhone_{0};
  static void run(void*);
  void worker();
  void push(Row&);

public:
  bool init();
  void event(const char*, uint32_t = 0, uint32_t = 0, bool fault = false);
  void bytes(const char*, const uint8_t*, size_t, uint32_t seq = 0, uint32_t pid = 0);
  void snapshot(const gti::Snapshot&);
  // One 1 Hz trip record. Skipped while the phone is connected (the phone saves the data) and
  // while there is no live vehicle data. See core/trip_log.hpp for the 3-day policy.
  void trip(const gti::Snapshot&, bool phoneConnected, bool haveTime, int64_t unixMs, int tzMinutes);
  void requestExport() {
    export_ = true;
  }
  uint32_t dropped() const {
    return dropped_;
  }
};
