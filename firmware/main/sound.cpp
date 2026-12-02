// Boot chime and UI beeps. See sound.hpp for the rules: never block, never abort, hold no audio
// hardware while silent.
//
// The BSP's bsp_audio_codec_speaker_init() is not used on purpose: with CONFIG_BSP_ERROR_CHECK=y
// it aborts (ESP_ERROR_CHECK / assert) on any I2S or codec error, which would turn a missing
// codec into a boot loop. The same ES8311 setup is done here with every error returned.
#include "sound.hpp"
#include "bsp/esp-bsp.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

#ifndef CONFIG_BSP_I2S_NUM
#define CONFIG_BSP_I2S_NUM 1
#endif

namespace {
constexpr int RATE = 16000;            // ES8311 runs from MCLK = 256 x 16 kHz
constexpr int IDLE_CLOSE_MS = 3000;    // release I2S + codec this long after the last sound
constexpr int MAX_OPEN_FAILURES = 3;   // then stop touching I2C/I2S for this boot
enum Kind : uint8_t { CHIME = 0, BEEP = 1, KINDS = 2 };

std::atomic<int> vol{sound::DEFAULT_VOLUME};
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
// Clips are rendered once into PSRAM. Playback is then only a copy into the I2S DMA buffers,
// so a busy LVGL frame cannot make the sound stutter.
struct Clip {
  int16_t* pcm = nullptr;
  size_t samples = 0;
};
struct Note {
  float hz, start, len, decay, amp;  // seconds; decay = exponential time constant
};

Clip render(const Note* notes, int count, float seconds) {
  Clip c;
  c.samples = size_t(seconds * RATE);
  auto* mix = static_cast<float*>(heap_caps_calloc(c.samples, sizeof(float), MALLOC_CAP_SPIRAM));
  c.pcm = static_cast<int16_t*>(heap_caps_calloc(c.samples, sizeof(int16_t), MALLOC_CAP_SPIRAM));
  if (!mix || !c.pcm) {
    heap_caps_free(mix);
    heap_caps_free(c.pcm);
    return Clip{};
  }
  constexpr float TWO_PI = 6.2831853f;
  constexpr float ATTACK = 0.004f, RELEASE = 0.03f;
  for (int n = 0; n < count; n++) {
    const Note& k = notes[n];
    const size_t s0 = size_t(k.start * RATE);
    const size_t s1 = std::min(c.samples, size_t((k.start + k.len) * RATE));
    for (size_t i = s0; i < s1; i++) {
      const float t = float(i - s0) / RATE, left = k.len - t;
      float env = std::exp(-t / k.decay);
      if (t < ATTACK) env *= t / ATTACK;            // no click at the start
      if (left < RELEASE) env *= left / RELEASE;    // no click at the end
      // Fundamental plus two soft harmonics: a small bell rather than a pure sine beep.
      const float w = TWO_PI * k.hz * t;
      const float v = std::sin(w) + 0.30f * std::sin(2 * w) + 0.12f * std::sin(3 * w);
      mix[i] += k.amp * env * v / 1.42f;
    }
  }
  for (size_t i = 0; i < c.samples; i++)
    c.pcm[i] = int16_t(std::clamp(mix[i], -1.0f, 1.0f) * 32000.0f);
  heap_caps_free(mix);
  return c;
}

Clip renderKind(Kind k) {
  if (k == CHIME) {
    // E5 then B5 (a fifth up), the second note overlapping the first: about 0.6 s.
    static const Note notes[] = {{659.26f, 0.00f, 0.30f, 0.10f, 0.50f},
                                 {987.77f, 0.12f, 0.50f, 0.20f, 0.55f}};
    return render(notes, 2, 0.64f);
  }
  static const Note note[] = {{987.77f, 0.00f, 0.15f, 0.06f, 0.50f}};
  return render(note, 1, 0.16f);
}

// ---- output ------------------------------------------------------------------------------
struct Out {
  i2s_chan_handle_t tx = nullptr;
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
  if (o.tx && i2s_del_channel(o.tx) == ESP_ERR_INVALID_STATE) {
    i2s_channel_disable(o.tx);  // a failed open can leave the channel running
    i2s_del_channel(o.tx);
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
  for (size_t i = 0; i < c.samples; i += CHUNK) {
    const size_t n = std::min(CHUNK, c.samples - i);
    if (esp_codec_dev_write(o.dev, c.pcm + i, int(n * sizeof(int16_t))) != ESP_CODEC_DEV_OK)
      return false;
  }
  // Clock out the tail before anything disables the channel (a cut tail pops).
  static int16_t silence[CHUNK] = {};
  for (int k = 0; k < 2; k++)
    if (esp_codec_dev_write(o.dev, silence, int(sizeof(silence))) != ESP_CODEC_DEV_OK) return false;
  return true;
}

void task(void*) {
  Clip clips[KINDS];
  Out out;
  int failures = 0;
  const bool blocked = lastResetWasAudioCrash();
  if (blocked) puts("GTI_SOUND off for this boot: the last reset happened inside audio code");
  for (;;) {
    uint8_t kind = CHIME;
    const TickType_t wait = out.dev ? pdMS_TO_TICKS(IDLE_CLOSE_MS) : portMAX_DELAY;
    if (xQueueReceive(requests, &kind, wait) != pdTRUE) {
      closeOut(out);  // idle: give the I2S DMA memory back and switch the amplifier off
      continue;
    }
    const int v = vol.load();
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
    audioGuard = AUDIO_ARMED;
    if (!out.dev && !openOut(out, v)) {
      audioGuard = 0;
      if (++failures >= MAX_OPEN_FAILURES) puts("GTI_SOUND giving up for this boot");
      continue;
    }
    failures = 0;
    esp_codec_dev_set_out_vol(out.dev, v);
    const bool ok = play(out, c);
    audioGuard = 0;
    printf("GTI_SOUND %s volume=%d %s\n", kind == CHIME ? "chime" : "beep", v, ok ? "ok" : "write_failed");
    if (!ok) closeOut(out);
  }
}

void request(Kind k) {
  if (!requests || vol.load() <= 0) return;
  const uint8_t v = k;
  xQueueOverwrite(requests, &v);  // a newer request replaces one still waiting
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
void chime() { request(CHIME); }
void beep() { request(BEEP); }
} // namespace sound
