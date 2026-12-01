// Host tests for ELM polling cadence: per-metric rate, freshness guard, page focus.
// Synthetic ECU answers every PID after 60 ms; this measures the scheduler, not a real car.
#include "engine.hpp"
#include <cassert>
#include <cstdio>
#include <iostream>
#include <string>
using namespace gti;
struct Port : EnginePort {
  std::string sent;
  bool send(const uint8_t* p, size_t n, uint8_t, uint8_t) override { sent.assign((const char*)p, n); return true; }
  void reconnect() override {}
  void disconnect() override {}
  void event(const char*, uint32_t, uint32_t) override {}
};
static void feed(Engine& e, const std::string& s, uint64_t t) { for (char c : s) e.feed((const uint8_t*)&c, 1, t); }

struct Result { double hz[MetricCount]; uint64_t worstGap[MetricCount]; };

static Result run(unsigned interval, uint32_t mask, uint32_t focus, uint64_t ms = 300000) {
  Port p; Engine e(p, true);
  CollectorConfig c; c.interval = uint16_t(interval); c.mask = mask; e.configure(c);
  e.start(1000); e.linkUp(1000); e.focus(focus);
  Result r{}; uint64_t last[MetricCount] = {}; unsigned count[MetricCount] = {};
  const uint64_t warm = 20000, end = 1000 + warm + ms;
  std::string pendingReply; uint64_t replyAt = 0;
  for (uint64_t t = 1000; t < end; t += 10) {
    if (!pendingReply.empty() && t >= replyAt) { feed(e, pendingReply, t); pendingReply.clear(); }
    p.sent.clear(); e.tick(t);
    if (p.sent.empty()) continue;
    if (p.sent.rfind("AT", 0) == 0) { pendingReply = p.sent == "ATZ\r" ? "ELM327 v2.3\r>" : "OK\r>"; replyAt = t + 20; continue; }
    unsigned pid = std::stoul(p.sent.substr(2, 2), nullptr, 16);
    char reply[80];
    if (pid == 0 || pid == 32 || pid == 64) std::snprintf(reply, sizeof(reply), "7E8 06 41 %02X FF FF FF FF\r>", pid);
    else {
      bool two = pid == 12 || pid == 16 || pid == 35 || pid == 60 || pid == 66 || pid == 67 || pid == 68 || pid == 94;
      std::snprintf(reply, sizeof(reply), two ? "7E8 04 41 %02X 10 00\r>" : "7E8 03 41 %02X 64\r>", pid);
      if (t >= 1000 + warm)
        for (int i = 0; i < MetricCount; i++)
          if (Engine::pid(MetricId(i)) == pid) {
            if (last[i]) r.worstGap[i] = std::max(r.worstGap[i], t - last[i]);
            last[i] = t; count[i]++;
          }
    }
    pendingReply = reply; replyAt = t + 60;
  }
  for (int i = 0; i < MetricCount; i++) {
    r.hz[i] = count[i] * 1000.0 / ms;
    if (last[i]) r.worstGap[i] = std::max(r.worstGap[i], end - last[i]);
  }
  return r;
}

int main() {
  const uint32_t all = ALL_METRICS;
  Result r4 = run(250, all, 0), r10 = run(100, all, 0), r1 = run(1000, all, 0);
  std::printf("4/s : RPM %.2f Hz  MAP %.2f  TPS %.2f  SPD %.2f  CLT %.2f  OIL %.2f\n", r4.hz[RPM], r4.hz[MAP], r4.hz[Throttle], r4.hz[Speed], r4.hz[Coolant], r4.hz[Oil]);
  std::printf("10/s: RPM %.2f Hz  MAP %.2f  TPS %.2f  SPD %.2f  CLT %.2f  OIL %.2f\n", r10.hz[RPM], r10.hz[MAP], r10.hz[Throttle], r10.hz[Speed], r10.hz[Coolant], r10.hz[Oil]);
  // 1. Fast signals get most of the budget (old periods gave RPM ~0.64 Hz at 4/s, ~0.67 Hz at 10/s).
  assert(r4.hz[RPM] >= 0.8 && r4.hz[MAP] >= 0.75);
  assert(r10.hz[RPM] >= 2.0 && r10.hz[MAP] >= 2.0 && r10.hz[Throttle] >= 1.0);
  // 2. Freshness guard: at 4/s and 10/s no enabled metric waits longer than its stale limit.
  //    At 1/s, 24 metrics need more reads than the budget allows; the guard spreads the shortfall
  //    (the old periods let 11 metrics go stale there), so only a 1.5x bound is checked.
  for (const Result* r : {&r1, &r4, &r10}) {
    double worst = 0;
    for (int i = 0; i < MetricCount; i++) {
      double ratio = r->worstGap[i] ? double(r->worstGap[i]) / Engine::staleAfter(MetricId(i)) : 99;
      worst = std::max(worst, ratio);
    }
    std::printf("%s worst gap / stale limit = %.2f\n", r == &r1 ? "1/s " : r == &r4 ? "4/s " : "10/s", worst);
    assert(worst <= (r == &r1 ? 1.5 : 1.0));
  }
  // 3. Page focus: the TEMP page raises temperature polling without starving RPM below 0.5 Hz.
  Result rf = run(250, all, (1u << Coolant) | (1u << Oil) | (1u << Intake));
  std::printf("4/s TEMP focus: CLT %.2f -> %.2f Hz, IAT %.2f -> %.2f, RPM %.2f\n", r4.hz[Coolant], rf.hz[Coolant], r4.hz[Intake], rf.hz[Intake], rf.hz[RPM]);
  assert(rf.hz[Coolant] > r4.hz[Coolant] * 1.3 && rf.hz[Intake] > r4.hz[Intake] * 1.3 && rf.hz[RPM] >= 0.5);
  // 4. Masked-off metrics are never requested.
  Result rm = run(250, 0x3ff, 0);
  for (int i = 10; i < MetricCount; i++) assert(rm.hz[i] == 0);
  std::printf("4/s core-10 only: RPM %.2f Hz\n", rm.hz[RPM]);
  // 5. Config bounds: 100..1000 ms accepted, default 250 ms.
  CollectorConfig d; assert(d.interval == 250);
  for (unsigned ms = 0; ms <= 1100; ms += 10) {
    CollectorConfig c; c.interval = uint16_t(ms); uint8_t b[8]; encodeConfig(c, b); CollectorConfig out;
    assert(decodeConfig(b, 8, out) == (ms >= MIN_INTERVAL && ms <= MAX_INTERVAL));
  }
  std::cout << "PASS: polling cadence (fast-lane share, freshness guard at 1/4/10 req/s, page focus, mask, 100-1000 ms bounds; synthetic ECU)\n";
}
