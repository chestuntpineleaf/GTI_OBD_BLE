#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace gti {
constexpr const char* SERVICE_UUID = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
constexpr const char* TX_UUID = "6e400004-b5a3-f393-e0a9-e50e24dcca9e";
constexpr const char* RX_UUID = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";
struct Frame {
  std::array<uint8_t, 260> bytes{};
  size_t size = 0;
  bool valid = false;
  uint8_t seq() const {
    return bytes[1];
  }
  uint8_t len() const {
    return bytes[2];
  }
  const uint8_t* body() const {
    return bytes.data() + 4;
  }
};
enum class ParseError { Noise, Escape, Header, PartialTimeout, BadChecksum, AmbiguousDebug };
struct DecoderSink {
  virtual ~DecoderSink() = default;
  virtual void frame(const Frame&) = 0;
  virtual void parseError(ParseError) = 0;
  virtual void debug(const uint8_t*, size_t) = 0;
};
class Decoder {
  std::array<uint8_t, 260> data_{};
  size_t size_ = 0;
  bool escaped_ = false;
  uint64_t last_ = 0;

public:
  void reset() {
    size_ = 0;
    escaped_ = false;
    last_ = 0;
  }
  void expire(uint64_t now, DecoderSink&);
  void feed(const uint8_t*, size_t, uint64_t, DecoderSink&);
};
bool allowedPid(uint8_t pid);
bool baselinePid(uint8_t pid);
// Mode 01 only. No AT, ECU writes, raw command input or private initialization.
size_t buildRead(uint8_t seq, uint8_t pid, uint8_t* out, size_t capacity);
bool response(const Frame&, uint8_t seq, uint8_t pid, double& value, uint32_t& bitmap);
bool supportBit(uint32_t bitmap, uint8_t base, uint8_t pid);
} // namespace gti
