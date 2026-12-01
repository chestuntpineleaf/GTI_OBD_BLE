#include "protocol.hpp"
#include <algorithm>
namespace gti {
void Decoder::expire(uint64_t now, DecoderSink& s) {
  if (size_ && now - last_ > 3000) {
    s.parseError(ParseError::PartialTimeout);
    reset();
  }
}
void Decoder::feed(const uint8_t* p, size_t n, uint64_t now, DecoderSink& s) {
  expire(now, s);
  if (!n)
    return;
  if (p[0] == 0xcc && !size_) {
    s.debug(p, n);
    return;
  }
  if (p[0] == 0xcc && size_)
    s.parseError(ParseError::AmbiguousDebug);
  for (size_t i = 0; i < n; i++) {
    uint8_t b = p[i];
    if (!size_) {
      if (b == 0x55) {
        data_[size_++] = b;
        last_ = now;
      } else
        s.parseError(ParseError::Noise);
      continue;
    }
    last_ = now;
    if (escaped_) {
      escaped_ = false;
      if (b != 1 && b != 2) {
        s.parseError(ParseError::Escape);
        reset();
        if (b == 0x55)
          data_[size_++] = b;
        continue;
      }
      b = b == 1 ? 0x56 : 0x55;
    } else if (b == 0x56) {
      escaped_ = true;
      continue;
    } else if (b == 0x55) {
      s.parseError(ParseError::Header);
      reset();
      data_[size_++] = b;
      last_ = now;
      continue;
    }
    if (size_ >= data_.size()) {
      s.parseError(ParseError::Header);
      reset();
      continue;
    }
    data_[size_++] = b;
    if (size_ >= 3 && size_ == size_t(data_[2]) + 5) {
      Frame f;
      f.size = size_;
      std::copy_n(data_.begin(), size_, f.bytes.begin());
      uint8_t x = 0;
      for (size_t j = 1; j + 1 < size_; j++)
        x ^= data_[j];
      f.valid = x == data_[size_ - 1];
      reset();
      if (!f.valid)
        s.parseError(ParseError::BadChecksum);
      s.frame(f);
    }
  }
}
bool baselinePid(uint8_t p) {
  return p == 5 || p == 12 || p == 13;
}
bool allowedPid(uint8_t p) {
  switch (p) {
  case 0:
  case 0x20:
  case 0x40:
  case 4:
  case 5:
  case 0x0b:
  case 0x0c:
  case 0x0d:
  case 0x0f:
  case 0x11:
  case 0x33:
  case 0x42:
  case 0x5c:
    return true;
  default:
    return false;
  }
}
size_t buildRead(uint8_t seq, uint8_t pid, uint8_t* out, size_t cap) {
  if (!allowedPid(pid) || !out)
    return 0;
  uint8_t p[] = {seq, 13, 0x60, 9, 11, 8, 7, 0xdf, 2, 1, pid, 0, 0, 0, 0, 0, 0};
  for (size_t i = 0; i < sizeof(p) - 1; i++)
    p[sizeof(p) - 1] ^= p[i];
  size_t n = 1;
  for (uint8_t b : p)
    n += (b == 0xaa || b == 0xab) ? 2 : 1;
  if (cap < n)
    return 0;
  size_t j = 0;
  out[j++] = 0xaa;
  for (uint8_t b : p) {
    if (b == 0xaa || b == 0xab) {
      out[j++] = 0xab;
      out[j++] = b == 0xaa ? 2 : 1;
    } else
      out[j++] = b;
  }
  return j;
}
bool supportBit(uint32_t bits, uint8_t base, uint8_t pid) {
  int k = int(pid) - int(base);
  return k >= 1 && k <= 32 && (bits & (uint32_t(1) << (32 - k)));
}
bool response(const Frame& f, uint8_t seq, uint8_t pid, double& value, uint32_t& bits) {
  if (!f.valid || f.size != 18 || f.seq() != seq || f.bytes[3] != 0x60 || !allowedPid(pid))
    return false;
  const uint8_t* b = f.body();
  if (b[0] != 10 || b[1] != 11 || b[2] != 8 || b[3] != 7 || b[4] != 0xe8 || b[6] != 0x41 ||
      b[7] != pid)
    return false;
  if (pid == 0 || pid == 0x20 || pid == 0x40) {
    if (b[5] != 6)
      return false;
    bits = (uint32_t(b[8]) << 24) | (uint32_t(b[9]) << 16) | (uint32_t(b[10]) << 8) | b[11];
    return true;
  }
  unsigned n = (pid == 12 || pid == 0x42) ? 2 : 1;
  if (b[5] != n + 2)
    return false;
  switch (pid) {
  case 5:
  case 0x0f:
  case 0x5c:
    value = int(b[8]) - 40;
    break;
  case 12:
    value = (256 * b[8] + b[9]) / 4.0;
    break;
  case 0x42:
    value = (256 * b[8] + b[9]) / 1000.0;
    break;
  case 4:
  case 0x11:
    value = b[8] * 100.0 / 255;
    break;
  default:
    value = b[8];
    break;
  }
  return true;
}
} // namespace gti
