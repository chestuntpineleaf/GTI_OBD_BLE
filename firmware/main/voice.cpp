#include "voice.hpp"
#include "sound.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace voice {
namespace {
std::atomic<State> status{State::Idle};
std::atomic<uint16_t> phoneResult{0};
std::atomic<uint8_t> playbackResult{0};
std::atomic<bool> refreshPhase{false};
std::atomic<bool> firstSample{false}, replyEnded{false};
std::atomic<size_t> buffered{0};
uint8_t* samples = nullptr;
uint8_t* replySamples = nullptr;
constexpr size_t MaxReply = 8000 * 18;
constexpr size_t PlayAhead = 4800; // 0.6 s over the phone link before feeding I2S.
size_t replyLength = 0, replyReceived = 0;
std::atomic<uint8_t> replyId{0};
bool streaming = false;
bool local = false;
size_t length = 0, sent = 0;
bool headerSent = false;
uint8_t request = 0;
uint32_t phaseSince = 0;
}

State state() { return status.load(); }
uint8_t* buffer() { return samples; }

void start(bool linkReady, bool localTest) {
  const auto old = state();
  if (old == State::Listening || old == State::Sending || old == State::Thinking || old == State::Speaking)
    return;
  if (!localTest && !linkReady) { status = State::NoPhone; return; }
  if (!samples) samples = static_cast<uint8_t*>(heap_caps_malloc(MaxSamples, MALLOC_CAP_SPIRAM));
  if (!samples) { status = State::MicError; return; }
  local = localTest;
  status = State::Listening;
  if (!sound::record()) status = State::MicError;
}

void captured(size_t count) {
  if (!count) { status = State::MicError; return; }
  if (local) { status = State::Done; return; }
  length = count;
  sent = 0;
  headerSent = false;
  if (++request == 0) ++request;
  phaseSince = 0;
  phoneResult = 0;
  replyLength = replyReceived = 0;
  buffered = 0;
  replyEnded = false;
  firstSample = false;
  playbackResult = 0;
  refreshPhase = false;
  status = State::Sending;
}

void result(uint8_t id, uint8_t code) { phoneResult.store(uint16_t(id) << 8 | code); }

static bool startReply() {
  playbackResult = 0;
  refreshPhase = true;
  status = State::Speaking;
  if (sound::reply()) return true;
  status = State::Thinking;
  return false;
}

bool receiveReply(const uint8_t* packet, size_t size) {
  if (size < 2) return false;
  const State current = state();
  const bool test = packet[1] == 0;
  const bool begin = (packet[0] == 4 || packet[0] == 8) && size == 5;
  const bool idle = current != State::Listening && current != State::Sending
      && current != State::Thinking && current != State::Speaking;
  if (begin) {
    if ((test && !idle) || (!test && (current != State::Thinking || packet[1] != request))) return false;
  } else if ((current != State::Thinking && !(current == State::Speaking && streaming)) ||
             !replyLength || packet[1] != replyId.load() || replyEnded.load()) return false;
  if (packet[0] == 6 && size == 2 && replyLength && replyReceived == replyLength) {
    std::printf("GTI_VOICE upload complete id=%u ms=%llu bytes=%u\n", packet[1],
                (unsigned long long)esp_timer_get_time() / 1000, unsigned(replyLength));
    replyEnded = true;
    return current == State::Speaking || startReply();
  }
  if (size < 5) return false;
  const size_t value = size_t(packet[2]) | (size_t(packet[3]) << 8) | (size_t(packet[4]) << 16);
  if (begin && value && value <= (test ? 8000 * 6 : MaxReply)) {
    if (!replySamples) replySamples = static_cast<uint8_t*>(heap_caps_malloc(MaxReply, MALLOC_CAP_SPIRAM));
    if (!replySamples) return false;
    replyLength = value;
    replyReceived = 0;
    buffered = 0;
    replyEnded = false;
    firstSample = false;
    replyId = packet[1];
    streaming = packet[0] == 8;
    std::printf("GTI_VOICE upload start id=%u mode=%s ms=%llu bytes=%u\n", packet[1],
                streaming ? "stream" : "buffer", (unsigned long long)esp_timer_get_time() / 1000, unsigned(replyLength));
    refreshPhase = true;
    if (test) status = State::Thinking;
    return true;
  }
  if (packet[0] != 5 || size == 5 || !replyLength || value != replyReceived
      || size - 5 > replyLength - replyReceived) return false;
  std::memcpy(replySamples + replyReceived, packet + 5, size - 5);
  replyReceived += size - 5;
  buffered.store(replyReceived);
  if (streaming && current == State::Thinking && replyReceived >= PlayAhead) startReply();
  return true;
}

