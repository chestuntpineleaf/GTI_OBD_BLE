#include "engine.hpp"
#include "ble_link.hpp"
#include "companion.hpp"
#include "recorder.hpp"
#include "dashboard.hpp"
#include "sound.hpp"
#include "voice.hpp"
#include "assistant_assets.hpp"
#include "thermal_alert.hpp"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "nvs_flash.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "driver/gpio.h"
#include "esp_lv_adapter_input.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cmath>

static uint64_t nowMs() {
  return esp_timer_get_time() / 1000;
}
static BleLink ble;
static Recorder recorder;
static Dashboard dashboard;
// One bounded recovery for a display-start failure. The guard survives esp_restart();
// a successful UI creation clears it. Never spin in a display-driven reset loop.
static RTC_NOINIT_ATTR uint32_t displayRetryGuard;
static constexpr uint32_t DISPLAY_RETRY = 0x47544944;
static void displayStartupFailed(const char* event) {
  recorder.event(event, 0, 0, true);
  if (displayRetryGuard != DISPLAY_RETRY) {
    displayRetryGuard = DISPLAY_RETRY;
    puts("GTI_UI display startup failed; one recovery restart");
    vTaskDelay(pdMS_TO_TICKS(250));
    esp_restart();
  }
  puts("GTI_UI display startup still unavailable; automatic restart exhausted");
}
static std::atomic<int> command{0};
// USB-only, volatile display demonstration. Never feeds BLE or the trip recorder.
static std::atomic<bool> displayDemo{false};
static std::atomic<int> requestedPage{-1};
static std::atomic<int> buttonSteps{0};
static std::atomic<int> requestedVoice{0}; // 1 = phone, 2 = local USB mic test
static std::atomic<int> requestedFace{-2}; // USB preview: -2 means no change.
static std::atomic<int> alertPreview{0};
static std::atomic<bool> hotCoolant{false};
static std::atomic<uint64_t> warmNoticeUntil{0};
static std::atomic<int> swipeStep{0};
static QueueHandle_t touchReads;
static portMUX_TYPE touchMux = portMUX_INITIALIZER_UNLOCKED;
static esp_lcd_touch_point_data_t touchPoint{};
static uint8_t touchCount = 0;
static bool touchConsumed = false;
static void IRAM_ATTR touchInterrupt(esp_lcd_touch_handle_t tp, void*) {
  BaseType_t wake = pdFALSE;
  xQueueOverwriteFromISR(touchReads, &tp, &wake);
  if (wake) portYIELD_FROM_ISR();
}
static void touchWorker(void*) {
  bool held = false, consumed = false;
  int startX = 0, startY = 0;
  for (;;) {
    esp_lcd_touch_handle_t tp;
    if (xQueueReceive(touchReads, &tp, portMAX_DELAY) != pdTRUE) continue;
    esp_lcd_touch_point_data_t p{};
    uint8_t count = 0;
    if (esp_lcd_touch_read_data(tp) != ESP_OK) continue;
    if (esp_lcd_touch_get_data(tp, &p, &count, 1) != ESP_OK) continue;
    if (count && !held) { startX = p.x; startY = p.y; consumed = false; }
    const int step = count && held && !consumed
        ? Dashboard::swipeDirection(int(p.x) - startX, int(p.y) - startY) : 0;
    if (step) consumed = true;
    held = count != 0;
    portENTER_CRITICAL(&touchMux);
    touchPoint = p; touchCount = count; touchConsumed = consumed;
    portEXIT_CRITICAL(&touchMux);
    if (step) swipeStep.fetch_add(step);
    if (!held) consumed = false;
  }
}
static esp_err_t cachedTouch(esp_lcd_touch_handle_t, esp_lcd_touch_point_data_t* p,
                             uint8_t* count, uint8_t maxCount, void* ctx) {
  bool consumed;
  portENTER_CRITICAL(&touchMux);
  *count = maxCount ? touchCount : 0;
  if (*count) p[0] = touchPoint;
  consumed = touchConsumed;
  portEXIT_CRITICAL(&touchMux);
  if (consumed) lv_indev_wait_release(static_cast<lv_indev_t*>(ctx));
  return ESP_OK;
}
static void buttonWorker(void*) {
  // 1.75C schematic: conditioned PWR/SYS_OUT is GPIO3, high while pressed.
  // BOOT is active low on GPIO0; it retains its normal bootloader strap function.
  struct Key {
    gpio_num_t pin;
    int active, step;
    bool ready = false, raw = false, stable = false;
    uint64_t changed = 0, pressed = 0;
  };
  Key keys[] = {{GPIO_NUM_3, 1, 1}, {GPIO_NUM_0, 0, -1}};
  for (auto& key : keys) {
    gpio_config_t cfg{};
    cfg.pin_bit_mask = 1ULL << key.pin;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = key.active ? GPIO_PULLUP_DISABLE : GPIO_PULLUP_ENABLE;
    key.ready = gpio_config(&cfg) == ESP_OK;
    if (!key.ready) {
      printf("GTI_BUTTON init_failed gpio=%d\n", int(key.pin));
      continue;
    }
    key.raw = key.stable = gpio_get_level(key.pin) == key.active;
  }
  for (;;) {
    const uint64_t now = nowMs();
    for (auto& key : keys) {
      if (!key.ready) continue;
      const bool down = gpio_get_level(key.pin) == key.active;
      if (down != key.raw) { key.raw = down; key.changed = now; }
      if (key.raw == key.stable || now - key.changed < 25) continue;
      key.stable = key.raw;
      if (key.stable) key.pressed = now;
      else {
        if (key.pressed) {
          const uint64_t duration = now - key.pressed;
          if (key.pin == GPIO_NUM_0 && duration >= 650) requestedVoice.store(1);
          else if (duration < 800) buttonSteps.fetch_add(key.step);
        }
        key.pressed = 0;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
static portMUX_TYPE snapshotMux = portMUX_INITIALIZER_UNLOCKED;
static gti::Snapshot sharedSnapshot;
static uint64_t displayStarted = 0;
struct App : gti::EnginePort, BleSink {
  gti::Engine engine{*this, true};
  bool send(const uint8_t* p, size_t n, uint8_t seq, uint8_t pid) override {
    recorder.bytes("tx_attempt", p, n, seq, pid);
    bool ok = ble.write(p, n);
    recorder.event(ok ? "tx_submitted" : "tx_failed", seq, pid);
    return ok;
  }
  void reconnect() override {
    ble.reconnect();
  }
  void disconnect() override {
    ble.disconnect();
  }
  void event(const char* k, uint32_t a = 0, uint32_t b = 0) override {
    bool f = !strcmp(k, "request_timeout") || !strcmp(k, "recovery_budget_exhausted") ||
             !strcmp(k, "rebuild_gatt") || !strcmp(k, "tx_submit_failed");
    recorder.event(k, a, b, f);
  }
  void probeReply(uint8_t pid, const std::string& text) override {
    for (size_t at = 0; at < text.size(); at += 200) {
      size_t n = text.size() - at;
      if (n > 200) n = 200;
      recorder.bytes("direct_probe_reply", reinterpret_cast<const uint8_t*>(text.data() + at),
                     n, uint32_t(at), pid);
    }
    recorder.event("direct_probe_reply_end", pid, uint32_t(text.size()));
  }
  void ready() override {
    engine.linkUp(nowMs());
  }
  void lost(int why) override {
    engine.linkDown(nowMs(), why);
  }
  void received(const uint8_t* p, size_t n) override {
    recorder.bytes("rx_notify", p, n);
    engine.feed(p, n, nowMs());
  }
  void bleEvent(const char* k, uint32_t a = 0, uint32_t b = 0) override {
    recorder.event(k, a, b);
  }
  void fault(const char* k) override {
    recorder.event(k, 0, 0, true);
    engine.transportFault(nowMs(), k);
  }
};
static App app;
static void retry() {
  command.store(1);
}
// SETUP page settings kept in NVS namespace "gti-ui": brightness (default 35 %, as before)
// and speaker volume (default sound::DEFAULT_VOLUME, 0 = off).
static uint8_t savedSetting(const char* key, uint8_t fallback) {
  uint8_t v = fallback;
  nvs_handle_t h;
  if (nvs_open("gti-ui", NVS_READONLY, &h) == ESP_OK) {
    nvs_get_u8(h, key, &v);
    nvs_close(h);
  }
  return v;
}
static void saveSetting(const char* key, uint8_t v) {
  nvs_handle_t h;
  if (nvs_open("gti-ui", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, key, v);
    nvs_commit(h);
    nvs_close(h);
  }
}
static int savedBrightness() { return std::clamp<int>(savedSetting("bright", 35), 10, 100); }
static void applyBrightness(int percent) {
  bsp_display_brightness_set(percent);
  saveSetting("bright", uint8_t(percent));
}
static int savedVolume() {
  return std::clamp<int>(savedSetting("vol", sound::DEFAULT_VOLUME), 0, 100);
}
static void applyVolume(int percent) {
  sound::setVolume(percent);
  saveSetting("vol", uint8_t(percent));
  sound::beep();  // hear the new level; nothing plays at 0
}
static void worker(void*) {
  if (!ble.init(app)) {
    recorder.event("ble_init_failed", 0, 0, true);
    vTaskDelete(nullptr);
    return;
  }
  esp_task_wdt_add(nullptr);
  app.engine.start(nowMs());
  uint64_t lastRssi = 0, lastLog = 0, lastHealth = 0;
  gti::ThermalAlert thermalAlert;
  while (true) {
    uint64_t now = nowMs();
    int cmd = command.exchange(0);
    if (cmd == 1)
      app.engine.start(now);
    if (cmd == 2) {
      app.engine.pause(now);
      recorder.event("usb_export_started");
      recorder.requestExport();
    }
    ble.tick(now, app.engine.wantsLink());
    now=nowMs();
    app.engine.tick(now);
    if (now - lastRssi > 5000) {
      app.engine.setRssi(ble.rssi());
      lastRssi = now;
    }
    auto s = app.engine.snapshot(now);
    companion::tick(app.engine,s);
    const unsigned limits = assistant_assets::limits();
    auto thermalEvent = thermalAlert.update(s, limits & 255, limits >> 8);
    hotCoolant.store(thermalAlert.highActive() && s.state == gti::State::Live
        && gti::ThermalAlert::fresh(s.metrics[gti::Coolant], now, 8000));
    if (thermalEvent != gti::ThermalEvent::None) {
      const bool high = thermalEvent == gti::ThermalEvent::High;
      if (!high) warmNoticeUntil.store(now + 4500);
      else warmNoticeUntil.store(0);
      sound::thermal(high);
      recorder.event(high ? "coolant_high" : "coolant_warm", uint32_t(s.metrics[gti::Coolant].value));
    }
    portENTER_CRITICAL(&snapshotMux);
    sharedSnapshot = s;
    portEXIT_CRITICAL(&snapshotMux);
    if (now - lastLog >= 1000) {
      recorder.snapshot(s);
      // Trip data on the board only while the phone is away; the phone saves it otherwise.
      int64_t wall = 0;
      int tz = 0;
      const bool haveTime = companion::wallClock(now, wall, tz);
      recorder.trip(s, companion::phoneConnected(), haveTime, wall, tz);
      lastLog = now;
    }
    if (now - lastHealth >= 30000) {
      recorder.event("health", heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     uxTaskGetStackHighWaterMark(nullptr));
      lastHealth = now;
    }
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
static void uiTimer(lv_timer_t*) {
  static uint64_t lastTick = 0, perfStart = 0, maxGap = 0;
  static unsigned frames = 0;
  uint64_t tick = nowMs();
  if (lastTick) maxGap = std::max(maxGap, tick - lastTick);
  lastTick = tick; ++frames;
  if (tick - perfStart >= 5000) {
    if (displayDemo.load()) printf("GTI_UI timing page=%d ticks=%u elapsed=%llu max_gap=%llu\n",
      dashboard.page(), frames, (unsigned long long)(tick-perfStart), (unsigned long long)maxGap);
    frames = 0; maxGap = 0; perfStart = tick;
  }
  gti::Snapshot s;
  portENTER_CRITICAL(&snapshotMux);
  s = sharedSnapshot;
  portEXIT_CRITICAL(&snapshotMux);
  const bool demo = displayDemo.load();
  dashboard.setDemo(demo);
  dashboard.setPhoneLinked(companion::phoneConnected());
  dashboard.setVolume(sound::volume(), applyVolume);  // follows a USB "vol N" too
  int page = requestedPage.exchange(-1);
  if (page >= 0) {
    if (dashboard.booting()) { dashboard.skipBoot(); sound::stop(); }
    dashboard.page(page);
  }
  const int buttonStep = buttonSteps.exchange(0);
  if (buttonStep) {
    if (dashboard.booting()) { dashboard.skipBoot(); sound::stop(); }
    else dashboard.page(dashboard.page() + buttonStep);
    printf("GTI_BUTTON %s page=%d step=%d\n", buttonStep > 0 ? "PWR" : "BOOT",
           dashboard.page(), buttonStep);
  }
  int swipe = swipeStep.exchange(0);
  if (swipe && !dashboard.booting()) {
    dashboard.page(dashboard.page() + swipe);
    printf("GTI_UI raw_swipe page=%d\n", dashboard.page());
  }
  const int voiceRequest = requestedVoice.exchange(0);
  static voice::State previousVoice = voice::State::Idle;
  static uint64_t voiceChanged = 0;
  if (voiceRequest && !dashboard.booting()) {
    voiceChanged = tick;
    voice::start(voiceRequest == 1 && companion::voiceReady(), voiceRequest == 2);
  }
  const auto voiceState = voice::state();
  if (voiceState != previousVoice) {
    previousVoice = voiceState;
    voiceChanged = tick;
    printf("GTI_VOICE state=%u\n", unsigned(voiceState));
  }
  Dashboard::Face face = Dashboard::FaceOff;
  switch (voiceState) {
    case voice::State::Listening: face = Dashboard::FaceListening; break;
    case voice::State::Sending:
    case voice::State::Thinking: face = Dashboard::FaceThinking; break;
    case voice::State::Speaking: face = Dashboard::FaceSpeaking; break;
    case voice::State::Done:
      if (tick - voiceChanged < 1600) face = Dashboard::FaceIdle;
      break;
    default: break;
  }
  static int faceOverride = -1;
  static uint64_t faceUntil = 0;
  const int faceCommand = requestedFace.exchange(-2);
  if (faceCommand != -2) { faceOverride = faceCommand; faceUntil = tick + 12000; }
  if (faceOverride >= 0 && tick < faceUntil) face = Dashboard::Face(faceOverride);
  const char* const voiceErrors[] = {"LINK PHONE / VOICE", "SET API ON PHONE", "MIC ERROR",
                                    "VOICE LINK LOST", "AI UNAVAILABLE"};
  const bool voiceFailed = voiceState >= voice::State::NoPhone && tick - voiceChanged < 3000;
  dashboard.setVoice(voiceFailed && face == Dashboard::FaceOff
      ? voiceErrors[unsigned(voiceState) - unsigned(voice::State::NoPhone)] : "");
  static uint8_t* customFace = nullptr;
  static Dashboard::Face cachedFace = Dashboard::FaceOff;
  static uint32_t cachedVersion = 0;
  static bool haveCustomFace = false;
  if (face != Dashboard::FaceOff) {
    const uint32_t version = assistant_assets::version(unsigned(face));
    if (cachedFace != face || cachedVersion != version) {
      cachedFace = face;
      cachedVersion = version;
      if (version && !customFace)
        customFace = static_cast<uint8_t*>(heap_caps_malloc(assistant_assets::FaceBytes, MALLOC_CAP_SPIRAM));
      haveCustomFace = version && assistant_assets::copy(unsigned(face), customFace, assistant_assets::FaceBytes)
          == assistant_assets::FaceBytes;
    }
  }
  dashboard.setAssistant(face, uint32_t(tick), haveCustomFace ? customFace : nullptr, cachedVersion);
  static int preview = 0;
  static uint64_t alertPreviewUntil = 0;
  const int alertCommand = alertPreview.exchange(0);
  if (alertCommand) { preview = alertCommand; alertPreviewUntil = tick + 4500; }
  const bool testingAlert = tick < alertPreviewUntil;
  const bool highAlert = hotCoolant.load() || (testingAlert && preview == 2);
  const bool warmAlert = !highAlert && (tick < warmNoticeUntil.load() || (testingAlert && preview == 1));
  const auto limits = assistant_assets::limits();
  const int alertTemp = testingAlert ? (highAlert ? limits >> 8 : limits & 255)
      : int(s.metrics[gti::Coolant].value);
  dashboard.setThermalAlert(highAlert, warmAlert, alertTemp);
  if (demo) {
    const double wave = (1.0 + std::sin(nowMs() / 3000.0)) / 2.0;
    s = gti::Snapshot{};
    s.now = nowMs(); s.lastValue = s.now; s.epoch = 0xDE00;
    s.state = gti::State::Live; s.linked = true; s.intent = true;
    const double values[] = {900 + 4500 * wave, 20 + 90 * wave, 92, 101,
                            35 + 180 * wave, 100, 31, 10 + 75 * wave, 14.1, 25 + 60 * wave};
    for (unsigned i = 0; i < sizeof(values)/sizeof(values[0]); ++i)
      s.metrics[i] = {values[i], s.now, true, gti::Support::Observed};
    s.boost = {(values[gti::MAP] - values[gti::Baro]) / 100.0,
               s.now, true, gti::Support::Observed};
    s.metrics[gti::PedalD] = {15 + 70 * wave, s.now, true, gti::Support::Observed};
    // Tyres are demo values too (no TPMS sensor is paired yet).
    s.tyreSensors = true;
    const double tyre[4] = {2.4, 2.3, 2.4, 2.35};
    for (int i = 0; i < 4; i++) s.tyres[i] = {tyre[i] * 100, 28 + 4 * wave, s.now, true};
  }
  // Keep the animation clock running after the intro for gauge easing and status pulses.
  dashboard.update(s, uint32_t(nowMs() - displayStarted));
  static bool introLogged = false;
  if (!introLogged && !dashboard.booting()) {
    printf("GTI_UI intro_done elapsed=%lu\n", (unsigned long)(nowMs() - displayStarted));
    introLogged = true;
  }
  // Page-aware polling: metrics on the visible page are read about 3x more often.
  app.engine.focus(dashboard.focusMask());
}
static void console(void*) {
  char line[80];
  while (true) {
    if (fgets(line, sizeof(line), stdin)) {
      line[strcspn(line, "\r\n")] = 0;
      if (!strcmp(line, "reconnect"))
        command.store(1);
      else if (!strcmp(line, "logs"))
        command.store(2);
      else if (!strcmp(line, "demo on")) { displayDemo.store(true); puts("DISPLAY DEMO ON (not recorded or transmitted)"); }
      else if (!strcmp(line, "demo off")) { displayDemo.store(false); puts("DISPLAY DEMO OFF"); }
      else if (strlen(line) == 6 && !strncmp(line, "page ", 5) && line[5] >= '0' && line[5] < '0' + Dashboard::PAGE_COUNT)
        requestedPage.store(line[5] - '0');
      else if (!strcmp(line, "chime")) { sound::chime(); printf("GTI_SOUND chime requested volume=%d\n", sound::volume()); }
      else if (!strcmp(line, "beep")) { sound::beep(); printf("GTI_SOUND beep requested volume=%d\n", sound::volume()); }
      else if (!strcmp(line, "voice")) requestedVoice.store(1);
      else if (!strcmp(line, "mic")) requestedVoice.store(2);
      else if (strlen(line) == 6 && !strncmp(line, "face ", 5) && line[5] >= '0' && line[5] <= '3')
        requestedFace.store(line[5] - '0');
      else if (!strcmp(line, "face off")) requestedFace.store(-1);
      else if (!strcmp(line, "alert warm") || !strcmp(line, "alert high")) {
        const bool high = line[6] == 'h';
        sound::thermal(high);
        alertPreview.store(high ? 2 : 1);
      }
      else if (!strncmp(line, "vol ", 4) && line[4] >= '0' && line[4] <= '9') {
        // Volume test from USB: "vol 30" sets, saves and plays the chime (SETUP follows it).
        const int v = std::clamp(atoi(line + 4), 0, 100);
        sound::setVolume(v);
        saveSetting("vol", uint8_t(v));
        sound::chime();
        printf("GTI_SOUND volume=%d saved%s\n", v, v ? "" : " (off)");
      }
      else
        puts("GTI commands: reconnect | logs | demo on/off | page 0..4 | chime | beep | mic | voice | face 0..3/off | alert warm/high | vol 0..100");
    } else {
      clearerr(stdin);
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
}
extern "C" void app_main() {
  if (esp_reset_reason() != ESP_RST_SW) displayRetryGuard = 0;
  // Never erase NVS automatically on an initialization failure.
  ESP_ERROR_CHECK(nvs_flash_init());
  if (!recorder.init()) {
    puts("GTI logger initialization failed");
    return;
  }
  assistant_assets::start();
  if (xTaskCreate(worker, "gti_obd", 8192, nullptr, 5, nullptr) != pdPASS) {
    recorder.event("worker_create_failed", 0, 0, true);
    return;
  }
  lv_display_t* display = bsp_display_start();
  if (!display) {
    displayStartupFailed("display_init_failed");
    return;
  }
  const int brightness = savedBrightness();
  const int volume = savedVolume();
  sound::setVolume(volume);
  bool uiReady = false;
  if (bsp_display_lock(5000) == ESP_OK) {
    // Serialize this LCD command with the adapter's initial screen flush.
    bsp_display_brightness_set(brightness);
    dashboard.create(false, retry);
    dashboard.setBrightness(brightness, applyBrightness);
    dashboard.setVolume(volume, applyVolume);
    auto* touch = bsp_display_get_input_dev();
    // Read CST9217 on a separate task: a heavy AMOLED frame must not lose swipe start points.
    touchReads = xQueueCreate(1, sizeof(esp_lcd_touch_handle_t));
    if (touch && touchReads && xTaskCreate(touchWorker, "gti_touch", 4096, nullptr, 4, nullptr) == pdPASS) {
      esp_lv_adapter_touch_callbacks_t callbacks{};
      callbacks.on_interrupt = touchInterrupt;
      callbacks.custom_touch_read = cachedTouch;
      callbacks.user_ctx = touch;
      ESP_ERROR_CHECK(esp_lv_adapter_set_touch_callbacks(touch, &callbacks));
    } else dashboard.attachInput(touch);
    // Start the animation clock only after page creation/touch setup. Otherwise the
    // initial scene is skipped and audio trails the picture by the UI setup duration.
    displayStarted = nowMs();
    printf("GTI_UI intro_start ms=%llu\n", (unsigned long long)displayStarted);
    dashboard.update(gti::Snapshot{}, 0);
    lv_timer_create(uiTimer, 33, nullptr);
    displayRetryGuard = 0;
    uiReady = true;
    bsp_display_unlock();
  } else {
    displayStartupFailed("display_lock_failed");
  }
  xTaskCreate(console, "gti_console", 4096, nullptr, 1, nullptr);
  xTaskCreate(buttonWorker, "gti_button", 2048, nullptr, 2, nullptr);
  // Boot chime on its own task, once the screen is up; an audio failure only logs a line.
  sound::start(volume, uiReady);
}
