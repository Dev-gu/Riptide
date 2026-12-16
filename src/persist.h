// Riptide - menu options that save and load by themselves (Riptide\options.ini), like ViceX's settings.
//
// A module lists its options once, in a persist::Reg at file scope:
//     const persist::Reg kPrefs([] { persist::addBool("weapons_infinite_ammo", &g_infAmmo); });
// persist::load() (start of the menu) runs every list and reads options.ini into the values; persist::tick()
// writes the file within half a second of any listed value changing. Effects that only last a moment
// (freezing, riots, slow motion, the clock, free cam) are not listed, so a new game starts without them.
#pragma once
#include <functional>
#include <string>

namespace persist {
void addBool(const char* key, bool* v);
void addInt(const char* key, int* v, int mn, int mx);
void addFloat(const char* key, float* v, float mn, float mx);
struct Reg {
    explicit Reg(std::function<void()> f);
};
void load();             // once, before the first tick
void tick(double now);   // UI fiber, every frame
void forget();  // every option here out of options.ini (Settings > Forget Remembered Options)
void hold();             // stop writing (Unload Riptide turns things off; the saved options stay as they were)
int count();             // how many options are saved
}  // namespace persist
