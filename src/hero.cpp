// Riptide - Superhero: the laser eyes, the Fly key, and what flying into things does to them.
// The flying itself is Riptide Flight (rfly.cpp), Riptide's only flight since 1.20.4.
//
// Running into people and cars at speed throws them, harder the faster you go (Hulk Mode's throw).
//
// Laser eyes (1.20.6): Riptide's own again, and real this time: laser.cpp puts them into the game's picture as light in
// three dimensions, from your eyes to what the camera looks at, so your head and walls hide them. In flight rfly turns the head to the aim and moves the camera
// to the side. Nothing here takes the character over: 1.20.5 fired the Superpowers mod's (Superhero.asi), which holds and
// moves the player its own way while it burns (stuck, in a fight with Riptide's flight) and draws its beams over the screen.
#include "kerosene.h"
#include "laserheat.h"
#include "planeride.h"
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
    bool flight = true;        // the Fly key takes off
    bool heat = true;          // the laser eyes key
    int landForce = 100;       // % the ground slam's shockwave
    bool heatFire = true;      // what they hit burns
    bool heatExplode = true;   // cars blow up
    int heatPower = 100;       // % of the damage
    bool heatGore = true;      // people lose their limbs and burst
    bool autoLock = true;      // they go for what is in front of you, and stay on it
    bool lockRing = true;      // a ring round that
};
Opts g_o;
const Opts kDefaults{};

