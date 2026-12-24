// The buttons of Superhuman's flight and fighting (1.21.2): one table, one page (Hotkeys), a key and a controller button for each.
// A button is read from the pad itself (util::padState), so every one of them works: the menu's own pad reading follows only
// the few it moves with.
#include "shkeys.h"

#include "kerosene.h"
#include "keygate.h"
#include "persist.h"
#include "superhuman.h"

#include <algorithm>

namespace shkeys {
namespace {
enum Where { InAir = 1, OnFoot = 2, Anywhere = 3, OnVehicle = 4 };  // where a button counts: two that never meet may share one
struct Row { const char* label; const char* ini; int key, pad; int where; const char* desc; };
const Row kRows[Count] = {
    {"Fly / Land", "fly", VK_CAPITAL, VK_GAMEPAD_DPAD_LEFT, Anywhere, "Take off, or land where you are."},
    {"Speed Up", "speed", 'E', VK_GAMEPAD_A, InAir, "Boost, and again for the next of seven speeds. On A you press it twice, on any other button once."},
    {"Hold to Boost", "boost", VK_SHIFT, VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON, InAir, "Boosts for as long as you hold it."},
    {"Up", "up", VK_SPACE, VK_GAMEPAD_RIGHT_TRIGGER, InAir, "Climb."},
    {"Down", "down", VK_CONTROL, VK_GAMEPAD_LEFT_TRIGGER, InAir, "Sink."},
    {"Grab / Hit", "grab", 'X', VK_GAMEPAD_X, InAir, "In flight: grab the vehicle you look at, or somebody by the shoulder. On a vehicle: a blow, or hold it for the laser eyes. With something in your hands: throw it."},
    {"Swing", "swing", 'Z', VK_GAMEPAD_Y, InAir, "In flight: grab the vehicle or person you look at by the end or the feet. Again: swing it round. Again: throw it at what the lock is on, or where you look. Held down at a vehicle: lift it over your head."},
    {"Burst Through", "through", 'V', VK_GAMEPAD_A, InAir, "In flight: straight through the vehicle you look at. On A one press is this and two are Speed Up; while you boost, A is only Speed Up."},
    {"Hammer", "hammer", 'G', VK_GAMEPAD_B, InAir, "In flight: down on the vehicle you look at with both fists."},
    {"Let Go", "letgo", VK_SPACE, VK_GAMEPAD_A, OnVehicle, "Jump off the vehicle you hold on to."},
    {"Laser Eyes", "heat", 'B', VK_GAMEPAD_DPAD_UP, Anywhere, "Hold to fire your laser eyes at what the camera looks at."},
    {"Attack", "attack", 'X', VK_GAMEPAD_X, OnFoot, "Tap for one move after another, or hold it. X is the game's own button for it: it punches with someone to hit, and jumps "
                                                    "otherwise. Left Click and RT always attack too."},
    {"Ground Smash", "smash", 0, 0, OnFoot, "Plays this one right away. Without a button it is still mixed in by itself."},
    {"Thunderclap", "clap", 0, 0, OnFoot, "Plays this one right away. Without a button it is still mixed in by itself."},
    {"Dash Punch", "dash", 0, 0, OnFoot, "Plays this one right away. Without a button it is still mixed in by itself."},
    {"Super Strength", "strength_toggle", 0, 0, Anywhere, "Switches Super Strength on or off."},
    {"Flight", "flight_toggle", 0, 0, Anywhere, "Switches Flight on or off, so that the Fly button does nothing."},
    {"Laser Auto Lock", "lock_toggle", 0, 0, Anywhere, "Switches the laser eyes' Auto Lock on or off."},
};
int g_key[Count], g_pad[Count];
bool g_was[Count];
const bool g_defaultsSet = [] {
    for (int a = 0; a < Count; ++a) g_key[a] = kRows[a].key, g_pad[a] = kRows[a].pad;
    return true;
}();

struct PadKey { int vk; uint32_t bit; };
const PadKey kPad[] = {{VK_GAMEPAD_A, 0x1000}, {VK_GAMEPAD_B, 0x2000}, {VK_GAMEPAD_X, 0x4000}, {VK_GAMEPAD_Y, 0x8000}, {VK_GAMEPAD_LEFT_SHOULDER, 0x0100},
                       {VK_GAMEPAD_RIGHT_SHOULDER, 0x0200}, {VK_GAMEPAD_DPAD_UP, 0x0001}, {VK_GAMEPAD_DPAD_DOWN, 0x0002}, {VK_GAMEPAD_DPAD_LEFT, 0x0004},
                       {VK_GAMEPAD_DPAD_RIGHT, 0x0008}, {VK_GAMEPAD_MENU, 0x0010}, {VK_GAMEPAD_VIEW, 0x0020}, {VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON, 0x0040},
                       {VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON, 0x0080}};
uint32_t bitOf(int vk) {
    for (const PadKey& p : kPad) if (p.vk == vk) return p.bit;
    return 0;
}
bool isPad(int vk) { return vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT; }
float padRaw(int vk) {
    if (!vk) return 0;
    util::Pad p{};
    if (!util::padState(&p)) return builder::keyHeld(vk) ? 1.f : 0.f;  // no pad Riptide reads: what ViceHook passes on
    if (vk == VK_GAMEPAD_LEFT_TRIGGER) return p.leftTrigger / 255.f;
    if (vk == VK_GAMEPAD_RIGHT_TRIGGER) return p.rightTrigger / 255.f;
    const uint32_t bit = bitOf(vk);
    // Hulk Mode keeps d-pad right and down (grab, stomp) while it's on.
    if ((bit & 0xA) && hulk::active()) return 0;
    return p.buttons & bit ? 1.f : 0.f;
}
// The buttons as the actions see them: read once a frame (poll()), without what belongs to a shortcut or to the menu.
keygate::Gate g_keyGate[Count], g_padGate[Count];
bool g_keyOn[Count], g_padOn[Count];
double g_bitAt[16];  // when each controller button was last down
bool g_bitsSet = false;
int bitWithTriggers(int vk) { return vk == VK_GAMEPAD_LEFT_TRIGGER ? ui::kPadLT : vk == VK_GAMEPAD_RIGHT_TRIGGER ? ui::kPadRT : int(bitOf(vk)); }
std::string padText(int a) {
    if (!g_pad[a]) return "";
    return builder::keyText(g_pad[a]) + (a == Speed && g_pad[a] == VK_GAMEPAD_A ? " twice" : "");
}
bool share(int a, int b) {  // they never count at the same time
    if ((a == Speed && b == Through) || (a == Through && b == Speed)) return true;  // once, and twice
    const int x = kRows[a].where, y = kRows[b].where;
    if ((x & y) || x == Anywhere || y == Anywhere) return false;
    if (x != OnVehicle && y != OnVehicle) return true;           // in the air, and on foot
    return a != Grab && b != Grab;                                // on a vehicle only Grab / Hit and Let Go count
}
// What the game itself does with a button on foot, for the notice when you pick it.
const char* gameUse(int vk) {
    switch (vk) {
    case VK_GAMEPAD_B: return "crouch";
    case VK_GAMEPAD_X: return "jump, and attack up close";
    case VK_GAMEPAD_RIGHT_SHOULDER: return "take cover";
    case VK_GAMEPAD_LEFT_TRIGGER: return "aim";
    case VK_GAMEPAD_RIGHT_TRIGGER: return "attack";
    case VK_GAMEPAD_MENU: return "pause menu";
    }
    return isPad(vk) ? "" : nullptr;
}

int g_waiting = -1;
void take(int a, int vk) {
    const bool pad = isPad(vk);
    int* slots = pad ? g_pad : g_key;
    const std::string name = builder::keyText(vk);
    std::string more, who;
    for (int b = 0; b < Count; ++b)
        if (b != a && slots[b] == vk && !share(a, b)) slots[b] = 0, more = util::fmt(". %s has no %s now", kRows[b].label, pad ? "button" : "key");
    slots[a] = vk;
    (pad ? g_padGate : g_keyGate)[a].state = keygate::Gate::Spent, g_was[a] = true;  // the press that set it does nothing yet
    if (!pad && settingsm::hotkeyUses(vk, &who)) more += ". Careful: " + who + " too";
    else if (const char* use = gameUse(vk); use && kRows[a].where != InAir && kRows[a].where != OnVehicle && vk != kRows[a].pad)
        more += *use ? util::fmt(". On foot the game uses it too (%s)", use) : std::string(". On foot the game uses it too");
    util::notify("%s: %s%s", kRows[a].label, name.c_str(), more.c_str());
    util::log("hotkeys: %s on %s", kRows[a].label, name.c_str());
}
void bindRow(ui::Menu& m, int a) {
    m.action(kRows[a].label, std::string(kRows[a].desc) + " Press this, then the key, mouse button or controller button you want. Esc: leave it. Backspace: no button.",
             [a] {
                 g_waiting = a;
                 ui::refresh();
                 ui::captureRawKey([a](int vk) {
                     g_waiting = -1;
                     if (vk == VK_BACK) g_key[a] = g_pad[a] = 0, util::notify("%s: no button", kRows[a].label);
                     else if (vk) take(a, vk);
                     ui::refresh();
                 });
             })
        .val([a] { return g_waiting == a && ui::capturingKey() ? std::string("Press a key or button...") : text(a); });
}
const persist::Reg kPrefs([] {
    static std::string names[Count * 2];  // (fly and heat are the names 1.19 to 1.21.1 saved them under)
    for (int a = 0; a < Count; ++a) {
        names[a * 2] = std::string("hero_key_") + kRows[a].ini, names[a * 2 + 1] = std::string("hero_pad_") + kRows[a].ini;
        persist::addInt(names[a * 2].c_str(), &g_key[a], 0, 255), persist::addInt(names[a * 2 + 1].c_str(), &g_pad[a], 0, 255);
    }
});
}  // namespace

void poll(double now) {
    if (!g_bitsSet) for (double& t : g_bitAt) t = -9, g_bitsSet = true;
    util::Pad p{};
    if (util::padState(&p)) {
        const int bits = int(p.buttons) | (p.leftTrigger > 80 ? ui::kPadLT : 0) | (p.rightTrigger > 80 ? ui::kPadRT : 0);
        for (int i = 0; i < 16; ++i) if (bits & (1 << i)) g_bitAt[i] = now;
    }
    int combos[160];
    const int n = ui::padCombosInUse(combos, 159);
    combos[n] = 0;
    const bool locked = ui::isOpen() || ui::capturingKey();
    const int menuKey = ui::hotkey(ui::Hotkey::Menu);
    for (int a = 0; a < Count; ++a) {
        const int bit = bitWithTriggers(g_pad[a]);
        int others = bit & 0xF ? 0x0200 : 0;  // RB + d-pad is the menu's and the guards' shortcut, whatever else you picked
        for (int i = 0; i < n; ++i) if (bit && (combos[i] & bit)) others |= combos[i] & ~bit;
        double at = -9;
        for (int i = 0; i < 16; ++i) if (others & (1 << i)) at = std::max(at, g_bitAt[i]);
        g_padOn[a] = g_padGate[a].step(padRaw(g_pad[a]) > .3f, others != 0, at, locked, now);
        g_keyOn[a] = g_keyGate[a].step(g_key[a] && builder::keyHeld(g_key[a]), false, -9, locked || (g_key[a] && g_key[a] == menuKey), now);
    }
}
float keyDown(int a) { return g_keyOn[a] ? 1.f : 0.f; }
float padDown(int a) { return g_padOn[a] ? std::max(padRaw(g_pad[a]), .31f) : 0.f; }
bool down(int a) { return keyDown(a) > 0 || padDown(a) > .3f; }
bool pressed(int a) {
    const bool d = down(a), edge = d && !g_was[a];
    g_was[a] = d;
    return edge;
}
int key(int a) { return g_key[a]; }
int pad(int a) { return g_pad[a]; }
bool own(int a) { return g_pad[a] != kRows[a].pad; }
bool ownKey(int a) { return g_key[a] != kRows[a].key; }
uint32_t padBit(int a) { return bitOf(g_pad[a]); }
std::string text(int a) {
    const std::string p = padText(a);
    if (!g_key[a]) return p.empty() ? std::string("none") : p;
    return p.empty() ? builder::keyText(g_key[a]) : builder::keyText(g_key[a]) + " / " + p;
}
void defaults() {
    for (int a = 0; a < Count; ++a) g_key[a] = kRows[a].key, g_pad[a] = kRows[a].pad;
}

void tick(bool blocked) {  // the switches
    const bool s = pressed(StrengthSwitch), f = pressed(FlightSwitch), l = pressed(LockSwitch);
    if (blocked) return;
    const auto say = [](const char* what, bool on) { util::notify("%s %s", what, on ? "on" : "off"), ui::refresh(); };
    if (s) superhuman::setStrength(!superhuman::strengthOn()), say("Super Strength", superhuman::strengthOn());
    if (f) *hero::flightOn() = !*hero::flightOn(), say("Flight", *hero::flightOn());
    if (l) *hero::autoLockOn() = !*hero::autoLockOn(), say("Laser Auto Lock", *hero::autoLockOn());
}

int menu() {
    static int id = -1;
    if (id >= 0) return id;
    id = ui::create("Hotkeys", "motion_hotkeys");
    const int fly = ui::create("Flying Hotkeys", "motion_hotkeys"), fight = ui::create("Fighting Hotkeys", "motion_hotkeys"),
              flip = ui::create("On / Off Hotkeys", "motion_hotkeys");
    for (int a = Fly; a <= Laser; ++a) bindRow(ui::get(fly), a);
    for (int a = Attack; a <= Dash; ++a) bindRow(ui::get(fight), a);
    for (int a = StrengthSwitch; a < Count; ++a) bindRow(ui::get(flip), a);
    ui::get(id)
        .link("Flying", fly, "Take off, speed, up and down, grabbing vehicles, and the laser eyes.")
        .link("Fighting", fight, "Attack, and a button of their own for Ground Smash, Thunderclap and Dash Punch if you want one.")
        .link("On / Off", flip, "Switch Super Strength, Flight or Auto Lock without opening the menu.")
        .action("Restore Defaults", "Every button on these pages back to its default.", [] {
            defaults();
            ui::refresh();
            util::notify("Superhuman hotkeys restored");
        });
    return id;
}
}  // namespace shkeys
