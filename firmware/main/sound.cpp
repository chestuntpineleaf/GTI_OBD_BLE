// Boot chime and UI beeps. See sound.hpp for the rules: never block, never abort, hold no audio
// hardware while silent.
//
// The BSP's bsp_audio_codec_speaker_init() is not used on purpose: with CONFIG_BSP_ERROR_CHECK=y
// it aborts (ESP_ERROR_CHECK / assert) on any I2S or codec error, which would turn a missing
// codec into a boot loop. The same ES8311 setup is done here with every error returned.
#include "sound.hpp"
#include "boot_sound.hpp"
#include "voice.hpp"
#include "assistant_assets.hpp"
#include "bsp/esp-bsp.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef CONFIG_BSP_I2S_NUM
#define CONFIG_BSP_I2S_NUM 1
#endif

namespace {
constexpr int RATE = 16000;            // ES8311 runs from MCLK = 256 x 16 kHz
constexpr int IDLE_CLOSE_MS = 3000;    // release I2S + codec this long after the last sound
constexpr int MAX_OPEN_FAILURES = 3;   // then stop touching I2C/I2S for this boot
enum Kind : uint8_t { CHIME = 0, BEEP = 1, KINDS = 2, RECORD = 2, REPLY = 3, THERMAL = 4 };

std::atomic<int> vol{sound::DEFAULT_VOLUME};
std::atomic<bool> cancelled{false};
std::atomic<uint8_t> pendingThermal{0};
QueueHandle_t requests = nullptr;

// Set while the codec is being opened or played. If the board then resets by panic or
// watchdog, the next boot skips audio instead of crashing at the same place again.
// RTC_NOINIT survives a software reset but not a power cycle.
constexpr uint32_t AUDIO_ARMED = 0x41554449;  // "AUDI"
RTC_NOINIT_ATTR uint32_t audioGuard;

bool lastResetWasAudioCrash() {
  const esp_reset_reason_t r = esp_reset_reason();
  const bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
                     r == ESP_RST_WDT;
  const bool armed = audioGuard == AUDIO_ARMED;
  audioGuard = 0;
  return crash && armed;
}

// ---- synthesis ---------------------------------------------------------------------------
// The long boot clip is generated on the host and embedded in flash. Only the short UI beep
// is synthesised once into PSRAM. Boot playback never competes with LVGL to render a waveform.
struct Clip {
  const int16_t* pcm = nullptr;
  size_t samples = 0;
};
Clip renderKind(Kind k) {
  Clip c;
  const bool boot = k == CHIME;
  if (boot) {
    extern const uint8_t start[] asm("_binary_startup_pcm_start");
    extern const uint8_t end[] asm("_binary_startup_pcm_end");
    return {reinterpret_cast<const int16_t*>(start), size_t(end - start) / 2};
  }
  c.samples = size_t(gti::audio::BEEP_SECONDS * RATE);
  auto* pcm = static_cast<int16_t*>(heap_caps_calloc(c.samples, sizeof(int16_t), MALLOC_CAP_SPIRAM));
  if (!pcm) return Clip{};
  for (size_t i = 0; i < c.samples; i++)
    pcm[i] = gti::audio::sample(float(i) / RATE, false);
  c.pcm = pcm;
  return c;
}

// ---- output ------------------------------------------------------------------------------
struct Out {
  i2s_chan_handle_t tx = nullptr, rx = nullptr;
  const audio_codec_data_if_t* data = nullptr;
  const audio_codec_ctrl_if_t* ctrl = nullptr;
  const audio_codec_gpio_if_t* gpio = nullptr;
  const audio_codec_if_t* codec = nullptr;
  esp_codec_dev_handle_t dev = nullptr;
};

void closeOut(Out& o) {
  if (o.dev) esp_codec_dev_delete(o.dev);  // closes first: amplifier off, I2S disabled
  if (o.codec) audio_codec_delete_codec_if(o.codec);
  if (o.ctrl) audio_codec_delete_ctrl_if(o.ctrl);
  if (o.gpio) audio_codec_delete_gpio_if(o.gpio);
  if (o.data) audio_codec_delete_data_if(o.data);
  for (auto* chan : {o.tx, o.rx})
    if (chan && i2s_del_channel(chan) == ESP_ERR_INVALID_STATE) {
      i2s_channel_disable(chan);
      i2s_del_channel(chan);
    }
  o = Out{};
}

bool fail(Out& o, const char* step) {
  printf("GTI_SOUND open failed at %s (no speaker codec?); display and OBD continue\n", step);
  closeOut(o);
  return false;
}

bool openOut(Out& o, int volume) {
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(i2s_port_t(CONFIG_BSP_I2S_NUM), I2S_ROLE_MASTER);
  cc.auto_clear = true;   // send silence, not stale samples, when the buffer runs dry
  cc.dma_desc_num = 4;
  cc.dma_frame_num = 256; // 4 x 256 frames = 64 ms buffered at 16 kHz
  if (i2s_new_channel(&cc, &o.tx, nullptr) != ESP_OK) return fail(o, "i2s_new_channel");
  i2s_std_config_t sc{};
  sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE);
  sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
  sc.gpio_cfg.mclk = BSP_I2S_MCLK;
  sc.gpio_cfg.bclk = BSP_I2S_SCLK;
  sc.gpio_cfg.ws = BSP_I2S_LCLK;
  sc.gpio_cfg.dout = BSP_I2S_DOUT;
  sc.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(o.tx, &sc) != ESP_OK) return fail(o, "i2s_init");

  audio_codec_i2s_cfg_t ic{};
  ic.port = CONFIG_BSP_I2S_NUM;
  ic.tx_handle = o.tx;
  if (!(o.data = audio_codec_new_i2s_data(&ic))) return fail(o, "i2s_data");

  // Same I2C bus as touch; the display start already created it.
  audio_codec_i2c_cfg_t i2c{};
  i2c.port = BSP_I2C_NUM;
  i2c.addr = ES8311_CODEC_DEFAULT_ADDR;
  i2c.bus_handle = bsp_i2c_get_handle();
  if (!i2c.bus_handle) return fail(o, "i2c_bus");
  if (!(o.ctrl = audio_codec_new_i2c_ctrl(&i2c))) return fail(o, "i2c_ctrl");
  if (!(o.gpio = audio_codec_new_gpio())) return fail(o, "gpio");

  es8311_codec_cfg_t ec{};
  ec.ctrl_if = o.ctrl;
  ec.gpio_if = o.gpio;
  ec.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
  ec.pa_pin = BSP_POWER_AMP_IO;
  ec.pa_reverted = false;
  ec.master_mode = false;
  ec.use_mclk = true;
  ec.hw_gain.pa_voltage = 5.0f;
  ec.hw_gain.codec_dac_voltage = 3.3f;
  if (!(o.codec = es8311_codec_new(&ec))) return fail(o, "es8311");  // probes the chip on I2C

  esp_codec_dev_cfg_t dc{};
  dc.dev_type = ESP_CODEC_DEV_TYPE_OUT;
  dc.codec_if = o.codec;
  dc.data_if = o.data;
  if (!(o.dev = esp_codec_dev_new(&dc))) return fail(o, "codec_dev");
  esp_codec_dev_set_out_vol(o.dev, volume);  // applied again by open
  esp_codec_dev_sample_info_t fs{};
  fs.bits_per_sample = 16;
  fs.channel = 1;
  fs.sample_rate = RATE;
  if (esp_codec_dev_open(o.dev, &fs) != ESP_CODEC_DEV_OK) return fail(o, "codec_open");
  return true;
}

