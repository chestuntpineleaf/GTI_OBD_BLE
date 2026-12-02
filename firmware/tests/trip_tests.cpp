// Host tests for the board trip log: record encoding and the 3-day / byte-budget retention rule.
#include "trip_log.hpp"
#include "companion_protocol.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <iostream>
using namespace gti;
using namespace gti::trip;

static bool has(const std::vector<uint32_t>& v, uint32_t d) { return std::find(v.begin(), v.end(), d) != v.end(); }

int main() {
  // Calendar days in UTC+8: 2026-12-02 00:30 local is 2026-12-01 16:30 UTC.
  const int64_t ms = 1796142600000LL;           // 2026-12-01T16:30:00Z
  assert(dayOf(ms, 480) == dayOf(ms, 0) + 1);   // already the next local day
  assert(secondOfDay(ms, 480) == 30 * 60);
  assert(dayOf(0, 0) == UNKNOWN_DAY && dayOf(-5, 0) == UNKNOWN_DAY);

  // Encoding round trip, including invalid metrics and negative values.
  Snapshot s{};
  s.state = State::Live;
  s.metrics[RPM] = {3250, 0, true, Support::Confirmed};
  s.metrics[Oil] = {102.4, 0, true, Support::Confirmed};
  s.metrics[Voltage] = {14.07, 0, true, Support::Confirmed};
  s.metrics[Intake] = {-7.3, 0, true, Support::Confirmed};
  s.metrics[Speed].valid = false;
  uint8_t rec[RECORD];
  encode(s, 12345 | UPTIME_FLAG, rec);
  Decoded d = decode(rec);
  assert(d.uptime && d.time == 12345 && d.state == uint8_t(State::Live));
  assert(d.valid[0] && d.value[0] == 3250);
  assert(!d.valid[1]);
  assert(d.valid[3] && std::abs(d.value[3] - 102.4) < 0.051);
  assert(d.valid[8] && std::abs(d.value[8] - 14.07) < 0.0051);
  assert(d.valid[6] && std::abs(d.value[6] + 7.3) < 0.051);
  uint8_t hdr[HEADER];
  encodeHeader(20789, 480, hdr);
  assert(get32(hdr) == MAGIC && get32(hdr + 4) == 20789 && int16_t(get16(hdr + 8)) == 480);

  // Retention: three days kept; a fourth day removes the oldest.
  Plan p = retention({{100, 1000}, {101, 1000}, {102, 1000}}, 102);
  assert(p.remove.empty() && !p.stop);
  p = retention({{100, 1000}, {101, 1000}, {102, 1000}}, 103);
  assert(p.remove.size() == 1 && has(p.remove, 100) && !p.stop);
  p = retention({{98, 10}, {99, 10}, {100, 10}, {101, 10}}, 101);
  assert(p.remove.size() == 1 && has(p.remove, 98));
  // Unknown-day data (day 0) is the oldest, so it goes first.
  p = retention({{UNKNOWN_DAY, 500}, {200, 10}, {201, 10}}, 202);
  assert(p.remove.size() == 1 && has(p.remove, UNKNOWN_DAY));
  // Byte budget: older days go even within 3 days; today is never removed.
  p = retention({{300, 900}, {301, 900}, {302, 900}}, 302, 2000);
  assert(p.remove.size() == 1 && has(p.remove, 300) && !p.stop);
  p = retention({{300, 900}, {301, 900}, {302, 2500}}, 302, 2000);
  assert(p.remove.size() == 2 && !has(p.remove, 302) && p.stop);
  // Today missing from the list (first record of the day) still counts as a day.
  p = retention({{400, 1}, {401, 1}, {402, 1}}, 403);
  assert(p.remove.size() == 1 && has(p.remove, 400));
  // Phone time sync packet (characteristic 0004).
  uint8_t tb[11] = {1};
  for (int i = 0; i < 8; i++) tb[1 + i] = uint8_t(uint64_t(ms) >> (8 * i));
  tb[9] = uint8_t(480 & 0xff); tb[10] = uint8_t(480 >> 8);
  WallTime wt;
  assert(decodeTime(tb, 11, wt) && wt.unixMs == ms && wt.tzMinutes == 480);
  assert(!decodeTime(tb, 10, wt));
  tb[0] = 2; assert(!decodeTime(tb, 11, wt)); tb[0] = 1;
  tb[10] = 0x7f; assert(!decodeTime(tb, 11, wt));               // offset out of range
  std::cout << "PASS: trip log (record round trip, local day, 3-day retention, byte budget, unknown day first, time sync packet)\n";
}
