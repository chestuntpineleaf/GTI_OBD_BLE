#include "companion.hpp"
#include "companion_schedule.hpp"
#include "voice.hpp"
#include "assistant_assets.hpp"
#include "host/ble_att.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include <atomic>
#include <cstring>
namespace companion {
// c0de0001-4754-4900-8000-000000000001 (service), 0002 config, 0003 samples
static const ble_uuid128_t svc=BLE_UUID128_INIT(1,0,0,0,0,0,0,0x80,0,0x49,0x54,0x47,1,0,0xde,0xc0);
static const ble_uuid128_t cfg=BLE_UUID128_INIT(1,0,0,0,0,0,0,0x80,0,0x49,0x54,0x47,2,0,0xde,0xc0);
static const ble_uuid128_t sample=BLE_UUID128_INIT(1,0,0,0,0,0,0,0x80,0,0x49,0x54,0x47,3,0,0xde,0xc0);
// 0004: phone writes wall time on connect (optional; older apps simply do not write it).
static const ble_uuid128_t timeChr=BLE_UUID128_INIT(1,0,0,0,0,0,0,0x80,0,0x49,0x54,0x47,4,0,0xde,0xc0);
static const ble_uuid128_t voiceChr=BLE_UUID128_INIT(1,0,0,0,0,0,0,0x80,0,0x49,0x54,0x47,5,0,0xde,0xc0);
static std::atomic<int64_t> wallBase{0};static std::atomic<int> wallTz{0};static std::atomic<bool> haveTime{false};
static std::atomic<uint16_t> conn{BLE_HS_CONN_HANDLE_NONE};static std::atomic<bool> subscribed{false},needAdv{false};
static uint16_t sampleHandle;static QueueHandle_t updates;static gti::CollectorConfig config;
static uint16_t voiceHandle;
static std::atomic<bool> voiceSubscribed{false}, voiceEnabled{false};
static std::atomic<bool> capsPending{false};
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static gti::schedule::Scheduler sched;
static int access(uint16_t,uint16_t,ble_gatt_access_ctxt* c,void*){
 if(c->op==BLE_GATT_ACCESS_OP_READ_CHR){uint8_t b[8];portENTER_CRITICAL(&mux);gti::encodeConfig(config,b);portEXIT_CRITICAL(&mux);return os_mbuf_append(c->om,b,8)?BLE_ATT_ERR_INSUFFICIENT_RES:0;}
 if(c->op!=BLE_GATT_ACCESS_OP_WRITE_CHR)return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
 uint8_t b[8];gti::CollectorConfig next;
 if(OS_MBUF_PKTLEN(c->om)!=8||os_mbuf_copydata(c->om,0,8,b)||!gti::decodeConfig(b,8,next))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
 return xQueueSend(updates,&next,0)==pdTRUE?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}
static int accessTime(uint16_t,uint16_t,ble_gatt_access_ctxt* c,void*){
 if(c->op!=BLE_GATT_ACCESS_OP_WRITE_CHR)return BLE_ATT_ERR_READ_NOT_PERMITTED;
 uint8_t b[11];gti::WallTime t;
 if(OS_MBUF_PKTLEN(c->om)!=11||os_mbuf_copydata(c->om,0,11,b)||!gti::decodeTime(b,11,t))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
 wallBase=t.unixMs-int64_t(esp_timer_get_time()/1000);wallTz=t.tzMinutes;haveTime=true;
 return 0;
}
static int accessVoice(uint16_t handle, uint16_t, ble_gatt_access_ctxt* c, void*) {
 if(c->op!=BLE_GATT_ACCESS_OP_WRITE_CHR || handle!=conn)
  return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
 uint8_t packet[244];
 const size_t size=OS_MBUF_PKTLEN(c->om);
 if(size<2 || size>sizeof(packet) || os_mbuf_copydata(c->om,0,size,packet))
  return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
 if((packet[0]>=4 && packet[0]<=6) || packet[0]==8)
  return voiceEnabled && voice::receiveReply(packet,size) ? 0 : BLE_ATT_ERR_VALUE_NOT_ALLOWED;
 if(packet[0]>=9 && packet[0]<=12)
  return voiceEnabled && assistant_assets::receive(packet,size) ? 0 : BLE_ATT_ERR_VALUE_NOT_ALLOWED;
 if(size!=3) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
 if(packet[0]!=1 || packet[2]>5) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
 if(!packet[1] && !packet[2]) { voiceEnabled=true; capsPending=true; return 0; } // Phone explicitly enables voice.
 if(!packet[1] || !packet[2] || !voiceEnabled) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
 voice::result(packet[1],packet[2]);
 return 0;
}
bool phoneConnected(){return subscribed&&conn!=BLE_HS_CONN_HANDLE_NONE;}
static size_t voicePayload() {
 const uint16_t handle = conn.load();
 if(handle==BLE_HS_CONN_HANDLE_NONE || !voiceSubscribed || !voiceEnabled) return 0;
 ble_gap_conn_desc desc{};
 if(ble_gap_conn_find(handle,&desc) || !desc.sec_state.encrypted) return 0;
 const uint16_t mtu=ble_att_mtu(handle);
 return mtu>=67 ? mtu-3 : 0;
}
bool voiceReady(){return voicePayload()!=0;}
static int notifyVoice(const uint8_t* bytes,size_t length) {
 const uint16_t handle=conn.load();
 if(handle==BLE_HS_CONN_HANDLE_NONE || !voiceSubscribed || !voiceEnabled) return BLE_HS_ENOTCONN;
 auto* packet=ble_hs_mbuf_from_flat(bytes,length);
 return packet ? ble_gatts_notify_custom(handle,voiceHandle,packet) : BLE_HS_ENOMEM;
}
bool wallClock(uint64_t nowMs,int64_t& unixMs,int& tzMinutes){
 if(!haveTime)
  return false;
 unixMs=wallBase+int64_t(nowMs);
 tzMinutes=wallTz;
 return true;
}
static int gap(ble_gap_event* e,void*){
 if(e->type==BLE_GAP_EVENT_CONNECT){if(!e->connect.status)conn=e->connect.conn_handle;else needAdv=true;}
 if(e->type==BLE_GAP_EVENT_DISCONNECT){voiceEnabled=false;voiceSubscribed=false;capsPending=false;conn=BLE_HS_CONN_HANDLE_NONE;subscribed=false;needAdv=true;assistant_assets::disconnected();}
 if(e->type==BLE_GAP_EVENT_SUBSCRIBE && e->subscribe.attr_handle==sampleHandle)subscribed=e->subscribe.cur_notify;
 if(e->type==BLE_GAP_EVENT_SUBSCRIBE && e->subscribe.attr_handle==voiceHandle)voiceSubscribed=e->subscribe.cur_notify;
 if(e->type==BLE_GAP_EVENT_ENC_CHANGE)
  printf("GTI_VOICE encryption status=%d\n",e->enc_change.status);
 return 0;
}
bool init(){
 updates=xQueueCreate(4,sizeof(config));if(!updates)return false;
 nvs_handle_t h;if(nvs_open("gti-collector",NVS_READONLY,&h)==ESP_OK){uint8_t b[8];size_t n=8;if(nvs_get_blob(h,"config",b,&n)==ESP_OK)gti::decodeConfig(b,n,config);nvs_close(h);}
 ble_svc_gap_init();ble_svc_gatt_init();ble_svc_gap_device_name_set("GTI-COMPANION");
 static ble_gatt_chr_def chars[5]{};chars[0].uuid=&cfg.u;chars[0].access_cb=access;chars[0].flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE;
 chars[1].uuid=&sample.u;chars[1].access_cb=access;chars[1].flags=BLE_GATT_CHR_F_NOTIFY;chars[1].val_handle=&sampleHandle;
 chars[2].uuid=&timeChr.u;chars[2].access_cb=accessTime;chars[2].flags=BLE_GATT_CHR_F_WRITE;
 chars[3].uuid=&voiceChr.u;chars[3].access_cb=accessVoice;
 chars[3].flags=BLE_GATT_CHR_F_NOTIFY|BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC;
 chars[3].val_handle=&voiceHandle;
 static ble_gatt_svc_def services[2]{};services[0].type=BLE_GATT_SVC_TYPE_PRIMARY;services[0].uuid=&svc.u;services[0].characteristics=chars;
 return !ble_gatts_count_cfg(services)&&!ble_gatts_add_svcs(services);
}
void advertise(){
 ble_hs_adv_fields f{};f.flags=BLE_HS_ADV_F_DISC_GEN|BLE_HS_ADV_F_BREDR_UNSUP;f.uuids128=const_cast<ble_uuid128_t*>(&svc);f.num_uuids128=1;f.uuids128_is_complete=1;
 ble_gap_adv_set_fields(&f);ble_hs_adv_fields r{};const char* name="GTI-COMPANION";r.name=(uint8_t*)name;r.name_len=strlen(name);r.name_is_complete=1;ble_gap_adv_rsp_set_fields(&r);
 uint8_t type;if(ble_hs_id_infer_auto(0,&type))return;ble_gap_adv_params p{};p.conn_mode=BLE_GAP_CONN_MODE_UND;p.disc_mode=BLE_GAP_DISC_MODE_GEN;
 if(ble_gap_adv_start(type,nullptr,BLE_HS_FOREVER,&p,gap,nullptr))needAdv=true;
}
static void put32(uint8_t* p,uint32_t v){for(int i=0;i<4;i++)p[i]=v>>(8*i);}

// Packet v1 bytes stay IDENTICAL; only slot scheduling moves into gti::schedule.
static void buildMetricPacket(uint8_t* b,const gti::Snapshot& s,uint8_t idx){
 b[0]=1;b[1]=1;b[2]=gti::Engine::pid(gti::MetricId(idx));
 const auto& m=s.metrics[idx];
 b[3]=(m.valid?1:0)|(uint8_t(m.support)<<1);
 put32(b+4,s.epoch);put32(b+8,s.now);
 float v=m.value;memcpy(b+12,&v,4);
 put32(b+16,m.valid?uint32_t(s.now-m.at):UINT32_MAX);
}
static void buildStatusPacket(uint8_t* b,const gti::Snapshot& s){
 b[0]=1;b[1]=2;b[2]=uint8_t(s.state);b[3]=s.linked;
 put32(b+4,s.epoch);put32(b+8,s.now);
 put32(b+12,s.timeouts);put32(b+16,s.recoveries);
}

void tick(gti::Engine& engine,const gti::Snapshot& s){
 static bool loaded=false;if(!loaded){engine.configure(config);loaded=true;}
 if(needAdv.exchange(false)&&conn==BLE_HS_CONN_HANDLE_NONE)advertise();
 const auto voiceState=voice::state();
 if(voiceState==voice::State::Sending || voiceState==voice::State::Thinking || voiceState==voice::State::Speaking)
  voice::tick(uint32_t(s.now),voicePayload(),notifyVoice);
 if(voiceEnabled) assistant_assets::tick(notifyVoice);
 if(capsPending.load() && voicePayload()) {
  const uint8_t caps[] = {15, 3}; // bit 0: stream from a short buffer; bit 1: local face and alert uploads
  if(!notifyVoice(caps,sizeof(caps))) capsPending=false;
 }
 gti::CollectorConfig next;
 if(xQueueReceive(updates,&next,0)==pdTRUE){
  nvs_handle_t h;uint8_t b[8];gti::encodeConfig(next,b);
  if(nvs_open("gti-collector",NVS_READWRITE,&h)==ESP_OK){esp_err_t rc=nvs_set_blob(h,"config",b,8);if(rc==ESP_OK)rc=nvs_commit(h);nvs_close(h);
   if(rc==ESP_OK){portENTER_CRITICAL(&mux);config=next;portEXIT_CRITICAL(&mux);engine.configure(next);}
  }
 }
 static uint64_t last=0;
 if(!subscribed||conn==BLE_HS_CONN_HANDLE_NONE||s.now-last<gti::schedule::SLOT_MS)return;
 last=s.now;
 gti::CollectorConfig cfgCopy;
 portENTER_CRITICAL(&mux);cfgCopy=config;portEXIT_CRITICAL(&mux);
 auto d=sched.next(cfgCopy,s);
 if(d.kind==gti::schedule::Pick::None)return;
 uint8_t b[20]{};
 if(d.kind==gti::schedule::Pick::Status)buildStatusPacket(b,s);
 else buildMetricPacket(b,s,d.id);
 auto* packet=ble_hs_mbuf_from_flat(b,20);
 if(packet && !ble_gatts_notify_custom(conn,sampleHandle,packet))sched.commit(d,s);
}
}
