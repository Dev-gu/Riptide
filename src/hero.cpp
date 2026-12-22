// Riptide - Superhero: the laser eyes, the Fly key, and what flying into things does to them.
// The flying itself is Riptide Flight (rfly.cpp), Riptide's only flight since 1.20.4.
//
// Running into people and cars at speed throws them, harder the faster you go (Hulk Mode's throw).
//
// Laser eyes (1.20.5): ForestHue's Superpowers mod's own (Superhero.asi, not part of Riptide), fired through the command
// file it reads for other mods, at what the camera looks at. Riptide's drawn beams are gone (the owner, 2026-12-22:
// "use the laser eyes from the mod that has good laser eyes and don't use on-screen elements from now on ever").
#include "kerosene.h"
#include "persist.h"
#include "superhuman.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace hero {
namespace {
constexpr uint64_t kTaskKnockedOut = 0xF5B6A5D706FBD80Full;   // (ped, float, BOOL permanently), as in hulk.cpp
constexpr uint64_t kActivatePhysics = 0x0F1DF8CF8EFCEE52ull;  // (entity)
constexpr uint64_t kSetEntityDynamic = 0x09931CBB0403BB8Cull; // (entity, BOOL)

// ---- settings -------------------------------------------------------------------------------------------------
struct Opts {
    bool flight = true;        // the Fly key takes off
    bool heat = true;          // the laser eyes key
    int landForce = 100;       // % the ground slam's shockwave
};
Opts g_o;
const Opts kDefaults{};

enum Act { aFly, aHeat, aCount };
struct Bind { const char* label; const char* ini; int defKey, defPad; const char* desc; };
const Bind kBinds[aCount] = {
    {"Fly / Land", "fly", VK_CAPITAL, VK_GAMEPAD_DPAD_LEFT,
     "Take off, or land where you are."},
    {"Laser Eyes", "heat", 'B', VK_GAMEPAD_DPAD_UP, "Hold for the Superpowers mod's laser eyes: they hit what the camera looks at."},
};
int g_key[aCount], g_pad[aCount];
bool g_was[aCount];
const bool g_defaultsSet = [] {
    for (int a = 0; a < aCount; ++a) g_key[a] = kBinds[a].defKey, g_pad[a] = kBinds[a].defPad;
    return true;
}();
int g_labPress = -1;
bool g_labHeat = false;

// ---- small vector helpers --------------------------------------------------------------------------------------
Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float len(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
float len2d(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
Vector3 norm(Vector3 a) {
    const float l = len(a);
    return l > 1e-5f ? mul(a, 1.f / l) : v3(0, 0, 0);
}
float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

// GTA VI's bone tags: (ElfHash of the upper-case name % 0xFE8F) + 0x170 (ViceHook's main.h; SKEL_HEAD is 21030,
// the head bone seen in Superhuman's punch logs).
int tagOf(const std::string& name) {
    uint32_t h = 0;
    for (char c : name) {
        h = (h << 4) + uint8_t(std::toupper(uint8_t(c)));
        const uint32_t g = h & 0xF0000000u;
        if (g) h ^= g >> 24;
        h &= ~g;
    }
    return int(h % 0xFE8Fu) + 0x170;
}

// ---- throwing what you fly into (Hulk Mode's way) --------------------------------------------------------------
struct Launch { Entity e; Vector3 v; double until; bool ped; int frames; };
std::vector<Launch> g_launches;
double g_now = 0;

void launch(const Entity& e, Vector3 v) {
    if (!game::exists(e)) return;
    const bool ped = ENTITY::IS_ENTITY_A_PED(e) != FALSE;
    if (ped && PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) return;
    for (Launch& l : g_launches)
        if (l.e == e) return;
    if (g_launches.size() >= 64) return;
    if (ped) {
        PED::SET_PED_CAN_RAGDOLL(e, TRUE);
        if (PED::IS_PED_HUMAN(e) && !ENTITY::IS_ENTITY_DEAD(e)) {
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(e, FALSE, FALSE);
            vh::invoke<void>(kTaskKnockedOut, e, 1.0f, FALSE);
        }
    } else {
        vh::invoke<void>(kSetEntityDynamic, e, TRUE);
        vh::invoke<void>(kActivatePhysics, e);
    }
    g_launches.push_back({e, v, g_now + 0.6, ped, 0});
}
void tickLaunches() {
    for (size_t i = 0; i < g_launches.size();) {
        Launch& l = g_launches[i];
        if (g_now > l.until || l.frames >= 3 || !game::exists(l.e)) {
            g_launches.erase(g_launches.begin() + long(i));
            continue;
        }
        const bool loose = !l.ped || PED::IS_PED_RAGDOLL(l.e) || ENTITY::IS_ENTITY_DEAD(l.e) || !PED::IS_PED_HUMAN(l.e);
        if (loose) {
            if (!l.ped) vh::invoke<void>(kActivatePhysics, l.e);
            ENTITY::SET_ENTITY_VELOCITY(l.e, l.v);
            ++l.frames;
        }
        ++i;
    }
}

Vector3 g_pos{}, g_vel{};       // the body flying into things, and its speed (m/s)
std::string g_last;
float g_standAbove = 1.0f;       // the game's "height above ground" while standing (about 1 m for a person)
}  // namespace

void shockwave(Vector3 ground, float speed) {
    const float k = clampf(speed / 40.f, 0.5f, 2.f) * float(g_o.landForce) / 100.f;
    const float radius = 8.f + 10.f * k, force = 16.f * k;
    int n = 0;
    auto hit = [&](const Entity& e) {
        if (!fun::fairTarget(e)) return;
        const Vector3 d = sub(game::coords(e), ground);
        const float dist = len2d(d);
        if (dist > radius || std::fabs(d.z) > 6.f) return;
        const float f = force * clampf(1.15f - dist / radius, 0.3f, 1.f);
        const Vector3 out = dist > 0.01f ? v3(d.x / dist, d.y / dist, 0.f) : v3(0, 1, 0);
        launch(e, add(mul(out, f), v3(0, 0, f * 0.5f)));
        ++n;
    };
    for (const Ped& p : game::nearbyPeds(radius + 2.f, 40)) hit(p);
    for (const Vehicle& v : game::nearbyVehicles(radius + 4.f, 24)) hit(v);
    // (No powder cloud: it read as snow on the ground, the owner 2026-12-21.) A crack of sound and light instead.
    FIRE::ADD_EXPLOSION(v3(ground.x, ground.y, ground.z - 1.5f), 3, 0.f, TRUE, TRUE, 0.f);
    CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), clampf(0.6f * k, 0.3f, 2.2f));
    g_last = util::fmt("Superhero landing: %d thrown", n);
    util::log("hero: %s (%.0f m/s)", g_last.c_str(), speed);
}
int boneTag(const std::string& name) { return tagOf(name); }
namespace {

void throwWhatWeHit(const Ped& me, float speed) {
    if (speed < 9.f) return;
    const Vector3 dir = norm(g_vel);
    const float reach = 1.6f + speed * 0.03f;
    const float force = clampf(speed * 1.1f, 10.f, 90.f);
    for (const Ped& p : game::nearbyPeds(reach + 2.f, 16)) {
        if (!fun::fairTarget(p)) continue;
        const Vector3 d = sub(game::coords(p), g_pos);
        if (len(d) < reach) launch(p, add(mul(dir, force), v3(0, 0, force * 0.25f)));
    }
    for (const Vehicle& v : game::nearbyVehicles(reach + 5.f, 12)) {
        if (!fun::fairTarget(v)) continue;
        const Vector3 d = sub(game::coords(v), g_pos);
        if (len(d) < reach + 2.2f) {
            bool already = false;
            for (const Launch& l : g_launches) already = already || l.e == v;
            if (already) continue;
            launch(v, add(mul(dir, force * 0.9f), v3(0, 0, force * 0.35f)));
            // The smash itself: glass gone, the panel caved in where you hit, a bang of sparks, the camera jolts. You
            // carry on through (a little slower), as Superman does.
            VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(v, TRUE);
            const Vector3 local = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(v, g_pos);
            if (game::nativeOk(0xA1DD317EA8FD4F29ull))
                vh::invoke<void>(0xA1DD317EA8FD4F29ull, v, clampf(local.x, -1.f, 1.f), clampf(local.y, -2.2f, 2.2f), 0.3f,
                                 clampf(speed * 25.f, 300.f, 2000.f), 1.6f, TRUE);
            for (int w = 0; w < 4; ++w) VEHICLE::REMOVE_VEHICLE_WINDOW(v, w);
            const float body = VEHICLE::GET_VEHICLE_BODY_HEALTH(v);
            if (body > 0.f) VEHICLE::SET_VEHICLE_BODY_HEALTH(v, std::max(60.f, body - speed * 12.f));
            FIRE::ADD_EXPLOSION(add(g_pos, mul(dir, 1.2f)), 3, 0.f, TRUE, TRUE, 0.f);
            CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), clampf(speed / 50.f, 0.4f, 1.4f));
            g_vel = mul(g_vel, 0.82f);
            g_last = "Smashed a car";
        }
    }
    (void)me;
}

