#include "engine.hpp"
#include "ble_link.hpp"
#include "companion.hpp"
#include "recorder.hpp"
#include "dashboard.hpp"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "nvs_flash.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "esp_heap_caps.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <algorithm>

static uint64_t nowMs() {
  return esp_timer_get_time() / 1000;
}
static BleLink ble;
static Recorder recorder;
static Dashboard dashboard;
static std::atomic<int> command{0};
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
  gti::Snapshot s;
  portENTER_CRITICAL(&snapshotMux);
  s = sharedSnapshot;
  portEXIT_CRITICAL(&snapshotMux);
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
      else
        puts("GTI commands: reconnect | logs (pauses acquisition; reconnect resumes)");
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
  bsp_display_brightness_set(35);
  if (bsp_display_lock(5000) == ESP_OK) {
    displayStarted = nowMs();
    dashboard.create(false, retry);
    dashboard.update(gti::Snapshot{}, 0);
    lv_timer_create(uiTimer, 100, nullptr);
    bsp_display_unlock();
  } else
    recorder.event("display_lock_failed", 0, 0, true);
  xTaskCreate(console, "gti_console", 4096, nullptr, 1, nullptr);
}
