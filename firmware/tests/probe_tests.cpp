// Actual capability masks from the capture; all value/error responses below are synthetic.
#include "engine.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
using namespace gti;
struct Port : EnginePort {
  std::string sent;
  unsigned reconnects = 0;
  std::map<unsigned, std::vector<uint64_t>> probes;
  std::map<unsigned, unsigned> replies;
  uint64_t now = 0;
  bool send(const uint8_t* p, size_t n, uint8_t, uint8_t) override {
    assert(sent.empty()); sent.assign((const char*)p, n); return true;
  }
  void reconnect() override { reconnects++; }
  void disconnect() override {}
  void event(const char* k, uint32_t a, uint32_t) override {
    if (std::string(k) == "direct_probe_start") probes[a].push_back(now);
  }
  void probeReply(uint8_t p, const std::string& text) override {
    assert(!text.empty()); replies[p]++;
  }
};
enum Reply { NoData, Valid, WrongECU, Silent };
struct Harness {
  Port p; Engine e{p, true};
  uint64_t t = 1000;
  unsigned handledReconnects = 1;
  std::map<unsigned, unsigned> requests;
  Harness(uint32_t mask = ALL_METRICS) {
    CollectorConfig c; c.mask = mask; e.configure(c); e.start(t); e.linkUp(t);
  }
  void run(uint64_t duration, Reply mode, bool running = true) {
    uint64_t end = t + duration;
    for (; t < end; t += 20) {
      p.now = t; e.tick(t);
      if (p.reconnects > handledReconnects) {
        handledReconnects = p.reconnects; e.linkDown(t, 0); e.linkUp(t + 1);
      }
      if (p.sent.empty()) continue;
      auto cmd = p.sent; p.sent.clear();
      std::string reply;
      if (cmd.rfind("AT", 0) == 0) reply = cmd == "ATZ\r" ? "ELM327 v2.3\r>" : "OK\r>";
      else {
        assert(cmd.size() == 5 && cmd.substr(0, 2) == "01");
        unsigned pid = std::stoul(cmd.substr(2, 2), nullptr, 16);
        requests[pid]++;
        if (pid == 0) reply = "7E8 06 41 00 BE 1F A8 13\r>";
        else if (pid == 32) reply = "7E8 06 41 20 A0 05 B0 11\r>";
        else if (pid == 64) reply = "7E8 06 41 40 FE D0 04 00\r>";
        else if (pid == 0x0b || pid == 0x5c) {
          if (mode == Silent) continue;
          if (mode == NoData) reply = "NO DATA\r>";
          else {
            char b[64]; std::snprintf(b, sizeof(b), "%s 03 41 %02X %02X\r>",
              mode == WrongECU ? "7E9" : "7E8", pid, pid == 0x0b ? 170 : 139);
            reply = b;
          }
        } else if (pid == 0x0c) reply = running ? "7E8 04 41 0C 0F A0\r>" : "7E8 04 41 0C 00 00\r>";
        else {
          char b[64];
          bool two = pid == 16 || pid == 35 || pid == 60 || pid == 66 || pid == 67 || pid == 68 || pid == 94;
          std::snprintf(b, sizeof(b), two ? "7E8 04 41 %02X 10 00\r>" : "7E8 03 41 %02X 65\r>", pid);
          reply = b;
        }
      }
      e.feed((const uint8_t*)reply.data(), reply.size(), t + 1);
    }
  }
  void reconnect() { e.linkDown(t, 0); e.linkUp(t + 1); t += 20; }
};
int main() {
  // Negative masks do not block verification; NO DATA cannot loop or stop regular readings.
  Harness no;
  no.run(150000, NoData);
  for (unsigned pid : {0x0bu, 0x5cu}) {
    assert(no.p.probes[pid].size() == 2 && no.p.replies[pid] == 2);
    assert(no.p.probes[pid][1] - no.p.probes[pid][0] >= 60000);
    assert(no.requests[pid] == 2);
  }
  assert(no.e.snapshot(no.t).metrics[RPM].valid && no.p.reconnects == 1);
  no.reconnect(); no.run(90000, NoData);
  assert(no.requests[0x0b] == 2 && no.requests[0x5c] == 2);
  // Real matched values override negative bits, survive subsequent capability pages/reconnect,
  // and enter normal scheduling. Fake values here verify decoding, not vehicle support.
  Harness yes; yes.run(45000, Valid);
  assert(yes.p.probes[0x0b].size() == 1 && yes.p.probes[0x5c].size() == 1);
  assert(yes.requests[0x0b] > 5 && yes.requests[0x5c] > 2);
  auto s = yes.e.snapshot(yes.t);
  assert(s.metrics[Oil].valid && s.metrics[Oil].value == 99);
  assert(s.boost.valid && std::abs(s.boost.value - 0.69) < 1e-6);
  yes.reconnect(); yes.run(45000, Valid);
  assert(yes.e.snapshot(yes.t).boost.valid && yes.p.probes[0x0b].size() == 1);
  // Another ECU's response is preserved for investigation but never used on the gauge.
  Harness wrong; wrong.run(100000, WrongECU);
  s = wrong.e.snapshot(wrong.t);
  assert(!s.metrics[Oil].valid && !s.metrics[MAP].valid && !s.boost.valid);
  assert(wrong.p.replies[0x0b] == 2 && wrong.p.replies[0x5c] == 2);
  // A missing prompt needs transport resync. Its probe budget must survive that reconnect.
  Harness silent; silent.run(180000, Silent);
  assert(silent.p.probes[0x0b].size() == 2 && silent.p.probes[0x5c].size() == 2);
  assert(silent.e.snapshot(silent.t).metrics[RPM].valid);
  assert(silent.p.reconnects == 5);
  // Ignition-on/engine-off does not spend the budget; starting the engine enables probes.
  Harness off; off.run(90000, NoData, false);
  assert(off.p.probes.empty()); off.run(90000, NoData);
  assert(off.p.probes[0x0b].size() == 2 && off.p.probes[0x5c].size() == 2);
  Harness masked(ALL_METRICS & ~(1u << Oil) & ~(1u << MAP));
  masked.run(120000, NoData); assert(masked.p.probes.empty());
  std::puts("PASS: bounded direct probes, complete replies, capability override, reconnect budget, ECU filter, engine-off and config mask");
}