// ---- input -----------------------------------------------------------------------------------------------------
bool down(int a) {
    const bool rb = builder::keyHeld(VK_GAMEPAD_RIGHT_SHOULDER);  // RB + d-pad is the menu's and the guards' shortcut
    // Hulk Mode keeps d-pad right and down (grab, stomp) while it's on.
    const bool hulkPad = hulk::active() && (g_pad[a] == VK_GAMEPAD_DPAD_RIGHT || g_pad[a] == VK_GAMEPAD_DPAD_DOWN);
    const bool padOk = g_pad[a] && !hulkPad && !(rb && g_pad[a] >= VK_GAMEPAD_DPAD_UP && g_pad[a] <= VK_GAMEPAD_DPAD_RIGHT);
    return (g_key[a] && builder::keyHeld(g_key[a])) || (padOk && builder::keyHeld(g_pad[a]));
}
bool pressed(int a) {
    if (g_labPress == a) { g_labPress = -1; return true; }
    const bool d = down(a);
    const bool edge = d && !g_was[a];
    g_was[a] = d;
    return edge;
}

// ---- the Superpowers mod ------------------------------------------------------------------------------------------
// ForestHue's GTA VI Superpowers mod (Superhero.asi, loaded by ViceHook beside Riptide) flies on the same double-tapped
// Jump: while Riptide's Flight is on, its powers are kept off and its keys wait.
bool superpowersLoaded(double now) {
    static double next = -1;
    static bool on = false;
    if (now >= next) {
        next = now + 3.0;
        const bool was = on;
        on = GetModuleHandleW(L"Superhero.asi") != nullptr || GetModuleHandleW(L"Superpowers.asi") != nullptr;
        if (on != was) util::log("hero: the Superpowers mod is %s", on ? "loaded: its powers wait while Riptide's Flight is on" : "not loaded");
    }
    return on;
}
bool g_superpowers = false;

