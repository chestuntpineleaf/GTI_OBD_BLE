#pragma once
#include <atomic>
#include "protocol.hpp"
#include "elm.hpp"
#include "companion_protocol.hpp"
namespace gti {
enum class State : uint8_t { Stopped, Connecting, WaitingECU, Live, Recovering, Paused, Attention };
enum class Support : uint8_t { Observed, Unknown, Confirmed, Unsupported, Suppressed };
enum MetricId : uint8_t {
  RPM,
  Speed,
  Coolant,
  Oil,
  MAP,
  Baro,
  Intake,
  Throttle,
  Voltage,
  Load,
  MAF, Timing, ShortTrim, LongTrim, RailPressure, Catalyst, AbsoluteLoad, Lambda,
  Ambient, PedalD, PedalE, RelativeThrottle, CommandedThrottle, FuelRate,
  MetricCount
};
struct Metric {
  double value = 0;
  uint64_t at = 0;
  bool valid = false;
  Support support = Support::Unknown;
};
// One tyre from an external BLE TPMS sensor. Standard OBD has no tyre pressure, so the
// engine never fills these; a sensor source does. Order: FL, FR, RL, RR.
struct Tyre {
  double kpa = 0, celsius = 0;
  uint64_t at = 0;
  bool valid = false;
};
struct Snapshot {
  std::array<Metric, MetricCount> metrics{};
  std::array<Tyre, 4> tyres{};
  bool tyreSensors = false;  // at least one sensor is paired
  Metric boost{};
  State state = State::Stopped;
  bool intent = false, linked = false;
  uint32_t epoch = 0;
  uint32_t tx = 0, rx = 0, values = 0, timeouts = 0, late = 0, unknown = 0, parseErrors = 0,
           recoveries = 0;
  int rssi = -127;
  uint64_t now = 0, lastValue = 0;
  uint8_t pendingPid = 0;
};
struct EnginePort {
  virtual ~EnginePort() = default;
  virtual bool send(const uint8_t*, size_t, uint8_t seq, uint8_t pid) = 0;
  virtual void reconnect() = 0;
  virtual void disconnect() = 0;
  virtual void event(const char* kind, uint32_t a = 0, uint32_t b = 0) = 0;
  // Complete ELM reply for a bounded capability override probe, kept apart from rolling traffic.
  virtual void probeReply(uint8_t, const std::string&) {}
};
class Engine : private DecoderSink {
  EnginePort& port_;
  Decoder decoder_;
  bool elm_=false; ElmBuffer elmBuffer_; unsigned initStep_=0; bool initializing_=false;
  uint64_t autoRetry_=0; CollectorConfig config_;
  void elmPrompt(); void sendInit(); void acceptValue(uint8_t,double,uint32_t);
  Snapshot snap_{};
  uint64_t now_ = 0, nextSend_ = 0, lastSend_ = 0, incidentStart_ = 0, stableSince_ = 0;
  bool incident_ = false, probing_ = false, extensions_ = true;
  uint8_t sequence_ = 1, failures_ = 0, probes_ = 0, cycles_ = 0;
  struct Pending {
    bool active = false;
    uint8_t seq = 0, pid = 0;
    uint64_t sent = 0, deadline = 0;
    bool directProbe = false;
  } pending_;
  std::array<uint64_t, MetricCount> due_{};
  std::array<uint64_t, MetricCount> lastReq_{};
  std::atomic<uint32_t> focus_{0};
  std::array<uint8_t, MetricCount> pidFailures_{};
  std::array<uint32_t, 3> capabilities_{};
  std::array<bool, 3> capKnown_{};
  std::array<uint8_t, 3> capTries_{};
  uint32_t baselineValues_ = 0;
  uint8_t lastDiscovery_ = 0;
  // Lifetime budget survives reconnects; a fresh boot permits a new verification.
  std::array<uint8_t, 2> directTries_{};
  std::array<uint64_t, 2> directDue_{};
  uint32_t directConfirmed_ = 0;
  void frame(const Frame&) override;
  void parseError(ParseError) override;
  void debug(const uint8_t*, size_t) override;
  void invalidate();
  void transition(State);
  void timeout();
  void sendPid(uint8_t, bool directProbe = false);
  int directProbe() const;
  void recover();
  void giveUp();
  void updateCapabilities();
  int chooseMetric();
  bool schedulable(int) const;
  double period(int) const;
  int discovery();

public:
  /** Metrics shown on the visible page (bit = MetricId); they are polled about 3x more often.
   *  Safe to call from the UI task. */
  void focus(uint32_t mask);
  explicit Engine(EnginePort& p, bool elm=false) : port_(p), elm_(elm) {
    for (size_t i = 0; i < MetricCount; i++)
      snap_.metrics[i].support = i <= Coolant ? Support::Observed : Support::Unknown;
  }
  void configure(const CollectorConfig& c){config_=c;}
  void start(uint64_t now);
  void pause(uint64_t now);
  void resume(uint64_t now);
  void stop(uint64_t now);
  void linkUp(uint64_t now);
  void linkDown(uint64_t now, int reason);
  void feed(const uint8_t*, size_t, uint64_t now);
  void tick(uint64_t now);
  void transportFault(uint64_t now, const char* reason);
  void setRssi(int n) {
    snap_.rssi = n;
  }
  void setExtensions(bool v) {
    extensions_ = v;
  }
  Snapshot snapshot(uint64_t now) const;
  bool wantsLink() const {
    return snap_.intent && snap_.state != State::Attention;
  }
  static uint8_t pid(MetricId);
  static uint64_t staleAfter(MetricId);
};
const char* stateName(State);
} // namespace gti
