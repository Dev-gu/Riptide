// Riptide - No Trackers (notracker.cpp): no tracker in any car you get into.
#pragma once

namespace notracker {
void load();   // settings.ini: notracker_*
void save();
int buildMenu();
void tick(double now);  // every frame, UI fiber
}  // namespace notracker
