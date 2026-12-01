#pragma once
#include "engine.hpp"
#include <array>
namespace gti {
namespace schedule {
// Lanes & cadence targets (host-testable, no ESP dependency).
// Slot is a nominal 40 ms notify tick.
constexpr unsigned SLOT_MS = 40;
// Fast lane metrics get served ~5 Hz each: 4 of every 5 slots cycle through them.
constexpr uint8_t FAST_LANE[] = {RPM, Speed, MAP, Throttle};
constexpr unsigned FAST_LANE_N = sizeof(FAST_LANE);
constexpr unsigned STATUS_PERIOD_MS = 1000;   // status once per ~1 s
constexpr unsigned KEEPALIVE_MS = 2000;       // every enabled metric re-sent within 2 s

enum class Pick : uint8_t { None, Status, Metric };
struct Decision { Pick kind; uint8_t id; };

inline bool isFast(uint8_t id) {
  for (unsigned i = 0; i < FAST_LANE_N; i++) if (FAST_LANE[i] == id) return true;
  return false;
}

// Pure scheduler. `next` chooses what the current slot should carry; `commit` records
// that the caller actually emitted it. A disabled metric (mask bit clear) is never chosen.
class Scheduler {
  uint64_t lastStatus_ = 0;
  uint64_t slot_ = 0;
  unsigned fastRot_ = 0;
  unsigned otherRot_ = 0;
  std::array<uint64_t, MetricCount> lastSent_{};
  std::array<double, MetricCount> lastVal_{};
  std::array<bool, MetricCount> lastValid_{};

  bool changed(uint8_t id, const Snapshot& s) const {
    const auto& m = s.metrics[id];
    return (m.valid != lastValid_[id]) || (m.valid && m.value != lastVal_[id]);
  }
  bool overdue(uint8_t id, uint64_t now) const {
    // Never sent yet counts as overdue only after KEEPALIVE_MS have elapsed, so the
    // lane rotation gets a chance to serve it first via the valid→invalid change.
    uint64_t sent = lastSent_[id] ? lastSent_[id] : 0;
    return (now - sent) >= KEEPALIVE_MS;
  }
  // First preempt: oldest overdue metric (any lane). Gives the 2 s keepalive bound.
  int pickOverdue(uint32_t mask, const Snapshot& s) {
    int best = -1;
    uint64_t oldest = s.now;
    for (unsigned i = 0; i < MetricCount; i++) {
      if (!(mask & (1u << i))) continue;
      if (!overdue(uint8_t(i), s.now)) continue;
      uint64_t sent = lastSent_[i];
      if (sent <= oldest) { oldest = sent; best = int(i); }
    }
    return best;
  }
  // Lane rotation: changed metrics preferred; falls through if nothing eligible.
  int pickFast(uint32_t mask, const Snapshot& s) {
    for (unsigned k = 0; k < FAST_LANE_N; k++) {
      unsigned pos = (fastRot_ + k) % FAST_LANE_N;
      uint8_t id = FAST_LANE[pos];
      if (!(mask & (1u << id))) continue;
      if (changed(id, s)) { fastRot_ = pos + 1; return id; }
    }
    return -1;
  }
  int pickOther(uint32_t mask, const Snapshot& s) {
    for (unsigned k = 0; k < MetricCount; k++) {
      unsigned pos = (otherRot_ + k) % MetricCount;
      if (isFast(uint8_t(pos))) continue;
      if (!(mask & (1u << pos))) continue;
      if (changed(uint8_t(pos), s)) { otherRot_ = pos + 1; return int(pos); }
    }
    return -1;
  }

public:
  // Returns the next packet to send this slot, or Pick::None if nothing eligible.
  Decision next(const CollectorConfig& cfg, const Snapshot& s) {
    slot_++;
    // Status cadence is its own rail.
    if (lastStatus_ == 0 || (s.now - lastStatus_) >= STATUS_PERIOD_MS) {
      return {Pick::Status, 0};
    }
    // 1) Keepalive: any metric past the 2 s bound preempts the lane rotation.
    int pick = pickOverdue(cfg.mask, s);
    if (pick >= 0) return {Pick::Metric, uint8_t(pick)};
    // 2) Lane rotation: 1 of every 5 slots feeds "other", rest feed fast.
    bool fastSlot = (slot_ % 5) != 0;
    pick = fastSlot ? pickFast(cfg.mask, s) : pickOther(cfg.mask, s);
    if (pick < 0) pick = fastSlot ? pickOther(cfg.mask, s) : pickFast(cfg.mask, s);
    if (pick < 0) return {Pick::None, 0};
    return {Pick::Metric, uint8_t(pick)};
  }
  void commit(const Decision& d, const Snapshot& s) {
    if (d.kind == Pick::Status) {
      lastStatus_ = s.now;
    } else if (d.kind == Pick::Metric) {
      lastSent_[d.id] = s.now;
      lastVal_[d.id] = s.metrics[d.id].value;
      lastValid_[d.id] = s.metrics[d.id].valid;
    }
  }
};
}} // namespace gti::schedule
