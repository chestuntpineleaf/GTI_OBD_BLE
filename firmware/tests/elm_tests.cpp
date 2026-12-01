#include "engine.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>
#include <set>
using namespace gti;
struct Port:EnginePort{std::string sent;int reconnects=0;bool send(const uint8_t* p,size_t n,uint8_t,uint8_t)override{sent.assign((const char*)p,n);return true;}void reconnect()override{reconnects++;}void disconnect()override{}void event(const char*,uint32_t,uint32_t)override{}};
void feed(Engine& e,std::string s,uint64_t t){for(char c:s)e.feed((const uint8_t*)&c,1,t);}
int main(){
 double v=0;uint32_t bits=0;
 assert(elmValue("010C\rSEARCHING...\r7E8 04 41 0C 1A F8\r",12,v,bits)&&v==1726);
 assert(!elmValue("7E9 04 41 0C 1A F8",12,v,bits));
 assert(!elmValue("7E8 03 41 0C 1A F8",12,v,bits));
 assert(!elmValue("7E8 04 41 0D 1A F8",12,v,bits));
 assert(!elmValue("7E8 04 41 0C 1A F8\r7E8 04 41 0C 1A F8",12,v,bits));
 assert(!elmValue("7E8 04 41 0C XX 00",12,v,bits));
 assert(elmValue("7E8 03 41 5C 8B",0x5c,v,bits)&&v==99);
 assert(elmValue("7E8 03 41 0B 1F",0x0b,v,bits)&&v==31);
 assert(elmValue("7E8 04 41 10 04 D2",0x10,v,bits)&&std::abs(v-12.34)<1e-8);
 assert(elmValue("7E8 03 41 06 40",6,v,bits)&&v==-50);
 assert(elmValue("7E8 04 41 5E 00 14",0x5e,v,bits)&&v==1);
 assert(elmValue("7E8 06 41 00 BE 1F A8 13",0,v,bits)&&bits==0xbe1fa813);
 assert(!elmInitOK("?",1));assert(elmInitOK("ELM327 v2.3",0));
 ElmBuffer b;for(int i=0;i<3000;i++)b.push('A');assert(b.overflow()&&b.text().size()==2048);assert(b.push('>'));b.reset();assert(!b.overflow());
 uint8_t config[8];CollectorConfig c;encodeConfig(c,config);CollectorConfig out;assert(decodeConfig(config,8,out)&&out.mask==ALL_METRICS);config[1]=0;config[2]=0;assert(!decodeConfig(config,8,out));encodeConfig(c,config);config[3]=0;assert(!decodeConfig(config,8,out));assert(!decodeConfig(config,7,out));
 Port port;Engine e(port,true);e.start(1000);e.linkUp(1000);uint64_t now=1000;
 for(int i=0;i<9;i++){e.tick(now);assert(port.sent.rfind("AT",0)==0);feed(e,i==0?"ELM327 v2.3\r>":"OK\r>",now+1);now+=1000;}
 e.tick(now);assert(port.sent=="010C\r");feed(e,"7E8 04 41 0C 1A F8\r",now+1);assert(!e.snapshot(now+1).metrics[RPM].valid);feed(e,">",now+2);assert(e.snapshot(now+2).metrics[RPM].value==1726);
 now+=1000;e.tick(now);assert(port.sent=="010D\r");feed(e,"NO DATA\r>",now+1);assert(!e.snapshot(now+1).metrics[Speed].valid);
 now+=1000;e.tick(now);const int before=port.reconnects;e.tick(now+10001);assert(port.reconnects>before);feed(e,"7E8 03 41 05 64\r>",now+10002);assert(!e.snapshot(now+10002).metrics[Coolant].valid);
 // Reconnect always starts AT init, rather than accepting an old reply as a new PID.
 e.linkDown(now+11000,0);e.linkUp(now+12000);e.tick(now+12000);assert(port.sent=="ATZ\r");
 assert(!e.snapshot(now+12000).metrics[RPM].valid);
 // Full synthetic supported ECU: all 24 configured metrics are reachable.
 Port p2;Engine e2(p2,true);CollectorConfig fast;fast.interval=250;e2.configure(fast);e2.start(1000);e2.linkUp(1000);
 std::set<unsigned> polled;std::string lastCommand;uint64_t lastTx=0;
 for(uint64_t t=1000;t<300000;t+=20){
  p2.sent.clear();e2.tick(t);if(p2.sent.empty())continue;
  assert(!lastTx||t-lastTx>=250);lastTx=t;
  if(p2.sent.rfind("AT",0)==0){feed(e2,p2.sent=="ATZ\r"?"ELM327 v2.3\r>":"OK\r>",t+1);continue;}
  assert(p2.sent.size()==5&&p2.sent.substr(0,2)=="01");unsigned pid=std::stoul(p2.sent.substr(2,2),nullptr,16);polled.insert(pid);
  char reply[80];if(pid==0||pid==32||pid==64)snprintf(reply,sizeof(reply),"7E8 06 41 %02X FF FF FF FF\r>",pid);
  else {bool two=pid==12||pid==16||pid==35||pid==60||pid==66||pid==67||pid==68||pid==94;unsigned a=pid==11?31:pid==51?101:100;snprintf(reply,sizeof(reply),two?"7E8 04 41 %02X %02X 00\r>":"7E8 03 41 %02X %02X\r>",pid,a);}
  feed(e2,reply,t+1);
 }
 for(int i=0;i<MetricCount;i++)assert(polled.count(Engine::pid(MetricId(i))));
 auto snap=e2.snapshot(299981);assert(snap.boost.valid&&std::abs(snap.boost.value+0.70)<1e-6);
 fast.mask=1023;e2.configure(fast);for(uint64_t t=300000;t<330000;t+=1000){p2.sent.clear();e2.tick(t);if(p2.sent.rfind("01",0)==0){unsigned pid=std::stoul(p2.sent.substr(2,2),nullptr,16);for(int i=10;i<MetricCount;i++)assert(pid!=Engine::pid(MetricId(i)));feed(e2,"NO DATA\r>",t+1);}else if(!p2.sent.empty())feed(e2,p2.sent=="ATZ\r"?"ELM327\r>":"OK\r>",t+1);}
 std::cout<<"PASS: ELM framing/source/PID/length/formulas/init/timeout resync/config bounds (synthetic, not vehicle evidence)\n";
}
