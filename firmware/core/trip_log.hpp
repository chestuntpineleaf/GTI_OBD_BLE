#pragma once
// Board-side trip data: compact 1 Hz records in one file per calendar day.
// Pure logic (no ESP-IDF), so encoding and the retention rule are host-tested.
//
// Policy:
//   * The board records only while the phone is NOT subscribed; when the phone is connected,
//     the phone keeps the data and the board does not duplicate it.
//   * At most KEEP_DAYS calendar days are kept. Starting a new day removes the oldest day.
//   * A byte budget is the backstop: when over budget the oldest day goes first; if today alone
//     is over budget, recording stops for today (the display keeps working).
//   * The board has no battery clock. The phone sends wall time when it connects. Until then the
//     board files records under the last day it knew (kept in NVS), or day 0 if it never knew one.
#include "engine.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gti::trip {
constexpr uint32_t MAGIC = 0x31445447;          // "GTD1" little endian
constexpr size_t HEADER = 16, RECORD = 28;
constexpr uint32_t KEEP_DAYS = 3;
constexpr uint32_t UNKNOWN_DAY = 0;              // 1970-01-01 is never a real driving day
constexpr uint64_t BUDGET = 2u * 1024 * 1024;    // of the 4 MB log partition
constexpr uint32_t UPTIME_FLAG = 0x80000000u;    // record time is board uptime, not time of day
// Metrics stored per record and their scale (value * scale is stored as int16).
constexpr MetricId FIELDS[10] = {RPM, Speed, Coolant, Oil, MAP, Baro, Intake, Throttle, Voltage, Load};
constexpr double SCALE[10] = {1, 1, 10, 10, 1, 1, 10, 10, 100, 10};

// Local calendar day number since 1970-01-01.
inline uint32_t dayOf(int64_t unixMs, int tzMinutes) {
  const int64_t local = unixMs + int64_t(tzMinutes) * 60000;
  return local <= 0 ? UNKNOWN_DAY : uint32_t(local / 86400000);
}
inline uint32_t secondOfDay(int64_t unixMs, int tzMinutes) {
  const int64_t local = unixMs + int64_t(tzMinutes) * 60000;
  return local <= 0 ? 0 : uint32_t((local % 86400000) / 1000);
}

inline void put16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
inline void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (8 * i)); }
inline uint16_t get16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
inline uint32_t get32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

inline void encodeHeader(uint32_t day, int tzMinutes, uint8_t out[HEADER]) {
  std::memset(out, 0, HEADER);
  put32(out, MAGIC);
  put32(out + 4, day);
  put16(out + 8, uint16_t(int16_t(tzMinutes)));
  put16(out + 10, uint16_t(RECORD));
}

// time: second of day, or uptime seconds with UPTIME_FLAG when the wall clock is unknown.
inline void encode(const Snapshot& s, uint32_t time, uint8_t out[RECORD]) {
  std::memset(out, 0, RECORD);
  put32(out, time);
  uint16_t valid = 0;
  for (int i = 0; i < 10; i++) {
    const auto& m = s.metrics[FIELDS[i]];
    if (!m.valid) continue;
    const double v = std::clamp(m.value * SCALE[i], -32768.0, 32767.0);
    valid |= uint16_t(1u << i);
    put16(out + 6 + 2 * i, uint16_t(int16_t(v < 0 ? v - 0.5 : v + 0.5)));
  }
  put16(out + 4, valid);
  out[26] = uint8_t(s.state);
}

struct Decoded { uint32_t time; bool uptime; bool valid[10]; double value[10]; uint8_t state; };
inline Decoded decode(const uint8_t in[RECORD]) {
  Decoded d{};
  const uint32_t t = get32(in);
  d.uptime = (t & UPTIME_FLAG) != 0;
  d.time = t & ~UPTIME_FLAG;
  const uint16_t valid = get16(in + 4);
  for (int i = 0; i < 10; i++) {
    d.valid[i] = (valid >> i) & 1;
    d.value[i] = int16_t(get16(in + 6 + 2 * i)) / SCALE[i];
  }
  d.state = in[26];
  return d;
}

struct File { uint32_t day; uint64_t bytes; };
struct Plan { std::vector<uint32_t> remove; bool stop = false; };

// Which day files to delete so that at most keepDays days remain (today included) and the total
// fits the budget. Today is never deleted; if today alone does not fit, stop = true.
inline Plan retention(std::vector<File> files, uint32_t today, uint64_t budget = BUDGET,
                      uint32_t keepDays = KEEP_DAYS) {
  Plan plan;
  std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.day < b.day; });
  bool hasToday = false;
  for (const auto& f : files) hasToday |= f.day == today;
  size_t days = files.size() + (hasToday ? 0 : 1);
  uint64_t total = 0;
  for (const auto& f : files) total += f.bytes;
  for (const auto& f : files) {
    if (f.day == today) continue;
    if (days <= keepDays && total <= budget) break;
    plan.remove.push_back(f.day);
    days--;
    total -= f.bytes;
  }
  plan.stop = total > budget;
  return plan;
}
} // namespace gti::trip
