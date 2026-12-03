#include "thermal_alert.hpp"
#include <cassert>
#include <cstdio>

int main() {
  using namespace gti;
  ThermalAlert alert;
  Snapshot s;
  s.state = State::Live;
  s.epoch = 1;
  auto update = [&](uint64_t at, double water, double rpm = 900, bool valid = true) {
    s.now = at;
    s.metrics[Coolant] = {water, at, valid, Support::Confirmed};
    s.metrics[RPM] = {rpm, at, true, Support::Confirmed};
    return alert.update(s, DefaultWarm, DefaultHigh);
  };
  assert(validThermalLimits(85, 110) && !validThermalLimits(99, 110) && !validThermalLimits(95, 100));
  assert(update(1000, 82) == ThermalEvent::None);
  assert(update(2000, 85) == ThermalEvent::None);
  assert(update(21999, 87) == ThermalEvent::None);
  assert(update(22000, 86) == ThermalEvent::Warm);
  assert(update(46000, 89) == ThermalEvent::None);
  s.state = State::Recovering;
  assert(update(46500, 90, 900, false) == ThermalEvent::None);
  s.state = State::Live; ++s.epoch;
  assert(update(50000, 90) == ThermalEvent::None);
  assert(update(71000, 90) == ThermalEvent::None); // a short link loss must not repeat warm-up
  assert(update(72000, 111) == ThermalEvent::None);
  assert(update(76999, 110) == ThermalEvent::None);
  assert(update(77000, 111) == ThermalEvent::High && alert.highActive());
  assert(update(78000, 112) == ThermalEvent::None);
  assert(update(81000, 106) == ThermalEvent::None && alert.highActive());
  assert(update(82000, 105) == ThermalEvent::None && alert.highActive());
  assert(update(101999, 103) == ThermalEvent::None && alert.highActive());
  assert(update(102000, 103) == ThermalEvent::None && !alert.highActive());
  assert(update(109000, 112, 900, false) == ThermalEvent::None);
  assert(update(110000, 112) == ThermalEvent::None);
  assert(update(115000, 112) == ThermalEvent::High);
  assert(update(116000, 95, 0) == ThermalEvent::None);
  assert(update(128000, 95, 0) == ThermalEvent::None && !alert.highActive());
  assert(update(130000, 88) == ThermalEvent::None);
  assert(update(150000, 88) == ThermalEvent::Warm);
  assert(!ThermalAlert::fresh({112, 1000, true, Support::Confirmed}, 10000, 8000));
  std::puts("PASS thermal alert thresholds, persistence, stale data and hysteresis");
}