bool play(Out& o, const Clip& c) {
  constexpr size_t CHUNK = 512;  // samples per write
  int16_t chunk[CHUNK]; // codec APIs may apply gain in-place; never give them flash storage
  for (size_t i = 0; i < c.samples; i += CHUNK) {
    if (cancelled.load() || pendingThermal.load() == 2) break;
    const size_t n = std::min(CHUNK, c.samples - i);
    std::memcpy(chunk, c.pcm + i, n * sizeof(int16_t));
    if (esp_codec_dev_write(o.dev, chunk, int(n * sizeof(int16_t))) != ESP_CODEC_DEV_OK)
      return false;
  }
  // Clock out the tail before anything disables the channel (a cut tail pops).
  static int16_t silence[CHUNK] = {};
  for (int k = 0; k < 2; k++)
    if (esp_codec_dev_write(o.dev, silence, int(sizeof(silence))) != ESP_CODEC_DEV_OK) return false;
  return true;
}

bool openMic(Out& m) {
  i2s_chan_config_t cfg = I2S_CHANNEL_DEFAULT_CONFIG(i2s_port_t(CONFIG_BSP_I2S_NUM), I2S_ROLE_MASTER);
  cfg.dma_desc_num = 4;
  cfg.dma_frame_num = 256;
  if (i2s_new_channel(&cfg, nullptr, &m.rx) != ESP_OK) return fail(m, "mic_channel");
  i2s_std_config_t sc{};
  sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE);
  sc.slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  sc.gpio_cfg.mclk = BSP_I2S_MCLK;
  sc.gpio_cfg.bclk = BSP_I2S_SCLK;
  sc.gpio_cfg.ws = BSP_I2S_LCLK;
  sc.gpio_cfg.dout = I2S_GPIO_UNUSED;
  sc.gpio_cfg.din = BSP_I2S_DSIN;
  if (i2s_channel_init_std_mode(m.rx, &sc) != ESP_OK) return fail(m, "mic_i2s");
  audio_codec_i2s_cfg_t ic{};
  ic.port = CONFIG_BSP_I2S_NUM;
  ic.rx_handle = m.rx;
  if (!(m.data = audio_codec_new_i2s_data(&ic))) return fail(m, "mic_data");
  audio_codec_i2c_cfg_t i2c{};
  i2c.port = BSP_I2C_NUM;
  i2c.addr = ES7210_CODEC_DEFAULT_ADDR;
  i2c.bus_handle = bsp_i2c_get_handle();
  if (!i2c.bus_handle || !(m.ctrl = audio_codec_new_i2c_ctrl(&i2c))) return fail(m, "mic_i2c");
  es7210_codec_cfg_t ec{};
  ec.ctrl_if = m.ctrl;
  ec.mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2;
  if (!(m.codec = es7210_codec_new(&ec))) return fail(m, "es7210");
  esp_codec_dev_cfg_t dc{};
  dc.dev_type = ESP_CODEC_DEV_TYPE_IN;
  dc.codec_if = m.codec;
  dc.data_if = m.data;
  if (!(m.dev = esp_codec_dev_new(&dc))) return fail(m, "mic_dev");
  esp_codec_dev_sample_info_t fs{};
  fs.bits_per_sample = 16;
  fs.channel = 2;
  fs.sample_rate = RATE;
  if (esp_codec_dev_open(m.dev, &fs) != ESP_CODEC_DEV_OK) return fail(m, "mic_open");
  esp_codec_dev_set_in_gain(m.dev, 30.0f);
  return true;
}

