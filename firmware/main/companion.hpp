#pragma once
#include "engine.hpp"
namespace companion {
bool init();
void advertise();
void tick(gti::Engine&,const gti::Snapshot&);
// True while the phone app is connected and subscribed to samples (it is saving the data).
bool phoneConnected();
bool voiceReady();
// Wall clock from the last phone time sync, if any this boot.
bool wallClock(uint64_t nowMs,int64_t& unixMs,int& tzMinutes);
}
