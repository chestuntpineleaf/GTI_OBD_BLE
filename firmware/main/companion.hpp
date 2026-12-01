#pragma once
#include "engine.hpp"
namespace companion {
bool init();
void advertise();
void tick(gti::Engine&,const gti::Snapshot&);
}