uint8_t encodeMulaw(int pcm) {
  const int sign = pcm < 0 ? 0x80 : 0;
  const int biased = std::min(std::abs(pcm), 32635) + 132;
  int exponent = 7;
  while (exponent > 0 && !(biased & (0x80 << exponent))) --exponent;
  return uint8_t(~(sign | (exponent << 4) | ((biased >> (exponent + 3)) & 15)));
}

bool playMulaw(Out& out, const uint8_t* audio, size_t size, bool reply, bool high = false) {
  constexpr size_t CHUNK = 256;
  int16_t pcm[CHUNK * 2];
  for (size_t pos = 0; pos < size; pos += CHUNK) {
    const size_t n = std::min(CHUNK, size - pos);
    if (!high && pendingThermal.load() == 2) return false;
    if (reply && !voice::waitForAudio(pos + n)) return false;
    for (size_t i = 0; i < n; ++i) {
      const int sample = ~audio[pos + i] & 255;
      const int magnitude = (((sample & 15) << 3) + 132) << ((sample >> 4) & 7);
      pcm[2 * i] = pcm[2 * i + 1] = int16_t((sample & 128) ? 132 - magnitude : magnitude - 132);
    }
    if (reply && !pos) voice::playing();
    if (esp_codec_dev_write(out.dev, pcm, int(n * 2 * sizeof(int16_t))) != ESP_CODEC_DEV_OK) return false;
  }
  std::memset(pcm, 0, sizeof(pcm));
  return esp_codec_dev_write(out.dev, pcm, sizeof(pcm)) == ESP_CODEC_DEV_OK
      && esp_codec_dev_write(out.dev, pcm, sizeof(pcm)) == ESP_CODEC_DEV_OK;
}