// The folder it is in, with its last slash.
std::wstring spFolder() {
    HMODULE m = GetModuleHandleW(L"Superhero.asi");
    if (!m) m = GetModuleHandleW(L"Superpowers.asi");
    if (!m) return L"";
    wchar_t p[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(m, p, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    std::wstring s(p, n);
    return s.substr(0, s.find_last_of(L"\\/") + 1);
}

// Its state, as it writes it for other mods on each change: FOREST_HUE_STATE = "powers=1 flying=0" (0.3).
int g_spPowers = 0, g_spFlying = 0;
void spReadState() {
    char b[64] = {};
    const DWORD n = GetEnvironmentVariableA("FOREST_HUE_STATE", b, sizeof(b));
    g_spPowers = g_spFlying = 0;
    if (!n || n >= sizeof(b)) return;
    if (const char* p = std::strstr(b, "powers=")) g_spPowers = std::atoi(p + 7);
    if (const char* f = std::strstr(b, "flying=")) g_spFlying = std::atoi(f + 7);
}
// Its command file (Superhero.command beside Superhero.asi): it reads it every 0.25 s and acts on a new save.
bool spCommand(const char* text) {
    std::wstring path = spFolder();
    if (path.empty()) return false;
    path += L"Superhero.command";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string line = std::string(text) + "\r\n";
    DWORD wrote = 0;
    const BOOL ok = WriteFile(h, line.data(), DWORD(line.size()), &wrote, nullptr);
    CloseHandle(h);
    return ok && wrote == line.size();
}
// Its calls into ViceHook go through its import table. While Riptide has its powers on for the lasers, its notices
// ("Superhero ON") and the panel of controls it shows for eight seconds after "on" stay off the screen; its beams, small
// pieces and pictures, pass.
using VhNotifyFn = void (*)(const char*);
using VhRectFn = void (*)(float, float, float, float, uint32_t);
using VhTextFn = void (*)(const char*, float, float, float, uint32_t, int);
VhNotifyFn g_vhNotify = nullptr;
VhRectFn g_vhRect = nullptr;
VhTextFn g_vhText = nullptr;
std::atomic<bool> g_spQuiet{false};
void spQuietNotify(const char* t) {
    if (!g_spQuiet.load() && g_vhNotify) g_vhNotify(t);
}
void spQuietRect(float x, float y, float w, float h, uint32_t c) {
    if (g_spQuiet.load() && (w > .06f || h > .06f)) return;
    if (g_vhRect) g_vhRect(x, y, w, h, c);
}
void spQuietText(const char* t, float x, float y, float size, uint32_t c, int align) {
    if (!g_spQuiet.load() && g_vhText) g_vhText(t, x, y, size, c, align);
}
HMODULE g_spPatched = nullptr;
struct SpSlot { void** at; void* was; void* now; };
std::vector<SpSlot> g_spSlots;
HMODULE spModule() {
    const HMODULE m = GetModuleHandleW(L"Superhero.asi");
    return m ? m : GetModuleHandleW(L"Superpowers.asi");
}
void spPatchImports(HMODULE m) {
    const HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    g_spSlots.clear();
    g_spPatched = m;
    if (!m || !vh) return;
    g_vhNotify = reinterpret_cast<VhNotifyFn>(reinterpret_cast<void*>(GetProcAddress(vh, "showNotification")));
    g_vhRect = reinterpret_cast<VhRectFn>(reinterpret_cast<void*>(GetProcAddress(vh, "drawRect")));
    g_vhText = reinterpret_cast<VhTextFn>(reinterpret_cast<void*>(GetProcAddress(vh, "drawText")));
    auto* base = reinterpret_cast<uint8_t*>(m);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "ViceHook.dll") != 0) continue;
        for (auto* t = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk); t->u1.Function; ++t) {
            void* f = reinterpret_cast<void*>(t->u1.Function);
            void* to = !f ? nullptr
                     : f == reinterpret_cast<void*>(g_vhNotify) ? reinterpret_cast<void*>(&spQuietNotify)
                     : f == reinterpret_cast<void*>(g_vhRect)   ? reinterpret_cast<void*>(&spQuietRect)
                     : f == reinterpret_cast<void*>(g_vhText)   ? reinterpret_cast<void*>(&spQuietText) : nullptr;
            DWORD old = 0;
            if (!to || !VirtualProtect(&t->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) continue;
            g_spSlots.push_back({reinterpret_cast<void**>(&t->u1.Function), f, to});
            t->u1.Function = reinterpret_cast<ULONGLONG>(to);
            VirtualProtect(&t->u1.Function, sizeof(void*), old, &old);
        }
    }
    util::log("hero: Superpowers mod: %d of its notice and drawing calls go through Riptide", int(g_spSlots.size()));
}

