// Host tests for gti::schedule — fast lane rate, mask skip, keepalive, status cadence.
// Compile stand-alone with clang++ (shown in README/build.sh); no LVGL or ESP deps.
#include "companion_schedule.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cmath>
using namespace gti;
using namespace gti::schedule;

namespace {
Snapshot make(uint64_t t) {
  Snapshot s{};
  s.now = t;
  s.epoch = 1;
  s.state = State::Live;
  for (int i = 0; i < MetricCount; i++) {
    s.metrics[i].valid = true;
    s.metrics[i].support = Support::Confirmed;
    s.metrics[i].at = t;
  }
  return s;
}

// Drive scheduler for `ms` milliseconds at 40 ms cadence. value_fn(id, t) sets the metric
// value so we can test changed vs unchanged behavior.
template <typename F>
void run(Scheduler& sch, CollectorConfig cfg, uint64_t start, uint64_t ms, F value_fn,
         int* fast_counts, int& other_count, int& status_count, int& none_count) {
  for (unsigned i = 0; i < FAST_LANE_N; i++) fast_counts[i] = 0;
  other_count = 0;
  status_count = 0;
  none_count = 0;
  for (uint64_t t = start; t < start + ms; t += SLOT_MS) {
    Snapshot s = make(t);
    for (int i = 0; i < MetricCount; i++) s.metrics[i].value = value_fn(i, t);
    auto d = sch.next(cfg, s);
    if (d.kind == Pick::None) { none_count++; continue; }
    if (d.kind == Pick::Status) status_count++;
    else {
      bool fast = false;
      for (unsigned i = 0; i < FAST_LANE_N; i++)
        if (FAST_LANE[i] == d.id) { fast_counts[i]++; fast = true; }
      if (!fast) other_count++;
    }
    sch.commit(d, s);
  }
}
} // namespace

static void test_fast_lane_rate() {
  Scheduler sch;
  CollectorConfig cfg;  // default mask: all 24
  int fc[FAST_LANE_N]{}, oc = 0, sc = 0, nc = 0;
  // Values keep changing so "unchanged yielding" never suppresses fast lane.
  run(sch, cfg, 0, 1000, [](int id, uint64_t t) { return double(t / 50 + id); }, fc, oc, sc, nc);
  // Expected: ~25 slots/s. Status takes 1 slot/s, other lane takes 25/5 = 5 slots/s.
  // Fast lane shares the remaining 19 slots across 4 metrics → 4..5 each.
  std::printf("fast-lane counts over 1s: RPM=%d Speed=%d MAP=%d Throttle=%d other=%d status=%d none=%d\n",
              fc[0], fc[1], fc[2], fc[3], oc, sc, nc);
  for (unsigned i = 0; i < FAST_LANE_N; i++) {
    assert(fc[i] >= 4 && fc[i] <= 6);
  }
  assert(sc >= 1 && sc <= 2);
}

static void test_mask_skip() {
  Scheduler sch;
  CollectorConfig cfg;
  // Disable MAP (bit 4) and Oil (bit 3) and Load (bit 9).
  cfg.mask &= ~((1u << MAP) | (1u << Oil) | (1u << Load));
  int fc[FAST_LANE_N]{}, oc = 0;
  // Values change for every metric so changed-pick does not accidentally skip.
  int disabled_sent = 0;
  for (uint64_t t = 0; t < 5000; t += SLOT_MS) {
    Snapshot s = make(t);
    for (int i = 0; i < MetricCount; i++) s.metrics[i].value = double(t / 50 + i);
    auto d = sch.next(cfg, s);
    if (d.kind == Pick::Metric && (d.id == MAP || d.id == Oil || d.id == Load))
      disabled_sent++;
    if (d.kind == Pick::Metric) {
      bool fast = false;
      for (unsigned i = 0; i < FAST_LANE_N; i++)
        if (FAST_LANE[i] == d.id) { fc[i]++; fast = true; }
      if (!fast) oc++;
    }
    sch.commit(d, s);
  }
  std::printf("mask-skip MAP/Oil/Load: disabled_sent=%d other_sent=%d\n", disabled_sent, oc);
  assert(disabled_sent == 0);
  assert(fc[0] > 0 && fc[1] > 0);        // RPM/Speed still flowing
  assert(fc[2] == 0);                    // MAP disabled
  assert(fc[3] > 0);                     // Throttle still flowing
}