enum Act { aFly, aHeat, aCount };
struct Bind { const char* label; const char* ini; int defKey, defPad; const char* desc; };
const Bind kBinds[aCount] = {
    {"Fly / Land", "fly", VK_CAPITAL, VK_GAMEPAD_DPAD_LEFT,
     "Take off, or land where you are."},
    {"Laser Eyes", "heat", 'B', VK_GAMEPAD_DPAD_UP, "Hold to fire your laser eyes at what the camera looks at."},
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
struct Launch { Entity e; Vector3 v; double until; bool ped; int frames; Vector3 turn; int age = 0, looseAt = -1; float best = 0; };
std::vector<Launch> g_launches;
double g_now = 0;

void launch(const Entity& e, Vector3 v, Vector3 turn = {}) {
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
    g_launches.push_back({e, v, g_now + 0.6, ped, 0, turn});
}
void tickLaunches() {
    for (size_t i = 0; i < g_launches.size();) {
        Launch& l = g_launches[i];
        const bool turns = l.turn.x || l.turn.y || l.turn.z;
        const bool there = game::exists(l.e);
        const float asked = std::sqrt(l.v.x * l.v.x + l.v.y * l.v.y + l.v.z * l.v.z), speed = there ? ENTITY::GET_ENTITY_SPEED(l.e) : 0;
        l.best = std::max(l.best, speed);
        if (g_now > l.until || l.frames >= (turns && l.ped ? 10 : 3) || !there) {
#ifdef KEROSENE_LAB
            if (l.ped) util::log("lab: throw: asked %.1f m/s, best %.1f, limp at frame %d, pushed on %d of %d frames", asked, l.best, l.looseAt, l.frames, l.age);
#endif
            g_launches.erase(g_launches.begin() + long(i));
            continue;
        }
        const bool loose = !l.ped || PED::IS_PED_RAGDOLL(l.e) || ENTITY::IS_ENTITY_DEAD(l.e) || !PED::IS_PED_HUMAN(l.e);
        if (loose) {
            if (!l.ped) vh::invoke<void>(kActivatePhysics, l.e);
            if (l.looseAt < 0) l.looseAt = l.age;
            // A body that has only just gone limp can shrug the first pushes off: they go on until it flies.
            const bool flies = l.best > asked * .5f;
            if (l.ped && !flies) l.frames = 0;
            if (l.frames < 3 && !(l.ped && flies && l.frames > 0)) ENTITY::SET_ENTITY_VELOCITY(l.e, l.v);
            if (turns) ENTITY::SET_ENTITY_ANGULAR_VELOCITY(l.e, l.turn);  // or a limp body glides off standing up
            ++l.frames;
        } else if (l.age == 3) {  // still on their feet: once more, from a clean slate
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(l.e, FALSE, FALSE);
            vh::invoke<void>(kTaskKnockedOut, l.e, 1.0f, FALSE);
        }
        ++l.age, ++i;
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

// ---- the laser eyes ------------------------------------------------------------------------------------------------
Entity g_heated;
laserheat::Heat g_heat;
double g_heatK = 0;  // how far along it is, 0 to 1
double g_nextBurn = 0, g_nextFire = 0;
struct Blown { Vehicle car; double at; float away; };
std::vector<Blown> g_blown;  // cars told to blow up, looked at again a moment later
bool g_lasers = false, g_sideCam = true;

// Where the camera is and looks: Riptide Flight's own in the air.
#ifdef KEROSENE_LAB
}  // namespace
Entity labAimAt;  // hero aim TARGET [R F U]: the beams go for this instead of what the camera looks at
Vector3 labAimOff{};
namespace {
#endif
void aimLine(Vector3* cam, Vector3* dir) {
    if (!rfly::view(cam, dir)) *cam = CAM::GET_GAMEPLAY_CAM_COORD(), *dir = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
#ifdef KEROSENE_LAB
    if (labAimAt.valid() && game::exists(labAimAt)) *dir = norm(sub(game::offset(labAimAt, labAimOff.x, labAimOff.y, labAimOff.z), *cam));
#endif
}
// On foot the character turns to the aim by itself, walking on as you steer. true: it faces near enough to fire.
bool faceAim(const Ped& me, Vector3 dir) {
    const float unit = game::rotIsDegrees() ? 57.2957795f : 1.f, want = std::atan2(-dir.x, dir.y);
    const float off = std::remainder(want - game::heading(me) / unit, 6.2831853f);
    if (std::fabs(off) > .12f) PED::SET_PED_DESIRED_HEADING(me, want * unit);
    return std::fabs(off) < 1.1f;
}
// Where the line meets a vehicle's box, `first` metres on at most: how far on, and the spot on the car itself.
bool throughBox(const Vehicle& v, Vector3 from, Vector3 dir, float first, float* far_, Vector3* at) {
    engine::Vec3 mn, mx;
    if (!game::exists(v) || !hitbox::bounds(game::modelOf(v), &mn, &mx)) return false;
    const Vector3 o = game::coords(v), r = norm(sub(game::offset(v, 1, 0, 0), o)), f = norm(sub(game::offset(v, 0, 1, 0), o)), u = norm(sub(game::offset(v, 0, 0, 1), o)), d = sub(from, o);
    const float pad = std::min(1.5f, .05f + len(d) * .006f);
    const Vector3 ax[3] = {r, f, u};
    const float lo[3] = {mn.x, mn.y, mn.z}, hi[3] = {mx.x, mx.y, mx.z};
    float in = 0.f, out = first;
    for (int k = 0; k < 3 && in <= out; ++k) {
        const float p = d.x * ax[k].x + d.y * ax[k].y + d.z * ax[k].z, w = dir.x * ax[k].x + dir.y * ax[k].y + dir.z * ax[k].z;
        if (std::fabs(w) < 1e-5f) {
            if (p < lo[k] - pad || p > hi[k] + pad) in = out + 1.f;
            continue;
        }
        const float a = (lo[k] - pad - p) / w, b = (hi[k] + pad - p) / w;
        in = std::max(in, std::min(a, b)), out = std::min(out, std::max(a, b));
    }
    if (in > out || in >= first) return false;
    // The beam ends on the car itself, not on the margin round it.
    *far_ = in;
    const Vector3 q = add(d, mul(dir, in));
    Vector3 on = o;
    for (int k = 0; k < 3; ++k) on = add(on, mul(ax[k], clampf(q.x * ax[k].x + q.y * ax[k].y + q.z * ax[k].z, lo[k], hi[k])));
    *at = on;
    return true;
}
// The game's rays go through most cars further off (they have no collision there), so those are found by their boxes: the
// first one on the way from `from` along `dir`, no further than `reach`. The box grows a little with the distance (about a
// third of a degree), as a car 200 m away is a few pixels.
Vehicle carOnTheWay(Vector3 from, Vector3 dir, float reach, Vector3* at) {
    static int set = 0;
    static double next = 0;
    static std::vector<Vehicle> near_;  // the ones close to the line
    if (g_now >= next || g_now < next - 1.) {
        next = g_now + .1;
        near_.clear();
        if (!set || !ITEMSET::IS_ITEMSET_VALID(set)) set = ITEMSET::CREATE_ITEMSET(TRUE);
        if (!ITEMSET::IS_ITEMSET_VALID(set)) return Vehicle{};
        // Balls of 60 m along the line rather than one big one: the set stays small in heavy traffic.
        for (float s = 50.f; s < reach + 50.f; s += 90.f) {
            ITEMSET::_CLEAR_ITEMSET(set);
            ENTITY::_GET_ENTITIES_NEAR_POINT(add(from, mul(dir, s)), 60.f, set, 2);
            const int n = std::min(ITEMSET::GET_ITEMSET_SIZE(set), 256);
            for (int i = 0; i < n; ++i) {
                const Vehicle v = MISC::_GET_VEHICLE_FROM_INDEXED_ITEM(ITEMSET::GET_INDEXED_ITEM_IN_ITEMSET(i, set));
                if (!v.valid() || !game::exists(v) || !fun::fairTarget(v)) continue;
                const Vector3 d = sub(game::coords(v), from);
                const float along = d.x * dir.x + d.y * dir.y + d.z * dir.z;
                if (len(sub(d, mul(dir, along))) < 16.f && std::find(near_.begin(), near_.end(), v) == near_.end()) near_.push_back(v);
            }
        }
    }
    Vehicle best;
    float first = reach;
    for (const Vehicle& v : near_)
        if (throughBox(v, from, dir, first, &first, at)) best = v;
    return best;
}
void blowUp(const Vehicle& car, float away) {
    VEHICLE::EXPLODE_VEHICLE(car, TRUE, FALSE, Entity{});
    FIRE::ADD_EXPLOSION(game::coords(car), 7, 1.0f, TRUE, FALSE, 0.6f);
    g_blown.push_back({car, g_now + .3, away});
    g_last = "Laser eyes: car blown up";
}
// One far away can stand through that: its engine and tank go then.
void tickBlown() {
    for (size_t i = 0; i < g_blown.size();) {
        const Blown b = g_blown[i];
        if (g_now < b.at) { ++i; continue; }
        g_blown.erase(g_blown.begin() + i);
        const bool there = game::exists(b.car), dead = there && ENTITY::IS_ENTITY_DEAD(b.car);
        util::log("hero: laser eyes: a car %.0f m away %s", b.away, !there ? "is gone" : dead ? "blew up" : "still stood: its engine and tank go");
        if (!there || dead) continue;
        VEHICLE::SET_VEHICLE_ENGINE_HEALTH(b.car, -4000.f);
        VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(b.car, -1000.f);
        FIRE::ADD_EXPLOSION(game::coords(b.car), 7, 1.0f, TRUE, FALSE, 0.6f);
    }
}
// People too: the first one on foot whose body the line passes, the same way (the rays miss those further off).
Ped personOnTheWay(Vector3 from, Vector3 dir, float reach, Vector3* at) {
    static int set = 0;
    static double next = 0;
    static std::vector<Ped> near_;
    if (g_now >= next || g_now < next - 1.) {
        next = g_now + .1;
        near_.clear();
        if (!set || !ITEMSET::IS_ITEMSET_VALID(set)) set = ITEMSET::CREATE_ITEMSET(TRUE);
        if (!ITEMSET::IS_ITEMSET_VALID(set)) return Ped{};
        for (float s = 25.f; s < std::min(reach, 250.f) + 25.f; s += 45.f) {
            ITEMSET::_CLEAR_ITEMSET(set);
            ENTITY::_GET_ENTITIES_NEAR_POINT(add(from, mul(dir, s)), 30.f, set, 1);
            const int n = std::min(ITEMSET::GET_ITEMSET_SIZE(set), 256);
            for (int i = 0; i < n; ++i) {
                const Ped p = MISC::_GET_PED_FROM_INDEXED_ITEM(ITEMSET::GET_INDEXED_ITEM_IN_ITEMSET(i, set));
                if (!p.valid() || !game::exists(p) || !fun::fairTarget(p) || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) continue;
                const Vector3 d = sub(game::coords(p), from);
                const float along = d.x * dir.x + d.y * dir.y + d.z * dir.z;
                if (len(sub(d, mul(dir, along))) < 5.f && std::find(near_.begin(), near_.end(), p) == near_.end()) near_.push_back(p);
            }
        }
    }
    static const int kHead = tagOf("skel_head"), kFoot[2] = {tagOf("skel_l_foot"), tagOf("skel_r_foot")};
    Ped best;
    float first = reach;
    for (const Ped& p : near_) {
        if (!game::exists(p) || !ENTITY::DOES_ENTITY_HAVE_DRAWABLE(p)) continue;
        const Vector3 o = game::coords(p);
        Vector3 top = game::bone(p, kHead), low = mul(add(game::bone(p, kFoot[0]), game::bone(p, kFoot[1])), .5f);
        if (len(sub(top, o)) > 2.5f || len(sub(low, o)) > 2.5f) top = add(o, v3(0, 0, .7f)), low = add(o, v3(0, 0, -.9f));
        // The closest the line comes to them, head to feet (standing or lying).
        float bestD = 1e9f, along = 0;
        Vector3 on{};
        for (int k = 0; k <= 8; ++k) {
            const Vector3 q = add(low, mul(sub(top, low), float(k) / 8.f)), d = sub(q, from);
            const float a = d.x * dir.x + d.y * dir.y + d.z * dir.z, off = len(sub(d, mul(dir, a)));
            if (a > .3f && off < bestD) bestD = off, along = a, on = q;
        }
        if (bestD < .28f + along * .004f && along < first) first = along, best = p, *at = on;
    }
    return best;
}

// Limbs off (Dev-gu, 2026-12-22). Tried in game that day, looking at the bodies: a silent Heavy Sniper round takes the head
// off (dead or alive) but never an arm or a leg, and nor do shotguns or any blast of ADD_EXPLOSION's; a rocket launcher's
// round does, every time, dead or alive (the limb it's aimed at or one close by). Its blast is part of the look.
struct Part { const char* name; int a, b; };
struct Torn { Ped ped; double first, last, next; float heat; uint32_t off; };
std::vector<Torn> g_torn;
const char* tearOff(const Ped& me, const Ped& p, Vector3 at, uint32_t* off) {
    static const Part kParts[] = {
        {"left forearm", tagOf("skel_l_forearm"), tagOf("skel_l_hand")}, {"right forearm", tagOf("skel_r_forearm"), tagOf("skel_r_hand")},
        {"left upper arm", tagOf("skel_l_upperarm"), tagOf("skel_l_forearm")}, {"right upper arm", tagOf("skel_r_upperarm"), tagOf("skel_r_forearm")},
        {"left shin", tagOf("skel_l_calf"), tagOf("skel_l_foot")}, {"right shin", tagOf("skel_r_calf"), tagOf("skel_r_foot")},
        {"left thigh", tagOf("skel_l_thigh"), tagOf("skel_l_calf")}, {"right thigh", tagOf("skel_r_thigh"), tagOf("skel_r_calf")},
        {"head", tagOf("skel_head"), tagOf("skel_head")},
    };
    const Vector3 root = game::coords(p), hips = game::bone(p, tagOf("skel_pelvis"));
    int best = -1;
    float bestD = 1e9f;
    Vector3 mid{};
    for (int i = 0; i < 9; ++i) {
        if (*off & (1u << i)) continue;
        const Vector3 a = game::bone(p, kParts[i].a), b = game::bone(p, kParts[i].b);
        const float da = len(sub(a, root)), db = len(sub(b, root));
        if (da < .01f || da > 2.5f || db < .01f || db > 2.5f) continue;  // an animal: no such bone
        const Vector3 m = mul(add(a, b), .5f);
        const float d = len(sub(m, at));
        if (d < bestD) bestD = d, best = i, mid = m;
    }
    if (best < 0) return nullptr;
    *off |= 1u << best;
    if (best < 8 && (best & 2)) *off |= 1u << (best ^ 2);  // an upper arm or thigh takes the rest of it along
    // From its outer side and yours, so their body isn't in the way.
    const Vector3 out = sub(mid, len(sub(hips, root)) < 2.5f ? hips : root), you = norm(sub(game::coords(me), mid));
    Vector3 d = add(norm(v3(out.x, out.y, 0)), v3(you.x, you.y, 0));
    if (len(d) < .2f) d = v3(out.x, out.y, 0);
    if (len(d) < .02f) d = v3(1, 0, 0);
    if (best < 8) d = add(norm(you), v3(0, 0, .5f));
    d = norm(d);
    superhuman::guardFor(1.5);  // your own blast can't hurt you or knock you down
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(add(mid, mul(d, .5f)), sub(mid, mul(d, .2f)), 1000, TRUE, best < 8 ? 0x1FEF3CBDu : 0xF6F083A9u, me, FALSE, 300.f, TRUE);
    return kParts[best].name;
}
void tearApart(const Ped& me, const Ped& p, Vector3 at) {
    g_torn.erase(std::remove_if(g_torn.begin(), g_torn.end(), [](const Torn& t) { return g_now - t.last > 20. || !game::exists(t.ped); }), g_torn.end());
    Torn* t = nullptr;
    for (Torn& o : g_torn)
        if (o.ped == p) t = &o;
    if (!t) g_torn.push_back({p, g_now, g_now, .25, 0.f, 0}), t = &g_torn.back();
    if (t->heat < 0.f) return;  // burst already
    t->heat += float(std::min(.25, g_now - t->last)), t->last = g_now;
    if (t->heat > 1.f) {
        t->heat = -1.f;
        const Vector3 c = game::coords(p);
        uint32_t head = ~(1u << 8) | t->off;
        tearOff(me, p, c, &head);
        t->off |= 1u << 8;
        for (int i = 0; i < 2 && tearOff(me, p, c, &t->off); ++i) {}
        g_last = "Laser eyes: someone blown apart";
        util::log("hero: laser eyes: someone %.0f m away blown apart", len(sub(c, game::coords(me))));
    } else if (t->heat >= float(t->next)) {
        t->next += .35;
        if (const char* limb = tearOff(me, p, at, &t->off)) util::log("hero: laser eyes: shot at the %s", limb);
    }
}
laserheat::Kind heatKind(const Vehicle& v) {
    const uint64_t key = game::modelOf(v);
    if (const models::Model* m = models::find(models::VEHICLES, key)) {
        if (m->category == "Planes" || m->category == "Helicopters") return laserheat::Kind::Aircraft;
        for (const char* a : {"buzzard", "cargobob", "crake", "lazer", "maverick", "polmav", "valkyrie"})  // listed under police or military
            if (m->name == a) return laserheat::Kind::Aircraft;
    }
    engine::Vec3 mn, mx;
    return hitbox::bounds(key, &mn, &mx) && mx.y - mn.y > 7.f ? laserheat::Kind::Big : laserheat::Kind::Car;
}
// Every frame the beams are on it: it smokes at once, its body gives way, and then it blows up.
void heatVehicle(const Ped& me, const Vehicle& v) {
    if (g_o.heatPower <= 0 || ENTITY::IS_ENTITY_DEAD(v)) return;
    static laserheat::Kind kind = laserheat::Kind::Car;
    if (g_heated != v) g_heated = v, g_heat.restart(), kind = heatKind(v);
    const double k = g_heatK = g_heat.add(g_now, laserheat::secondsFor(kind, g_o.heatPower));
    if (VEHICLE::GET_VEHICLE_BODY_HEALTH(v) > laserheat::bodyLeft(k)) VEHICLE::SET_VEHICLE_BODY_HEALTH(v, laserheat::bodyLeft(k));
    if (VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v) > laserheat::engineLeft(k)) VEHICLE::SET_VEHICLE_ENGINE_HEALTH(v, laserheat::engineLeft(k));
    if (k < 1. || !g_o.heatExplode) return;
    const float away = len(sub(game::coords(v), game::coords(me)));
    util::log("hero: laser eyes: %s %.0f m away blows up after %.2f s", kind == laserheat::Kind::Aircraft ? "an aircraft" : kind == laserheat::Kind::Big ? "a big vehicle" : "a car", away, g_heat.spent);
    blowUp(v, away), g_heated = Entity{};
}
void burnIt(const Ped& me, const Entity& e, Vector3 at, Vector3 n) {
    const bool any = e.valid() && game::exists(e), ent = any && fun::fairTarget(e);
    if (!any || !(ENTITY::IS_ENTITY_A_PED(e) || ENTITY::IS_ENTITY_A_VEHICLE(e))) laser::burn(at, n, g_now);
    if (ent && ENTITY::IS_ENTITY_A_VEHICLE(e)) return heatVehicle(me, e);
    if (g_now < g_nextBurn) return;
    g_nextBurn = g_now + .12;
    if (ent && ENTITY::IS_ENTITY_A_PED(e) && g_o.heatGore) {
        tearApart(me, e, at);
        if (g_o.heatFire && !ENTITY::IS_ENTITY_DEAD(e)) FIRE::START_ENTITY_FIRE(e, 1.0f, 0, 0);
    } else if (ent && ENTITY::IS_ENTITY_A_PED(e)) {
        if (ENTITY::IS_ENTITY_DEAD(e)) return;
        PED::APPLY_DAMAGE_TO_PED(e, 18 * g_o.heatPower / 100, 0, me, FALSE, 0);
        if (g_o.heatFire) FIRE::START_ENTITY_FIRE(e, 1.0f, 0, 0);
    } else {
        if (g_o.heatFire && g_now > g_nextFire) g_nextFire = g_now + .6, FIRE::START_SCRIPT_FIRE(at, 3.f, 0, 1.0f, 0);
    }
}
// ---- the auto lock ---------------------------------------------------------------------------------------------------
// While the key is held the beams go for the best target near the middle of the view that your eyes can see, and stay on it:
// through short cover, until it is done, you look clearly away, or you look straight at another one.
constexpr float kCone = 12.f, kLetGo = 24.f;  // degrees from the middle of the view
struct Target {
    Entity e;
    bool ped = false;
    Vector3 on{}, onTo{};       // where on a vehicle (its own axes), and where that is going
    Vector3 at{};               // the spot in the world
    float radius = .5f;         // about how big it is, m
    double seen = 0, look = 0, spot = 0;  // last seen; when to look again; when to feel for its hull again
    int probe = 0;
} g_target;
struct Beam { bool was = false, led = false; Entity on; Vector3 dir{}, left{}; } g_beam;  // left: what is still to go of a swing to another target
laser::Ring g_ring;
double g_pickAt = 0, g_holdTill = 0;
Vector3 g_holdAt{};
struct Near { Entity e; bool ped; };
std::vector<Near> g_nearby;

float dot3(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float reachOf(bool ped) { return ped ? 150.f : 350.f; }
float degrees(Vector3 a, Vector3 b) { return std::acos(clampf(dot3(norm(a), norm(b)), -1.f, 1.f)) * 57.29578f; }
float radiusOf(const Entity& e, bool ped) {
    engine::Vec3 mn, mx;
    if (ped || !hitbox::bounds(game::modelOf(e), &mn, &mx)) return ped ? .5f : 2.f;
    return clampf((mx.y - mn.y) * .3f, .5f, 14.f);
}
Vector3 torso(const Ped& p) {
    static const int kChest = tagOf("skel_spine2");
    const Vector3 o = game::coords(p), c = game::bone(p, kChest);
    return len(sub(c, o)) < 2.f && len(sub(c, o)) > .001f ? c : o;
}
// Everyone and everything there is roughly ahead, a few times a second.
void lookRound(Vector3 cam, Vector3 dir) {
    static double next = 0;
    if (g_now < next && g_now > next - 1.) return;
    next = g_now + .15, g_nearby.clear();
    static std::vector<Entity> all(2048);
    const bool every = getHookFeature("worldGetAll") != 0;
    for (const bool ped : {true, false}) {
        std::vector<Entity> found;
        const int n = every ? std::min(worldGetAll(ped ? VH_WORLD_PEDS : VH_WORLD_VEHICLES, all.data(), int(all.size())), int(all.size())) : -1;
        if (n >= 0) found.assign(all.begin(), all.begin() + n);
        else if (ped) for (const Ped& p : game::nearbyPeds(150.f, 64)) found.push_back(p);
        else for (const Vehicle& v : game::nearbyVehicles(280.f, 96)) found.push_back(v);
        for (const Entity& e : found) {
            if (!game::exists(e)) continue;
            const Vector3 d = sub(game::coords(e), cam);
            const float l = len(d);
            if (l > reachOf(ped) + 10.f || (l > 25.f && dot3(d, dir) < l * .8f) || !fun::fairTarget(e) || ENTITY::IS_ENTITY_DEAD(e)) continue;
            if (!ENTITY::DOES_ENTITY_HAVE_DRAWABLE(e)) continue;  // there, but not to be seen (up to half of a crowd)
            if (ped && PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) continue;
            g_nearby.push_back({e, ped});
        }
    }
}
bool inSight(const Ped& me, Vector3 eyes, Vector3 at, const Entity& e, float radius) {
    Entity hit;
    Vector3 p{}, n{};
    if (!game::rayHit(eyes, at, 1 | 2 | 16, me, &hit, &p, &n)) return true;
    return (hit.valid() && hit == e) || len(sub(p, at)) < radius + .3f;
}
// The best one within `cone` degrees of the middle of the view: near the middle, near to you, and sooner someone or something
// that moves than a parked car.
bool choose(const Ped& me, Vector3 eyes, Vector3 cam, Vector3 dir, float skip, float cone, Near* out) {
    struct Pick { Near n; float score, radius; Vector3 at; };
    std::vector<Pick> picks;
    for (const Near& n : g_nearby) {
        if (!game::exists(n.e) || n.e == g_target.e || ENTITY::IS_ENTITY_DEAD(n.e)) continue;
        bool blown = false;
        for (const Blown& b : g_blown) blown |= b.car == n.e;
        if (blown) continue;
        const Vector3 at = n.ped ? torso(n.e) : game::coords(n.e), d = sub(at, cam);
        const float l = std::max(len(d), .1f), far_ = len(sub(at, eyes));
        if (dot3(d, dir) < skip + .4f || far_ > reachOf(n.ped)) continue;
        const float radius = radiusOf(n.e, n.ped), middle = degrees(d, dir), off = std::max(0.f, middle - std::atan(radius / l) * 57.29578f);
        if (off > cone) continue;
        float score = off / kCone + .2f * std::min(middle, 30.f) / kCone + .6f * far_ / reachOf(n.ped);
        if (!n.ped && ENTITY::GET_ENTITY_SPEED(n.e) < 1.f && !game::exists(VEHICLE::GET_PED_IN_VEHICLE_SEAT(n.e, -1))) score += .35f;
        picks.push_back({n, score, radius, at});
    }
    std::sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) { return a.score < b.score; });
    for (size_t i = 0; i < picks.size() && i < 6; ++i)
        if (inSight(me, eyes, picks[i].at, picks[i].n.e, picks[i].radius)) return *out = picks[i].n, true;
    return false;
}
void lockOnTo(const Near& n, Vector3 eyes) {
    g_target = Target{};
    g_target.e = n.e, g_target.ped = n.ped, g_target.seen = g_now, g_target.radius = radiusOf(n.e, n.ped);
    g_ring.flash = 1.f;
    util::log("hero: laser eyes: locked on to %s %.0f m away", n.ped ? "someone" : "a vehicle", len(sub(game::coords(n.e), eyes)));
}
bool finished(const Target& t) {
    if (!t.ped) {
        for (const Blown& b : g_blown) if (b.car == t.e) return true;
        return ENTITY::IS_ENTITY_DEAD(t.e) != FALSE;
    }
    if (!g_o.heatGore) return ENTITY::IS_ENTITY_DEAD(t.e) != FALSE;
    for (const Torn& o : g_torn) if (o.ped == t.e) return o.heat < 0.f;
    return ENTITY::IS_ENTITY_DEAD(t.e) != FALSE;
}
float heatOf(const Target& t) {
    if (!t.ped) return g_heated == t.e && g_o.heatPower > 0 ? float(g_heatK) : 0.f;
    if (!g_o.heatGore) return clampf(1.f - float(ENTITY::GET_ENTITY_HEALTH(t.e)) / float(std::max(1, ENTITY::GET_ENTITY_MAX_HEALTH(t.e, FALSE))), 0.f, 1.f);
    for (const Torn& o : g_torn) if (o.ped == t.e) return o.heat < 0.f ? 1.f : clampf(o.heat, 0.f, 1.f);
    return 0.f;
}
// Where on it the beams go: a person's chest, the middle of a vehicle's hull, felt for with a ray now and then.
void follow(const Ped& me, Vector3 eyes, float dt) {
    Target& t = g_target;
    if (t.ped) { t.at = torso(t.e); return; }
    if (g_now >= t.spot) {
        engine::Vec3 mn{}, mx{};
        hitbox::bounds(game::modelOf(t.e), &mn, &mx);
        const float midY = (mn.y + mx.y) * .5f, midZ = (mn.z + mx.z) * .5f;
        const Vector3 tries[] = {v3(0, 0, 0), v3(0, 0, midZ), v3(0, midY, midZ), v3(0, mx.y * .3f, 0), v3(0, 0, mn.z * .5f), v3(0, mx.y * .5f, midZ)};
        bool found = false;
        for (int i = 0; i < 6 && !found; ++i) {  // the one that worked last first
            const int k = (t.probe + i) % 6;
            const Vector3 at = game::offset(t.e, tries[k].x, tries[k].y, tries[k].z), way = norm(sub(at, eyes));
            Entity e;
            Vector3 p{}, n{};
            if (game::rayHit(eyes, add(at, mul(way, 1.f)), 2, me, &e, &p, &n) && e.valid() && e == t.e) t.probe = k, t.onTo = tries[k], found = true;
        }
        t.spot = g_now + (found ? .5 : .25);
    }
    t.on = add(t.on, mul(sub(t.onTo, t.on), 1.f - std::exp(-7.f * dt)));
    t.at = game::offset(t.e, t.on.x, t.on.y, t.on.z);
}
// Every frame the key is held. True: `at` is where the beams should go.
bool autoLock(const Ped& me, Vector3 eyes, Vector3 cam, Vector3 dir, float skip, float dt, Vector3* at) {
    lookRound(cam, dir);
    Target& t = g_target;
    if (t.e.valid()) {
        const bool there = game::exists(t.e);
        if (!there || finished(t)) {  // on to the next one, after a moment on what is left of it
            g_holdAt = t.at, g_holdTill = g_pickAt = g_now + .14, g_ring.flash = .8f;
            t = Target{};
        } else {
            follow(me, eyes, dt);
            const Vector3 d = sub(t.at, cam);
            const float off = std::max(0.f, degrees(d, dir) - std::atan(t.radius / std::max(len(d), .1f)) * 57.29578f), far_ = len(sub(t.at, eyes));
            const char* why = !ENTITY::DOES_ENTITY_HAVE_DRAWABLE(t.e) ? "gone from sight" : off > kLetGo ? "you looked away" : far_ > reachOf(t.ped) * 1.15f ? "too far away" : t.ped && PED::IS_PED_IN_ANY_VEHICLE(t.e, FALSE, FALSE, FALSE) ? "got into a car" : nullptr;
            if (!why && g_now >= t.look) {
                t.look = g_now + .1;
                if (inSight(me, eyes, t.at, t.e, t.radius)) t.seen = g_now;
                else if (g_now - t.seen > 1.3) why = "out of sight";
                Near other;
                if (!why && off > 5.f && choose(me, eyes, cam, dir, skip, 1.5f, &other)) lockOnTo(other, eyes), follow(me, eyes, dt);
            }
            if (why) util::log("hero: laser eyes: let go: %s", why), t = Target{};
        }
    }
    if (!t.e.valid() && g_now >= g_pickAt) {
        g_pickAt = g_now + .06;
        Near n;
        if (choose(me, eyes, cam, dir, skip, kCone, &n)) lockOnTo(n, eyes), follow(me, eyes, dt);
    }
    if (t.e.valid()) return *at = t.at, true;
    return g_now < g_holdTill ? (*at = g_holdAt, true) : false;
}
// The ring round it, as wide and high as it looks from here, standing on the ground when the target does.
void tickRing(Vector3 cam, Vector3 dir, float dt) {
    laser::Ring& r = g_ring;
    const Target& t = g_target;
    r.flash *= std::exp(-7.f * dt);
    if (r.flash < .01f) r.flash = 0.f;
    static float wide = 1, high = 1, rise = 0;
    static Entity of;
    if (t.e.valid() && g_o.lockRing) {
        engine::Vec3 mn{}, mx{};
        const bool box = hitbox::bounds(game::modelOf(t.e), &mn, &mx), person = t.ped && PED::IS_PED_HUMAN(t.e);
        if (person || !box) mn = {-.45f, -.45f, -.95f}, mx = {.45f, .45f, .95f};
        const Vector3 o = game::coords(t.e), mid = game::offset(t.e, (mn.x + mx.x) * .5f, (mn.y + mx.y) * .5f, (mn.z + mx.z) * .5f);
        const Vector3 half[3] = {mul(sub(game::offset(t.e, 1, 0, 0), o), (mx.x - mn.x) * .5f), mul(sub(game::offset(t.e, 0, 1, 0), o), (mx.y - mn.y) * .5f), mul(sub(game::offset(t.e, 0, 0, 1), o), (mx.z - mn.z) * .5f)};
        const Vector3 ahead = norm(sub(mid, cam));
        Vector3 right = norm(v3(ahead.y, -ahead.x, 0.f));
        if (len(right) < .5f) right = v3(1, 0, 0);
        const Vector3 up = v3(right.y * ahead.z - right.z * ahead.y, right.z * ahead.x - right.x * ahead.z, right.x * ahead.y - right.y * ahead.x);
        float a = 0, b = 0, deep = 0, tall = 0;
        for (const Vector3& h : half) a += std::fabs(dot3(h, right)), b += std::fabs(dot3(h, up)), deep += std::fabs(dot3(h, ahead)), tall += std::fabs(h.z);
        a = a * 1.08f + .12f, b = b * 1.1f + .12f;
        b = std::max(b, a * .45f), a = std::max(a, b * .72f);
        const float ground = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(t.e, FALSE), lift = ground < tall + 1.5f ? std::max(0.f, b * std::fabs(up.z) - tall) : 0.f;
        const bool fresh = !(of == t.e);
        const float k = fresh ? 1.f : 1.f - std::exp(-9.f * dt);
        wide += (a - wide) * k, high += (b - high) * k, rise += (lift - rise) * k, of = t.e;
        r.at = add(mid, v3(0, 0, rise)), r.room = deep + .25f, r.heat = heatOf(t);
        const float snap = 1.f + .6f * r.flash * r.flash;
        r.wide = wide * snap, r.high = high * snap;
        r.seen += (1.f - r.seen) * (1.f - std::exp(-25.f * dt));
    } else {  // it opens as it goes
        of = Entity{};
        r.seen *= std::exp(-9.f * dt), r.wide *= 1.f + 1.2f * dt, r.high *= 1.f + 1.2f * dt;
        if (r.seen < .01f) r.seen = 0.f;
    }
    laser::ring(r);
}
void tickLasers(const Ped& me, bool held, float dt) {
    static const int kEyeL = tagOf("FB_L_EYEBALL"), kEyeR = tagOf("FB_R_EYEBALL");
    const bool air = rfly::active();
    const bool want = held && g_o.heat && !ENTITY::IS_ENTITY_DEAD(me) && (air || PED::IS_PED_ON_FOOT(me));
    const bool riding = planeride::active();  // on a plane they burn that, and planeride.cpp says when
    rfly::aiming(want && air && !riding);
    Vector3 cam{}, dir{}, spot{}, out{};
    aimLine(&cam, &dir);
    const bool burns = riding && planeride::beams(&spot, &out);
    Vector3 head = game::bone(me, 21030);
    if (len(sub(head, game::coords(me))) > 2.5f) head = game::bone(me, tagOf("skel_head"));
    if (len(sub(head, game::coords(me))) > 2.5f) head = game::offset(me, 0, .1f, .65f);  // never from the map's origin
    Vector3 eyes[2] = {game::bone(me, kEyeL), game::bone(me, kEyeR)};
    const float apart = len(sub(eyes[0], eyes[1]));
    if (!(apart > .03f && apart < .12f) || len(sub(eyes[0], head)) > .35f) {  // a model without those bones: near the front of the head
        const Vector3 right = norm(v3(dir.y, -dir.x, 0.f)), face = add(add(head, mul(dir, .1f)), v3(0, 0, .06f));
        eyes[0] = sub(face, mul(right, .032f)), eyes[1] = add(face, mul(right, .032f));
    }
    if (riding) {
        g_target = Target{}, g_beam = Beam{};
        tickRing(cam, dir, dt);
        dir = burns ? norm(sub(spot, mul(add(eyes[0], eyes[1]), .5f))) : dir;
        laser::tick(burns, add(eyes[0], mul(dir, .012f)), add(eyes[1], mul(dir, .012f)), burns ? spot : add(eyes[0], dir), burns ? out : mul(dir, -1.f), burns, g_now, dt, true);
        flightsound::laser(burns, g_now);
        g_lasers = burns, tickBlown();
        return;
    }
    const Vector3 mid = mul(add(eyes[0], eyes[1]), .5f);
    // What the camera looks at, from your own distance on: never something between it and you.
    const float skip = std::max(1.f, dot3(sub(head, cam), dir));
    const auto trace = [&](Vector3 from, Vector3 way, Entity* e, Vector3* at, Vector3* n) {
        *at = add(from, mul(way, 400.f)), *n = mul(way, -1.f);
        bool solid = game::rayHit(from, *at, 1 | 2 | 4 | 8 | 16, me, e, at, n);
        if (solid && e->valid() && game::exists(*e) && ENTITY::IS_ENTITY_A_VEHICLE(*e)) return true;
        const float reach = solid ? len(sub(*at, from)) + 1.f : 400.f;
        Vector3 there{};
        const Vehicle v = carOnTheWay(from, way, reach, &there);
        if (v.valid()) *e = v, *at = there, *n = mul(way, -1.f), solid = true;
        if (!(solid && e->valid() && game::exists(*e) && ENTITY::IS_ENTITY_A_PED(*e))) {
            const Ped p = personOnTheWay(from, way, solid ? len(sub(*at, from)) + .6f : 250.f, &there);
            if (p.valid()) *e = p, *at = there, *n = mul(way, -1.f), solid = true;
        }
        return solid;
    };
    // The auto lock. A beam that has to go elsewhere swings there; one that follows its target is on it.
    Vector3 aim{};
    const bool led = want && g_o.autoLock && autoLock(me, mid, cam, dir, skip, dt, &aim);
    if (!want || !g_o.autoLock) g_target = Target{}, g_holdTill = 0;
    Vector3 way = dir;
    Entity e;
    Vector3 at = add(cam, mul(dir, skip + 400.f)), n = mul(dir, -1.f);
    bool solid = false;
    if (led) way = norm(sub(aim, mid));
    const bool on = want && (air ? rfly::facing() : faceAim(me, way));
    if (on && !led) solid = trace(add(cam, mul(dir, skip)), dir, &e, &at, &n), way = norm(sub(at, mid));
    if (!on || !g_beam.was) g_beam.left = Vector3{};
    else if (led != g_beam.led || g_beam.on != g_target.e) g_beam.left = sub(g_beam.dir, way);
    g_beam.left = mul(g_beam.left, std::exp(-11.f * dt));
    if (len(g_beam.left) < .003f) g_beam.left = Vector3{};
    const bool swings = len(g_beam.left) > 0.f;
    if (swings) way = norm(add(way, g_beam.left));
    if (on && (led || swings)) {
        e = Entity{}, solid = trace(mid, way, &e, &at, &n);
        // The game's rays miss a lot that is far away: with nothing in between, the target itself is hit.
        if (g_target.e.valid() && !swings && !(solid && e.valid() && e == g_target.e)) {
            const float far_ = len(sub(aim, mid));
            if (!solid || len(sub(at, mid)) > far_ - g_target.radius) {
                float in = 0;
                Vector3 there{};
                at = !g_target.ped && throughBox(g_target.e, mid, way, far_ + g_target.radius * 4.f, &in, &there) ? there : aim;
                e = g_target.e, n = mul(way, -1.f), solid = true;
            }
        }
    }
    g_beam.was = on, g_beam.led = led, g_beam.on = g_target.e, g_beam.dir = way;
    tickBlown();
    tickRing(cam, dir, dt);
    const bool follows = on && solid && g_target.e.valid() && e.valid() && e == g_target.e;  // it is drawn where it was when your eyes were there
    laser::tick(on, add(eyes[0], mul(way, .012f)), add(eyes[1], mul(way, .012f)), at, n, solid, g_now, dt, follows);
    flightsound::laser(on, g_now);
    if (on && !g_lasers) g_last = "Laser eyes", util::log("hero: laser eyes %s: eyes %.3f apart, %.0f m%s", air ? "in flight" : "on foot", apart, len(sub(at, head)), solid ? "" : " (nothing there)");
    g_lasers = on;
    if (solid) burnIt(me, e, at, n);
}
}  // namespace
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
    persist::addBool("laser_fire", &g_o.heatFire);
    persist::addBool("laser_explode", &g_o.heatExplode);
    persist::addBool("laser_gore", &g_o.heatGore);
    persist::addBool("laser_auto_lock", &g_o.autoLock);
    persist::addBool("laser_lock_ring", &g_o.lockRing);
    persist::addInt("laser_damage", &g_o.heatPower, 0, 300);
    persist::addBool("laser_side_cam", &g_sideCam);
    persist::addInt("laser_width", &laser::look().width, 50, 300);
    persist::addInt("laser_glow", &laser::look().glow, 0, 300);
    persist::addInt("laser_light", &laser::look().light, 0, 200);
    persist::addBool("laser_sparks", &laser::look().sparks);
    persist::addBool("laser_scorch", &laser::look().scorch);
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
void throwAt(const Entity& e, Vector3 v, Vector3 turn) { launch(e, v, turn); }
bool sideCamera() { return g_sideCam; }
bool laserAim(Vector3* dir) {
    if (!g_beam.led) return false;
    return *dir = g_beam.dir, true;
}
int laserPower() { return g_o.heat ? g_o.heatPower : -1; }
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
    const bool heatHeld = (down(aHeat) && !typing) || g_labHeat;
    (void)pressed(aHeat);
    // The game's own d-pad up (a wink) and d-pad left would come along with these keys: it doesn't get them.
    if (!typing) {
        uint32_t mine = 0;
        const bool air = rfly::active(), foot = PED::IS_PED_ON_FOOT(me) != FALSE;
        const auto bit = [](int vk) -> uint32_t {
            return vk == VK_GAMEPAD_DPAD_UP ? 1u : vk == VK_GAMEPAD_DPAD_DOWN ? 2u : vk == VK_GAMEPAD_DPAD_LEFT ? 4u : vk == VK_GAMEPAD_DPAD_RIGHT ? 8u : 0u;
        };
        if (g_o.heat && (foot || air)) mine |= bit(g_pad[aHeat]);
        if (g_o.flight && air) mine |= bit(g_pad[aFly]);
        if (air && planeride::on()) mine |= 0x4000u;  // X grabs a plane, and hits it
        mine |= strike::hiddenButtons();
        if (mine) pads::hideButtons(mine);
    }
    if (g_o.flight && g_superpowers && (g_spPowers || g_spFlying) && now >= spNextOff) {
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
    strike::tick(me, now, dt, g_standAbove, rfly::busy() || (g_o.flight && fly), typing);
    planeride::heat(heatHeld);
    planeride::wrecks(me, now, dt);
    if (g_o.flight) {
        rfly::tick(me, now, dt, fly, g_standAbove, typing);
    }
    if (g_o.heat) flightsound::ready();
    tickLasers(me, heatHeld, dt);  // after the flight has moved you this frame
}