bool playAlert(Out& out, bool high) {
  extern const uint8_t warmStart[] asm("_binary_warm_alert_ulaw_start");
  extern const uint8_t warmEnd[] asm("_binary_warm_alert_ulaw_end");
  extern const uint8_t highStart[] asm("_binary_high_alert_ulaw_start");
  extern const uint8_t highEnd[] asm("_binary_high_alert_ulaw_end");
  const auto slot = high ? assistant_assets::HighAudio : assistant_assets::WarmAudio;
  uint8_t* custom = assistant_assets::version(slot) ? static_cast<uint8_t*>(
      heap_caps_malloc(assistant_assets::AudioMax, MALLOC_CAP_SPIRAM)) : nullptr;
  size_t n = custom ? assistant_assets::copy(slot, custom, assistant_assets::AudioMax) : 0;
  const uint8_t* start = high ? highStart : warmStart;
  const uint8_t* end = high ? highEnd : warmEnd;
  const bool ok = playMulaw(out, n ? custom : start, n ? n : size_t(end - start), false, high);
  std::printf("GTI_THERMAL audio=%s asset=%s result=%s\n", high ? "high" : "warm",
              n ? "custom" : "default", ok ? "ok" : "interrupted");
  free(custom);
  return ok;
}

size_t captureMic(Out& m, uint8_t* dst) {
  constexpr size_t Samples = 160; // 20 ms at 8 kHz after downsampling.
  int16_t frame[Samples * 4];
  size_t count = 0;
  int peak = 0, loudest = 0;
  unsigned quietFrames = 0;
  // Wait for the ADC to settle. Discard startup samples that can contain an I2S click.
  for (int i = 0; i < 4; ++i)
    if (esp_codec_dev_read(m.dev, frame, sizeof(frame)) != ESP_CODEC_DEV_OK) return 0;
  while (count + Samples <= voice::MaxSamples) {
    if (pendingThermal.load() == 2) return 0;
    if (esp_codec_dev_read(m.dev, frame, sizeof(frame)) != ESP_CODEC_DEV_OK) return 0;
    int level = 0;
    for (size_t i = 0; i < Samples; ++i) {
      const int value = (int(frame[i * 4]) + frame[i * 4 + 2]) / 2;
      level += std::abs(value);
      peak = std::max(peak, std::abs(value));
      dst[count++] = encodeMulaw(value);
    }
    level /= Samples;
    loudest = std::max(loudest, level);
    quietFrames = level < 220 ? quietFrames + 1 : 0;
    if (loudest >= 400 && count >= 10400 && quietFrames >= 32) break;
  }
  printf("GTI_VOICE mic bytes=%u peak=%d level=%d\n", unsigned(count), peak, loudest);
  return peak > 20 ? count : 0;
}

