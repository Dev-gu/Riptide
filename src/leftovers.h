// What a fight with the powers leaves behind (leftovers.cpp).
#pragma once
#include "natives.h"

namespace leftovers {
void note(const Entity& e);  // the powers wrecked, tore or threw this: it and its place are tidied up once you are away
void tick(double now);       // every frame, from hero::tick
}  // namespace leftovers
