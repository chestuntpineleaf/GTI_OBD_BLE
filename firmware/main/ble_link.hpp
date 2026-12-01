#pragma once
#include <atomic>
#include <cstdint>
#include <cstddef>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_hs.h"

struct BleSink {
  virtual ~BleSink() = default;
  virtual void ready() = 0;
  virtual void lost(int) = 0;
  virtual void received(const uint8_t*, size_t) = 0;
  virtual void bleEvent(const char*, uint32_t = 0, uint32_t = 0) = 0;
  virtual void fault(const char*) = 0;
};
// The application worker owns mutable state. NimBLE callbacks copy events into a
// bounded queue (an unexpected passkey request is rejected immediately). Tokens
// reject events from previous attempts.
class BleLink {
  enum class Phase { Idle, Scan, Connect, Service, Chars, Descriptors, Subscribe, Ready, Closing };
  enum class Kind {
    Seen,
    ScanDone,
    Connected,
    Disconnected,
    Service,
    Char,
    Descriptor,
    Subscribed,
    Notify,
    Reset, WriteFailed
  };
  struct Event {
    Kind kind{};
    uint32_t token = 0;
    int status = 0;
    uint16_t conn = BLE_HS_CONN_HANDLE_NONE, a = 0, b = 0, c = 0, n = 0;
    uint8_t id = 0, props = 0;
    ble_addr_t address{};
    uint8_t data[244]{};
  };
  QueueHandle_t queue_ = nullptr;
  std::atomic<uint32_t> dropped_{0};
  std::atomic<bool> synced_{false};
  static BleLink* self_;
  Phase phase_ = Phase::Idle;
  uint32_t token_ = 0;
  uint16_t conn_ = BLE_HS_CONN_HANDLE_NONE;
  uint16_t svcStart_ = 0, svcEnd_ = 0, tx_ = 0, rx_ = 0, rxEnd_ = 0, cccd_ = 0;
  uint8_t ownType_ = 0, attempts_ = 0;
  uint64_t now_ = 0, deadline_ = 0, next_ = 0;
  bool retry_ = true, writeResponse_=false;
  BleSink* sink_ = nullptr;
  static void host(void*);
  static void sync();
  static void reset(int);
  static int gap(ble_gap_event*, void*);
  static int service(uint16_t, const ble_gatt_error*, const ble_gatt_svc*, void*);
  static int chr(uint16_t, const ble_gatt_error*, const ble_gatt_chr*, void*);
  static int descriptor(uint16_t, const ble_gatt_error*, uint16_t, const ble_gatt_dsc*, void*);
  static int subscribed(uint16_t, const ble_gatt_error*, ble_gatt_attr*, void*);
  static int written(uint16_t,const ble_gatt_error*,ble_gatt_attr*,void*);
  static void enqueue(const Event&);
  static uint8_t uuidId(const ble_uuid_t*);
  void handle(const Event&);
  void scan();
  void fail(const char*, int);
  void idle();
  void* context() const {
    return reinterpret_cast<void*>(uintptr_t(token_));
  }

public:
  bool init(BleSink&);
  void tick(uint64_t, bool wantsLink);
  void reconnect();
  void disconnect();
  bool write(const uint8_t*, size_t);
  int rssi() const;
  bool isReady() const {
    return phase_ == Phase::Ready;
  }
};