void task(void*) {
  Clip clips[KINDS];
  Out out;
  int failures = 0;
  const bool blocked = lastResetWasAudioCrash();
  if (blocked) puts("GTI_SOUND off for this boot: the last reset happened inside audio code");
  for (;;) {
    uint8_t kind = THERMAL;
    const TickType_t wait = out.dev ? pdMS_TO_TICKS(IDLE_CLOSE_MS) : portMAX_DELAY;
    if (!pendingThermal.load() && xQueueReceive(requests, &kind, wait) != pdTRUE) {
      closeOut(out);  // idle: give the I2S DMA memory back and switch the amplifier off
      continue;
    }
    if (kind == RECORD) {
      closeOut(out);
      audioGuard = AUDIO_ARMED;
      size_t size = !blocked && openMic(out) ? captureMic(out, voice::buffer()) : 0;
      closeOut(out);
      audioGuard = 0;
      voice::captured(size);
      continue;
    }
    const int v = vol.load();
    if (kind == THERMAL) {
      uint8_t alert = pendingThermal.exchange(0);
      if (!alert || blocked || v <= 0) continue;
      audioGuard = AUDIO_ARMED;
      if (out.dev || openOut(out, v)) {
        esp_codec_dev_set_out_vol(out.dev, v);
        if (!playAlert(out, alert == 2)) closeOut(out);
      }
      audioGuard = 0;
      continue;
    }
    if (kind == REPLY) {
      audioGuard = AUDIO_ARMED;
      const bool opened = !blocked && v > 0 && (out.dev || openOut(out, v));
      if (opened) esp_codec_dev_set_out_vol(out.dev, v);
      size_t count = 0;
      const uint8_t* bytes = voice::replyAudio(count);
      const bool ok = opened && playMulaw(out, bytes, count, true);
      if (!ok) closeOut(out);
      audioGuard = 0;
      printf("GTI_VOICE speaker %s\n", ok ? "ok" : "unavailable");
      voice::played(ok);
      continue;
    }
    if (blocked || v <= 0 || failures >= MAX_OPEN_FAILURES || kind >= KINDS) {
      closeOut(out);
      continue;
    }
    Clip& c = clips[kind];
    if (!c.pcm) c = renderKind(Kind(kind));
    if (!c.pcm) {
      puts("GTI_SOUND no PSRAM for the clip");
      continue;
    }
    if (cancelled.load()) { puts("GTI_SOUND cancelled before playback"); continue; }
    audioGuard = AUDIO_ARMED;
    if (!out.dev && !openOut(out, v)) {
      audioGuard = 0;
      if (++failures >= MAX_OPEN_FAILURES) puts("GTI_SOUND giving up for this boot");
      continue;
    }
    failures = 0;
    esp_codec_dev_set_out_vol(out.dev, v);
    printf("GTI_SOUND start kind=%u ms=%llu samples=%u\n", unsigned(kind),
           (unsigned long long)(esp_timer_get_time() / 1000), unsigned(c.samples));
    const bool ok = play(out, c);
    audioGuard = 0;
    printf("GTI_SOUND %s volume=%d %s\n", kind == CHIME ? "chime" : "beep", v,
           !ok ? "write_failed" : cancelled.load() ? "stopped" : "ok");
    if (!ok || cancelled.load()) closeOut(out);
  }
}

void request(Kind k) {
  if (!requests || vol.load() <= 0) return;
  cancelled.store(false);
  const uint8_t v = k;
  xQueueSend(requests, &v, 0);
}
} // namespace

namespace sound {
void start(int volume, bool bootChime) {
  setVolume(volume);
  if (requests) return;
  requests = xQueueCreate(1, sizeof(uint8_t));
  if (!requests) return;
  // Low priority, below touch (4) and OBD (5); playback itself is DMA.
  if (xTaskCreate(task, "gti_sound", 4096, nullptr, 2, nullptr) != pdPASS) {
    vQueueDelete(requests);
    requests = nullptr;
    puts("GTI_SOUND task create failed");
    return;
  }
  if (bootChime) chime();
}
void setVolume(int volume) { vol.store(std::clamp(volume, 0, 100)); }
int volume() { return vol.load(); }
bool record() {
  const uint8_t kind = RECORD;
  return requests && xQueueSend(requests, &kind, 0) == pdTRUE;
}
bool reply() {
  const uint8_t kind = REPLY;
  return requests && xQueueSend(requests, &kind, 0) == pdTRUE;
}
void thermal(bool high) {
  if (!requests) return;
  const uint8_t next = high ? 2 : 1;
  uint8_t current = pendingThermal.load();
  while (current < next && !pendingThermal.compare_exchange_weak(current, next)) {}
  const uint8_t kind = THERMAL;
  xQueueSend(requests, &kind, 0);
}
void chime() { request(CHIME); }
void beep() { request(BEEP); }
void stop() { cancelled.store(true); if (requests) xQueueReset(requests); }
} // namespace sound
