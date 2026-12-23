// Riptide - Superhuman (superhuman.cpp): the owner's four powers and their finer settings.
#pragma once

namespace superhuman {
void load();          // Riptide\superhuman.ini (also sets Player > God Mode, which is Invincibility)
void save();
int buildMenu();
void tick(double now);  // every frame, UI fiber
void reset(bool persist);  // all four powers off (saved when persist)
void guardFor(double secs);  // you can't be hurt or knocked down for that long (Fun's Keep Me Safe)
void setStrength(bool on);
bool strengthOn();    // Super Strength is on
bool jumpOn();
bool fastRunOn();     // Player > Run Speed waits while Fast Running is on
}  // namespace superhuman
