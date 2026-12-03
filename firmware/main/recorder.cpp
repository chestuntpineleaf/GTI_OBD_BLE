#include "recorder.hpp"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_spiffs.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"
#include "nvs.h"
#include "trip_log.hpp"
#include <dirent.h>
#include <sys/stat.h>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <unistd.h>

static uint64_t ms() {
  return esp_timer_get_time() / 1000;
}
bool Recorder::init() {
  boot_ = esp_random();
  nvs_handle_t h;
  if (nvs_open("gti-trip", NVS_READONLY, &h) == ESP_OK) {
    nvs_get_u32(h, "last_day", &lastDay_);
    nvs_close(h);
  }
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
  r.diagnostic = !strncmp(k, "direct_probe_", 13) || !strcmp(k, "capabilities");
  snprintf(r.text, sizeof(r.text),
           "{\"boot\":\"%08lx\",\"ms\":%llu,\"kind\":\"%s\",\"a\":%lu,\"b\":%lu}",
           static_cast<unsigned long>(boot_), static_cast<unsigned long long>(ms()), k,
           static_cast<unsigned long>(a), static_cast<unsigned long>(b));
  push(r);
}
void Recorder::bytes(const char* k, const uint8_t* p, size_t n, uint32_t seq, uint32_t pid) {
  Row r{};
  r.diagnostic = !strcmp(k, "direct_probe_reply");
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
void Recorder::trip(const gti::Snapshot& s, bool phone, bool haveTime, int64_t unixMs, int tz) {
  if (phone) { tripSkippedPhone_++; return; }   // the phone is saving this second
  bool any = false;
  for (auto m : gti::trip::FIELDS) any |= s.metrics[m].valid;
  if (s.state != gti::State::Live || !any) return;
  uint32_t day = lastDay_, time = uint32_t(s.now / 1000) | gti::trip::UPTIME_FLAG;
  if (haveTime) {
    day = gti::trip::dayOf(unixMs, tz);
    time = gti::trip::secondOfDay(unixMs, tz);
    if (day != lastDay_ && day != gti::trip::UNKNOWN_DAY) {
      lastDay_ = day;
      nvs_handle_t h;
      if (nvs_open("gti-trip", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "last_day", day);
        nvs_commit(h);
        nvs_close(h);
      }
    }
  }
  Row r{};
  r.trip = true;
  gti::trip::put32(reinterpret_cast<uint8_t*>(r.text), day);
  gti::trip::put16(reinterpret_cast<uint8_t*>(r.text) + 4, uint16_t(int16_t(haveTime ? tz : 0)));
  gti::trip::encode(s, time, reinterpret_cast<uint8_t*>(r.text) + 8);
  push(r);
}

// ---- trip files: /logs/dNNNNN.bin, one per local calendar day ---------------------------
static std::vector<gti::trip::File> tripFiles() {
  std::vector<gti::trip::File> out;
  DIR* d = opendir("/logs");
  if (!d) return out;
  while (dirent* e = readdir(d)) {
    unsigned day = 0;
    char tail[8] = {};
    if (sscanf(e->d_name, "d%u.%3s", &day, tail) != 2 || strcmp(tail, "bin")) continue;
    char path[300];
    snprintf(path, sizeof(path), "/logs/%s", e->d_name);
    struct stat st{};
    if (stat(path, &st) == 0) out.push_back({day, uint64_t(st.st_size)});
  }
  closedir(d);
  return out;
}
static void tripPath(uint32_t day, char* out, size_t n) { snprintf(out, n, "/logs/d%05lu.bin", (unsigned long)day); }
static bool lowFlash() {
  size_t total = 0, used = 0;
  return esp_spiffs_info("logs", &total, &used) == ESP_OK && total - used < 256 * 1024;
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
static void exportTrip(const char* name) {
  char path[64];
  snprintf(path, sizeof(path), "/logs/%s", name);
  FILE* f = fopen(path, "rb");
  if (!f) return;
  printf("GTI_TRIP_BEGIN %s\n", name);
  uint8_t buf[64];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
    fputs("GTI_TRIP ", stdout);
    for (size_t i = 0; i < n; i++) printf("%02x", buf[i]);
    fputc('\n', stdout);
    vTaskDelay(1);
  }
  fclose(f);
  printf("GTI_TRIP_END %s\n", name);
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
  cfg.max_files = 6;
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
  // Trip file state.
  FILE* tripFile = nullptr;
  uint32_t tripDay = 0xffffffff, stoppedDay = 0xffffffff;
  uint64_t tripChecked = 0, tripFlushed = 0;
  auto closeTrip = [&]() { if (tripFile) { fclose(tripFile); tripFile = nullptr; } tripDay = 0xffffffff; };
  // Apply the 3-day / budget rule; returns false when today must stop recording.
  auto enforce = [&](uint32_t today) {
    auto files = tripFiles();
    auto plan = gti::trip::retention(files, today);
    for (uint32_t d : plan.remove) {
      char path[64];
      tripPath(d, path, sizeof(path));
      remove(path);
      event("trip_day_removed", d);
    }
    // Free-space backstop for the debug logs sharing the partition.
    if (!plan.stop && lowFlash()) {
      std::vector<uint32_t> older;
      for (const auto& f : files)
        if (f.day != today && std::find(plan.remove.begin(), plan.remove.end(), f.day) == plan.remove.end())
          older.push_back(f.day);
      std::sort(older.begin(), older.end());
      if (!older.empty()) {
        char path[64];
        tripPath(older.front(), path, sizeof(path));
        remove(path);
        event("trip_day_removed_low_flash", older.front());
      } else plan.stop = true;
    }
    return !plan.stop;
  };
  event(disk ? "log_flash_ready" : "log_usb_only", mounted);
  event("boot_v0_1_0", esp_reset_reason());
  while (true) {
    Row r{};
    if (xQueueReceive(queue_, &r, pdMS_TO_TICKS(200)) == pdTRUE && r.trip) {
      const auto* b = reinterpret_cast<const uint8_t*>(r.text);
      const uint32_t day = gti::trip::get32(b);
      if (!disk || day == stoppedDay) continue;
      if (day != tripDay) {
        closeTrip();
        if (!enforce(day)) { stoppedDay = day; event("trip_storage_full", day, 0, true); continue; }
        char path[64];
        tripPath(day, path, sizeof(path));
        tripFile = fopen(path, "ab");
        if (!tripFile) { stoppedDay = day; event("trip_open_failed", day, 0, true); continue; }
        fseek(tripFile, 0, SEEK_END);
        if (ftell(tripFile) == 0) {
          uint8_t hdr[gti::trip::HEADER];
          gti::trip::encodeHeader(day, int16_t(gti::trip::get16(b + 4)), hdr);
          fwrite(hdr, 1, sizeof(hdr), tripFile);
        }
        tripDay = day;
        tripChecked = ms();
        event("trip_day_open", day);
      }
      if (fwrite(b + 8, 1, gti::trip::RECORD, tripFile) != gti::trip::RECORD) {
        closeTrip();
        stoppedDay = day;
        event("trip_write_error", day, 0, true);
      }
      tripRows_++;
      if (tripFile && ms() - tripChecked >= 60000) {   // the day file grows: re-check the budget
        tripChecked = ms();
        if (!enforce(day)) { closeTrip(); stoppedDay = day; event("trip_storage_full", day, 0, true); }
      }
      if (tripFile && ms() - tripFlushed >= 10000) { fflush(tripFile); tripFlushed = ms(); }
      continue;
    }
    if (r.text[0]) {
      // Rare diagnostic replies have their own bounded journal. Ordinary 4 Hz traffic must
      // not overwrite the evidence before the user returns from a drive. No raw identifiers
      // are transmitted; export remains the existing USB command.
      if (r.diagnostic && disk) {
        struct stat st{};
        if (!stat("/logs/diagnostic-latest.jsonl", &st) && st.st_size >= 64 * 1024) {
          remove("/logs/diagnostic-previous.jsonl");
          rename("/logs/diagnostic-latest.jsonl", "/logs/diagnostic-previous.jsonl");
        }
        FILE* diag = fopen("/logs/diagnostic-latest.jsonl", "a");
        if (diag) { writeLine(diag, r.text); fclose(diag); }
      }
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
      if (tripFile)
        fflush(tripFile);
      // Callers pause acquisition first. BLE event handling remains on another task.
      for (const char* n : {"session-3.jsonl", "session-2.jsonl", "session-1.jsonl",
                            "session-0.jsonl", "fault-previous.jsonl", "fault-latest.jsonl",
                            "diagnostic-previous.jsonl", "diagnostic-latest.jsonl"})
        exportFile(n);
      for (const auto& f : tripFiles()) {
        char name[24];
        snprintf(name, sizeof(name), "d%05lu.bin", (unsigned long)f.day);
        exportTrip(name);
      }
      puts("GTI_EXPORT_DONE");
    }
  }
}
