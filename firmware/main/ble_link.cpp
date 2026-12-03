#include "ble_link.hpp"
#include "companion.hpp"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/util/util.h"
#include <cstring>
#include <algorithm>
#include <string>

BleLink* BleLink::self_ = nullptr;
static const ble_uuid16_t elmService=BLE_UUID16_INIT(0x18f0);
uint8_t BleLink::uuidId(const ble_uuid_t* u) {
 const ble_uuid16_t rx=BLE_UUID16_INIT(0x2af0),tx=BLE_UUID16_INIT(0x2af1);
 if(!ble_uuid_cmp(u,&rx.u))return 3;
 if(!ble_uuid_cmp(u,&tx.u))return 4;
 return 0;
}
void BleLink::enqueue(const Event& e) {
  if (!self_ || !self_->queue_)
    return;
  if (xQueueSend(self_->queue_, &e, 0) != pdTRUE)
    self_->dropped_++;
}
extern "C" void ble_store_config_init(void);

void BleLink::host(void*) {
  nimble_port_run();
  nimble_port_freertos_deinit();
}
void BleLink::sync() {
  self_->synced_ = true;
  ble_att_set_preferred_mtu(247);
  companion::advertise();
}
void BleLink::reset(int reason) {
  self_->synced_ = false;
  Event e;
  e.kind = Kind::Reset;
  e.status = reason;
  enqueue(e);
}
bool BleLink::init(BleSink& s) {
  sink_ = &s;
  self_ = this;
  queue_ = xQueueCreate(40, sizeof(Event));
  if (!queue_)
    return false;
  if (nimble_port_init() != ESP_OK)
    return false;
  if(!companion::init())return false;
  ble_hs_cfg.sync_cb = sync;
  ble_hs_cfg.reset_cb = reset;
  // Only the phone's voice characteristic requires encryption. The iCar client
  // never initiates pairing and still rejects passkey requests.
  ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
  ble_hs_cfg.sm_bonding = 1;
  ble_hs_cfg.sm_sc = 1;
  ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_store_config_init();
  nimble_port_freertos_init(host);
  return true;
}
int BleLink::gap(ble_gap_event* g, void* arg) {
  Event e;
  e.token = uint32_t(uintptr_t(arg));
  switch (g->type) {
  case BLE_GAP_EVENT_DISC: {
    ble_hs_adv_fields f{};
    if (ble_hs_adv_parse_fields(&f, g->disc.data, g->disc.length_data))
      return 0;
    bool known=false;
    if(f.name){std::string name(reinterpret_cast<const char*>(f.name),f.name_len);
      known=name=="IOS-Vlink"||name=="V-LINK"||name=="iCar Pro 2S"||name=="Vgate iCar Pro 2S";}
    if(!known)return 0;
    e.kind = Kind::Seen;
    e.address = g->disc.addr;
    e.status = g->disc.rssi;
    break;
  }
  case BLE_GAP_EVENT_DISC_COMPLETE:
    e.kind = Kind::ScanDone;
    e.status = g->disc_complete.reason;
    break;
  case BLE_GAP_EVENT_CONNECT:
    e.kind = Kind::Connected;
    e.conn = g->connect.conn_handle;
    e.status = g->connect.status;
    break;
  case BLE_GAP_EVENT_DISCONNECT:
    e.kind = Kind::Disconnected;
    e.conn = g->disconnect.conn.conn_handle;
    e.status = g->disconnect.reason;
    break;
  case BLE_GAP_EVENT_NOTIFY_RX: {
    e.kind = Kind::Notify;
    e.conn = g->notify_rx.conn_handle;
    e.a = g->notify_rx.attr_handle;
    size_t n = OS_MBUF_PKTLEN(g->notify_rx.om);
    if (n > sizeof(e.data)) {
      self_->dropped_++;
      return 0;
    }
    e.n = n;
    if (os_mbuf_copydata(g->notify_rx.om, 0, n, e.data)) {
      self_->dropped_++;
      return 0;
    }
    break;
  }
  case BLE_GAP_EVENT_PASSKEY_ACTION: // Authentication is intentionally not guessed.
    ble_gap_terminate(g->passkey.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    return 0;
  default:
    return 0;
  }
  enqueue(e);
  return 0;
}
int BleLink::service(uint16_t c, const ble_gatt_error* err, const ble_gatt_svc* s, void* arg) {
  Event e;
  e.kind = Kind::Service;
  e.conn = c;
  e.token = uintptr_t(arg);
  e.status = err->status;
  if (s) {
    e.a = s->start_handle;
    e.b = s->end_handle;
  }
  enqueue(e);
  return 0;
}
int BleLink::chr(uint16_t c, const ble_gatt_error* err, const ble_gatt_chr* v, void* arg) {
  Event e;
  e.kind = Kind::Char;
  e.conn = c;
  e.token = uintptr_t(arg);
  e.status = err->status;
  if (v) {
    e.a = v->def_handle;
    e.b = v->val_handle;
    e.props = v->properties;
    e.id = uuidId(&v->uuid.u);
  }
  enqueue(e);
  return 0;
}
int BleLink::descriptor(uint16_t c, const ble_gatt_error* err, uint16_t cv, const ble_gatt_dsc* v,
                        void* arg) {
  Event e;
  e.kind = Kind::Descriptor;
  e.conn = c;
  e.token = uintptr_t(arg);
  e.status = err->status;
  e.a = cv;
  if (v) {
    e.b = v->handle;
    e.c = ble_uuid_u16(&v->uuid.u);
  }
  enqueue(e);
  return 0;
}
int BleLink::subscribed(uint16_t c, const ble_gatt_error* err, ble_gatt_attr*, void* arg) {
  Event e;
  e.kind = Kind::Subscribed;
  e.conn = c;
  e.token = uintptr_t(arg);
  e.status = err->status;
  enqueue(e);
  return 0;
}
int BleLink::written(uint16_t c,const ble_gatt_error* err,ble_gatt_attr*,void* arg){
 if(err->status){Event e;e.kind=Kind::WriteFailed;e.conn=c;e.token=uintptr_t(arg);e.status=err->status;enqueue(e);}return 0;
}
void BleLink::idle() {
  phase_ = Phase::Idle;
  conn_ = BLE_HS_CONN_HANDLE_NONE;
  deadline_ = 0;
  next_ = now_ + std::min<uint32_t>(30000, 1000u << std::min<unsigned>(attempts_++, 5));
}
void BleLink::fail(const char* why, int status) {
  sink_->bleEvent(why, status, uint32_t(phase_));
  disconnect();
  retry_ = true;
}
void BleLink::disconnect() {
  retry_ = false;
  if (phase_ == Phase::Scan) {
    ble_gap_disc_cancel();
    idle();
  } else if (phase_ == Phase::Connect) {
    ble_gap_conn_cancel();
    phase_ = Phase::Closing;
    deadline_ = now_ + 4000;
  } else if (conn_ != BLE_HS_CONN_HANDLE_NONE) {
    int rc = ble_gap_terminate(conn_, BLE_ERR_REM_USER_CONN_TERM);
    if (rc == BLE_HS_ENOTCONN) {
      idle();
      sink_->lost(rc);
    } else {
      phase_ = Phase::Closing;
      deadline_ = now_ + 4000;
    }
  } else
    idle();
}
void BleLink::reconnect() {
  disconnect();
  retry_ = true;
  next_ = now_ + 1000;
}
void BleLink::scan() {
  if (ble_hs_id_infer_auto(0, &ownType_)) {
    next_ = now_ + 2000;
    return;
  }
  ++token_;
  svcStart_ = svcEnd_ = tx_ = rx_ = rxEnd_ = cccd_ = 0;
  ble_gap_disc_params p{};
  p.passive = 0;
  p.itvl = 0x80;
  p.window = 0x60;
  p.filter_duplicates = 0;
  phase_ = Phase::Scan;
  deadline_ = now_ + 6500;
  int rc = ble_gap_disc(ownType_, 5000, &p, gap, context());
  sink_->bleEvent("scan", token_, rc);
  if (rc)
    idle();
}
void BleLink::handle(const Event& e) {
  if (e.kind == Kind::Reset) {
    idle();
    sink_->lost(e.status);
    sink_->bleEvent("ble_host_reset", e.status);
    return;
  }
  if (e.token != token_) {
    sink_->bleEvent("stale_ble_callback", e.token, token_);
    return;
  }
  int rc = 0;
  if (e.kind == Kind::Seen && phase_ == Phase::Scan) {
    ble_gap_disc_cancel();
    phase_ = Phase::Connect;
    deadline_ = now_ + 10000;
    rc = ble_gap_connect(ownType_, &e.address, 8000, nullptr, gap, context());
    sink_->bleEvent("connect", uint32_t(-e.status), rc);
    if (rc)
      idle();
    return;
  }
  if (e.kind == Kind::ScanDone) {
    if (phase_ == Phase::Scan)
      idle();
    return;
  }
  if (e.kind == Kind::Connected) {
    if (e.status) {
      idle();
      sink_->bleEvent("connect_failed", e.status);
      return;
    }
    conn_ = e.conn;
    if (phase_ != Phase::Connect) {
      disconnect();
      return;
    }
    phase_ = Phase::Service;
    deadline_ = now_ + 10000;
    rc = ble_gattc_disc_svc_by_uuid(conn_, &elmService.u, service, context());
    if (rc)
      fail("discover_service_failed", rc);
    return;
  }
  if (e.conn != conn_)
    return;
  if (e.kind == Kind::Disconnected) {
    idle();
    sink_->lost(e.status);
    return;
  }
  switch (e.kind) {
  case Kind::Service:
    if (phase_ != Phase::Service)
      break;
    if (!e.status) {
      if (svcStart_) {
        fail("duplicate_elm_service", 0);
        break;
      }
      svcStart_ = e.a;
      svcEnd_ = e.b;
    } else if (e.status == BLE_HS_EDONE && svcStart_) {
      phase_ = Phase::Chars;
      rxEnd_ = svcEnd_;
      rc = ble_gattc_disc_all_chrs(conn_, svcStart_, svcEnd_, chr, context());
    } else
      fail("elm_service_missing", e.status);
    break;
  case Kind::Char:
    if (phase_ != Phase::Chars)
      break;
    if (!e.status) {
      if (rx_ && e.a > rx_)
        rxEnd_ = std::min<uint16_t>(rxEnd_, e.a - 1);
      if (e.id == 4 && (e.props & (BLE_GATT_CHR_PROP_WRITE_NO_RSP|BLE_GATT_CHR_PROP_WRITE))){
        tx_ = e.b;writeResponse_=!(e.props & BLE_GATT_CHR_PROP_WRITE_NO_RSP);
      }
      if (e.id == 3 && (e.props & BLE_GATT_CHR_PROP_NOTIFY))
        rx_ = e.b;
    } else if (e.status == BLE_HS_EDONE && tx_ && rx_ && rxEnd_ > rx_) {
      phase_ = Phase::Descriptors;
      rc = ble_gattc_disc_all_dscs(conn_, rx_, rxEnd_, descriptor, context());
    } else
      fail("elm_characteristic_missing", e.status);
    break;
  case Kind::Descriptor:
    if (phase_ != Phase::Descriptors)
      break;
    if (!e.status) {
      if (e.a == rx_ && e.c == 0x2902)
        cccd_ = e.b;
    } else if (e.status == BLE_HS_EDONE && cccd_) {
      phase_ = Phase::Subscribe;
      const uint8_t on[] = {1, 0};
      rc = ble_gattc_write_flat(conn_, cccd_, on, sizeof(on), subscribed, context());
    } else
      fail("notify_descriptor_missing", e.status);
    break;
  case Kind::WriteFailed:
    fail("elm_write_failed",e.status);break;
  case Kind::Subscribed:
    if (phase_ != Phase::Subscribe)
      break;
    if (e.status)
      fail("subscribe_failed", e.status);
    else {
      phase_ = Phase::Ready;
      deadline_ = 0;
      attempts_ = 0;
      sink_->bleEvent("gatt_handles", tx_, rx_);
      sink_->bleEvent("cccd_enabled", cccd_);
      sink_->ready();
    }
    break;
  case Kind::Notify:
    // Keep early device messages as evidence even if the CCCD write callback
    // has not completed. Engine has no pending request until ready().
    if (rx_ && e.a == rx_ && phase_ != Phase::Closing)
      sink_->received(e.data, e.n);
    break;
  default:
    break;
  }
  if (rc)
    fail("gatt_submit_failed", rc);
}
void BleLink::tick(uint64_t now, bool wants) {
  now_ = now;
  Event e;
  uint32_t dropped = dropped_.exchange(0);
  if (dropped) {
    xQueueReset(queue_);
    sink_->bleEvent("ble_queue_overflow", dropped);
    sink_->fault("ble_queue_loss");
  }
  for (int i = 0; i < 40 && xQueueReceive(queue_, &e, 0) == pdTRUE; i++)
    handle(e);
  if (!wants && (phase_ == Phase::Scan || phase_ == Phase::Connect)) {
    disconnect();
    return;
  }
  if (deadline_ && now_ > deadline_) {
    if (phase_ == Phase::Closing) {
      deadline_ = 0;
      sink_->fault("disconnect_timeout");
    } else
      fail("ble_phase_timeout", int(phase_));
  }
  if (wants && retry_ && phase_ == Phase::Idle && synced_ && now_ >= next_)
    scan();
}
bool BleLink::write(const uint8_t* p, size_t n) {
  if (phase_ != Phase::Ready || !n || n > 20)
    return false;
  int rc = writeResponse_ ? ble_gattc_write_flat(conn_,tx_,p,n,written,context()) : ble_gattc_write_no_rsp_flat(conn_, tx_, p, n);
  if (rc)
    sink_->bleEvent("write_submit_error", rc);
  return rc == 0;
}
int BleLink::rssi() const {
  int8_t r = -127;
  if (conn_ != BLE_HS_CONN_HANDLE_NONE)
    ble_gap_conn_rssi(conn_, &r);
  return r;
}
