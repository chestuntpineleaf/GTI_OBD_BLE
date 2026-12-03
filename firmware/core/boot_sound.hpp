#pragma once
// Original procedural "little GTI engine": four short exhaust-like puffs, then one rev.
// Shared by the host PCM builder and firmware. No recorded engine or third-party samples.
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace gti::audio {
constexpr unsigned RATE = 16000;
constexpr float BOOT_SECONDS = 2.65f;
constexpr float BEEP_SECONDS = 0.16f;
constexpr float TAU = 6.283185307f;
inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float smooth(float v) { v=clamp01(v); return v*v*(3-2*v); }

// Rounded, harmonic-rich engine voice. Gentle amplitude flutter suggests combustion;
// harmonics stay audible on the small speaker even when the fundamental is weak.
inline float engineVoice(float cycles, float t) {
  const float p=TAU*cycles;
  float v=.62f*std::sin(p)+.25f*std::sin(2*p)+.15f*std::sin(3*p)
         +.075f*std::sin(4*p)+.045f*std::sin(6*p);
  v *= .91f+.06f*std::sin(TAU*27*t)+.03f*std::sin(TAU*43*t);
  return std::tanh(1.45f*v)/1.45f;
}
inline float bootWave(float time) {
  constexpr float starts[]={.10f,.40f,.67f,.91f};
  constexpr float lengths[]={.23f,.22f,.22f,.25f};
  constexpr float hz[]={205,225,245,265};
  float mix=0;
  for (unsigned i=0;i<4;++i) {
    const float t=time-starts[i], len=lengths[i];
    if(t<0 || t>=len) continue;
    const float p=t/len;
    // A little downward pitch kick on each "du", while successive puffs rise.
    const float cycles=hz[i]*(t-.12f*t*t/len);
    const float env=smooth(t/.018f)*smooth((len-t)/.055f)*std::exp(-1.35f*p);
    mix += .63f*env*engineVoice(cycles,t);
  }
  const float t=time-1.35f, len=1.08f, rise=.40f;
  if(t>=0 && t<len) {
    // Continuous phase: rev from 215 to 430 Hz, then coast down to 195 Hz.
    float cycles;
    if(t<rise) cycles=215*t+.5f*(430-215)*t*t/rise;
    else {
      const float u=t-rise;
      cycles=(215+430)*rise*.5f+430*u+.5f*(195-430)*u*u/(len-rise);
    }
    const float env=smooth(t/.035f)*smooth((len-t)/.18f)*(.90f+.10f*std::sin(3.14159265f*t/len));
    mix += .63f*env*engineVoice(cycles,t);
  }
  return mix;
}
inline int16_t sample(float time, bool boot) {
  if(boot) return int16_t(std::clamp(bootWave(time),-1.0f,1.0f)*30000);
  if(time<0 || time>=.15f) return 0;
  const float env=std::exp(-time/.06f)*std::min(1.0f,time/.012f)*std::min(1.0f,(.15f-time)/.04f);
  const float phase=TAU*987.77f*time;
  const float v=.45f*env*(std::sin(phase)+.18f*std::sin(2*phase))/1.18f;
  return int16_t(std::clamp(v,-1.0f,1.0f)*30000);
}
} // namespace gti::audio