const uint8_t* replyAudio(size_t& size) {
  size = replyLength;
  return replySamples;
}

void played(bool ok) { playbackResult = ok ? 2 : 3; }

bool waitForAudio(size_t through) {
  const int64_t until = esp_timer_get_time() + 1800000;
  while (state() == State::Speaking) {
    const size_t have = buffered.load();
    if (have >= through && (through < replyLength || replyEnded.load())) return true;
    if (esp_timer_get_time() >= until) break;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return false;
}

void playing() {
  std::printf("GTI_VOICE speaker start id=%u ms=%llu buffered=%u total=%u\n", replyId.load(),
              (unsigned long long)esp_timer_get_time() / 1000, unsigned(buffered.load()), unsigned(replyLength));
  if (streaming) firstSample = true;
}

void tick(uint32_t now, size_t mtuPayload, int (*send)(const uint8_t*, size_t)) {
  const State current = state();
  if (current != State::Sending && current != State::Thinking && current != State::Speaking) return;
  if (mtuPayload < 64) { status = State::LinkError; return; }
  if (!phaseSince) phaseSince = now;
  if (refreshPhase.exchange(false)) phaseSince = now;
  if (current == State::Speaking && firstSample.load()) {
    const uint8_t event[] = {7, replyId.load(), 1};
    if (!send(event, sizeof(event))) firstSample = false;
  }
  const uint8_t playback = playbackResult.load();
  if (current == State::Speaking && playback) {
    const uint8_t event[] = {7, replyId.load(), playback};
    if (!send(event, sizeof(event))) {
      playbackResult = 0;
      phaseSince = now;
      status = playback == 2 ? State::Done : State::ApiError;
    }
    return;
  }
  const uint16_t reply = phoneResult.exchange(0);
  const auto code = uint8_t(reply);
  if (reply >> 8 == request) {
    if (code == 1) { phaseSince = now; status = State::Speaking; return; }
    if (code == 2) { status = State::Done; return; }
    if (code == 3) { status = State::NoApi; return; }
    if (code == 4) { status = State::ApiError; return; }
    if (code == 5) { status = State::LinkError; return; }
  }
  const uint32_t timeout = current == State::Sending ? 14000u : current == State::Thinking ? 65000u : 42000u;
  if (now - phaseSince > timeout) {
    status = current == State::Sending ? State::LinkError : State::ApiError;
    return;
  }
  if (current != State::Sending) return;
  if (!headerSent) {
    const uint8_t header[] = {1, request, uint8_t(length), uint8_t(length >> 8)};
    headerSent = send(header, sizeof(header)) == 0;
    return;
  }
  if (sent == length) {
    const uint8_t end[] = {3, request};
    if (!send(end, sizeof(end))) {
      printf("GTI_VOICE sent id=%u bytes=%u\n", request, unsigned(length));
      phaseSince = now;
      status = State::Thinking;
    }
    return;
  }
  // Send at most two notifications per BLE worker cycle; OBD traffic stays on its normal schedule.
  uint8_t packet[244] = {2, request};
  for (int i = 0; i < 2 && sent < length; ++i) {
    const size_t n = std::min(length - sent, std::min(mtuPayload, sizeof(packet)) - 4);
    packet[2] = uint8_t(sent);
    packet[3] = uint8_t(sent >> 8);
    std::memcpy(packet + 4, samples + sent, n);
    if (send(packet, n + 4)) break;
    sent += n;
  }
}
}
