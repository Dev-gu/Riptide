#pragma once
// Unbreakable Grab: whoever you grab can't push you off, and the choke and the slam are there at once.
namespace grab {
void tick(double now);
#ifdef KEROSENE_LAB
void labWatch(bool on);
void labMove(unsigned mine, unsigned theirs);
void labTick();
#endif
}
