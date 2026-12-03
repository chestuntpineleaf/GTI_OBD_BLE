#include "assistant_assets.hpp"
#include "thermal_alert.hpp"
#include "sound.hpp"
#include "esp_heap_caps.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace assistant_assets {
namespace {
struct Item {
  uint8_t* data = nullptr;
  uint32_t size = 0, generation = 0;
};
struct Job {
  uint8_t id = 0, slot = 0;
  uint32_t generation = 0, crc = 0;
  Item item;
};
struct FileHeader {
  uint32_t magic, generation, size, crc;
};
constexpr uint32_t Magic = 0x31544947;
Item slots[SlotCount];
std::atomic<uint32_t> published[SlotCount]{};
std::atomic<uint16_t> thresholds{uint16_t(gti::DefaultWarm | (gti::DefaultHigh << 8))};
std::atomic<uint32_t> ack{0}, linkGeneration{0};
std::atomic<bool> working{false}, ready{false};
SemaphoreHandle_t mutex;
QueueHandle_t jobs;
Job incoming;
size_t received = 0;
int64_t lastWrite = 0;

uint32_t crc32(const uint8_t* data, uint32_t size) {
  uint32_t crc = ~0u;
  for (uint32_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (int j = 0; j < 8; ++j) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
  }
  return ~crc;
}

bool sizeOk(unsigned slot, uint32_t size) {
  if (slot >= SlotCount) return false;
  if (!size) return true;
  if (slot <= SpeakingFace) return size == FaceBytes;
  if (slot == Limits) return size == 2;
  return size >= 80 && size <= AudioMax;
}

bool contentOk(unsigned slot, const Item& a) {
  return slot != Limits || !a.size || gti::validThermalLimits(a.data[0], a.data[1]);
}

void path(char* out, size_t capacity, unsigned slot, uint32_t generation) {
  std::snprintf(out, capacity, "/logs/va%u%c", slot, generation & 1 ? 'a' : 'b');
}

Item load(unsigned slot, uint32_t bank) {
  Item out;
  char name[24];
  path(name, sizeof(name), slot, bank);
  FILE* f = std::fopen(name, "rb");
  if (!f) return out;
  FileHeader h{};
  if (std::fread(&h, 1, sizeof(h), f) == sizeof(h) && h.magic == Magic && (h.generation & 1) == bank &&
      h.generation && sizeOk(slot, h.size)) {
    out.size = h.size;
    if (h.size) out.data = static_cast<uint8_t*>(heap_caps_malloc(h.size, MALLOC_CAP_SPIRAM));
    if ((!h.size || (out.data && std::fread(out.data, 1, h.size, f) == h.size)) &&
        crc32(out.data, h.size) == h.crc && contentOk(slot, out)) {
      out.generation = h.generation;
    } else {
      free(out.data);
      out = {};
    }
  }
  std::fclose(f);
  return out;
}

void install(unsigned slot, Item item) {
  xSemaphoreTake(mutex, portMAX_DELAY);
  free(slots[slot].data);
  slots[slot] = item;
  if (slot == Limits) {
    thresholds.store(item.size ? uint16_t(item.data[0] | (uint16_t(item.data[1]) << 8))
                               : uint16_t(gti::DefaultWarm | (gti::DefaultHigh << 8)));
  }
  published[slot].store(item.generation);
  xSemaphoreGive(mutex);
}

bool save(unsigned slot, Item& item, uint32_t crc) {
  size_t total = 0, used = 0;
  if (esp_spiffs_info("logs", &total, &used) != ESP_OK || total < used ||
      (item.size && total - used < 300 * 1024 + item.size)) return false;
  const uint32_t old = published[slot].load();
  item.generation = old + 1;
  char name[24];
  path(name, sizeof(name), slot, item.generation);
  FILE* f = std::fopen(name, "wb");
  if (!f) return false;
  const FileHeader h{Magic, item.generation, item.size, crc};
  bool ok = std::fwrite(&h, 1, sizeof(h), f) == sizeof(h) &&
      (!item.size || std::fwrite(item.data, 1, item.size, f) == item.size);
  ok = std::fclose(f) == 0 && ok;
  if (!ok) return false;
  Item check = load(slot, item.generation & 1);
  ok = check.generation == item.generation;
  free(check.data);
  if (!ok) return false;
  if (old) {
    path(name, sizeof(name), slot, old);
    std::remove(name);
  }
  return true;
}

void task(void*) {
  for (int i = 0; !esp_spiffs_mounted("logs") && i < 80; ++i)
    vTaskDelay(pdMS_TO_TICKS(100));
  if (esp_spiffs_mounted("logs")) {
    for (unsigned i = 0; i < SlotCount; ++i) {
      Item a = load(i, 1), b = load(i, 0);
      bool newer = a.generation > b.generation;
      install(i, newer ? a : b);
      free(newer ? b.data : a.data);
    }
    ready = true;
  }
  for (;;) {
    Job job;
    if (xQueueReceive(jobs, &job, portMAX_DELAY) != pdTRUE) continue;
    uint8_t result = 2;
    if (contentOk(job.slot, job.item) && crc32(job.item.data, job.item.size) == job.crc)
      result = ready && save(job.slot, job.item, job.crc) ? 0 : 1;
    if (!result) install(job.slot, job.item);
    else free(job.item.data);
    if (job.generation == linkGeneration.load())
      ack.store(uint32_t(job.id) | (uint32_t(job.slot) << 8) | (uint32_t(result) << 16));
    working = false;
    std::printf("GTI_ASSET slot=%u bytes=%lu result=%u\n", unsigned(job.slot),
                (unsigned long)job.item.size, unsigned(result));
  }
}

void dropIncoming() {
  free(incoming.item.data);
  incoming = {};
  received = 0;
}

uint32_t field(const uint8_t* p, unsigned n) {
  uint32_t out = 0;
  for (unsigned i = 0; i < n; ++i) out |= uint32_t(p[i]) << (8*i);
  return out;
}
}

