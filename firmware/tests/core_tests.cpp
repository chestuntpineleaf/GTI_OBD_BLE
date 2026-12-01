#include "engine.hpp"
#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <cmath>
#include <cstdlib>
#include <random>
using namespace gti;
#define CHECK(x)                                                                                   \
  do {                                                                                             \
    if (!(x)) {                                                                                    \
      std::cerr << __FILE__ << ":" << __LINE__ << " " << #x << "\n";                               \
      std::exit(1);                                                                                \
    }                                                                                              \
  } while (0)
struct Sink : DecoderSink {
  std::vector<Frame> frames;
  int errors = 0, debugs = 0;
  void frame(const Frame& f) override {
    frames.push_back(f);
  }
  void parseError(ParseError) override {
    errors++;
  }
  void debug(const uint8_t*, size_t) override {
    debugs++;
  }
};
std::vector<uint8_t> hex(const std::string& s) {
  std::vector<uint8_t> b;
  for (size_t i = 0; i < s.size(); i += 2)
    b.push_back(std::stoul(s.substr(i, 2), nullptr, 16));
  return b;
}
std::vector<uint8_t> wire(uint8_t seq, uint8_t pid, uint32_t data = 0) {
  bool bitmap = pid == 0 || pid == 0x20 || pid == 0x40;
  bool two = pid == 12 || pid == 0x42;
  std::vector<uint8_t> b = {
      0x55, seq, 13,   0x60, 10,   11,   8,    7, 0xe8, uint8_t(bitmap ? 6 : two ? 4 : 3),
      0x41, pid, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0};
  int n = bitmap ? 4 : two ? 2 : 1;
  for (int i = 0; i < n; i++)
    b[12 + i] = (data >> (8 * (n - i - 1))) & 255;
  for (size_t i = 1; i + 1 < b.size(); i++)
    b.back() ^= b[i];
  std::vector<uint8_t> w{0x55};
  for (size_t i = 1; i < b.size(); i++) {
    if (b[i] == 0x55 || b[i] == 0x56) {
      w.push_back(0x56);
      w.push_back(b[i] == 0x55 ? 2 : 1);
    } else
      w.push_back(b[i]);
  }
  return w;
}
struct Port : EnginePort {
  struct Tx {
    uint8_t seq, pid;
  };
  std::vector<Tx> tx;
  std::vector<std::string> events;
  int reconnects = 0, disconnects = 0;
  bool accept = true;
  bool send(const uint8_t*, size_t, uint8_t s, uint8_t p) override {
    tx.push_back({s, p});
    return accept;
  }
  void reconnect() override {
    reconnects++;
  }
  void disconnect() override {
    disconnects++;
  }
  void event(const char* k, uint32_t, uint32_t) override {
    events.push_back(k);
  }
};
struct Rig {
  Port p;
  Engine e{p};
  uint64_t now = 1000;
  size_t consumed = 0;
  Rig(bool ext = false) {
    e.setExtensions(ext);
    e.start(now);
    e.linkUp(now);
  }
  void step(uint64_t n) {
    for (uint64_t end = now + n; now < end; now += 20)
      e.tick(now);
  }
  void answer(uint32_t v) {
    CHECK(p.tx.size() > consumed);
    auto q = p.tx[consumed++];
    auto b = wire(q.seq, q.pid, v);
    now += 10;
    e.feed(b.data(), b.size(), now);
  }
};
uint32_t bitmap(uint8_t base, std::initializer_list<uint8_t> pids) {
  uint32_t x = 0;
  for (auto p : pids)
    x |= 1u << (32 - (p - base));
  return x;
}
void replay(const char* path) {
  std::ifstream f(path);
  CHECK(f.good());
  std::string line;
  int pairs = 0, late = 0;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#')
      continue;
    std::istringstream in(line);
    unsigned pid;
    double expected;
    int latency;
    std::string tx, rx;
    in >> pid >> expected >> latency >> tx >> rx;
    CHECK(in.good() || in.eof());
    auto request = hex(tx);
    uint8_t seq = request[1];
    if (seq == 0xab)
      seq = request[2] == 1 ? 0xab : 0xaa;
    uint8_t built[32];
    size_t n = buildRead(seq, pid, built, sizeof(built));
    CHECK(n == request.size());
    CHECK(std::equal(request.begin(), request.end(), built));
    Decoder d;
    Sink sink;
    size_t begin = 0;
    while (begin < rx.size()) {
      auto end = rx.find('/', begin);
      auto chunk = hex(rx.substr(begin, end == std::string::npos ? end : end - begin));
      // Fragment every byte, including escape pairs, to exercise stream parsing.
      for (auto b : chunk)
        d.feed(&b, 1, 1000, sink);
      if (end == std::string::npos)
        break;
      begin = end + 1;
    }
    CHECK(sink.frames.size() == 1);
    double v = 0;
    uint32_t bits = 0;
    CHECK(response(sink.frames[0], seq, pid, v, bits));
    CHECK(std::abs(v - expected) < 0.001);
    if (latency > 5000)
      late++;
    pairs++;
  }
  CHECK(pairs == 2600);
  CHECK(late == 1);
  std::cout << "Real capture: " << pairs << " decoded pairs, " << pairs - late
            << " within deadline, " << late << " late sample\n";
}
void protocolTests() {
  for (int p = 0; p < 256; p++)
    for (int seq = 0; seq < 256; seq++) {
      uint8_t b[32];
      size_t n = buildRead(seq, p, b, sizeof(b));
      CHECK((n > 0) == allowedPid(p));
      CHECK(n <= 20);
      if (n) {
        uint8_t tiny[1];
        CHECK(buildRead(seq, p, tiny, 1) == 0);
      }
    }
  Decoder d;
  Sink s;
  auto w = wire(0x55, 12, 0x5655);
  for (auto b : w)
    d.feed(&b, 1, 0, s);
  CHECK(s.frames.size() == 1 && s.frames[0].valid);
  auto bad = w;
  bad.back() ^= 1;
  d.feed(bad.data(), bad.size(), 1, s);
  CHECK(s.errors >= 1);
  d.feed(w.data(), 2, 2, s);
  d.expire(3003, s);
  auto before = s.frames.size();
  d.feed(w.data(), w.size(), 3004, s);
  CHECK(s.frames.size() == before + 1);
  uint8_t debug[] = {0xcc, 'x', 'y'};
  d.feed(debug, 3, 4000, s);
  CHECK(s.debugs == 1);
  // Bounded random garbage under address/undefined sanitizers, then resynchronize.
  std::mt19937 rng(17);
  for (int k = 0; k < 10000; k++) {
    uint8_t b[31];
    for (auto& x : b)
      x = rng();
    d.feed(b, sizeof(b), 5000 + k, s);
  }
  d.expire(30000, s);
  d.feed(w.data(), w.size(), 30001, s);
  CHECK(s.frames.back().valid);
}
void lifecycleTests() {
  Rig r;
  r.step(20);
  r.answer(3200);
  CHECK(r.e.snapshot(r.now).state == State::Live);
  auto good = wire(r.p.tx.back().seq, 12, 3200);
  uint32_t values = r.e.snapshot(r.now).values;
  r.now += 50;
  r.e.feed(good.data(), good.size(), r.now);
  CHECK(r.e.snapshot(r.now).values == values);
  r.step(20000);
  CHECK(r.e.snapshot(r.now).intent);
  CHECK(r.e.snapshot(r.now).state == State::Recovering);
  CHECK(!r.e.snapshot(r.now).metrics[RPM].valid);
  r.step(15000);
  CHECK(r.p.tx.back().pid == 12);
  auto q = r.p.tx.back();
  auto recovery = wire(q.seq, 12, 3600);
  r.e.feed(recovery.data(), recovery.size(), r.now);
  CHECK(r.e.snapshot(r.now).state == State::Live);
  r.e.pause(r.now);
  size_t stopped = r.p.tx.size();
  r.step(60000);
  CHECK(r.p.tx.size() == stopped);
  CHECK(!r.e.snapshot(r.now).intent);
  r.e.resume(r.now);
  r.step(2000);
  CHECK(r.p.tx.size() > stopped);
  r.e.linkDown(r.now, 8);
  CHECK(!r.e.snapshot(r.now).metrics[RPM].valid);
  r.now += 10;
  r.e.linkUp(r.now);
  r.now += 10;
  r.e.feed(recovery.data(), recovery.size(), r.now);
  CHECK(r.e.snapshot(r.now).values == values + 1);
  Rig waiting;
  waiting.step(181000);
  CHECK(waiting.e.snapshot(waiting.now).state == State::Attention);
  CHECK(!waiting.e.snapshot(waiting.now).intent);
  auto tx = waiting.p.tx.size();
  waiting.step(100000);
  CHECK(waiting.p.tx.size() == tx);
  CHECK(waiting.p.disconnects >= 1);
  Rig failed;
  failed.p.accept = false;
  failed.step(20);
  CHECK(failed.e.snapshot(failed.now).state == State::Connecting);
  CHECK(failed.p.reconnects == 2);
}
void rejectedResponseTests() {
  Rig r;
  r.step(20);
  CHECK(r.p.tx.size() == 1 && r.p.tx[0].seq == 1 && r.p.tx[0].pid == 12);
  // Actual unclassified device reply from the 11:19 pre-ignition capture.
  auto shortReply = hex("550104600b60090007");
  r.now = 3048;
  r.e.feed(shortReply.data(), shortReply.size(), r.now);
  CHECK(r.e.snapshot(r.now).unknown == 1);
  CHECK(r.e.snapshot(r.now).values == 0);
  auto wrongPid = wire(1, 13, 50);
  r.e.feed(wrongPid.data(), wrongPid.size(), ++r.now);
  auto wrongSeq = wire(2, 12, 3200);
  r.e.feed(wrongSeq.data(), wrongSeq.size(), ++r.now);
  auto corrupt = wire(1, 12, 3200);
  corrupt.back() ^= 1;
  r.e.feed(corrupt.data(), corrupt.size(), ++r.now);
  r.e.tick(5500);
  CHECK(r.p.tx.size() == 1);
  CHECK(r.e.snapshot(5500).values == 0);
  CHECK(r.e.snapshot(5500).parseErrors > 0);
  auto late = wire(1, 12, 3200);
  r.now = 6001;
  r.e.feed(late.data(), late.size(), r.now);
  CHECK(r.e.snapshot(r.now).values == 0);
  r.e.tick(++r.now);
  CHECK(r.p.tx.size() == 2);
  r.e.feed(late.data(), late.size(), ++r.now);
  CHECK(r.e.snapshot(r.now).values == 0);
  auto current = r.p.tx.back();
  auto valid = wire(current.seq, current.pid, 40);
  r.e.feed(valid.data(), valid.size(), ++r.now);
  CHECK(r.e.snapshot(r.now).values == 1);
  CHECK(r.e.snapshot(r.now).state == State::Live);
}
void capabilitiesTests() {
  Rig r(true);
  bool oil = false, map = false, baro = false;
  for (int i = 0; i < 1000; i++) {
    r.step(100);
    while (r.consumed < r.p.tx.size()) {
      auto p = r.p.tx[r.consumed].pid;
      uint32_t v = 0;
      switch (p) {
      case 0:
        v = bitmap(0, {4, 5, 11, 12, 13, 15, 17, 32});
        break;
      case 32:
        v = bitmap(32, {51, 64});
        break;
      case 64:
        v = bitmap(64, {66, 92});
        break;
      case 12:
        v = 12000;
        break;
      case 5:
        v = 130;
        break;
      case 92:
        v = 145;
        oil = true;
        break;
      case 11:
        v = 165;
        map = true;
        break;
      case 51:
        v = 99;
        baro = true;
        break;
      case 66:
        v = 14000;
        break;
      default:
        v = 50;
      }
      if (p == 92 || p == 11 || p == 51)
        CHECK(r.e.snapshot(r.now)
                  .metrics[p == 92   ? Oil
                           : p == 11 ? MAP
                                     : Baro]
                  .support == Support::Confirmed);
      r.answer(v);
    }
  }
  CHECK(oil && map && baro);
  auto s = r.e.snapshot(r.now);
  CHECK(s.metrics[Oil].value == 105);
  CHECK(s.boost.valid);
  CHECK(std::abs(s.boost.value - 0.66) < 0.00001);
  CHECK(!r.e.snapshot(r.now + 50000).boost.valid);
  Rig unsupported(true);
  for (int i = 0; i < 600; i++) {
    unsupported.step(100);
    while (unsupported.consumed < unsupported.p.tx.size()) {
      auto p = unsupported.p.tx[unsupported.consumed].pid;
      CHECK(p != 0x5c && p != 0x0b && p != 0x33 && p != 0x20 && p != 0x40);
      unsupported.answer(p == 0 ? bitmap(0, {5, 12, 13}) : 3200);
    }
  }
  CHECK(unsupported.e.snapshot(unsupported.now).metrics[Oil].support == Support::Unsupported);
  CHECK(!unsupported.e.snapshot(unsupported.now).boost.valid);
}
int main(int argc, char** argv) {
  CHECK(argc == 1 || argc == 2);
  protocolTests();
  lifecycleTests();
  rejectedResponseTests();
  capabilitiesTests();
  if(argc == 2) replay(argv[1]);
  std::cout << "PASS: protocol, bounds, recovery, deadlines, user intent, capability gating, "
               "freshness (private capture replay optional)\n";
}
