#include "engine.hpp"
#include "ble_link.hpp"
#include "companion.hpp"
#include "recorder.hpp"
#include "dashboard.hpp"
#include "sound.hpp"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "nvs_flash.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "esp_heap_caps.h"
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
static std::atomic<int> command{0};
// USB-only, volatile display demonstration. Never feeds BLE or the trip recorder.
static std::atomic<bool> displayDemo{false};
static std::atomic<int> requestedPage{-1};
static std::atomic<unsigned> buttonClicks{0};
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
    if (count && held && !consumed) {
      int dx = int(p.x) - startX, dy = int(p.y) - startY;
      if (std::abs(dx) >= 32 && std::abs(dx) > std::abs(dy) * 3 / 2) {
        consumed = true;
        swipeStep.store(dx < 0 ? 1 : -1);
        printf("GTI_TOUCH raw_swipe dx=%d dy=%d\n", dx, dy);
      }
    }
    held = count != 0;
    portENTER_CRITICAL(&touchMux);
    touchPoint = p; touchCount = count; touchConsumed = consumed;
    portEXIT_CRITICAL(&touchMux);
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
  // Input only; do not change AXP2101 settings or its native long-hold action.
  gpio_config_t cfg{};
  cfg.pin_bit_mask = 1ULL << GPIO_NUM_3;
  cfg.mode = GPIO_MODE_INPUT;
  ESP_ERROR_CHECK(gpio_config(&cfg));
  bool stable = gpio_get_level(GPIO_NUM_3), raw = stable;
  uint64_t changed = nowMs(), pressed = 0;
  for (;;) {
    bool level = gpio_get_level(GPIO_NUM_3);
    uint64_t now = nowMs();
    if (level != raw) { raw = level; changed = now; }
    if (raw != stable && now - changed >= 40) {
      stable = raw;
      if (stable) pressed = now;
      else if (pressed && now - pressed < 800) {
        buttonClicks.fetch_add(1);
        puts("GTI_BUTTON short_press");
        pressed = 0;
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
  if (page >= 0) dashboard.page(page);
  unsigned clicks = buttonClicks.exchange(0);
  if (clicks) dashboard.page(dashboard.page() + int(clicks % Dashboard::PAGE_COUNT));
  int swipe = swipeStep.exchange(0);
  if (swipe && nowMs() - displayStarted >= 2000) {
    dashboard.page(dashboard.page() + swipe);
    printf("GTI_UI raw_swipe page=%d\n", dashboard.page());
  }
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
  // Milliseconds since the display started. Not clamped: the boot animation stops by itself at 2 s,
  // and easing, pulses, peak fade and page slides need a clock that keeps running.
  dashboard.update(s, uint32_t(nowMs() - displayStarted));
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
      else if (!strncmp(line, "vol ", 4) && line[4] >= '0' && line[4] <= '9') {
        // Volume test from USB: "vol 30" sets, saves and plays the chime (SETUP follows it).
        const int v = std::clamp(atoi(line + 4), 0, 100);
        sound::setVolume(v);
        saveSetting("vol", uint8_t(v));
        sound::chime();
        printf("GTI_SOUND volume=%d saved%s\n", v, v ? "" : " (off)");
      }
      else
        puts("GTI commands: reconnect | logs | demo on/off | page 0..5 | chime | beep | vol 0..100");
    } else {
      clearerr(stdin);
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
}
extern "C" void app_main() {
  // Never erase NVS automatically on an initialization failure.
  ESP_ERROR_CHECK(nvs_flash_init());
  if (!recorder.init()) {
    puts("GTI logger initialization failed");
    return;
  }
  if (xTaskCreate(worker, "gti_obd", 8192, nullptr, 5, nullptr) != pdPASS) {
    recorder.event("worker_create_failed", 0, 0, true);
    return;
  }
  lv_display_t* display = bsp_display_start();
  if (!display) {
    recorder.event("display_init_failed", 0, 0, true);
    return;
  }
  const int brightness = savedBrightness();
  bsp_display_brightness_set(brightness);
  const int volume = savedVolume();
  sound::setVolume(volume);
  if (bsp_display_lock(5000) == ESP_OK) {
    displayStarted = nowMs();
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
    if (touch) lv_indev_add_event_cb(touch, [](lv_event_t* e) {
      auto code = lv_event_get_code(e);
      if (code != LV_EVENT_PRESSED && code != LV_EVENT_RELEASED) return;
      lv_point_t point{};
      lv_indev_get_point(static_cast<lv_indev_t*>(lv_event_get_target(e)), &point);
      printf("GTI_TOUCH event=%d x=%ld y=%ld\n", int(code), long(point.x), long(point.y));
    }, LV_EVENT_ALL, nullptr);
    dashboard.update(gti::Snapshot{}, 0);
    lv_timer_create(uiTimer, 33, nullptr);
    bsp_display_unlock();
  } else
    recorder.event("display_lock_failed", 0, 0, true);
  xTaskCreate(console, "gti_console", 4096, nullptr, 1, nullptr);
  xTaskCreate(buttonWorker, "gti_button", 2048, nullptr, 2, nullptr);
  // Boot chime on its own task, once the screen is up; an audio failure only logs a line.
  sound::start(volume, true);
}