// The laser eyes. Its command "laser <ms> <x> <y> <z>" fires its beams at a point, with its powers on, and while they
// burn it reads the point again every frame from FOREST_HUE_AIM. It looks at the file every quarter of a second, so its
// powers stay on for a moment after you let go: the next burst starts sooner.
bool g_lasers = false, g_spOurs = false;  // firing now; Riptide turned its powers on
double g_spNextAsk = 0, g_laserSent = 0, g_spOffAt = 0;
Vector3 laserPoint(const Ped& me) {
    const bool own = rfly::active();  // Riptide Flight has a camera of its own: aim with the one on screen
    const Vector3 cam = own ? CAM::GET_FINAL_RENDERED_CAM_COORD() : CAM::GET_GAMEPLAY_CAM_COORD();
    const Vector3 dir = game::rotToDir(own ? CAM::GET_FINAL_RENDERED_CAM_ROT(2) : CAM::GET_GAMEPLAY_CAM_ROT(2));
    Vector3 at{}, n{};
    const Vector3 far_ = add(cam, mul(dir, 300.f));
    return game::rayHit(add(cam, mul(dir, 1.5f)), far_, 1 | 2 | 4 | 8 | 16, me, nullptr, &at, &n) ? at : far_;
}
void tickLasers(const Ped& me, bool held) {
    const bool want = held && g_o.heat && g_superpowers && !ENTITY::IS_ENTITY_DEAD(me);
    if (want) {
        g_spOffAt = g_now + (rfly::active() ? 8.0 : 2.5);
        const Vector3 p = laserPoint(me);
        SetEnvironmentVariableA("FOREST_HUE_AIM", util::fmt("%.3f %.3f %.3f", p.x, p.y, p.z).c_str());
        if (!g_spPowers) {
            if (g_now >= g_spNextAsk) {
                g_spNextAsk = g_now + 1.5, g_spOurs = true, g_laserSent = 0;
                const bool ok = spCommand("on");
                util::log("hero: laser eyes: the Superpowers mod's powers asked on%s", ok ? "" : " (could not write Superhero.command)");
            }
        } else if (!g_lasers || g_now - g_laserSent > 1.8) {
            g_laserSent = g_now;
            spCommand(util::fmt("laser 2600 %.3f %.3f %.3f", p.x, p.y, p.z).c_str());
            if (!g_lasers) g_last = "Laser eyes";
            g_lasers = true;
        }
        return;
    }
    if (g_lasers) g_lasers = false, spCommand("laser 200");  // out
    if (g_spOurs && !g_spPowers && g_now > g_spOffAt) g_spOurs = false, SetEnvironmentVariableA("FOREST_HUE_AIM", nullptr);
}
}  // namespace
void spUnpatch() {
    const HMODULE m = spModule();
    if (m && m == g_spPatched)
        for (const SpSlot& s : g_spSlots) {
            DWORD old = 0;
            if (*s.at != s.now || !VirtualProtect(s.at, sizeof(void*), PAGE_READWRITE, &old)) continue;
            *s.at = s.was;
            VirtualProtect(s.at, sizeof(void*), old, &old);
        }
    g_spSlots.clear();
    g_spPatched = nullptr;
}
namespace {

// ---- Controls pages (Hulk Mode's rows) ---------------------------------------------------------------------------
int g_waiting = -1;
void bindRows(ui::Menu& m, bool pad) {
    for (int a = 0; a < aCount; ++a) {
        const int slot = a + (pad ? 100 : 0);
        m.action(kBinds[a].label, std::string(kBinds[a].desc) + (pad ? " Press this, then the controller button you want (Esc cancels)."
                                                                       : " Press this, then the key or mouse button you want (Esc cancels)."),
                 [a, pad, slot] {
                     g_waiting = slot;
                     ui::refresh();
                     ui::captureAnyKey([a, pad](int vk) {
                         g_waiting = -1;
                         if (!vk) return ui::refresh();
                         const bool isPad = vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT;
                         if (isPad != pad) {
                             util::notify(pad ? "That's a keyboard key: press a controller button" : "That's a controller button: use the Controller page");
                             return ui::refresh();
                         }
                         int* slots = pad ? g_pad : g_key;
                         for (int j = 0; j < aCount; ++j)
                             if (j != a && slots[j] == vk) slots[j] = 0;
                         slots[a] = vk;
                         g_was[a] = true;
                         util::notify("Superhero %s: %s", kBinds[a].label, builder::keyText(vk).c_str());
                         ui::refresh();
                     });
                 })
            .val([a, pad, slot] {
                if (g_waiting == slot && ui::capturingKey()) return std::string(pad ? "Press a button..." : "Press a key...");
                const int k = pad ? g_pad[a] : g_key[a];
                return k ? builder::keyText(k) : std::string("none");
            });
    }
    m.action(pad ? "Reset Controller Buttons" : "Reset Keys", "Every one back to its default.", [pad] {
        for (int a = 0; a < aCount; ++a) (pad ? g_pad : g_key)[a] = pad ? kBinds[a].defPad : kBinds[a].defKey;
        ui::refresh();
    });
}

const persist::Reg kPrefs([] {
    persist::addBool("hero_flight", &g_o.flight);
    persist::addBool("hero_heat", &g_o.heat);
    persist::addInt("hero_land_force", &g_o.landForce, 0, 400);
    static std::string names[aCount * 2];
    for (int a = 0; a < aCount; ++a) {
        names[a * 2] = std::string("hero_key_") + kBinds[a].ini;
        names[a * 2 + 1] = std::string("hero_pad_") + kBinds[a].ini;
        persist::addInt(names[a * 2].c_str(), &g_key[a], 0, 255);
        persist::addInt(names[a * 2 + 1].c_str(), &g_pad[a], 0, 255);
    }
});
}  // namespace