void draw() {
    // No key bar while flying (the owner, 2026-12-21: it should be intuitive); How to Fly in the menu says the controls.
    rfly::afterFrame(g_now);
}

void reset() {
    strike::reset();
    rfly::reset();
    laser::clear();
    g_target = Target{}, g_beam = Beam{}, g_ring = laser::Ring{};
    g_labHeat = false;
    g_launches.clear();
}

void labState() {
    rfly::labState();
    planeride::labState();
    laser::labDump();
    util::log("lab: hero: stand %.2f superpowers %d powers %d flying %d last '%s'", g_standAbove, int(g_superpowers), g_spPowers, g_spFlying, g_last.c_str());
}

// lab: hero [land|heat on|heat off|reload|anim]
void labAct(const std::string& a, const std::string& b, const std::string& c, const std::string& d, const std::string& e_) {
    if (a == "move") return strike::labMove(b);
    if (a == "nobone") return void(game::g_boneTest = b == "on");  // as if ViceHook had switched GET_PED_BONE_COORDS off
    if (a == "land" || a == "fly") g_labPress = aFly;
    else if (a == "heat") g_labHeat = b == "on";
#ifdef KEROSENE_LAB
    else if (a == "bones") {  // hero bones [all]: asks everyone in the world for their head, the raw way; all: also those without a drawable
        static std::vector<Entity> all(2048);
        const int n = std::min(worldGetAll(VH_WORLD_PEDS, all.data(), int(all.size())), int(all.size()));
        int good = 0, none = 0, bare = 0;
        const Ped me = game::me();
        for (int i = 0; i < n; ++i) {
            const Entity p = all[size_t(i)];
            if (!game::exists(p)) { ++none; continue; }
            const int drawn = ENTITY::DOES_ENTITY_HAVE_DRAWABLE(p) != 0, body = ENTITY::DOES_ENTITY_HAVE_PHYSICS(p) != 0, ready = PED::IS_PED_READY_TO_RENDER(p) != 0;
            bare += !drawn;
            if (!drawn && b != "all") continue;
            const Vector3 h = PED::GET_PED_BONE_COORDS(p, tagOf("skel_head"), v3(0, 0, 0)), c = game::coords(p);
            const bool ok = h.x != 0.f || h.y != 0.f;
            PED::GET_PED_BONE_COORDS(me, tagOf("skel_head"), v3(0, 0, 0));  // ends a row of faults
            good += ok;
            if (!ok || !drawn || !body || !ready) util::log("lab: bones: %s %.0f m: drawable %d physics %d ready %d dead %d inside %d by index %d model %016llX", ok ? "head" : "NOTHING", len(sub(c, game::coords(me))), drawn, body, ready,
                int(ENTITY::IS_ENTITY_DEAD(p)), int(PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)), b == "all" ? -9 : PED::GET_PED_BONE_INDEX(p, tagOf("skel_head")), (unsigned long long)game::modelOf(p));
        }
        util::log("lab: bones: %d people, %d heads, %d without a drawable, %d gone", n, good, bare, none);
    }
    else if (a == "ride") return planeride::labAct(b, c);
