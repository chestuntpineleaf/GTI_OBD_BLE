#pragma once
#include <cstddef>
#include <cstdint>

namespace assistant_assets {
enum Slot : uint8_t { IdleFace, ListeningFace, ThinkingFace, SpeakingFace, WarmAudio, HighAudio, Limits, SlotCount };
constexpr unsigned FaceSide = 200;
constexpr size_t FaceBytes = FaceSide * FaceSide * 2;
constexpr size_t AudioMax = 8000 * 8;

void start();
bool receive(const uint8_t* packet, size_t size);
void disconnected();
void tick(int (*notify)(const uint8_t*, size_t));
uint32_t version(unsigned slot);
size_t copy(unsigned slot, uint8_t* out, size_t capacity);
uint16_t limits();
}