bool flying() { return rfly::active(); }
void flyInto(const Ped& me, Vector3 at, Vector3* vel) {
    g_pos = at, g_vel = *vel;
    throwWhatWeHit(me, len(g_vel));
    *vel = g_vel;
}
bool superpowersJumps() { return g_superpowers && !g_o.flight && !g_spOurs && (g_spFlying || g_spPowers); }

void tick(double now, float dt) {
    g_now = now;
    dt = clampf(dt, 0.f, 0.1f);
    tickLaunches();
    const Ped me = game::me();
    if (!game::exists(me)) return;
    // Typing, the menu, Builder Mode (its own X, N, B, G keys) and a vehicle (N is Drivetrain's neutral) keep the keys.
    const bool typing = ui::textInputActive() || ui::capturingKey() || ui::isOpen() || builder::active() || game::vehicle().valid();
    const bool fly = pressed(aFly) && !typing;
    g_superpowers = superpowersLoaded(now);
    spReadState();
    // The Superpowers mod reads FOREST_HUE_TYPING (any value) as "someone is typing": its keys wait while Riptide's Flight
    // is on, and while Riptide's menu, a text box, a key capture or Builder Mode has the keyboard.
    static bool spTyping = false;
    const bool wantTyping = g_superpowers && (g_o.flight || ui::isOpen() || ui::textInputActive() || ui::capturingKey() || builder::active());
    if (wantTyping != spTyping) {
        spTyping = wantTyping;
        SetEnvironmentVariableW(L"FOREST_HUE_TYPING", wantTyping ? L"1" : nullptr);
    }
    static double spNextOff = 0;
    const bool heatHeld = (down(aHeat) && !typing) || g_labHeat;
    (void)pressed(aHeat);
    if (g_superpowers && spModule() != g_spPatched) spPatchImports(spModule());
    tickLasers(me, heatHeld);
    g_spQuiet = g_spOurs;
    // The game's own d-pad up (a wink) and d-pad left would come along with these keys: it doesn't get them.
    if (!typing) {
        uint32_t mine = 0;
        const bool air = rfly::active(), foot = PED::IS_PED_ON_FOOT(me) != FALSE;
        const auto bit = [](int vk) -> uint32_t {
            return vk == VK_GAMEPAD_DPAD_UP ? 1u : vk == VK_GAMEPAD_DPAD_DOWN ? 2u : vk == VK_GAMEPAD_DPAD_LEFT ? 4u : vk == VK_GAMEPAD_DPAD_RIGHT ? 8u : 0u;
        };
        if (g_superpowers && g_o.heat && (foot || air)) mine |= bit(g_pad[aHeat]);
        if (g_o.flight && air) mine |= bit(g_pad[aFly]);
        if (mine) pads::hideButtons(mine);
    }
    if ((g_o.flight || g_spOurs) && g_superpowers && (g_spPowers || g_spFlying) && now >= spNextOff && now >= g_spOffAt) {
        spNextOff = now + 2.0;
        const char* c = g_spFlying ? "flight-off" : "off";
        const bool ok = spCommand(c);
        util::log("hero: Superpowers mod: \"%s\"%s", c, ok ? "" : " (could not write Superhero.command)");
    }

    // The game's standing height above the ground, learnt while you stand still.
    if (!rfly::active() && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) &&
        !PED::IS_PED_JUMPING(me) && ENTITY::GET_ENTITY_SPEED(me) < 3.f) {
        const float a = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        if (a > 0.5f && a < 3.f) g_standAbove += (a - g_standAbove) * 0.2f;
    }
    if (!g_o.flight && rfly::active()) rfly::reset();  // turned off in the air
    if (g_o.flight) {
        rfly::tick(me, now, dt, fly, g_standAbove, typing);
    }
}

