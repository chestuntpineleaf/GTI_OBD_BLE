#include "engine.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace gti {
static constexpr uint8_t PIDS[] = {0x0c, 0x0d, 0x05, 0x5c, 0x0b, 0x33, 0x0f, 0x11, 0x42, 0x04, 0x10,0x0e,6,7,0x23,0x3c,0x43,0x44,0x46,0x49,0x4a,0x45,0x4c,0x5e};
// Target re-read periods. One request is in flight at a time and requests are spaced by
// config_.interval, so when the budget is short every metric slows down in proportion to 1/PERIOD.
// Fast driving signals (RPM, MAP, throttle, speed) get the short periods; slow temperatures and
// trims keep long ones. freshnessGuard() re-reads anything about to go stale before that happens.
static constexpr uint64_t PERIOD[] = {250,   600,   6000, 6000,  300,
                                      30000, 4000,  500,  10000, 1500, 3000,3000,5000,30000,3000,15000,3000,5000,40000,1500,10000,5000,5000,5000};
// A metric on the visible page is scheduled as if its period were this many times shorter.
static constexpr double FOCUS_BOOST = 3.0;
// Re-read a metric once its last request is this fraction of its stale limit old.
static constexpr double GUARD_FRACTION = 0.6;
static constexpr uint64_t STALE[] = {7000,  8000,  20000, 20000, 7000,
                                     45000, 30000, 15000, 40000, 25000, 60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000};
