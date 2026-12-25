// The parts of Riptide that Superhuman's source asks about but this mod doesn't have: no bodyguards, no spawner, no addons,
// no Favorites, no Workshop. Each answers "none", so the shared source needs no switches.
#include "kerosene.h"
#include "workshop.h"

// ---- answers that matter to the powers ------------------------------------------------------------------------------
namespace fun {
bool fairTarget(const Entity& e) { return game::exists(e) && !(e == game::me()) && !(e == game::vehicle()); }
}  // namespace fun
namespace player {  // Invincibility lives in God Mode's switch; sh_powers.cpp applies it
namespace { State g_state; }
State& state() { return g_state; }
void applyOffs(const State& before) {
    const Ped p = game::me();
    if (!before.god || g_state.god || !p.valid()) return;
    ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
    ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE);
}
}  // namespace player
namespace remember { bool& enabled() { static bool on = true; return on; } void changed() {} void pageBuilt(int) {} }
namespace world { float speed() { return 1.f; } void holdSpeed(float) {} }
namespace restricted { void ownInputs(bool, bool) {} }  // only No Restricted Areas gives the game its buttons back

// ---- modes that are never on ----------------------------------------------------------------------------------------
namespace hulk { bool active() { return false; } unsigned int hiddenButtons() { return 0; } }
namespace builder { bool active() { return false; } }
namespace freecam { bool active() { return false; } bool ghostOn() { return false; } }
namespace animals { bool controlling() { return false; } }
namespace bodyguards { bool isBodyguard(const engine::Handle&) { return false; } }
bool riptideIsBodyguard(uint64_t, uint64_t) { return false; }  // sh_powers.cpp asks through this one
namespace peds { bool isPreview(const Entity&) { return false; } }
namespace vehicles { bool isPreview(const Entity&) { return false; } }

// ---- pages that aren't here -----------------------------------------------------------------------------------------
namespace favorites {
bool marked(int, const ui::Item&) { return false; }
bool pageIsFavorite() { return false; }
void toggleCurrentPage() {}
void toggleSelected() {}
}  // namespace favorites
namespace search { void open(bool) {} }
namespace updates { bool& enabled() { static bool on = false; return on; } }
namespace keybinds {
bool keyUsed(int, int, std::string*) { return false; }
bool padUsed(int, std::string*) { return false; }
int padCombos(int*, int) { return 0; }
}  // namespace keybinds
namespace input {
bool keyUsed(int, int, std::string*) { return false; }
bool padUsed(int, std::string*) { return false; }
int padCombos(int*, int) { return 0; }
void readSettings(const util::Ini&) {}
void writeSettings(util::Ini&) {}
}  // namespace input
namespace hud { void readSettings(const util::Ini&) {} void writeSettings(util::Ini&) {} }
namespace workshop {
void readSettings(const util::Ini&) {}
void writeSettings(util::Ini&) {}
std::vector<ThemeDir> themeDirs() { return {}; }
std::wstring themeDirFor(const std::string&) { return L""; }
}  // namespace workshop
namespace addons {
void scanBegin() {}
void found(HMODULE, const std::wstring&) {}
void scanEnd() {}
void reap(const std::vector<uint64_t>&) {}
void entitySpawned(int, uint64_t, const Entity&) {}
void playerModelChanged(uint64_t, uint64_t) {}
std::vector<std::string> dataLines(int) { return {}; }
std::vector<std::pair<std::string, std::string>> themeSources() { return {}; }
void readSettings(const util::Ini&) {}
void writeSettings(util::Ini&) {}
}  // namespace addons

// ---- changing who you are (game.cpp has it, nothing here calls it) ----------------------------------------------------
namespace failsafe { void beforeChange(const char*) {} }
namespace asplayer {
Snapshot capture(const Ped&) { return {}; }
void apply(const Ped&, const Snapshot&, bool, bool) {}
void keepOwn(const Ped&) {}
void release(const Ped&) {}
}  // namespace asplayer
namespace weapons {
uint32_t armPed(const Ped&, int, std::string*, bool) { return 0; }
std::vector<uint32_t> carriedList(const Ped&) { return {}; }
bool clearGuns(const Ped&) { return false; }
bool equip(const Ped&, uint32_t) { return false; }
bool giveTo(const Ped&, uint32_t) { return false; }
bool longGun(uint32_t) { return false; }
}  // namespace weapons
