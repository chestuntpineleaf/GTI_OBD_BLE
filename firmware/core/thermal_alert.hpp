#pragma once
#include <cstdint>
#include <cmath>
#include "engine.hpp"

namespace gti {
constexpr uint8_t DefaultWarm = 85, DefaultHigh = 110;
enum class ThermalEvent : uint8_t { None, Warm, High };

inline bool validThermalLimits(unsigned warm, unsigned high) {
  return warm >= 75 && warm <= 95 && high >= 100 && high <= 115 && high >= warm + 8;
}

class ThermalAlert {
public:
  ThermalEvent update(const Snapshot& s, unsigned warm, unsigned high) {
    const auto now = s.now;
    if (warm != warmLimit_ || high != highLimit_) {
      warmSince_ = highSince_ = coolSince_ = 0;
      warmLimit_ = warm;
      highLimit_ = high;
    }
    const auto& rpm = s.metrics[RPM];
    const bool running = s.state == State::Live && fresh(rpm, now, 3000) && rpm.value >= 300;
    if (!running) {
      warmSince_ = highSince_ = coolSince_ = 0;
      const bool stopped = s.state == State::Live && fresh(rpm, now, 3000) && rpm.value < 100;
      if (stopped) {
        if (!stoppedSince_) stoppedSince_ = now;
      } else {
        stoppedSince_ = 0;
      }
      if ((lastRunning_ && now - lastRunning_ >= 90000) ||
          (stoppedSince_ && now - stoppedSince_ >= 12000)) resetSession();
      return ThermalEvent::None;
    }
    stoppedSince_ = 0;
    lastRunning_ = now;
    const auto& water = s.metrics[Coolant];
    if (!fresh(water, now, 8000) || water.value < -35 || water.value > 155) {
      warmSince_ = highSince_ = coolSince_ = 0;
      return ThermalEvent::None;
    }
    if (water.value >= high) {
      warmSince_ = coolSince_ = 0;
      if (!highSince_) highSince_ = now;
      if (!highActive_ && now - highSince_ >= 5000) {
        highActive_ = true;
        return ThermalEvent::High;
      }
      return ThermalEvent::None;
    }
    highSince_ = 0;
    if (highActive_) {
      if (water.value > high - 5) coolSince_ = 0;
      else {
        if (!coolSince_) coolSince_ = now;
        if (now - coolSince_ >= 20000) highActive_ = false;
      }
      return ThermalEvent::None;
    }
    if (warmPlayed_ || water.value < warm) { warmSince_ = 0; return ThermalEvent::None; }
    if (!warmSince_) warmSince_ = now;
    if (now - warmSince_ < 20000) return ThermalEvent::None;
    warmPlayed_ = true;
    return ThermalEvent::Warm;
  }

  bool highActive() const { return highActive_; }
  static bool fresh(const Metric& m, uint64_t now, unsigned maxAge) {
    return m.valid && m.at && m.at <= now && now - m.at <= maxAge && std::isfinite(m.value);
  }

private:
  void resetSession() {
    warmPlayed_ = highActive_ = false;
    warmSince_ = highSince_ = coolSince_ = lastRunning_ = 0;
  }

  uint64_t lastRunning_ = 0, stoppedSince_ = 0, warmSince_ = 0, highSince_ = 0, coolSince_ = 0;
  unsigned warmLimit_ = DefaultWarm, highLimit_ = DefaultHigh;
  bool warmPlayed_ = false, highActive_ = false;
};
}