static int indexOf(uint8_t p) {
  for (int i = 0; i < MetricCount; i++)
    if (PIDS[i] == p)
      return i;
  return -1;
}
uint8_t Engine::pid(MetricId i) {
  return PIDS[i];
}
uint64_t Engine::staleAfter(MetricId i) {
  return STALE[i];
}
const char* stateName(State s) {
  switch (s) {
  case State::Stopped:
    return "STOPPED";
  case State::Connecting:
    return "SEARCHING";
  case State::WaitingECU:
    return "WAITING FOR ECU";
  case State::Live:
    return "LIVE";
  case State::Recovering:
    return "RECOVERING";
  case State::Paused:
    return "PAUSED";
  default:
    return "RETRY REQUIRED";
  }
}
void Engine::transition(State s) {
  if (s != snap_.state) {
    snap_.state = s;
    port_.event("state", uint32_t(s));
  }
}
void Engine::invalidate() {
  for (auto& m : snap_.metrics)
    m.valid = false;
  snap_.boost.valid = false;
  pending_ = {};
  decoder_.reset();
  elmBuffer_.reset();
}
void Engine::start(uint64_t now) {
  autoRetry_=0;
  now_ = now;
  snap_.intent = true;
  incident_ = true;
  incidentStart_ = now;
  cycles_ = 0;
  failures_ = probes_ = 0;
  probing_ = false;
  invalidate();
  transition(State::Connecting);
  port_.reconnect();
}
void Engine::pause(uint64_t now) {
  autoRetry_=0;
  now_ = now;
  snap_.intent = false;
  pending_ = {};
  probing_ = false;
  transition(State::Paused);
  port_.event("user_pause");
}
void Engine::resume(uint64_t now) {
  now_ = now;
  snap_.intent = true;
  incident_ = true;
  incidentStart_ = now;
  cycles_ = failures_ = probes_ = 0;
  probing_ = false;
  nextSend_ = now;
  pending_ = {};
  if (snap_.linked)
    transition(State::WaitingECU);
  else {
    transition(State::Connecting);
    port_.reconnect();
  }
  port_.event("user_resume");
}
void Engine::stop(uint64_t now) {
  autoRetry_=0;
  now_ = now;
  snap_.intent = false;
  invalidate();
  transition(State::Stopped);
  port_.disconnect();
}
void Engine::linkUp(uint64_t now) {
  now_ = now;
  snap_.linked = true;
  snap_.epoch++;
  invalidate();
  failures_ = probes_ = 0;
  probing_ = false;
  nextSend_ = now;
  lastSend_ = now >= 1000 ? now - 1000 : 0;
  due_.fill(now);
  lastReq_.fill(now); // ages count from link-up, so never-read metrics are not starved
  pidFailures_.fill(0);
  capKnown_.fill(false);
  capTries_.fill(0);
  baselineValues_ = 0;
  lastDiscovery_ = 0;
  for (size_t i = 0; i < MetricCount; i++)
    snap_.metrics[i].support = (directConfirmed_ & (1u << i)) ? Support::Confirmed :
                              i <= Coolant ? Support::Observed : Support::Unknown;
  initializing_ = elm_; initStep_=0;
  port_.event("link_ready", snap_.epoch);
  if (snap_.intent)
    transition(State::WaitingECU);
}
void Engine::linkDown(uint64_t now, int reason) {
  now_ = now;
  snap_.linked = false;
  invalidate();
  port_.event("link_down", uint32_t(reason));
  if (snap_.intent && snap_.state != State::Attention) {
    if (!incident_) {
      incident_ = true;
      incidentStart_ = now;
      cycles_ = 0;
    }
    transition(State::Connecting);
  }
}
void Engine::giveUp() {
  pending_ = {};
  snap_.intent = false;
  autoRetry_ = elm_ ? now_ + 30000 : 0;
  probing_ = false;
  transition(State::Attention);
  port_.event("recovery_budget_exhausted", cycles_);
  port_.disconnect();
}
void Engine::recover() {
  if (!incident_) {
    incident_ = true;
    incidentStart_ = now_;
    cycles_ = 0;
  }
  probing_ = true;
  probes_ = 0;
  pending_ = {};
  nextSend_ = now_ + 15000;
  transition(State::Recovering);
  port_.event("probe_backoff", 15000);
}
void Engine::transportFault(uint64_t now, const char* why) {
  now_ = now;
  port_.event(why);
  pending_ = {};
  decoder_.reset();
  elmBuffer_.reset();
  if (!snap_.intent)
    return;
  if (!incident_) {
    incident_ = true;
    incidentStart_ = now;
    cycles_ = 0;
  }
  if (++cycles_ > 3) {
    giveUp();
    return;
  }
  snap_.recoveries++;
  transition(State::Connecting);
  port_.reconnect();
}
void Engine::timeout() {
  uint8_t p = pending_.pid;
  if (pending_.directProbe) {
    if (!elmBuffer_.text().empty()) port_.probeReply(p, elmBuffer_.text());
    port_.event("direct_probe_timeout", p);
  }
  pending_.active = false;
  snap_.timeouts++;
  port_.event("request_timeout", pending_.seq, p);
  if(elm_){transportFault(now_,"elm_timeout_resync");return;}
  if (p == 0 || p == 0x20 || p == 0x40) {
    port_.event("capability_timeout", p);
    nextSend_ = now_ + 1000;
    return;
  }
  int i = indexOf(p);
  if (i >= 0) {
    if (++pidFailures_[i] >= 3) {
      due_[i] = now_ + 30000;
      if (i > Coolant) {
        snap_.metrics[i].support = Support::Suppressed;
        snap_.metrics[i].valid = false;
        port_.event("optional_pid_suppressed", p);
      }
    }
  }
  failures_++;
  if (probing_) {
    if (++probes_ >= 2) {
      probing_ = false;
      if (++cycles_ > 3) {
        giveUp();
        return;
      }
      snap_.recoveries++;
      transition(State::Connecting);
      port_.event("rebuild_gatt", cycles_);
      port_.reconnect();
    } else
      nextSend_ = now_ + 15000;
  } else if (failures_ >= 3 && (!snap_.lastValue || now_ - snap_.lastValue >= 12000))
    recover();
}
int Engine::discovery() {
  if (!extensions_ || baselineValues_ < 3)
    return -1;
  for (int i = 0; i < 3; i++) {
    if (i && (!capKnown_[i - 1] ||
              !supportBit(capabilities_[i - 1], uint8_t((i - 1) * 32), uint8_t(i * 32))))
      break;
    if (!capKnown_[i] && capTries_[i] < 2)
      return i * 32;
  }
  return -1;
}
void Engine::updateCapabilities() {
  for (int i = Oil; i < MetricCount; i++) {
    // A matched response is stronger evidence than an absent support bit. Never erase it
    // when a later capability group arrives; repeated read failures still suppress the PID.
    if ((directConfirmed_ & (1u << i)) || snap_.metrics[i].valid ||
        snap_.metrics[i].support == Support::Suppressed) continue;
    uint8_t p = PIDS[i];
    int group = (p - 1) / 32;
    bool unreachable = false;
    for (int j = 0; j < group; j++)
      if (capKnown_[j] && !supportBit(capabilities_[j], j * 32, (j + 1) * 32))
        unreachable = true;
    if (unreachable)
      snap_.metrics[i].support = Support::Unsupported;
    else if (capKnown_[group])
      snap_.metrics[i].support = supportBit(capabilities_[group], group * 32, p)
                                     ? Support::Confirmed
                                     : Support::Unsupported;
  }
}
int Engine::directProbe() const {
  const auto& rpm = snap_.metrics[RPM];
  if (!elm_ || !extensions_ || baselineValues_ < 3 || !rpm.valid || rpm.value <= 0 ||
      now_ - rpm.at > STALE[RPM]) return -1;
  // Only the two requested, standard Mode 01 measurements. No PID sweep or ECU writes.
  for (int k = 0; k < 2; k++) {
    int i = k == 0 ? MAP : Oil;
    if ((config_.mask & (1u << i)) && snap_.metrics[i].support == Support::Unsupported &&
        directTries_[k] < 2 && now_ >= directDue_[k]) return i;
  }
  return -1;
}
bool Engine::schedulable(int i) const {
  if(!elm_ && i>=10)return false;
  if(elm_ && !(config_.mask & (1u<<i)))return false;
  auto s = snap_.metrics[i].support;
  return s == Support::Observed || s == Support::Confirmed;
}
double Engine::period(int i) const {
  return (focus_.load(std::memory_order_relaxed) & (1u << i)) ? PERIOD[i] / FOCUS_BOOST : double(PERIOD[i]);
}
int Engine::chooseMetric() {
  // 1) Freshness guard: the most overdue metric relative to its stale limit, so a short budget
  //    cannot starve slow metrics into showing "--". Failure back-off (due_ in the future after
  //    repeated timeouts) still wins over the guard.
  int best = -1;
  double score = -1;
  for (int i = 0; i < MetricCount; i++) {
    if (!schedulable(i) || (pidFailures_[i] >= 3 && now_ < due_[i]))
      continue;
    double age = double(now_ - lastReq_[i]) / STALE[i];
    if (age >= GUARD_FRACTION && age > score) {
      best = i;
      score = age;
    }
  }
  if (best >= 0)
    return best;
  // 2) Otherwise the most late metric relative to its (focus-adjusted) period.
  for (int i = 0; i < MetricCount; i++) {
    if (!schedulable(i) || now_ < due_[i])
      continue;
    double late = double(now_ - due_[i]) / period(i);
    if (late > score) {
      best = i;
      score = late;
    }
  }
  return best;
}
void Engine::focus(uint32_t mask) { focus_.store(mask & ((1u << MetricCount) - 1), std::memory_order_relaxed); }
void Engine::sendPid(uint8_t p, bool directProbe) {
  uint8_t buf[32];
  uint8_t seq = sequence_++;
  size_t n = elm_ ? size_t(std::snprintf(reinterpret_cast<char*>(buf),sizeof(buf),"01%02X\r",p)) : buildRead(seq, p, buf, sizeof(buf));
  if (!n || n > 20) {
    port_.event("write_rejected", p);
    giveUp();
    return;
  }
  pending_ = {true, seq, p, now_, now_ + (elm_ ? 10000 : 5000), directProbe};
  lastSend_ = now_;
  nextSend_ = now_ + (elm_ ? config_.interval : 1000);
  snap_.pendingPid = p;
  if (!port_.send(buf, n, seq, p)) {
    pending_ = {};
    transportFault(now_, "tx_submit_failed");
    return;
  }
  snap_.tx++;
}
void Engine::tick(uint64_t now) {
  now_ = now;
  if(elm_ && autoRetry_ && now>=autoRetry_){autoRetry_=0;start(now);}
  if(!elm_)decoder_.expire(now, *this);
  if (!snap_.intent || snap_.state == State::Attention)
    return;
  if (incident_ && now - incidentStart_ >= 180000) {
    giveUp();
    return;
  }
  if (pending_.active && now > pending_.deadline)
    timeout();
  if (!snap_.intent || snap_.state == State::Attention || snap_.state == State::Connecting ||
      !snap_.linked || pending_.active || now < nextSend_ || now - lastSend_ < (elm_ ? config_.interval : 1000))
    return;
  if(initializing_){sendInit();return;}
  if (probing_) {
    sendPid(0x0c);
    return;
  }
  int d = discovery();
  if (d >= 0 && lastDiscovery_ >= 4) {
    capTries_[d / 32]++;
    lastDiscovery_ = 0;
    sendPid(uint8_t(d));
    return;
  }
  int probe = directProbe();
  if (probe >= 0 && lastDiscovery_ >= 4) {
    int k = probe == MAP ? 0 : 1;
    directTries_[k]++;
    directDue_[k] = now + 60000;
    lastDiscovery_ = 0;
    lastReq_[probe] = now;
    due_[probe] = now + uint64_t(period(probe));
    port_.event("direct_probe_start", PIDS[probe], directTries_[k]);
    sendPid(PIDS[probe], true);
    return;
  }
  int i = chooseMetric();
  if (i < 0)
    return;
  due_[i] = now + uint64_t(period(i));
  lastReq_[i] = now;
  lastDiscovery_++;
  sendPid(PIDS[i]);
}
void Engine::feed(const uint8_t* p, size_t n, uint64_t now) {
  now_ = now;
  snap_.rx++;
  if(!elm_){decoder_.feed(p,n,now,*this);return;}
  for(size_t i=0;i<n;i++)if(elmBuffer_.push(p[i])){elmPrompt();elmBuffer_.reset();}
}
void Engine::parseError(ParseError e) {
  snap_.parseErrors++;
  port_.event("parse_error", uint32_t(e));
}
void Engine::debug(const uint8_t*, size_t n) {
  port_.event("debug_text", n);
}
void Engine::frame(const Frame& f) {
  if (!f.valid)
    return;
  if (!pending_.active || now_ > pending_.deadline) {
    snap_.late++;
    port_.event("unsolicited_or_late", f.seq());
    return;
  }
  if (f.seq() != pending_.seq) {
    snap_.late++;
    port_.event("wrong_sequence", f.seq(), pending_.seq);
    return;
  }
  double value = 0;
  uint32_t bits = 0;
  uint8_t p = pending_.pid;
  if (!response(f, pending_.seq, p, value, bits)) {
    snap_.unknown++;
    port_.event("unknown_valid_frame", f.seq(), f.len());
    return;
  }
  acceptValue(p,value,bits);
}
void Engine::acceptValue(uint8_t p,double value,uint32_t bits){
  uint32_t latency = uint32_t(now_ - pending_.sent);
  if (pending_.directProbe) {
    int i = indexOf(p);
    if (i >= 0) directConfirmed_ |= 1u << i;
    port_.event("direct_probe_valid", p, latency);
  }
  pending_ = {};
  if (p == 0 || p == 0x20 || p == 0x40) {
    capabilities_[p / 32] = bits;
    capKnown_[p / 32] = true;
    updateCapabilities();
    port_.event("capabilities", p, bits);
    return;
  }
  int i = indexOf(p);
  if (i < 0)
    return;
  snap_.metrics[i].support=Support::Confirmed;
  snap_.metrics[i].value = value;
  snap_.metrics[i].at = now_;
  snap_.metrics[i].valid = true;
  pidFailures_[i] = 0;
  snap_.values++;
  snap_.lastValue = now_;
  failures_ = 0;
  if (baselinePid(p))
    baselineValues_++;
  if (snap_.state != State::Live) {
    stableSince_ = now_;
    port_.event("data_resumed", latency);
  }
  probing_ = false;
  probes_ = 0;
  transition(State::Live);
  // A successful matched vehicle response ends waiting/probing. New incidents have their own
  // budget.
  incident_ = false;
  if (now_ - stableSince_ >= 60000)
    cycles_ = 0;
  port_.event("value", p, latency);
}
static const char* INIT[]={"ATZ\r","ATE0\r","ATL0\r","ATS1\r","ATH1\r","ATD0\r","ATSP6\r","ATCAF1\r","ATSH7DF\r"};
void Engine::sendInit(){
 const char* cmd=INIT[initStep_];pending_={true,sequence_++,0xff,now_,now_+5000};lastSend_=now_;nextSend_=now_+config_.interval;
 if(!port_.send(reinterpret_cast<const uint8_t*>(cmd),strlen(cmd),pending_.seq,0xff)){pending_={};transportFault(now_,"elm_init_write_failed");}else snap_.tx++;
}
void Engine::elmPrompt(){
 if(!pending_.active||!snap_.linked||now_>pending_.deadline){snap_.late++;return;}
 if(elmBuffer_.overflow()){
  if(pending_.directProbe){
   port_.probeReply(pending_.pid, elmBuffer_.text());
   port_.event("direct_probe_overflow", pending_.pid);
  }
  transportFault(now_,"elm_overflow");return;
 }
 if(initializing_){
  if(!elmInitOK(elmBuffer_.text(),initStep_)){transportFault(now_,"elm_init_rejected");return;}
  pending_={};if(++initStep_==sizeof(INIT)/sizeof(*INIT)){initializing_=false;port_.event("elm_initialized");}return;
 }
 double value=0;uint32_t bits=0;uint8_t p=pending_.pid;
 if(pending_.directProbe) port_.probeReply(p, elmBuffer_.text());
 if(elmValue(elmBuffer_.text(),p,value,bits)){acceptValue(p,value,bits);return;}
 if(pending_.directProbe){
  port_.event("direct_probe_no_value",p);pending_={};return;
 }
 port_.event("elm_no_matching_value",p);pending_.active=false;snap_.timeouts++;
 int i=indexOf(p);if(i>Coolant && ++pidFailures_[i]>=2){snap_.metrics[i].support=Support::Suppressed;snap_.metrics[i].valid=false;}
 if(baselinePid(p)&&++failures_>=3)recover();
}
Snapshot Engine::snapshot(uint64_t now) const {
  Snapshot s = snap_;
  s.now = now;
  for (int i = 0; i < MetricCount; i++)
    if (s.metrics[i].valid && now - s.metrics[i].at > STALE[i])
      s.metrics[i].valid = false;
  const auto& m = s.metrics[MAP];
  const auto& b = s.metrics[Baro];
  s.boost.support = (m.support == Support::Unsupported || b.support == Support::Unsupported)
                        ? Support::Unsupported
                        : Support::Unknown;
  if (m.valid && b.valid) {
    s.boost = {(m.value - b.value) / 100.0, std::min(m.at, b.at), true, Support::Confirmed};
  }
  if (!s.intent) {
    for (auto& m : s.metrics)
      m.valid = false;
    s.boost.valid = false;
  }
  return s;
}
} // namespace gti
