#pragma once
#include <cstddef>
#include <cstdint>

namespace voice {
enum class State : uint8_t {
  Idle, Listening, Sending, Thinking, Speaking, Done, NoPhone, NoApi, MicError, LinkError, ApiError
};
constexpr size_t MaxSamples = 8000 * 5;

void start(bool linkReady, bool localTest);
State state();
// The sound task owns the buffer while the microphone is open.
uint8_t* buffer();
void captured(size_t count);
void tick(uint32_t now, size_t mtuPayload, int (*send)(const uint8_t*, size_t));
void result(uint8_t id, uint8_t code);
bool receiveReply(const uint8_t* packet, size_t size);
const uint8_t* replyAudio(size_t& size);
bool waitForAudio(size_t through);
void playing();
void played(bool ok);
}