void start() {
  mutex = xSemaphoreCreateMutex();
  jobs = xQueueCreate(1, sizeof(Job));
  if (mutex && jobs) xTaskCreate(task, "gti_assets", 4608, nullptr, 1, nullptr);
}

bool receive(const uint8_t* p, size_t size) {
  if (!ready || size < 2 || !p[1] || working || ack) return false;
  int64_t now = esp_timer_get_time();
  if (incoming.id && now - lastWrite > 8000000) dropIncoming();
  if (p[0] == 12 && size == 3 && !incoming.id && (p[2] == WarmAudio || p[2] == HighAudio)) {
    const bool muted = sound::volume() == 0;
    if (!muted) sound::thermal(p[2] == HighAudio);
    ack.store(uint32_t(p[1]) | (uint32_t(p[2]) << 8) | (uint32_t(muted ? 3 : 0) << 16));
    return true;
  }
  if (p[0] == 9 && size == 10) {
    unsigned slot = p[2];
    uint32_t length = field(p + 3, 3);
    if (!sizeOk(slot, length)) return false;
    dropIncoming();
    uint8_t* data = length ? static_cast<uint8_t*>(heap_caps_malloc(length, MALLOC_CAP_SPIRAM)) : nullptr;
    if (length && !data) return false;
    incoming = {p[1], p[2], linkGeneration.load(), field(p + 6, 4), {data, length, 0}};
    lastWrite = now;
    return true;
  }
  if (p[1] != incoming.id) return false;
  if (p[0] == 10 && size > 5 && field(p + 2, 3) == received && size - 5 <= incoming.item.size - received) {
    std::memcpy(incoming.item.data + received, p + 5, size - 5);
    received += size - 5;
    lastWrite = now;
    return true;
  }
  if (p[0] == 11 && size == 2 && received == incoming.item.size) {
    working = true;
    if (xQueueSend(jobs, &incoming, 0) != pdTRUE) { working = false; return false; }
    incoming = {};
    received = 0;
    return true;
  }
  return false;
}

void disconnected() {
  linkGeneration.fetch_add(1);
  ack.store(0);
  dropIncoming();
}

void tick(int (*notify)(const uint8_t*, size_t)) {
  uint32_t value = ack.load();
  if (!value) return;
  uint8_t packet[] = {14, uint8_t(value), uint8_t(value >> 8), uint8_t(value >> 16)};
  if (!notify(packet, sizeof(packet))) ack.compare_exchange_strong(value, 0);
}

uint32_t version(unsigned slot) { return slot < SlotCount ? published[slot].load() : 0; }
uint16_t limits() { return thresholds.load(); }

size_t copy(unsigned slot, uint8_t* out, size_t capacity) {
  if (!mutex || !out || slot >= SlotCount || xSemaphoreTake(mutex, pdMS_TO_TICKS(5)) != pdTRUE) return 0;
  size_t n = slots[slot].size;
  if (n && n <= capacity) std::memcpy(out, slots[slot].data, n);
  else n = 0;
  xSemaphoreGive(mutex);
  return n;
}
}
