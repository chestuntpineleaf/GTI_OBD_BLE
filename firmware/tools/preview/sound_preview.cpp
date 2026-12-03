// Build with a host C++17 compiler; writes the exact firmware synthesizer to PCM WAV.
#include "../../core/boot_sound.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
int main(int argc, char** argv) {
  if (argc != 2 && argc != 3) return 2;
  const unsigned samples = unsigned(gti::audio::BOOT_SECONDS * gti::audio::RATE);
  std::vector<int16_t> pcm(samples);
  int peak = 0;
  for (unsigned i = 0; i < samples; ++i) {
    pcm[i] = gti::audio::sample(float(i) / gti::audio::RATE, true);
    peak = std::max(peak, std::abs(int(pcm[i])));
  }
  assert(peak > 1000 && peak < 30000 && pcm.front() == 0 && pcm.back() == 0);
  FILE* f = std::fopen(argv[1], "wb"); if (!f) return 1;
  auto le16 = [&](unsigned v) { std::fputc(v & 255, f); std::fputc((v >> 8) & 255, f); };
  auto le32 = [&](unsigned v) { le16(v); le16(v >> 16); };
  std::fwrite("RIFF", 1, 4, f); le32(36 + samples * 2); std::fwrite("WAVEfmt ", 1, 8, f);
  le32(16); le16(1); le16(1); le32(gti::audio::RATE); le32(gti::audio::RATE * 2);
  le16(2); le16(16); std::fwrite("data", 1, 4, f); le32(samples * 2);
  for (int16_t v : pcm) le16(uint16_t(v));
  std::fclose(f);
  if (argc == 3) {
    FILE* raw = std::fopen(argv[2], "wb"); if (!raw) return 1;
    for (int16_t v : pcm) { std::fputc(uint16_t(v) & 255, raw); std::fputc(uint16_t(v) >> 8, raw); }
    std::fclose(raw);
  }
  std::printf("PASS: %.2f s mono startup, peak %d/32767, silent endpoints\n", gti::audio::BOOT_SECONDS, peak);
}
