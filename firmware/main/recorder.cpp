#include "recorder.hpp"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_spiffs.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <unistd.h>

static uint64_t ms() {
  return esp_timer_get_time() / 1000;
}
bool Recorder::init() {
  boot_ = esp_random();
  // Log rows need no DMA access. Keep the 64 KiB queue off the scarce internal heap.
  queue_ = xQueueCreateWithCaps(64, sizeof(Row), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!queue_)
    return false;
  return xTaskCreate(run, "gti_log", 6144, this, 2, nullptr) == pdPASS;
}
void Recorder::push(Row& r) {
  if (xQueueSend(queue_, &r, 0) != pdTRUE)
    dropped_++;
}
void Recorder::event(const char* k, uint32_t a, uint32_t b, bool fault) {
  Row r{};
  r.fault = fault;
  snprintf(r.text, sizeof(r.text),
           "{\"boot\":\"%08lx\",\"ms\":%llu,\"kind\":\"%s\",\"a\":%lu,\"b\":%lu}",
           static_cast<unsigned long>(boot_), static_cast<unsigned long long>(ms()), k,
           static_cast<unsigned long>(a), static_cast<unsigned long>(b));
  push(r);
}
void Recorder::bytes(const char* k, const uint8_t* p, size_t n, uint32_t seq, uint32_t pid) {
  Row r{};
  char hex[489];
  if (n > 244) {
    event("log_payload_oversize", n, 0, true);
    return;
  }
  for (size_t i = 0; i < n; i++)
    snprintf(hex + i * 2, 3, "%02x", p[i]);
  hex[n * 2] = 0;
  snprintf(
      r.text, sizeof(r.text),
      "{\"boot\":\"%08lx\",\"ms\":%llu,\"kind\":\"%s\",\"seq\":%lu,\"pid\":%lu,\"hex\":\"%s\"}",
      static_cast<unsigned long>(boot_), static_cast<unsigned long long>(ms()), k,
      static_cast<unsigned long>(seq), static_cast<unsigned long>(pid), hex);
  push(r);
}
void Recorder::snapshot(const gti::Snapshot& s) {
  Row r{};
  int n = snprintf(
      r.text, sizeof(r.text),
      "{\"boot\":\"%08lx\",\"ms\":%llu,\"kind\":\"snapshot\",\"state\":\"%s\",\"epoch\":%lu,"
      "\"rssi\":%d,\"tx\":%lu,\"values\":%lu,\"timeouts\":%lu,\"log_drops\":%lu,\"metrics\":[",
      static_cast<unsigned long>(boot_), static_cast<unsigned long long>(s.now),
      gti::stateName(s.state), static_cast<unsigned long>(s.epoch), s.rssi,
      static_cast<unsigned long>(s.tx), static_cast<unsigned long>(s.values),
      static_cast<unsigned long>(s.timeouts), static_cast<unsigned long>(dropped_.load()));
  for (int i = 0; i < gti::MetricCount && n < int(sizeof(r.text)) - 40; i++) {
    const auto& m = s.metrics[i];
    n += snprintf(r.text + n, sizeof(r.text) - n, "%s[%u,%.2f,%d,%u]", i ? "," : "",
                  gti::Engine::pid(gti::MetricId(i)), m.value, m.valid, unsigned(m.support));
  }
  snprintf(r.text + n, sizeof(r.text) - n, "]}");
  push(r);
}
void Recorder::run(void* p) {
  static_cast<Recorder*>(p)->worker();
}
static bool entirelyBlank(const esp_partition_t* p) {
  if (!p)
    return false;
  uint8_t buf[512];
  for (size_t off = 0; off < p->size; off += sizeof(buf)) {
    if (esp_partition_read(p, off, buf, sizeof(buf)) != ESP_OK)
      return false;
    for (uint8_t b : buf)
      if (b != 0xff)
        return false;
  }
  return true;
}
static void writeLine(FILE* f, const char* s) {
  if (f) {
    fputs(s, f);
    fputc('\n', f);
  }
}
static void rotate() {
  remove("/logs/session-3.jsonl");
  rename("/logs/session-2.jsonl", "/logs/session-3.jsonl");
  rename("/logs/session-1.jsonl", "/logs/session-2.jsonl");
  rename("/logs/session-0.jsonl", "/logs/session-1.jsonl");
}
static void exportFile(const char* name) {
  char path[80], buf[1152];
  snprintf(path, sizeof(path), "/logs/%s", name);
  FILE* f = fopen(path, "r");
  if (!f)
    return;
  printf("GTI_FILE_BEGIN %s\n", name);
  while (fgets(buf, sizeof(buf), f)) {
    fputs("GTI_FILE ", stdout);
    fputs(buf, stdout);
    vTaskDelay(1);
  }
  fclose(f);
  printf("GTI_FILE_END %s\n", name);
}
void Recorder::worker() {
  esp_vfs_spiffs_conf_t cfg{};
  cfg.base_path = "/logs";
  cfg.partition_label = "logs";
  cfg.max_files = 5;
  cfg.format_if_mount_failed = false;
  esp_err_t mounted = esp_vfs_spiffs_register(&cfg);
  if (mounted != ESP_OK) {
    const auto* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                             ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "logs");
    if (entirelyBlank(p) && esp_spiffs_format("logs") == ESP_OK)
      mounted = esp_vfs_spiffs_register(&cfg);
  }
  bool disk = mounted == ESP_OK;
  FILE *file = nullptr, *fault = nullptr;
  if (disk) {
    rotate();
    file = fopen("/logs/session-0.jsonl", "w");
  }
  // A small pre-failure ring and 120 s post-failure file survive normal log rotation.
  constexpr size_t RING = 48;
  auto* ring = static_cast<Row*>(calloc(RING, sizeof(Row)));
  size_t count = 0, head = 0;
  uint64_t faultUntil = 0, flushed = ms();
  event(disk ? "log_flash_ready" : "log_usb_only", mounted);
  event("boot_v0_1_0", esp_reset_reason());
  while (true) {
    Row r{};
    if (xQueueReceive(queue_, &r, pdMS_TO_TICKS(200)) == pdTRUE) {
      if (file && ftell(file) > 192 * 1024) {
        fclose(file);
        rotate();
        file = fopen("/logs/session-0.jsonl", "w");
      }
      writeLine(file, r.text);
      if (r.fault && disk && !fault) {
        rename("/logs/fault-latest.jsonl", "/logs/fault-previous.jsonl");
        fault = fopen("/logs/fault-latest.jsonl", "w");
        faultUntil = ms() + 120000;
        if (ring)
          for (size_t i = 0; i < count; i++)
            writeLine(fault, ring[(head + RING - count + i) % RING].text);
      }
      writeLine(fault, r.text);
      if (r.fault) {
        if (file)
          fflush(file);
        if (fault)
          fflush(fault);
      }
      if (ring) {
        ring[head] = r;
        head = (head + 1) % RING;
        if (count < RING)
          count++;
      }
      printf("GTI %s\n", r.text);
    }
    if (ms() - flushed >= 1000) {
      if (file && fflush(file))
        event("log_write_error");
      if (fault)
        fflush(fault);
      flushed = ms();
    }
    if (fault && ms() > faultUntil) {
      fclose(fault);
      fault = nullptr;
    }
    if (export_.exchange(false)) {
      if (file)
        fflush(file);
      if (fault)
        fflush(fault);
      // Callers pause acquisition first. BLE event handling remains on another task.
      for (const char* n : {"session-3.jsonl", "session-2.jsonl", "session-1.jsonl",
                            "session-0.jsonl", "fault-previous.jsonl", "fault-latest.jsonl"})
        exportFile(n);
      puts("GTI_EXPORT_DONE");
    }
  }
}