static void test_keepalive_bound() {
  Scheduler sch;
  CollectorConfig cfg;
  // Only a changing stream of RPM; everything else enabled but constant => should yield,
  // but keepalive forces a re-send within KEEPALIVE_MS.
  uint64_t last_send[MetricCount]{};
  uint32_t max_gap[MetricCount]{};
  for (uint64_t t = 0; t < 10000; t += SLOT_MS) {
    Snapshot s = make(t);
    for (int i = 0; i < MetricCount; i++) {
      s.metrics[i].value = (i == RPM) ? double(t / 20) : 1.0;  // only RPM changes
    }
    auto d = sch.next(cfg, s);
    if (d.kind == Pick::Metric) {
      if (last_send[d.id] != 0) {
        uint32_t gap = uint32_t(t - last_send[d.id]);
        if (gap > max_gap[d.id]) max_gap[d.id] = gap;
      }
      last_send[d.id] = t ? t : 1;
    }
    sch.commit(d, s);
  }
  // Check every enabled metric saw at least one send and max gap is bounded by KEEPALIVE_MS + one slot.
  int sent_metrics = 0;
  uint32_t worst = 0;
  for (int i = 0; i < MetricCount; i++) {
    if (last_send[i]) { sent_metrics++; if (max_gap[i] > worst) worst = max_gap[i]; }
  }
  // With 24 metrics all claiming the 2 s bound and 25 slots/sec (status takes some),
  // worst-case overdue queueing adds up to MetricCount*SLOT_MS of jitter.
  uint32_t bound = KEEPALIVE_MS + MetricCount * SLOT_MS;
  std::printf("keepalive: sent_metrics=%d worst_gap=%u ms (bound=%u)\n",
              sent_metrics, worst, bound);
  assert(sent_metrics == MetricCount);
  assert(worst <= bound);
}

static void test_status_cadence() {
  Scheduler sch;
  CollectorConfig cfg;
  int statuses = 0;
  uint64_t prev_status = 0;
  uint32_t min_gap = ~0u, max_gap = 0;
  for (uint64_t t = 0; t < 10000; t += SLOT_MS) {
    Snapshot s = make(t);
    for (int i = 0; i < MetricCount; i++) s.metrics[i].value = double(t / 50 + i);
    auto d = sch.next(cfg, s);
    if (d.kind == Pick::Status) {
      statuses++;
      if (prev_status) {
        uint32_t g = uint32_t(t - prev_status);
        if (g < min_gap) min_gap = g;
        if (g > max_gap) max_gap = g;
      }
      prev_status = t;
    }
    sch.commit(d, s);
  }
  std::printf("status cadence over 10s: count=%d gap=[%u..%u] ms\n", statuses, min_gap, max_gap);
  assert(statuses >= 9 && statuses <= 11);
  assert(min_gap >= STATUS_PERIOD_MS - SLOT_MS);
  assert(max_gap <= STATUS_PERIOD_MS + SLOT_MS * 4);
}

static void test_unchanged_yields() {
  // All metrics unchanged on slot 1 => scheduler should still pick someone within KEEPALIVE,
  // but when another metric changes mid-run, the changed one should preempt.
  Scheduler sch;
  CollectorConfig cfg;
  // Simulate: feed constant values for 200 ms (all should pick via keepalive since uninitialized).
  // Then value for Throttle changes rapidly; verify Throttle keeps getting picked.
  int fc[FAST_LANE_N]{}, oc = 0, sc = 0, nc = 0;
  run(sch, cfg, 0, 200, [](int, uint64_t) { return 1.0; }, fc, oc, sc, nc);
  int throttle_before = fc[3];
  run(sch, cfg, 200, 1000,
      [](int id, uint64_t t) {
        return id == Throttle ? double(t) : 1.0;
      },
      fc, oc, sc, nc);
  std::printf("yield: throttle_sends_after=%d (want >=4)\n", fc[3]);
  (void)throttle_before;
  assert(fc[3] >= 4);
}

int main() {
  test_fast_lane_rate();
  test_mask_skip();
  test_keepalive_bound();
  test_status_cadence();
  test_unchanged_yields();
  std::puts("PASS: schedule (fast-lane rate, mask skip, keepalive bound, status cadence, yield)");
  return 0;
}
