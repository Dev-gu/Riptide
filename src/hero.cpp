// Riptide - Superhero: Heat Vision (laser eyes), the Fly and Heat Vision keys, and what flying into things does to them.
// The flying itself is Riptide Flight (rfly.cpp), Riptide's only flight since 1.20.4.
//
// Running into people and cars at speed throws them, harder the faster you go (Hulk Mode's throw).
//
// Heat Vision. Hold its key: two red beams from your eyes to what the camera looks at, burning people, setting fires
// and blowing up cars that are held in the beam. Works on foot and in flight.
#include "kerosene.h"
#include "persist.h"
#include "superhuman.h"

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
    bool flight = true;        // the Fly key and double jump take off
    bool doubleJump = true;    // jump, then Jump again in the air, takes off
    bool heat = true;          // Heat Vision
    bool heatFire = true;      // the beams set fires
    bool heatExplode = true;   // a car held in the beam blows up
    int landForce = 100;       // % the ground slam's shockwave
    int heatRange = 300;       // m
    int beamWidth = 100;       // %
};
Opts g_o;
const Opts kDefaults{};

enum Act { aFly, aHeat, aCount };
struct Bind { const char* label; const char* ini; int defKey, defPad; const char* desc; };
const Bind kBinds[aCount] = {
    {"Fly / Land", "fly", VK_CAPITAL, VK_GAMEPAD_DPAD_LEFT,
     "Take off, or land where you are. Double-tapping Jump (Space / A) also takes off."},
    {"Heat Vision", "heat", 'B', VK_GAMEPAD_DPAD_UP, "Hold for the laser eyes: they hit what the camera looks at."},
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
double g_lastJumpTap = 0;
bool g_jumpWas = false;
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

// ---- Heat Vision -------------------------------------------------------------------------------------------------
struct Beam { bool on = false; Vector3 eyeL{}, eyeR{}, hit{}; bool hitSomething = false; };
Beam g_beam;
double g_nextBurn = 0;
Entity g_heated;
double g_heatedSince = 0;

void tickHeat(const Ped& me, bool held) {
    g_beam.on = false;
    if (!held || !g_o.heat || !game::exists(me) || ENTITY::IS_ENTITY_DEAD(me)) {
        g_heated = Entity{};
        return;
    }
    // Riptide Flight has a camera of its own: aim with the one on screen.
    const bool own = rfly::active();
    const Vector3 camPos = own ? CAM::GET_FINAL_RENDERED_CAM_COORD() : CAM::GET_GAMEPLAY_CAM_COORD();
    const Vector3 dir = game::rotToDir(own ? CAM::GET_FINAL_RENDERED_CAM_ROT(2) : CAM::GET_GAMEPLAY_CAM_ROT(2));
    const Vector3 right = norm(v3(dir.y, -dir.x, 0.f));
    // The eyes: a little in front of and above the head bone, either side of the middle.
    const Vector3 head = PED::GET_PED_BONE_COORDS(me, 21030, v3(0, 0, 0));
    const Vector3 face = add(add(head, mul(dir, 0.11f)), v3(0, 0, 0.045f));
    g_beam.eyeL = sub(face, mul(right, 0.032f));
    g_beam.eyeR = add(face, mul(right, 0.032f));
    // What the camera looks at (from the camera, so the beams meet where the crosshair is).
    const float range = float(g_o.heatRange);
    Vector3 hitAt{}, n{};
    Entity hitEnt;
    g_beam.hitSomething = game::rayHit(add(camPos, mul(dir, 1.5f)), add(camPos, mul(dir, range)), 1 | 2 | 4 | 8 | 16, me, &hitEnt, &hitAt, &n);
    g_beam.hit = g_beam.hitSomething ? hitAt : add(camPos, mul(dir, range));
    g_beam.on = true;
    // Light at the eyes and where it hits.
    GRAPHICS::DRAW_LIGHT_WITH_RANGE(face, 255, 30, 20, 3.f, 6.f);
    if (g_beam.hitSomething) GRAPHICS::DRAW_LIGHT_WITH_RANGE(add(g_beam.hit, mul(n, 0.4f)), 255, 60, 20, 6.f, 25.f);
    if (!g_beam.hitSomething || g_now < g_nextBurn) return;
    g_nextBurn = g_now + 0.12;
    // Burn what's hit: people catch fire and fall, cars heat up and blow, the ground scorches and burns.
    const bool ent = hitEnt.valid() && game::exists(hitEnt) && fun::fairTarget(hitEnt);
    if (ent && ENTITY::IS_ENTITY_A_PED(hitEnt)) {
        if (!ENTITY::IS_ENTITY_DEAD(hitEnt)) {
            PED::APPLY_DAMAGE_TO_PED(hitEnt, 18, 0, me, FALSE, 0);
            if (g_o.heatFire) FIRE::START_ENTITY_FIRE(hitEnt, 1.0f, 0, 0);
        }
    } else if (ent && ENTITY::IS_ENTITY_A_VEHICLE(hitEnt)) {
        if (g_heated != hitEnt) g_heated = hitEnt, g_heatedSince = g_now;
        FIRE::ADD_EXPLOSION(g_beam.hit, 3, 0.f, FALSE, TRUE, 0.f);  // sparks and heat, no damage of its own
        if (g_o.heatExplode && g_now - g_heatedSince > 1.4) {
            FIRE::ADD_EXPLOSION(game::coords(hitEnt), 7, 1.0f, TRUE, FALSE, 0.6f);
            g_heated = Entity{};
            g_last = "Heat Vision: car blown up";
        }
    } else {
        g_heated = Entity{};
        if (g_o.heatFire && std::fmod(g_now, 0.6) < 0.13) FIRE::START_SCRIPT_FIRE(g_beam.hit, 3.f, 0, 1.0f, 0);
        if (std::fmod(g_now, 0.36) < 0.13) FIRE::ADD_EXPLOSION(g_beam.hit, 3, 0.f, FALSE, TRUE, 0.f);
    }
}

// The beams, drawn over the game: a wide red glow, a red core and a white-hot middle, each from an eye to the hit.
void drawBeam() {
    if (!g_beam.on || ui::hidden()) return;
    const float w = float(g_o.beamWidth) / 100.f;
    const float flicker = 0.85f + 0.15f * std::sin(float(g_now) * 47.f);
    for (const Vector3& eye : {g_beam.eyeL, g_beam.eyeR}) {
        // The far end in front of the camera: walk it toward the eye until it projects.
        Vector3 tip = g_beam.hit;
        float x0, y0, x1, y1;
        if (!hitbox::projectPoint(engine::Vec3{eye.x, eye.y, eye.z}, &x0, &y0)) continue;
        bool ok = false;
        for (int i = 0; i < 12 && !ok; ++i) {
            ok = hitbox::projectPoint(engine::Vec3{tip.x, tip.y, tip.z}, &x1, &y1);
            if (!ok) tip = add(eye, mul(sub(tip, eye), 0.5f));
        }
        if (!ok) continue;
        ui::line(x0, y0, x1, y1, 9.f * w * flicker, 0xFF10104A);
        ui::line(x0, y0, x1, y1, 4.f * w, 0xFF2A18E0);
        ui::line(x0, y0, x1, y1, 1.6f * w, 0xFFE8D8FF);
    }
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

// The Jump control pressed again while in the air after a jump (or a fall): take off from there.
bool jumpTappedInAir(const Ped& me) {
    util::Pad pad;
    const bool padA = util::padState(&pad) && (pad.buttons & 0x1000);
    const bool jump = (!ui::textInputActive() && ui::keyDown(VK_SPACE)) || padA;
    const bool edge = jump && !g_jumpWas;
    g_jumpWas = jump;
    if (!edge) return false;
    const bool air = PED::IS_PED_JUMPING(me) || ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me);
    const bool second = air && g_now - g_lastJumpTap < 1.2;
    g_lastJumpTap = g_now;
    return second;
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
    persist::addBool("hero_double_jump", &g_o.doubleJump);
    persist::addBool("hero_heat", &g_o.heat);
    persist::addBool("hero_heat_fire", &g_o.heatFire);
    persist::addBool("hero_heat_explode", &g_o.heatExplode);
    persist::addInt("hero_land_force", &g_o.landForce, 0, 400);
    persist::addInt("hero_heat_range", &g_o.heatRange, 50, 1000);
    persist::addInt("hero_beam_width", &g_o.beamWidth, 25, 300);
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
bool superpowersJumps() { return g_superpowers && !g_o.flight && (g_spFlying || g_spPowers); }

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
    if (g_o.flight && g_superpowers && (g_spPowers || g_spFlying) && now >= spNextOff) {
        spNextOff = now + 2.0;
        const char* c = g_spFlying ? "flight-off" : "off";
        const bool ok = spCommand(c);
        util::log("hero: Superpowers mod: \"%s\"%s", c, ok ? "" : " (could not write Superhero.command)");
    }
    // Heat Vision waits while the mod's own powers are on (Riptide's Flight off): it has beams of its own.
    const bool heatHeld = (down(aHeat) && !typing && (g_o.flight || !g_superpowers || !g_spPowers)) || g_labHeat;
    (void)pressed(aHeat);

    // The game's standing height above the ground, learnt while you stand still.
    if (!rfly::active() && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) &&
        !PED::IS_PED_JUMPING(me) && ENTITY::GET_ENTITY_SPEED(me) < 3.f) {
        const float a = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        if (a > 0.5f && a < 3.f) g_standAbove += (a - g_standAbove) * 0.2f;
    }
    if (!g_o.flight && rfly::active()) rfly::reset();  // turned off in the air
    if (g_o.flight) {
        const bool tapped = !rfly::active() && jumpTappedInAir(me) && g_o.doubleJump;
        rfly::tick(me, now, dt, fly, tapped, g_standAbove, typing);
    }
    tickHeat(me, heatHeld);
}

