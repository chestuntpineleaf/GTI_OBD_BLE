#pragma once
#include <cstdint>
#include <cstddef>
namespace gti {
// Config v1: version, interval LE16, enabled metric mask LE32, reserved zero.
constexpr uint32_t ALL_METRICS=(1u<<24)-1;
// interval = minimum spacing between OBD requests: 100 ms (10/s, experimental) .. 1000 ms (1/s). Default 4/s.
constexpr unsigned MIN_INTERVAL=100,MAX_INTERVAL=1000;
struct CollectorConfig{uint16_t interval=250;uint32_t mask=ALL_METRICS;};
inline bool decodeConfig(const uint8_t* b,size_t n,CollectorConfig& c){
 if(n!=8||b[0]!=1||b[7])return false;
 unsigned interval=b[1]|(unsigned(b[2])<<8);uint32_t mask=b[3]|(uint32_t(b[4])<<8)|(uint32_t(b[5])<<16)|(uint32_t(b[6])<<24);
 if(interval<MIN_INTERVAL||interval>MAX_INTERVAL||(mask&7)!=7||(mask&~ALL_METRICS))return false;
 // Existing visible slots stay enabled. Optional additions are independently configurable.
 if((mask&0x3ff)!=0x3ff)return false;
 c={uint16_t(interval),mask};return true;
}
// Time v1 (phone -> board, characteristic 0004): version 1, unix ms LE64, local offset from
// UTC in minutes LE16. The board has no battery clock; this only names the day of trip files.
struct WallTime{int64_t unixMs=0;int16_t tzMinutes=0;};
inline bool decodeTime(const uint8_t* b,size_t n,WallTime& t){
 if(n!=11||b[0]!=1)return false;
 int64_t ms=0;for(int i=0;i<8;i++)ms|=int64_t(b[1+i])<<(8*i);
 int16_t tz=int16_t(b[9]|(b[10]<<8));
 // 2020-01-01 .. 2100-01-01, and real-world offsets only.
 if(ms<1577836800000LL||ms>4102444800000LL||tz<-840||tz>840)return false;
 t={ms,tz};return true;
}
inline void encodeConfig(const CollectorConfig& c,uint8_t* b){b[0]=1;b[1]=c.interval;b[2]=c.interval>>8;for(int i=0;i<4;i++)b[3+i]=c.mask>>(8*i);b[7]=0;}
}