#endif
    else if (a == "laser") {  // hero laser lag|linear|debug|bright|width|glow|light N | dump: how the beams are drawn
        laser::Look& l = laser::look();
        const float v = float(std::atof(c.c_str()));
        if (b == "lag") l.lag = int(v);
        else if (b == "linear") l.linear = int(v);
        else if (b == "debug") l.debug = v > 0;
        else if (b == "bright") l.bright = v;
        else if (b == "width") l.width = int(v);
        else if (b == "glow") l.glow = int(v);
        else if (b == "light") l.light = int(v);
        return laser::labDump();
    }
#ifdef KEROSENE_LAB
    else if (a == "limb") {  // hero limb shot WEAPON|blast TYPE|scale VALUE  BONE  [DAMAGE or SIZE]: one try at taking BONE off the aim target
        const int bone = tagOf(d.c_str());
        const Vector3 at = game::bone(labAimAt, bone);
        const float v = float(std::atof(e_.c_str()));
        const Ped me = game::me();
        const Vector3 from = add(at, mul(norm(add(sub(game::coords(me), at), v3(0, 0, .5f))), .5f));
        if (b == "shot") MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, sub(at, mul(sub(from, at), .4f)), int(v), TRUE, Hash(std::strtoul(c.c_str(), nullptr, 0)), me, FALSE, 300.f, TRUE);
        else if (b == "blast") FIRE::ADD_OWNED_EXPLOSION(me, at, std::atoi(c.c_str()), v, TRUE, FALSE, 0.f);
        else if (b == "scale") { const float k = float(std::atof(c.c_str())); PED::_SET_PED_RAGDOLL_BONE_SCALE(labAimAt, bone, v3(k, k, k)); }
        util::log("lab: limb %s %s %s", b.c_str(), c.c_str(), d.c_str());
        return;
    }
    else if (a == "gore") {  // hero gore MASK [BLAST]: rounds into those parts of the aim target now, then a type 0 blast that big
        uint32_t off = ~uint32_t(std::atoi(b.c_str()));
        const Vector3 at = game::coords(labAimAt);
        while (const char* n = tearOff(game::me(), labAimAt, at, &off)) util::log("lab: gore: round into the %s", n);
        if (!c.empty()) FIRE::ADD_EXPLOSION(at, 0, float(std::atof(c.c_str())), TRUE, FALSE, 0.f);
        return;
    }