void draw() {
    // No key bar while flying (the owner, 2026-12-21: it should be intuitive); How to Fly in the menu says the controls.
    rfly::afterFrame(g_now);
}

void reset() {
    rfly::reset();
    g_labHeat = false;
    g_launches.clear();
}

void labState() {
    rfly::labState();
    util::log("lab: hero: stand %.2f superpowers %d powers %d flying %d last '%s'", g_standAbove, int(g_superpowers), g_spPowers, g_spFlying, g_last.c_str());
}

// lab: hero [land|heat on|heat off|reload|anim]
void labAct(const std::string& a, const std::string& b, const std::string&, const std::string&, const std::string&) {
    if (a == "land" || a == "fly") g_labPress = aFly;
    else if (a == "heat") g_labHeat = b == "on";
    else if (a == "reload") flightpose::load(true);
    else if (a == "anim") util::log("lab: hero anim: %s", flightpose::state().c_str());
    labState();
}

int g_flightMenuId = -1;  // Riptide Flight's page, the one Superhuman links to
bool* flightOn() { return &g_o.flight; }
int flightMenu() { return g_flightMenuId; }
std::string howToFly() { return rfly::howToFly(); }

int buildMenu() {
    const int id = ui::create("Superhero", "hero");
    const int keysM = ui::create("Superhero Keys", "hero_keys");
    const int padM = ui::create("Superhero Controller", "hero_pad");
    ui::Menu& m = ui::get(id);
    m.toggle("Laser Eyes", &g_o.heat, "Hold the Laser Eyes key to fire the Superpowers mod's laser eyes at what the camera looks at, on foot and in flight. "
             "The game's own d-pad up waits while this is on.")
        .info("Superpowers Mod", "The laser eyes are ForestHue's Superpowers mod's own: put its Superhero.asi in the mods folder beside Riptide.",
              [] { return std::string(g_superpowers ? "loaded" : "not installed"); })
        .info("Laser Eyes Key", "Hold to fire where the camera looks.",
              [] { return builder::keyText(g_key[aHeat]) + " / " + builder::keyText(g_pad[aHeat]); })
        .info("Last", "The last thing that happened.", [] { return g_last.empty() ? std::string("-") : g_last; })
        .link("Keys", keysM, "Change the keyboard keys.")
        .link("Controller", padM, "Change the controller buttons.")
        .action("Restore Defaults", "Every Superhero setting and key back to how it first played.", [] {
            g_o = kDefaults;
            for (int a = 0; a < aCount; ++a) g_key[a] = kBinds[a].defKey, g_pad[a] = kBinds[a].defPad;
            ui::refresh();
            util::notify("Superhero settings restored");
        });
    bindRows(ui::get(keysM), false);
    bindRows(ui::get(padM), true);
    g_flightMenuId = rfly::buildMenu(&g_o.landForce);
    return id;
}
}  // namespace hero