void draw() {
    // No key bar while flying (the owner, 2026-12-21: it should be intuitive); How to Fly in the menu says the controls.
    rfly::afterFrame(g_now);
    drawBeam();
}

void reset() {
    rfly::reset();
    g_beam.on = false;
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
    const int heatM = ui::create("Heat Vision", "hero_heat");
    const int keysM = ui::create("Superhero Keys", "hero_keys");
    const int padM = ui::create("Superhero Controller", "hero_pad");
    ui::Menu& m = ui::get(id);
    m.toggle("Heat Vision", &g_o.heat, "Hold the Heat Vision key for laser eyes: they burn people, set fires and blow up cars.")
        .info("Heat Vision Key", "Hold to fire the beams where the camera looks.",
              [] { return builder::keyText(g_key[aHeat]) + " / " + builder::keyText(g_pad[aHeat]); })
        .info("Last", "The last thing that happened.", [] { return g_last.empty() ? std::string("-") : g_last; })
        .link("Heat Vision Settings", heatM, "Fire, explosions, range and the beam's width.")
        .link("Keys", keysM, "Change the keyboard keys.")
        .link("Controller", padM, "Change the controller buttons.")
        .action("Restore Defaults", "Every Superhero setting and key back to how it first played.", [] {
            g_o = kDefaults;
            for (int a = 0; a < aCount; ++a) g_key[a] = kBinds[a].defKey, g_pad[a] = kBinds[a].defPad;
            ui::refresh();
            util::notify("Superhero settings restored");
        });
    ui::get(heatM)
        .toggle("Sets Fires", &g_o.heatFire, "The beams set people and the ground on fire.")
        .toggle("Blows Up Cars", &g_o.heatExplode, "A car held in the beams for a second and a half blows up.")
        .integer("Range", &g_o.heatRange, 50, 1000, 50, "%d m", "How far the beams reach.")
        .integer("Beam Width", &g_o.beamWidth, 25, 300, 25, "%d%%", "How thick the beams are drawn.");
    bindRows(ui::get(keysM), false);
    bindRows(ui::get(padM), true);
    g_flightMenuId = rfly::buildMenu(&g_o.doubleJump, &g_o.landForce);
    return id;
}
}  // namespace hero