#endif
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
    m.info("Beams", "The beams are drawn inside the game's own picture, right after DLSS (or DLSS Ray Reconstruction): they need DLSS on in your launcher.", [] { return laser::state(); });
    m.toggle("Laser Eyes", &g_o.heat, "Hold the Laser Eyes key to burn what the camera looks at, on foot and in flight. "
             "The game's own d-pad up waits while this is on.")
        .integer("Beam Width", &laser::look().width, 50, 300, 10, "%d%%", "How thick the beams are.")
        .integer("Beam Glow", &laser::look().glow, 0, 300, 25, "%d%%", "How much red glow there is round the beams.")
        .integer("Beam Light", &laser::look().light, 0, 200, 10, "%d%%", "How strongly the beams light up what is round them.")
        .integer("Laser Damage", &g_o.heatPower, 0, 300, 25, "%d%%", "How much the beams hurt people and vehicles, and how fast vehicles blow up: 200% takes half as long. At 0% they do vehicles no harm.")
        .toggle("Auto Lock", &g_o.autoLock, "The beams go for the person, car, plane, helicopter or boat in front of you and stay on it while it moves. Look clearly away to let go, or straight at another one to switch.")
        .toggle("Lock Indicator", &g_o.lockRing, "A thin red ring round what the beams are locked on to. It fills up as that heats, until it blows.")
        .toggle("Set On Fire", &g_o.heatFire, "What the beams hit catches fire.")
        .toggle("Cars Blow Up", &g_o.heatExplode, "A car in the beams explodes after about a third of a second, a plane or helicopter after half of one, a truck or bus a little later, near or far.")
        .toggle("People Blow Apart", &g_o.heatGore, "The beams take people's limbs off, then blow them up.")
        .toggle("Sparks", &laser::look().sparks, "Sparks fly where the beams hit.")
        .toggle("Burn Marks", &laser::look().scorch, "The beams leave a dark line on walls and ground for 20 seconds.")
        .toggle("Side Camera In Flight", &g_sideCam, "While you fire in the air the camera moves to the side, so you see what you aim at.")
        .info("Laser Eyes Key", "Hold to fire where the camera looks.",
              [] { return builder::keyText(g_key[aHeat]) + " / " + builder::keyText(g_pad[aHeat]); })
        .info("Last", "The last thing that happened.", [] { return g_last.empty() ? std::string("-") : g_last; })
        .link("Keys", keysM, "Change the keyboard keys.")
        .link("Controller", padM, "Change the controller buttons.")
        .action("Restore Defaults", "Every Superhero setting and key back to how it first played.", [] {
            g_o = kDefaults, g_sideCam = true;
            laser::look() = laser::Look();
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
