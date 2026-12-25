// Riptide Flight (1.20.0): the flying of the Riptide Flight desktop app, in the game.
//
// rflight.h is the app's own maths (tests/rflight_test.cpp holds the two together): it says where the body goes and how
// every bone is turned. This file is what the app's main.js is to it: the controls, the camera, the ground under you, the
// dust and the cracks; and what only the game has: walls, cars and people, water, your own animation before and after.
// The body is written onto the character's skeleton by flightpose.cpp; the character itself is held frozen where the
// flight is each frame, leaning with it, so hair and clothes hang and swing from the body you see.
//
// It is linked to the app: its Tuning (Boost arms, Quickness, Looseness...) is read from the app's notes.json while the
// game runs, and what you change here is written there, so the two always fly the same.
#include "kerosene.h"
#include "persist.h"
#include "shkeys.h"
#include "planeride.h"
#include "rflight.h"
#include "superhuman.h"
#include "workshop.h"

#include <cmath>
#include <fstream>
#include <sstream>

namespace rfly {
#ifdef KEROSENE_LAB
int labGate = 0;  // parts of the flight left out: 1 camera, 2 place, 8 hidden buttons
#define LAB_GATE(b) (labGate & (b))
#else
#define LAB_GATE(b) false
#endif
namespace {
using rflight::kD;

// ---- settings ----
struct Opts {
    int speed = 100;          // % of the app's speeds
    bool hardTurns = true;
    int camDist = 100;        // %
    bool camTilt = true;      // the camera tips in turns
    bool shake = true;        // hard landings shake the camera
    bool rumble = true;
    bool shockwave = true;    // hero landings throw what's round you
    bool impacts = true;      // flying into people and cars throws them
    bool safe = true;         // nothing hurts you
    bool linked = true;       // shares its tuning with the app
    // the app's Tuning, %
    int boostArms = 0, snap = 100, loose = 100, hover = 100, lean = 100, wind = 100, arms = 100, sound = 100, clothes = 100;
    int dust = 100;
};
Opts g_o;
const Opts kDefaults{};

const persist::Reg kPrefs([] {
    persist::addInt("rflight_speed", &g_o.speed, 50, 300);
    persist::addBool("rflight_hard_turns", &g_o.hardTurns);
    persist::addInt("rflight_cam_dist", &g_o.camDist, 50, 250);
    persist::addBool("rflight_cam_tilt", &g_o.camTilt);
    persist::addBool("rflight_shake", &g_o.shake);
    persist::addBool("rflight_rumble", &g_o.rumble);
    persist::addBool("rflight_shockwave", &g_o.shockwave);
    persist::addBool("rflight_impacts", &g_o.impacts);
    persist::addBool("rflight_safe", &g_o.safe);
    persist::addBool("rflight_linked", &g_o.linked);
    persist::addInt("rflight_fly_arms", &g_o.boostArms, 0, 3);
    persist::addInt("rflight_snap", &g_o.snap, 50, 180);
    persist::addInt("rflight_loose", &g_o.loose, 0, 200);
    persist::addInt("rflight_hover", &g_o.hover, 0, 250);
    persist::addInt("rflight_lean", &g_o.lean, 0, 250);
    persist::addInt("rflight_wind", &g_o.wind, 0, 300);
    persist::addInt("rflight_clothes", &g_o.clothes, 0, 200);
    persist::addInt("rflight_arms_out", &g_o.arms, 0, 250);
    persist::addInt("rflight_sound", &g_o.sound, 0, 200);
    persist::addBool("rflight_rubble", &flightfx::settings().rubble);
    persist::addInt("rflight_crack_look", &flightfx::settings().crackLook, 0, 2);
    persist::addBool("rflight_dust", &flightfx::settings().dust);
    persist::addBool("rflight_grab_planes", &planeride::on());
    persist::addBool("rflight_grab_people", &planeride::people());
    persist::addBool("rflight_air_moves", &planeride::moves());
    persist::addBool("rflight_ring", &planeride::ringOn());
    persist::addBool("rflight_boom", &flightfx::settings().boom);
    persist::addInt("rflight_dust_amount", &g_o.dust, 25, 200);
    persist::addBool("rflight_cracks", &flightfx::settings().cracks);
});

double g_now = 0;
float clampf(float v, float a, float b) { return std::max(a, std::min(b, v)); }
Vector3 v3(double x, double y, double z) { return game::vec(float(x), float(y), float(z)); }
Vector3 add(Vector3 a, Vector3 b) { return game::vec(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return game::vec(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return game::vec(a.x * k, a.y * k, a.z * k); }
float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float len(Vector3 a) { return std::sqrt(dot(a, a)); }
double toRad(float v) { return game::rotIsDegrees() ? v * kD : v; }
float fromDeg(double deg) { return float(game::rotIsDegrees() ? deg : deg * kD); }
// The app's space (Y up, facing +Z at yaw 0, left +X) and the game's (Z up, facing +Y at heading 0, left -X): yaw and
// heading are the same number.
Vector3 toGame(const rflight::V& v) { return v3(-v.x, v.z, v.y); }
rflight::V toSim(Vector3 v) { return {-double(v.x), double(v.z), double(v.y)}; }

// ---- the link to the app: Desktop\Riptide Motion Files\notes.json (Riptide Flight Files before 1.22.0) ----
const char* const kArms[4] = {"sides", "right", "left", "both"};
std::wstring g_notes;       // the file ("" not found)
double g_nextLook = 0;
FILETIME g_seen{};
bool g_heard = false;       // the app's tuning has been read at least once
std::wstring envPath(const wchar_t* name) {
    wchar_t b[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(b, n) : std::wstring();
}
bool stamp(const std::wstring& f, FILETIME* t) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &d)) return false;
    *t = d.ftLastWriteTime;
    return true;
}
std::wstring findNotes() {
    const std::wstring home = envPath(L"USERPROFILE"), one = envPath(L"OneDrive");
    std::vector<std::wstring> desks;
    if (!home.empty()) desks.push_back(home + L"\\Desktop"), desks.push_back(home + L"\\OneDrive\\Desktop");
    if (!one.empty()) desks.push_back(one + L"\\Desktop");
    for (const std::wstring& d : desks)
        for (const wchar_t* folder : {L"\\Riptide Motion Files", L"\\Riptide Flight Files"})
            if (GetFileAttributesW((d + folder).c_str()) != INVALID_FILE_ATTRIBUTES) return d + folder + L"\\notes.json";
    return L"";
}
std::string readText(const std::wstring& f) {
    std::ifstream in(f, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
int percent(const json::Value& t, const char* key, int lo, int hi) {
    const double v = t.n(key, 1.0);
    return std::isfinite(v) ? int(std::lround(clampf(float(v) * 100.f, float(lo), float(hi)))) : 100;
}
void hear() {  // the app's tuning into ours, when its file has changed
    if (!g_o.linked || g_now < g_nextLook) return;
    g_nextLook = g_now + 2.0;
    if (g_notes.empty()) {
        g_notes = findNotes();
        if (g_notes.empty()) { g_nextLook = g_now + 15.0; return; }
    }
    FILETIME t{};
    if (!stamp(g_notes, &t)) return;  // no notes yet: nothing tuned in the app
    if (t.dwLowDateTime == g_seen.dwLowDateTime && t.dwHighDateTime == g_seen.dwHighDateTime) return;
    json::Value all;
    if (!json::parse(readText(g_notes), &all)) return;  // being written: looked at again in 2 s
    g_seen = t;
    const json::Value* tunes = all.get("tune");
    const json::Value* mine = tunes ? tunes->get(rflight::kBuild) : nullptr;
    if (!mine && !g_heard) { g_heard = true; return; }  // never tuned there: what's set here stays
    static const json::Value kNone = json::Value::object();
    const json::Value& v = mine ? *mine : kNone;       // put back to the design in the app
    const std::string arms = v.s("hold", "sides");
    for (int i = 0; i < 4; ++i) if (arms == kArms[i]) g_o.boostArms = i;
    g_o.snap = percent(v, "snap", 50, 180), g_o.loose = percent(v, "loose", 0, 200), g_o.hover = percent(v, "hover", 0, 250);
    g_o.lean = percent(v, "lean", 0, 250), g_o.wind = percent(v, "wind", 0, 300), g_o.arms = percent(v, "arms", 0, 250), g_o.sound = percent(v, "sound", 0, 200);
    if (g_heard) ui::refresh();
    g_heard = true;
    util::log("riptide flight: tuning from the app: arms %s, quickness %d, looseness %d, hover %d, lean %d, wind %d, arms out %d", kArms[g_o.boostArms], g_o.snap,
              g_o.loose, g_o.hover, g_o.lean, g_o.wind, g_o.arms);
}
void tell() {  // ours into the app's file, everything else in it kept
    if (!g_o.linked) return;
    if (g_notes.empty()) g_notes = findNotes();
    if (g_notes.empty()) return;
    FILETIME t{};
    json::Value all = json::Value::object();
    if (stamp(g_notes, &t) && !json::parse(readText(g_notes), &all)) return;  // never written over when it can't be read
    json::Value tunes = json::Value::object(), mine = json::Value::object();
    if (const json::Value* v = all.get("tune"); v && v->type == json::Value::Object) tunes = *v;
    mine.set("hold", json::Value::string(kArms[g_o.boostArms & 3]));
    const std::pair<const char*, int> rows[] = {{"snap", g_o.snap}, {"loose", g_o.loose}, {"hover", g_o.hover}, {"lean", g_o.lean}, {"wind", g_o.wind}, {"arms", g_o.arms}, {"sound", g_o.sound}};
    for (const auto& r : rows) mine.set(r.first, json::Value::number(r.second / 100.0));
    tunes.set(rflight::kBuild, mine);
    all.set("tune", tunes);
    const std::wstring tmp = g_notes + L".game";
    if (!util::writeFile(tmp, json::write(all)) || !MoveFileExW(tmp.c_str(), g_notes.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
    stamp(g_notes, &g_seen);
    g_heard = true;
}

// ---- the flight ----
enum class Phase { Off, Flying, Fading };  // Fading: on your feet again, the pose easing back into the game's own
Phase g_phase = Phase::Off;
bool g_broken = false;          // the skeleton can't be posed on this build: no flight
double g_failSince = -1;
rflight::Sim g_sim;
rflight::Body g_body;
flightpose::Fit g_fit;
Ped g_me;
Vector3 g_put{};                // where we put the body last
float g_stand = 1.f, g_weight = 0.f, g_onGround = 1.f, g_hips = 0.f, g_outUp = 0.f;  // g_hips: the hips over the ground level of the flight
double g_outTilt = 0, g_outBank = 0;  // g_out*: how the body was held when the game got it back, eased out of the pose
double g_audible = -10;  // the last time the flight could be heard
double g_yawOff = 0, g_camYawWas = 0, g_hold = 0, g_since = 0, g_landedAt = -1;
bool g_heroLanded = false;
int g_gear = 1;
bool g_landing = false;         // Land was pressed
bool g_rush = false;            // boosting because of a double-tapped A: until the stick is let go
Vector3 g_floorN{0, 0, 1};
bool g_overWater = false;
double g_shakeAt = -10;
int g_cam = -1;
float g_fov = 50.f;
bool g_aiming = false;          // the laser eyes burn
float g_aimIn = 0, g_side = 0;  // how far the head is turned to the aim, and the camera moved to the side (0 to 1)
double g_faceOff = 180;         // degrees between the face and the aim
Vector3 g_eye{}, g_dir{0, 1, 0};

struct Tap {  // two presses within 0.32 s, as in the app
    bool was = false;
    double last = -10;
    bool operator()(bool down, bool* edge = nullptr) {
        const bool hit = down && !was;
        was = down;
        if (edge) *edge = hit;
        if (!hit) return false;
        if (g_now - last < 0.32) { last = -10; return true; }
        last = g_now;
        return false;
    }
};
Tap g_tapSpace, g_tapA, g_tapE;
bool g_grabWas = true, g_jumpWas = true;   // X, and A or Space, last frame
bool g_swingWas = true, g_hammerWas = true, g_throughWas = true, g_throughKeyWas = true;
double g_onceAt = -10;                     // A went down once: burst through, unless it is pressed again
double g_boomAt = -100;                    // the sound barrier was broken
bool g_under = true;                       // slower than sound since
float g_boomFar = 0;                       // the camera falls back for a moment then
float g_back = 0, g_open = 0;              // on a plane: how far the camera is behind you, and may be

void rumble(double strong, int ms) {
    if (!g_o.rumble || strong <= 0 || !game::nativeOk(0xECA72F2AB74C7793ull)) return;
    PAD::SET_CONTROL_SHAKE(0, ms, int(std::min(1.0, strong) * 255));
}

// Through the sound barrier: a cone of cloud bursts open round you, with the boom, and the camera falls back for a moment.
constexpr double kSound = 340;
void barrier(const rflight::Sim& s, float dt) {
    const double v = rflight::length(s.vel);
    if (v < kSound - 35) g_under = true;
    if (g_under && v > kSound && !s.ground) {
        g_under = false;
        if (flightfx::settings().boom) {
            g_boomAt = g_now;
            flightsound::play(flightsound::Boom, 1.f, .97f + .06f * float(std::rand() % 100) / 100.f);
            rumble(1, 350);
            if (g_o.shake) g_shakeAt = g_now;
            util::log("flight: through the sound barrier, %.0f m/s", v);
        }
    }
    const double age = g_now - g_boomAt;
    const bool on = age >= 0 && age < laser::kBoom && v > 60 && !s.ground;
    g_boomFar += ((on && age < .55 ? 4.5f : 0.f) - g_boomFar) * (1.f - std::exp(-(age < .55 ? 9.f : 2.2f) * dt));
    if (!on) return;
    const Vector3 way = mul(toGame(s.vel), float(1 / v));
    laser::boom(add(toGame(s.pos), v3(0, 0, g_hips)), way, float(age));
}

struct In { double x = 0, y = 0, up = 0, down = 0; bool boost = false, faster = false, grab = false, hit = false, jump = false, swing = false, hammer = false, through = false, lift = false, spike = false; double hammerAt = -1; };  // hammerAt: since when Hammer is down, -1: it isn't
void dead(SHORT sx, SHORT sy, double* x, double* y) {
    const double a = sx / 32767.0, b = sy / 32767.0, l = std::hypot(a, b);
    if (l < .14) { *x = *y = 0; return; }
    const double k = std::min(1., (l - .14) / .82) / l;
    *x = a * k, *y = b * k;
}
In readInput(bool blocked) {
    In in;
    const bool keys = !blocked && !ui::textInputActive() && !ui::capturingKey();
    auto k = [keys](int vk) { return keys && ui::keyDown(vk) ? 1. : 0.; };
    util::Pad pad{};
    if (blocked || !util::padState(&pad)) pad = util::Pad{};
    double lx, ly;
    dead(pad.lx, pad.ly, &lx, &ly);
    in.x = rflight::clampd(k('D') - k('A') + lx, -1, 1), in.y = rflight::clampd(k('W') - k('S') + ly, -1, 1);
    using namespace shkeys;  // the Hotkeys page says which button is which
    const auto held = [&](int a) { return std::max(keys ? double(keyDown(a)) : 0., blocked ? 0. : double(padDown(a))); };
    in.up = held(Up);
    in.down = std::max(held(Down), ownKey(Down) ? 0. : k('C'));
    in.boost = held(Boost) > .3;  // a left stick click
    const bool twice = shkeys::pad(Speed) == VK_GAMEPAD_A;  // A twice; any other button once
    bool e = false, once = false;
    const bool s2 = g_tapSpace(k(VK_SPACE) > 0) && shkeys::key(Up) == VK_SPACE, a2 = g_tapA(!blocked && padDown(Speed) > .3f, &once);
    g_tapE(keys && keyDown(Speed) > 0, &e);
    in.faster = e || s2 || (twice ? a2 : once);
    in.hit = held(Grab) > .3;  // on a plane: a blow, held: the laser eyes
#ifdef KEROSENE_LAB
    const planeride::Buttons lab = planeride::labButtons();
    in.hit |= lab.hit, in.jump |= lab.jump;
#endif
    in.grab = in.hit && !g_grabWas, g_grabWas = in.hit;
    const bool j = held(LetGo) > .3;
    in.jump |= j && !g_jumpWas, g_jumpWas = j;
    const bool y = held(Swing) > .3, b = held(Hammer) > .3, a = !blocked && padDown(Through) > .3f, v = keys && keyDown(Through) > 0;
    in.swing = y && !g_swingWas, g_swingWas = in.lift = y;
    // B on somebody has to be held; a tap there is still the hammer, for the vehicle behind them, as it comes up again.
    static double since = -1;
    static bool waits = false;
    if (b && !g_hammerWas) since = g_now, waits = planeride::personAhead(), in.hammer = !waits;
    if (!b && waits && since >= 0 && g_now - since < .28) in.hammer = true;
    if (!b) since = -1, waits = false;
    g_hammerWas = b, in.hammerAt = since;
    in.through = v && !g_throughKeyWas, g_throughKeyWas = v;
    // On the button that also speeds up, once is through it and twice is faster: known when no second press comes.
    if (a && !g_throughWas) {
        if (!twice || shkeys::pad(Through) != shkeys::pad(Speed)) in.through = true;
        else if (!g_rush && !in.boost) g_onceAt = g_now;  // boosting, that button only goes faster
    }
    g_throughWas = a;
    if (in.faster || (g_onceAt > 0 && (g_rush || in.boost))) g_onceAt = -10;
    if (g_onceAt > 0 && g_now - g_onceAt >= .32) in.through = true, g_onceAt = -10;
#ifdef KEROSENE_LAB
    in.swing |= lab.y, in.grab |= lab.x, in.lift |= lab.hold;
    if (const int m = planeride::labStart(); m == 3) in.through = true; else if (m == 4) in.hammer = true; else if (m == 5) in.hammerAt = g_now - .3;
#endif
    return in;
}

// What is under the body: the ground, a roof, or the water. false: nothing near enough to matter.
void findFloor(const Ped& me) {
    const Vector3 at = toGame(g_sim.pos);
    Vector3 hit{}, n{};
    double floor = -1e5;
    {   // Hovering well over it: what was found a moment ago still holds, and the longest ray there is needn't go out every frame.
        static Vector3 was{};
        static double seen = -9;
        if (!g_sim.ground && g_now >= seen && g_now - seen < .2 && std::hypot(at.x - was.x, at.y - was.y) < .5 && std::fabs(at.z - was.z) < 1 && g_sim.floor > -9e4 && at.z - g_sim.floor > 4) return;
        was = at, seen = g_now;
    }
    if (game::rayHit(v3(at.x, at.y, at.z + 1.1), v3(at.x, at.y, at.z - 900), 1 | 16, me, nullptr, &hit, &n)) floor = hit.z, g_floorN = n;
    else {
        // Nothing below: high up, or so fast that the world came in after you and you're under it: up onto it then.
        g_floorN = v3(0, 0, 1);
        if (!g_sim.ground && at.z < 400 && game::rayHit(v3(at.x, at.y, at.z + 600), v3(at.x, at.y, at.z + 1.1), 1 | 16, me, nullptr, &hit, &n) && n.z > .3f) floor = hit.z, g_floorN = n;
    }
    static Vector3 known{}, knownN{};
    static float knownZ = -1e5f;
    if (planeride::away(g_now) && floor < -9e4) {  // the ground you had there is still there
        if (std::hypot(at.x - known.x, at.y - known.y) < 60) floor = knownZ, g_floorN = knownN;
    } else known = at, knownZ = float(floor), knownN = g_floorN;
    // What the flight is about to run into from above, when it covers metres in a frame.
    if (!g_sim.ground && g_sim.vel.y < -4) {
        const Vector3 v = toGame(g_sim.vel), mid = v3(at.x, at.y, at.z + .3);
        if (game::rayHit(mid, add(mid, add(mul(v, .05f), v3(0, 0, -.4))), 1 | 16, me, nullptr, &hit, &n) && n.z > .6f && hit.z > floor) floor = hit.z, g_floorN = n;
    }
    g_overWater = false;
    if (game::nativeOk(0x5D9D3FC0230C96F5ull)) {
        alignas(16) float h[4] = {};
        if (WATER::GET_WATER_HEIGHT_NO_WAVES(v3(at.x, at.y, std::max(at.z, 0.f) + 3), reinterpret_cast<Any>(h)) && std::isfinite(h[0]) && h[0] > floor + .4 &&
            h[0] > -20.f && h[0] < 300.f)
            floor = h[0], g_overWater = true, g_floorN = v3(0, 0, 1);
    }
    g_sim.floor = floor;
}

// The way from `was` to where the flight went, stopped at walls and slid along them. Ground is the flight's own affair.
void keepOutOfWalls(const Ped& me, Vector3 was) {
    Vector3 step = sub(toGame(g_sim.pos), was);
    const float all = len(step);
    if (all < 1e-4f) return;
    constexpr float kRoom = .55f;
    Vector3 at = was, wall{};
    bool hitWall = false;
    for (int go = 0; go < 2; ++go) {
        const float l = len(step);
        if (l < 1e-4f) break;
        const Vector3 dir = mul(step, 1.f / l);
        float best = l;
        Vector3 bn{};
        for (float up : {.25f, 1.f, 1.7f}) {  // shins, hips, head
            Vector3 hit{}, n{};
            const Vector3 from = v3(at.x, at.y, at.z + up);
            if (!game::rayHit(from, add(from, mul(dir, l + kRoom)), 1 | 16, me, nullptr, &hit, &n) || n.z > .6f) continue;
            const float d = std::max(0.f, len(sub(hit, from)) - kRoom);
            if (d < best) best = d, bn = n;
        }
        at = add(at, mul(dir, best));
        if (best >= l - 1e-4f || len(bn) < .5f) { step = v3(0, 0, 0); break; }
        hitWall = true, wall = mul(bn, 1.f / len(bn));
        step = mul(dir, l - best);
        step = sub(step, mul(wall, dot(step, wall)));
    }
    if (!hitWall) return;
    const double fast = rflight::length(g_sim.vel);
    g_sim.pos = toSim(at);
    for (rflight::V* v : {&g_sim.vel, &g_sim.acc}) {
        Vector3 g = toGame(*v);
        const float in = dot(g, wall);
        if (in < 0) g = sub(g, mul(wall, in));
        *v = toSim(g);
    }
    if (fast > 35 && rflight::length(g_sim.vel) < fast * .5) g_shakeAt = g_now, rumble(.6, 200);
}

#ifdef KEROSENE_LAB
bool g_labLook = false;
double g_labPitch = 9;  // 9: the mouse's
Vector3 g_labAt{};
#endif
void dropCam() {
    if (g_cam < 0) return;
    CAM::SET_CAM_ACTIVE(g_cam, FALSE);
    CAM::RENDER_SCRIPT_CAMS(FALSE, TRUE, 600, TRUE, FALSE, 0);
    CAM::DESTROY_CAM(g_cam, FALSE);
    g_cam = -1;
}
float g_far = 0;  // m further off than when flying
double g_farTill = -10;  // it stays there until then: what was let go of is still that near
// Is it our camera that is drawn? The switch to it can get lost when the first take-off stalls the game for a second in the
// middle of the blend: the game's own view then stays, close over the shoulder. Taken back at once, without a blend.
double g_camSince = 0;
#ifdef KEROSENE_LAB
}
bool labCamera = false;  // a test camera is drawn on purpose
namespace {
#endif
void keepCam() {
    static Vector3 was{};
    static int off = 0, tries = 0;
    if (g_cam < 0) { off = tries = 0; return; }
#ifdef KEROSENE_LAB
    if (labCamera) { off = tries = 0; return; }
#endif
    const Vector3 drawn = CAM::GET_FINAL_RENDERED_CAM_COORD();
    const float moved = len(sub(g_eye, was));
    was = g_eye;
    if (g_now - g_camSince < .7) { off = 0; return; }
    const float d = len(sub(drawn, g_eye));
    if (d < 1.f + moved * 4) { off = 0; return; }  // (it is drawn a frame or two late)
    if (++off < 10 || tries > 8) return;
    ++tries, off = 0;
    CAM::SET_CAM_ACTIVE(g_cam, FALSE);
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    CAM::DESTROY_CAM(g_cam, FALSE);
    g_cam = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
    if (g_cam < 0) return;
    CAM::SET_CAM_COORD(g_cam, g_eye, FALSE);
    CAM::SET_CAM_FOV(g_cam, g_fov);
    CAM::SET_CAM_ACTIVE(g_cam, TRUE);
    CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
    g_camSince = g_now;
    util::log("riptide flight: the game's own camera was still drawn, %.1f m from ours: taken back", d);
}
// The app's flying camera: it looks along your aim at a point just over the hips, backs off and widens with speed, tips
// a little in turns.
void camera(const Ped& me, float dt, double yaw, double pitch) {
    keepCam();
    const double spd = rflight::length(g_sim.vel), fast = g_sim.fl.fast, t = g_now - g_shakeAt;
    const double shake = g_o.shake && t < 2 ? std::exp(-5 * t) : 0;
    Vector3 look = add(toGame(g_sim.pos), v3(0, 0, g_hips - (g_sim.ground ? .12 : .08) + .35 + fast * .35));
    const Vector3 dir = v3(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    // Firing the laser eyes: over your right shoulder, so you're not in front of what you aim at.
    g_side += ((g_aiming && hero::sideCamera() ? 1.f : 0.f) - g_side) * (1.f - std::exp(-7.f * dt));
    if (g_side > .002f) {
        const float over = g_side * float(1.05 + fast * .55);
        const Vector3 right = v3(std::cos(yaw), std::sin(yaw), 0), was = look;
        Vector3 wall{}, wn{};
        float room = over;
        if (game::rayHit(was, add(was, mul(right, over + .3f)), 1 | 16, me, nullptr, &wall, &wn)) room = std::max(0.f, len(sub(wall, was)) - .3f);
        look = add(was, add(mul(right, std::min(over, room)), v3(0, 0, .12f * g_side)));
    }
    float dist = float((4.4 - .9 * g_side + fast * .5 + std::min(1., spd / 160)) * g_o.camDist / 100.);
    dist += g_boomFar;
    if (g_far > .02f) g_far *= std::exp((g_now < g_farTill ? -.5f : -2.6f) * dt), dist += g_far;  // from where a ride or a throw left the camera, not in one jump
    Vector3 hit{}, n{};
    if (game::rayHit(look, sub(look, mul(dir, dist + .3f)), 1 | 16, me, nullptr, &hit, &n)) dist = std::max(.5f, len(sub(hit, look)) - .3f);
    Vector3 eye = sub(look, mul(dir, dist));
    if (g_sim.pos.y - g_sim.floor < 60 && eye.z < g_sim.floor + .25) eye.z = float(g_sim.floor + .25);
    const Vector3 d = sub(look, eye);  // aimed before the shake, which moves the whole view
    const double p = std::atan2(d.z, std::hypot(d.x, d.y)), y = std::atan2(-d.x, d.y);
    eye.z += float(std::sin(shake * 38) * shake * .09), eye.x += float(std::sin(shake * 53) * shake * .05);
    g_eye = eye, g_dir = mul(d, 1.f / std::max(len(d), 1e-3f));
#ifdef KEROSENE_LAB
    static double said = 0;
    if (g_now - said > 1) {
        said = g_now;
        const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD(), h = game::bone(me, hero::boneTag("SKEL_Head"));
        util::log("lab: fly camera %.1f m, setting %d, far %.1f, wall at %.1f %.1f %.1f, eye %.1f %.1f %.1f, drawn from %.1f %.1f %.1f, head %.1f %.1f %.1f, look %.1f %.1f %.1f, fov %.1f", dist, int(g_o.camDist), g_far, hit.x, hit.y, hit.z, eye.x, eye.y, eye.z, c.x, c.y, c.z, h.x, h.y, h.z, look.x, look.y, look.z, g_fov);
    }
#endif
    const float want = float(50 + fast * std::min(22., spd * .16));
    if (LAB_GATE(1)) return dropCam();
    if (g_cam < 0) {
        g_cam = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
        if (g_cam < 0) return;
        g_fov = want;
        CAM::SET_CAM_ACTIVE(g_cam, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, TRUE, 350, TRUE, FALSE, 0);
        g_camSince = g_now;
    }
    g_fov += (want - g_fov) * (1.f - std::exp(-4.f * dt));
    CAM::SET_CAM_COORD(g_cam, eye, FALSE);
    CAM::SET_CAM_ROT(g_cam, v3(fromDeg(p / kD), fromDeg(g_o.camTilt ? g_sim.fl.bank * .16 : 0), fromDeg(y / kD)), 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, g_fov);
}

// On a plane, and at the moves in the air: round you, along your aim, turning along with the plane.
void rideCamera(const Ped& me, float dt, double yaw, double pitch, const planeride::View& v, const Vector3& hips) {
    keepCam();
    if (v.shake > 0 && g_o.shake) g_shakeAt = g_now - std::max(0., -std::log(std::min(1., v.shake)) / 5);
    const double t = g_now - g_shakeAt, shake = g_o.shake && t < 2 ? std::exp(-5 * t) : 0;
    const Vector3 dir = v3(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    // On something that falls you swing round its middle as it tumbles: the camera goes with the fall and takes that in slowly.
    static Vector3 lag{}, armWas{};
    static bool was = false;
    const Vector3 arm = sub(hips, v.middle);
    if (v.tumbling && was) lag = sub(lag, sub(arm, armWas));
    was = v.tumbling, armWas = arm;
    lag = mul(lag, std::exp(-2.5f * dt));
    if (const float l = len(lag); l > 2.2f) lag = mul(lag, 2.2f / l);
    Vector3 look = add(add(hips, lag), v3(0, 0, .3f)), hit{}, n{};
    g_back += (float(v.back) * g_o.camDist / 100.f - g_back) * (1.f - std::exp(-3.f * dt));
    // The plane itself in the way: the camera comes nearer, but not at every twitch, and it takes its time going back.
    float open = 99;
    if (!v.clear && game::rayHit(look, sub(look, mul(dir, g_back + .3f)), 2, me, nullptr, &hit, &n)) open = std::max(1.4f, len(sub(hit, look)) - .3f);
    open = std::min(open, g_back);
    g_open += (open - g_open) * (1.f - std::exp(-(open < g_open ? 6.f : 2.5f) * dt));
    float dist = std::min(g_back, g_open);
    if (game::rayHit(look, sub(look, mul(dir, g_back + .3f)), 1, me, nullptr, &hit, &n)) dist = std::min(dist, std::max(1.f, len(sub(hit, look)) - .3f));
#ifdef KEROSENE_LAB
    static double said = 0;
    if (g_now - said > .25) said = g_now, util::log("lab: ride camera %.1f m, wants %.1f (%.1f, setting %d), open %.1f, wall at %.1f %.1f %.1f from %.1f %.1f %.1f", dist, g_back, v.back, int(g_o.camDist), g_open, hit.x, hit.y, hit.z, look.x, look.y, look.z);
#endif
    Vector3 eye = sub(look, mul(dir, dist));
    const bool low = eye.z < g_sim.floor + 1.2 && g_sim.pos.y - g_sim.floor < 60;
    if (low) eye.z = float(g_sim.floor + 1.2);
    // Lifted off the ground it still looks the way you do: a move never turns the view. Only when you'd be out of the picture
    // does it look down to you.
    Vector3 d = sub(look, eye);
    if (low) {
        const double at = std::atan2(d.z, std::hypot(d.x, d.y)), to = std::min(pitch, at + 17 * kD);
        d = v3(-std::sin(yaw) * std::cos(to), std::cos(yaw) * std::cos(to), std::sin(to));
    }
    const double p = std::atan2(d.z, std::hypot(d.x, d.y)), y = std::atan2(-d.x, d.y);
    eye.z += float(std::sin(shake * 38) * shake * .09), eye.x += float(std::sin(shake * 53) * shake * .05);
    g_eye = eye, g_dir = mul(d, 1.f / std::max(len(d), 1e-3f));
    g_far = std::max(0.f, dist - 4.4f * g_o.camDist / 100.f);
    if (g_far > 3.f) g_farTill = g_now + .9;
    if (g_cam < 0) return;
    g_fov += (52.f - g_fov) * (1.f - std::exp(-4.f * dt));
    CAM::SET_CAM_COORD(g_cam, eye, FALSE);
    CAM::SET_CAM_ROT(g_cam, v3(fromDeg(p / kD), 0, fromDeg(y / kD)), 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, g_fov);
}

void giveBack(const Ped& me) {  // the game has the character again
    if (!game::exists(me)) return;
    // Upright and on its own height; what that changes, the pose takes over at once and eases out (showBody).
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, add(toGame(g_sim.pos), v3(0, 0, g_stand)), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me, v3(0, 0, fromDeg(g_sim.yaw / kD)), 2, FALSE);
    planeride::reset();
    g_outTilt = g_sim.fl.tilt, g_outBank = g_sim.fl.bank, g_outUp = g_hips - g_stand - g_fit.hips.z;
    flightpose::carry(g_outTilt, g_outBank, g_outUp);
    flightpose::wind(false, {});
    ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
    PED::SET_PED_CAN_RAGDOLL(me, TRUE);
}
// Out of the flight. Without `landed` you're in the air (or something took you out of it): you fall, unhurt.
void finish(bool landed) {
    if (g_phase != Phase::Flying) return;
    const Ped me = g_me;
    dropCam();
    giveBack(me);
    if (!landed) {
        superhuman::guardFor(6.0);
        if (game::exists(me)) ENTITY::SET_ENTITY_VELOCITY(me, toGame(g_sim.vel));
    }
    g_phase = Phase::Fading;
    util::log("riptide flight: %s", landed ? "landed" : "stopped in the air");
}
void stop() {  // everything off at once
    if (g_phase == Phase::Flying) finish(false);
    flightpose::end();
    g_weight = 0.f;
    g_phase = Phase::Off;
}

void begin(const Ped& me, bool air) {
    const Vector3 at = game::coords(me);
    const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);
    g_me = me, g_put = at;
    g_sim = rflight::Sim();
    flightfx::ready(at);
    g_sim.pos = toSim(v3(at.x, at.y, at.z - g_stand));
    g_sim.yaw = toRad(ENTITY::GET_ENTITY_ROTATION(me, 2).z);
    g_yawOff = 0, g_camYawWas = toRad(CAM::GET_GAMEPLAY_CAM_ROT(2).z);
    g_gear = 1, g_landing = g_rush = false, g_hold = 0, g_landedAt = -1, g_since = g_now, g_failSince = -1, g_shakeAt = -10;
    g_onGround = 1.f, g_side = g_aimIn = 0, g_faceOff = 180;
    g_hips = g_fit.hipHeight;
    g_tapSpace = g_tapA = g_tapE = Tap{true, -10};  // the press that took you off isn't the first of the next two
    findFloor(me);
    if (air) {  // already in the air from a jump: the push off the ground is behind you, the launch isn't
        g_sim.ground = false, g_sim.lift = .37;
        g_sim.vel = toSim(v3(clampf(v.x, -13, 13), clampf(v.y, -13, 13), std::max(9.f, v.z)));
        g_sim.fl.play(rflight::actTakeoff);
        g_sim.fl.actT = .36;
        g_onGround = 0.f;
        flightsound::play(flightsound::TakeOff, .6f);
    } else if (g_sim.floor > -1e4) g_sim.pos.y = g_sim.floor;
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
    PED::SET_PED_CAN_RAGDOLL(me, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    g_grabWas = g_jumpWas = g_swingWas = g_hammerWas = g_throughWas = g_throughKeyWas = true, g_onceAt = -10;
    g_phase = Phase::Flying;
    util::log("riptide flight: take-off%s at %.1f %.1f %.1f, facing %.0f", air ? " from the air" : "", at.x, at.y, at.z, g_sim.yaw / kD);
}

// A hit on the ground, or the push off it (only a rush of air: no dust, no bang).
void impact() {
    if (!g_sim.landed) return flightsound::play(flightsound::TakeOff, .6f);
    const double k = rflight::clampd(g_sim.impact / 34, 0, 1);
    if (g_sim.slam) flightsound::play(flightsound::Land, float(.55 + .45 * k), float(1.12 - .15 * k));
    else flightsound::play(flightsound::Step, float(.1 + .5 * k));
    if (!g_sim.slam) {  // a normal landing: on the toes, nothing thrown up, nobody disturbed
        g_landedAt = g_now, g_heroLanded = false;
        util::log("riptide flight: %s at %.1f m/s", g_overWater ? "water" : "light landing", g_sim.impact);
        return;
    }
    Vector3 p = toGame(g_sim.pos);
    p.z = float(g_sim.floor);
    if (!g_overWater) {
        flightfx::hit(p, g_floorN, float(k), true, g_now);
        if (k > .4) g_shakeAt = g_now;
    }
    rumble(k, int(120 + 300 * k));
    g_landedAt = g_now, g_heroLanded = true;
    util::log("riptide flight: %s at %.1f m/s", g_overWater ? "water" : "ground slam", g_sim.impact);
    if (g_o.shockwave && !g_overWater) hero::shockwave(p, float(g_sim.impact));
}

// A last look at which way the body faces, once a session: the line between the hips against where the flight's left is.
bool g_faceKnown = false;
double g_checkFace = 0;
void checkFacing(const Ped& me, float dt) {
    if (g_faceKnown || g_weight < .99f || std::fabs(g_sim.fl.bank) > 12 || std::fabs(g_sim.turn) > 25) return;
    if ((g_checkFace += dt) < .4) return;
    const Vector3 l = game::bone(me, hero::boneTag("SKEL_L_THIGH")), r = game::bone(me, hero::boneTag("SKEL_R_THIGH"));
    const Vector3 d = sub(l, r);
    if (len(d) < .05f || len(d) > .6f) return;
    const double left = g_sim.yaw + g_sim.fl.x[rflight::j_pelvisYaw] * kD, wx = -std::cos(left), wy = -std::sin(left);
    const double off = std::atan2(wx * d.y - wy * d.x, wx * d.x + wy * d.y) / kD;
    g_faceKnown = true;
    if (std::fabs(off) > 120) flightpose::turnRound();
    util::log("riptide flight: the body faces %.0f deg from the flight%s", off, std::fabs(off) > 120 ? ": turned round to it" : "");
}

// While the laser eyes burn, the head turns to the aim: neck a little, head the rest, as far as a neck goes.
void turnHead(float dt) {
    using namespace rflight;
    g_aimIn += ((g_aiming ? 1.f : 0.f) - g_aimIn) * (1.f - std::exp(-12.f * dt));
    if (g_aimIn < .003f) { g_faceOff = 180; return; }
    const Q q = rflight::mul(axis({0, 1, 0}, g_sim.yaw / kD), rflight::mul(axis({0, 0, 1}, -g_sim.fl.bank), axis({1, 0, 0}, g_sim.fl.tilt)));
    Vector3 aim = g_dir;
    hero::laserAim(&aim);  // locked on to something: at that
    const V to = rot(conj(q), toSim(aim)), at = rot(g_body.head, V{0, 0, 1});
    const V c = cross(at, to);
    const double l = length(c), off = std::atan2(l, rflight::dot(at, to)) / kD;
    const double turn = std::min(off, 65.) * g_aimIn;
    g_faceOff = off - turn;
    if (l < 1e-5) return;
    const V n = c * (1 / l);
    g_body.neck = rflight::mul(axis(n, turn * .45), g_body.neck), g_body.head = rflight::mul(axis(n, turn), g_body.head);
}
void showBody(const Ped& me, float dt, float weight) {
    rflight::solve(g_sim.fl.x, g_body);
    turnHead(dt);
    if (!flightpose::show(me, g_body, g_sim.fl.tilt, g_sim.fl.bank, weight, &g_fit)) {
        if (g_failSince < 0) g_failSince = g_now;
        if (g_now - g_failSince > 1.0 && !g_broken) {
            g_broken = true;
            util::log("riptide flight: off, the skeleton can't be posed: %s", flightpose::state().c_str());
            util::notify("Riptide Motion can't pose your character on this game version, so Flight is off");
        }
        return;
    }
    g_failSince = -1;
    // Hips: their own height in the air, whatever the legs reach down to on the ground (body.js).
    g_onGround += ((g_sim.ground ? 1.f : 0.f) - g_onGround) * (1.f - std::exp(-(g_sim.ground ? 30.f : 7.f) * dt));
    const float low = g_fit.low, over = g_sim.pos.y - g_sim.floor < 5 ? float(g_sim.floor - g_sim.pos.y) - low : -9.f;
    g_hips = g_fit.hipHeight * (1.f - g_onGround) - low * g_onGround + float(g_sim.fl.bob) * (1.f - g_onGround);
    if (!g_sim.ground) g_hips = std::max(g_hips, over);
}
// Puts the character so its hips are where the flight has them, turned as the whole body leans. `w`: how much of it is the
// flight's yet (the rest: standing as the game has it).
void placeBody(const Ped& me, float w) {
    using namespace rflight;
    const Q q = rflight::mul(axis({0, 1, 0}, g_sim.yaw / kD), rflight::mul(axis({0, 0, 1}, -g_sim.fl.bank * w), axis({1, 0, 0}, g_sim.fl.tilt * w)));
    // The character's own right, ahead and up, in the world.
    const Vector3 right = toGame(rot(q, {-1, 0, 0})), ahead = toGame(rot(q, {0, 0, 1})), up = toGame(rot(q, {0, 1, 0}));
    const Vector3 h = g_fit.hips, hips = add(add(rfly::mul(right, h.x), rfly::mul(ahead, h.y)), rfly::mul(up, h.z));
    const Vector3 to = sub(add(toGame(g_sim.pos), v3(0, 0, g_hips)), hips), stand = add(toGame(g_sim.pos), v3(0, 0, g_stand));
    g_put = add(stand, rfly::mul(sub(to, stand), w));
    // The game's order: pitch about its right, inside roll about ahead, inside turn about up (rotation order 2).
    const double pitch = std::asin(clampd(ahead.z, -1, 1));
    double roll, turn;
    if (std::fabs(ahead.z) < .9999998f) roll = std::atan2(-right.z, up.z), turn = std::atan2(-ahead.x, ahead.y);
    else roll = 0, turn = std::atan2(right.y, right.x);
    if (LAB_GATE(2)) return;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, g_put, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me, v3(fromDeg(pitch / kD), fromDeg(roll / kD), fromDeg(turn / kD)), 2, FALSE);
}

// A body of planeride's: how the whole of it is turned goes on the character, so hair and clothes hang from the body you see.
void showRide(const Ped& me, float dt, const planeride::Show& s) {
    g_body = s.body;
    turnHead(dt);
    if (!flightpose::show(me, g_body, 0, 0, g_weight, &g_fit)) return;
    g_onGround = 0;
    const Vector3 right = toGame(rflight::rot(s.turn, {-1, 0, 0})), ahead = toGame(rflight::rot(s.turn, {0, 0, 1})), up = toGame(rflight::rot(s.turn, {0, 1, 0})), h = g_fit.hips;
    g_put = sub(toGame(s.hips), add(add(mul(right, h.x), mul(ahead, h.y)), mul(up, h.z)));
    const double pitch = std::asin(rflight::clampd(ahead.z, -1, 1));
    double roll = 0, turn = 0;
    if (std::fabs(ahead.z) < .9999998f) roll = std::atan2(-right.z, up.z), turn = std::atan2(-ahead.x, ahead.y);
    else turn = std::atan2(right.y, right.x);
    if (LAB_GATE(2)) return;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, g_put, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me, v3(fromDeg(pitch / kD), fromDeg(roll / kD), fromDeg(turn / kD)), 2, FALSE);
}

// The wind hair and clothes feel. Up to 12 m/s it's your real speed; above, it grows ever more slowly to about 34, as
// fast as cloth stays cloth. It never blows evenly: it swells and drops and pulls to the sides, so nothing hangs still.
void clothesWind(float dt) {
    static double t = 0;
    t += dt;
    const double v = rflight::length(g_sim.vel);
    if (v < 9) return flightpose::wind(false, {});  // slow: the game's own way, from how you really move
    const double past = std::max(0., v - 12), felt = (std::min(v, 12.) + 22 * (1 - std::exp(-past / 70))) * g_o.clothes / 100.;
    const double k = std::min(1., (v - 9) / 10);  // the gusts come in with speed
    const double gust = .10 * std::sin(t * 5.3) + .08 * std::sin(t * 8.9 + 1.7) + .05 * std::sin(t * 14.3 + .6);
    const Vector3 ahead = rfly::mul(toGame(g_sim.vel), float(1 / v));
    const Vector3 side = std::fabs(ahead.z) < .95f ? rfly::mul(v3(ahead.y, -ahead.x, 0), 1 / std::sqrt(ahead.x * ahead.x + ahead.y * ahead.y)) : v3(1, 0, 0);
    const Vector3 up = v3(side.y * ahead.z - side.z * ahead.y, side.z * ahead.x - side.x * ahead.z, side.x * ahead.y - side.y * ahead.x);
    const double across = .09 * std::sin(t * 6.7 + .9) + .05 * std::sin(t * 11.9), lift = .08 * std::sin(t * 7.7 + 2.1) + .05 * std::sin(t * 13.1 + .3);
    flightpose::wind(true, add(rfly::mul(ahead, float(felt * (1 + k * gust))), add(rfly::mul(side, float(felt * k * across)), rfly::mul(up, float(felt * k * lift)))));
}

void fly(const Ped& me, float dt, bool landKey, bool blocked) {
    if (!game::exists(me) || ENTITY::IS_ENTITY_DEAD(me) || !PED::IS_PED_ON_FOOT(me) || !(me == g_me)) return finish(false);
    if (len(sub(game::coords(me), g_put)) > 8.f) {  // something else moved you (a teleport): carry on from there
        const Vector3 at = game::coords(me);
        g_sim.pos = toSim(v3(at.x, at.y, at.z - g_stand)), g_put = at;
        g_sim.vel = g_sim.acc = {};
    }
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    if (g_o.safe) superhuman::guardFor(0.6);
    pads::blockAllButEsc();
    if (ui::isOpen()) pads::block(VH_BLOCK_PAD_NAV);
    pads::keepCameraPad(false, true);

    // Where you look: the game's own camera turns underneath, plus what a hard turn has added. As you look round, that
    // extra is given back a little at a time, so the game's camera is behind you again when you land.
    const Vector3 cam = CAM::GET_GAMEPLAY_CAM_ROT(2);
#ifdef KEROSENE_LAB
    const double camYaw = toRad(cam.z), pitch = g_labPitch < 9 ? g_labPitch : toRad(cam.x);
#else
    const double camYaw = toRad(cam.z), pitch = toRad(cam.x);
#endif
    double moved = std::remainder(camYaw - g_camYawWas, 2 * 3.14159265358979);
    g_camYawWas = camYaw;
    g_yawOff = std::remainder(g_yawOff, 2 * 3.14159265358979);
    g_yawOff -= rflight::sign(g_yawOff) * std::min(std::fabs(g_yawOff), .35 * std::fabs(moved));

    In in = readInput(blocked);
    {   // pressed while the last move was still ending: it counts as soon as that is over
        static bool next[4];
        static double at = -9;
        bool* const now[4] = {&in.grab, &in.swing, &in.through, &in.hammer};
        if (planeride::ending()) {
            for (int i = 0; i < 4; ++i)
                if (*now[i]) { for (bool& b : next) b = false; next[i] = true, at = g_now; }
        } else {
            if (!planeride::active() && g_now - at < .7) for (int i = 0; i < 4; ++i) *now[i] = *now[i] || next[i];
            at = -9;
            for (bool& b : next) b = false;
        }
    }
    { const perflog::Lap lap("  floor"); findFloor(me); }
    rflight::Sim& s = g_sim;
#ifdef KEROSENE_LAB
    if (g_labLook) {  // the camera turns to a place
        const Vector3 d = sub(g_labAt, g_eye);
        g_yawOff = std::atan2(-d.x, d.y) - camYaw, g_labPitch = std::atan2(d.z, std::hypot(d.x, d.y)), g_labLook = false;
    }
#endif
    if (!planeride::active() && !s.ground && !g_landing) {
        using planeride::Button;
        // Boosting, a press counts for as long as it takes to get to somebody or something: there is no aiming at that speed.
        static int seek = 0;  // 1 X, 2 Y, 3 A, 4 B
        static double seekTill = 0, seekAt = 0;
        static const char* const kBy[] = {"", "X", "Y", "A", "B"};
        const double speed = rflight::length(s.vel);
        // B still down with somebody in the ring: up with them, and into the ground.
        static double spent = -1;  // the press that has had its move
        in.spike = in.hammerAt >= 0 && in.hammerAt != spent && g_now - in.hammerAt > .28 && planeride::personAhead();
        const int now = in.grab ? 1 : in.swing ? 2 : in.through ? 3 : in.hammer ? 4 : 0;
        if (in.faster && seek == 3) seek = 0;  // that press was the first of two
        if (now) seek = speed > 60 ? now : 0, seekTill = g_now + 1.5;
        else if (blocked || speed < 40 || g_now > seekTill || g_now < seekAt - 1) seek = 0;
        if (seek && !now && g_now >= seekAt) (seek == 1 ? in.grab : seek == 2 ? in.swing : seek == 3 ? in.through : in.hammer) = true;
        if (seek && (now || g_now >= seekAt)) seekAt = g_now + .04;
        planeride::reach(speed, !now);
        Entity lockE;
        Vector3 lockAt{};
        { const perflog::Lap lap("  target ring"); planeride::seek(me, g_eye, g_dir, !g_aiming && !blocked && !hero::lockedOn(&lockE, &lockAt)); }
        const bool off = (in.grab && (planeride::start(Button::X, me, g_eye, g_dir, s, g_hips) || planeride::lock(me, g_eye, g_dir, s, g_hips))) || (in.swing && planeride::start(Button::Y, me, g_eye, g_dir, s, g_hips)) ||
                         (in.through && planeride::start(Button::A, me, g_eye, g_dir, s, g_hips)) || (in.hammer && planeride::start(Button::B, me, g_eye, g_dir, s, g_hips)) ||
                         (in.spike && planeride::start(Button::HoldB, me, g_eye, g_dir, s, g_hips));
        if (off) spent = in.hammerAt;
        if (off || now) util::log("flight: %s at %.0f m/s: %s", kBy[off && !now ? seek : now], speed, off ? now ? "at once" : "found one after a moment" : seek ? "nothing yet, still looking" : "nothing there");
        if (off) seek = 0, g_back = g_open = 4.4f, g_rush = false, g_gear = 1;
    }
    if (planeride::active()) {
        planeride::Show show;
        planeride::View view;
        const planeride::Buttons b{in.hit, in.jump || landKey, in.grab, in.swing, in.lift, in.up > .3};
#ifdef KEROSENE_LAB
        const Vector3 labMe = game::coords(me), labCam = g_cam >= 0 ? CAM::GET_CAM_COORD(g_cam) : g_eye, labSeen = CAM::GET_FINAL_RENDERED_CAM_COORD();
#endif
        const double yaw = camYaw + g_yawOff;  // the stick carries what he holds along, as the camera looks
        planeride::look(g_eye, g_dir, {std::sin(yaw) * in.y - std::cos(yaw) * in.x, in.up - in.down, std::cos(yaw) * in.y + std::sin(yaw) * in.x});
        if (planeride::tick(me, g_now, dt, b, s, g_hips, &show, &view)) {
            g_weight = std::min(1.f, g_weight + dt / .14f), g_landedAt = -1;
            flightpose::carry(0, 0, 0);
            clothesWind(dt);
            showRide(me, dt, show);
            // Where it looks is yours alone: no move turns the camera. It only goes round with what he holds on to.
            g_yawOff += view.yawAlong;
            rideCamera(me, dt, camYaw + g_yawOff, rflight::clampd(pitch, -1.45, 1.45), view, toGame(show.hips));
#ifdef KEROSENE_LAB
            {  // any jump: of what we ask for, or of what the game made of it a frame later
                static Vector3 hipsWas{}, eyeWas{};
                static double at = -9;
                const Vector3 h = toGame(show.hips);
                if (g_now - at < .3) {
                    if (!(len(sub(h, hipsWas)) < 12) || !(len(sub(g_eye, eyeWas)) < 12)) util::log("lab: jump: asked: hips %.1f %.1f %.1f, were %.1f %.1f %.1f, eye %.1f %.1f %.1f, dt %.3f", h.x, h.y, h.z, hipsWas.x, hipsWas.y, hipsWas.z, g_eye.x, g_eye.y, g_eye.z, dt);
                    if (!(len(sub(labMe, hipsWas)) < 8) || !(len(sub(labCam, eyeWas)) < 8) || !(len(sub(labSeen, eyeWas)) < 12)) util::log("lab: jump: the game: body %.1f %.1f %.1f for %.1f %.1f %.1f, camera %.1f %.1f %.1f, drawn from %.1f %.1f %.1f for %.1f %.1f %.1f, dt %.3f", labMe.x, labMe.y, labMe.z, hipsWas.x, hipsWas.y, hipsWas.z, labCam.x, labCam.y, labCam.z, labSeen.x, labSeen.y, labSeen.z, eyeWas.x, eyeWas.y, eyeWas.z, dt);
                }
                hipsWas = h, eyeWas = g_eye, at = g_now;
            }
#endif
            return;
        }
    }
    rflight::Pilot p;
    const double aim = rflight::clampd(pitch / kD + 8, -88, 88);
    const bool toggle = landKey;
    if (toggle && s.ground) g_landedAt = -1;  // straight up again out of a landing
    if (toggle && !s.ground && s.lift == 0) g_landing = !g_landing;
    if (s.ground) g_landing = false;
    if (in.up > .3 && g_landing && !toggle) g_landing = false;
    // Double-tap A (E, or Space twice) while you move: boost, for as long as you keep moving. Again: faster.
    const bool moving = std::hypot(in.x, in.y) > .3, already = in.boost || g_rush;
    if (in.faster && !already && in.y > .3 && !s.ground && !g_landing) g_rush = true;
    if (!moving || s.ground || g_landing) g_rush = false;
    const bool fast = in.boost || g_rush;
    if (!fast) g_gear = 1;
    else if (already && in.faster && !s.ground && g_gear < rflight::kGears) ++g_gear, rumble(.5, 120), flightsound::play(flightsound::Whoosh, .75f, 1.f + .1f * float(std::min(g_gear, 5)));
    const bool boost = fast && !s.ground && !g_landing;
    // Holding a turn while boosting tightens it into a hard turn.
    g_hold = boost && g_o.hardTurns && std::fabs(in.x) > .9 ? g_hold + dt : 0;
    if (boost) {
        g_yawOff -= in.x * (62 + (rflight::kHard - 62) * rflight::clampd((g_hold - .2) / .35, 0, 1)) * kD * dt;
        p.boost = g_gear, p.pitch = rflight::clampd(aim + (in.up - in.down) * 45, -88, 88), p.steer = true;
    } else if (g_landing) p.land = true;
    else {
        p.f = in.y, p.s = -in.x;
        p.u = rflight::clampd(in.up - in.down + (std::fabs(aim) > 14 ? in.y * std::sin(aim * kD) * 1.5 : 0), -1, 1);
        p.steer = std::hypot(in.x, in.y) > .1;
    }
    if (g_aiming && !g_landing) p.steer = true;  // the body turns to what you burn
    const double yaw = camYaw + g_yawOff;
    p.face = yaw;
    p.jump = s.ground && g_landedAt < 0 && s.lift == 0;

    s.speed = g_o.speed / 100.;
    s.fl.tune.snap = g_o.snap / 100., s.fl.tune.loose = g_o.loose / 100., s.fl.tune.hover = g_o.hover / 100.;
    s.fl.tune.lean = g_o.lean / 100., s.fl.tune.wind = g_o.wind / 100., s.fl.tune.arms = g_o.arms / 100., s.fl.tune.boost = g_o.boostArms;
    const Vector3 was = toGame(s.pos);
    const int act = s.fl.act;
    const double hard = s.fl.hard;
    for (double left = dt; left > 1e-6;) {
        const double h = std::min(left, 1. / 60);
        s.step(h, p);
        p.jump = false;
        left -= h;
        if (s.impact > 0) impact();
    }
    if (s.fl.act == rflight::actBurst && act != rflight::actBurst) flightsound::play(flightsound::Whoosh, 1.f, .95f);
    if (s.fl.hard > .35 && hard <= .35) flightsound::play(flightsound::Whoosh, .6f, .8f);
    if (!s.ground) {
        { const perflog::Lap lap("  walls"); keepOutOfWalls(me, was); }
        // No ground there yet: not down through where it will be.
        if (s.floor < -9e4 && s.vel.y < 0 && s.pos.y < 40 && rflight::length(s.vel) > 150) s.pos.y = std::max(s.pos.y, double(was.z)), s.vel.y = 0;
        if (s.pos.y < s.floor) s.pos.y = s.floor;  // the ground rises under a level flight
        if (g_o.impacts) {
            Vector3 v = toGame(s.vel);
            const Vector3 at = toGame(s.pos);
            const perflog::Lap lap("  fly into");
            hero::flyInto(me, v3(at.x, at.y, at.z + g_stand), &v);
            s.vel = toSim(v);
        }
    }
    barrier(s, dt);
    if (g_landedAt >= 0 && g_overWater) return finish(false);  // into the water: swim

    g_weight = std::min(1.f, g_weight + dt / .14f);
    flightpose::carry(0, 0, 0);
    clothesWind(dt);
    { const perflog::Lap lap("  pose"); showBody(me, dt, g_weight); }
    { const perflog::Lap lap("  place"); placeBody(me, g_weight); }
    checkFacing(me, dt);
    if (g_broken) return stop();
    { const perflog::Lap lap("  camera"); camera(me, dt, yaw, pitch); }

    // On your feet: the game's own animation again once the landing has played, or sooner if you walk off.
    if (g_landedAt >= 0) {
        const double t = g_now - g_landedAt;
        const bool go = std::hypot(in.x, in.y) > .4;
        if (s.fl.act == rflight::actNone || (go && t > (g_heroLanded ? .8 : .3))) finish(true);
    }
}
}  // namespace

bool active() { return g_phase == Phase::Flying; }
bool busy() { return g_phase != Phase::Off; }
void aiming(bool on) { g_aiming = on; }
bool facing() { return g_faceOff < 40; }
bool view(Vector3* eye, Vector3* dir) {
    if (g_phase != Phase::Flying || g_cam < 0) return false;
    *eye = g_eye, *dir = g_dir;
    return true;
}

// What the first punch or take-off would have to wait for (Dev-gu, 2026-12-25: the game hitched there), done a few seconds after the
// game has loaded instead: the body's skeleton is found and measured, and then the rubble, a piece a frame.
void getReady(const Ped& me, bool can) {
    static double from = -1;
    static int done = 0;
    if (done > 1 || g_broken || g_phase != Phase::Off) return;
    if (!can) return void(from = -1);
    if (from < 0) from = g_now;
    if (g_now - from < 3 + done) return;
    if (done++) return flightfx::ready(game::coords(me));
    rfight::Rig r;
    const auto t0 = std::chrono::steady_clock::now();
    flightpose::rig(me, &r);
    util::log("riptide flight: ready before the first move, %.0f ms", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}
void tick(const Ped& me, double now, float dt, bool fly_, float stand, bool blocked) {
    g_now = now;
    hear();
    if (!g_broken) flightsound::ready();
    flightfx::settings().dustAmount = float(g_o.dust) / 100.f;
    dt = clampf(dt, 0.f, .06f);
    if (g_phase == Phase::Flying) return fly(me, dt, fly_, blocked);
    g_stand = stand;
    if (g_phase == Phase::Fading) {
        g_weight -= dt / .35f;
        if (g_weight <= 0.f || !game::exists(me) || !(me == g_me)) {
            flightpose::end();
            g_weight = 0.f, g_phase = Phase::Off;
        } else {
            rflight::Pilot p;
            if (g_sim.ground) g_sim.step(dt, p);
            const float e = g_weight * g_weight * (3.f - 2.f * g_weight);
            flightpose::carry(g_outTilt, g_outBank, g_outUp);
            showBody(me, dt, e);
        }
    }
    const bool can = game::exists(me) && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_DEAD(me);
    getReady(me, can);
    if (g_broken || !can || blocked || !fly_) return;
    begin(me, ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me) || PED::IS_PED_JUMPING(me));
}

void afterFrame(double now) {
    flightfx::tick(now);
    flightsound::g_volume = float(g_o.sound) / 100.f;
    if (g_phase != Phase::Off || now - g_audible < 1.5) {
        if (g_phase != Phase::Off) g_audible = now;
        const bool air = g_phase == Phase::Flying && !g_sim.ground;
        flightsound::wind(float(rflight::length(g_sim.vel)), float(g_sim.turn), air ? 1.f : 0.f, now);
    }
}

void reset() {
    if (g_phase != Phase::Off) stop();
    flightfx::clear();
}

std::string howToFly() {
    return "Take off: d-pad left, or Caps Lock. Move: W A S D or the left stick; sideways is a "
           "side cruise. Up and down: Space and Ctrl, or RT and LT. Boost: double-tap A as you fly (E on the keyboard), or hold the left stick in (Shift); you fly where you look. "
           "Faster: the same again, up to seven speeds and 2,000 mph. Hard turn: hold A or D (the stick all the way) while boosting. "
           "Land: d-pad left or Caps Lock again; from any height you come down lightly on your toes. Fly into the ground and you slam into it. "
           "Grab a plane, helicopter, boat, car or truck: X as you look at one; then X to hit it, hold X to burn it, Space or A to jump off. "
           "Swing: Y (Z) as you look at a vehicle or a person, Y again to swing, Y once more to throw, at what the ring is on or where you look; Space or A lets go. "
           "Hold Y (Z) at a vehicle and you lift it over your head instead: fly or walk with it, Y or X throws it, Space or A lets go. "
           "People: X lands in front of them, takes them up and swats the head off; hold Y (Z) and you pull them apart in the air; hold B (G) and you drive them into the ground. Burst Through a vehicle: A once (V). Hammer: B (G).";
}

int buildMenu(int* landForce) {
    const int id = ui::create("Flight", "hero_flight"), tuneM = ui::create("Flight Tuning", "hero_flight"), movesM = ui::create("Flight Moves", "hero_flight");
    flightfx::Settings& fx = flightfx::settings();
    ui::get(id)
        .toggle("Flight", hero::flightOn(), "Press Fly (d-pad left / Caps Lock, or your own button from Hotkeys) to take off, and again to land.")
        .info("Status", "Riptide Motion poses your character's own skeleton, which needs the game version it was made for.",
              [] { return std::string(g_broken ? "not on this game version" : g_phase == Phase::Flying ? "flying" : flightpose::running() ? "ready" : "ready to try"); })
        .link("Moves and Controls", movesM, "Every move, and how to do it.")
        .link("Hotkeys", shkeys::menu(), "Your own keys and controller buttons for flight, fighting and the laser eyes.").markNew("1.21.2")
        .link("Tuning", tuneM, "Boost arms, quickness, looseness, hover movement, lean, wind and how far out the arms are: the same sliders as in the app.")
        .integer("Speed", &g_o.speed, 50, 300, 10, "%d%%", "100%: as in the app. Cruise 47 km/h, boost 173, then 288, 432, 594, 1,008, 1,609 (1,000 mph) and 3,218 km/h (2,000 mph), the most there is.")
        .toggle("Hard Turns", &g_o.hardTurns, "Holding a full left or right while boosting tightens into a hard turn, up on your edge.")
        .toggle("Grab Vehicles", &planeride::on(), "X as you fly locks on to the plane, helicopter, boat, car or truck you look at: you fly up and hold on to it. Then every X is a blow until it blows up, holding X burns it with your laser eyes, and Space or A jumps off.")
        .toggle("Grab People", &planeride::people(), "X at somebody as you fly: down in front of them, up with a hand on their shoulder, and your right arm takes the head off. Y: up with them by the feet, to swing round and throw. Hold Y: you pull them apart. Hold B: you drive them into the ground.").markNew("1.25.0")
        .toggle("Swing, Burst Through, Hammer", &planeride::moves(), "Y grabs the vehicle you look at by its end: Y again swings it round, and once more throws it at what the laser eyes' lock is on. Hold Y: he lifts it over his head, flies or walks with it, and Y again throws it. A once goes straight through it, B hammers it down.").markNew("1.23.0")
        .toggle("Target Ring", &planeride::ringOn(), "As you fly, the ring is always round what your next X, Y, A or B will take: the vehicle or person nearest to the middle of the picture.").markNew("1.24.0")
        .toggle("Sonic Boom", &fx.boom, "Break the sound barrier and a cone of cloud bursts open round you, with the boom that goes with it.").markNew("1.24.0")
        .toggle("Dust", &fx.dust, "Dust rolls out from under you as you slam into the ground; the harder you hit, the more.")
        .integer("Dust Amount", &g_o.dust, 25, 200, 25, "%d%%", "How thick the dust is. 100%: as in the app.")
        .toggle("Ground Cracks", &fx.cracks, "Slamming into the ground cracks it for 12 seconds.")
        .list("Crack Look", &fx.crackLook, {"Dark Cracks", "Sharp Lines", "Shards Only"}, "The cracks are marks the game itself puts on the ground. Sharp Lines are thinner and cleaner, but shine in bright sun.")
        .toggle("Broken Ground", &fx.rubble, "Pieces of the ground are pushed up along the cracks.")
        .integer("Flight Sounds", &g_o.sound, 0, 200, 10, "%d%%", "Wind, boosts, take-offs and landings.", [] { tell(); })
        .toggle("Landing Shake", &g_o.shake, "The camera shakes as you hit the ground hard.")
        .toggle("Ground Slam Shockwave", &g_o.shockwave, "Flying into the ground throws people and cars round you.")
        .integer("Shockwave Strength", landForce, 0, 400, 25, "%d%%", "How hard the ground slam throws things.")
        .toggle("Fly Into Things", &g_o.impacts, "Fly into people and cars at speed and they're thrown.")
        .toggle("Can't Be Hurt While Flying", &g_o.safe, "Nothing hurts you in the air.")
        .toggle("Camera Tilts In Turns", &g_o.camTilt, "The camera tips a little as you bank.")
        .integer("Camera Distance", &g_o.camDist, 50, 250, 10, "%d%%", "How far behind you the camera follows.")
        .toggle("Controller Rumble", &g_o.rumble, "Ground slams and speeding up can be felt.")
        .action("Restore Defaults", "Everything on this page and Tuning as in the app.", [landForce] {
            g_o = kDefaults, *landForce = 100;
            flightfx::settings() = flightfx::Settings{};
            tell();
            ui::refresh();
            util::notify("Flight settings restored");
        });
    ui::get(tuneM)
        .toggle("Linked to the App", &g_o.linked, "Tuning changed in the Riptide Motion app shows here within two seconds, and what you change here shows in "
                "the app.", [] { g_seen = FILETIME{}, g_nextLook = 0; })
        .info("App", "The Riptide Motion Files folder on your desktop.", [] {
            return std::string(!g_o.linked ? "off" : !g_notes.empty() ? "linked" : "not found on the desktop"); })
        .list("Boost Arms", &g_o.boostArms, {"Arms by Your Sides", "Right Fist Forward", "Left Fist Forward", "Both Fists Forward"}, "How you hold your arms while "
              "boosting, however fast. The other three bring both fists forward from the second speed.", [] { tell(); })
        .integer("Quickness", &g_o.snap, 50, 180, 5, "%d%%", "How quickly the body follows into a new pose.", [] { tell(); })
        .integer("Looseness", &g_o.loose, 0, 200, 5, "%d%%", "How much arms and legs swing past before they settle.", [] { tell(); })
        .integer("Hover Movement", &g_o.hover, 0, 250, 5, "%d%%", "How much you float about while hovering.", [] { tell(); })
        .integer("Lean When Cruising", &g_o.lean, 0, 250, 5, "%d%%", "How far you lean into flying without boost.", [] { tell(); })
        .integer("Arms Out", &g_o.arms, 0, 250, 5, "%d%%", "How far the arms are held out from the body.", [] { tell(); })
        .integer("Wind on Clothes", &g_o.clothes, 0, 200, 5, "%d%%", "How hard the wind pulls at clothes and hair as you fly.")
        .integer("Wind on the Legs", &g_o.wind, 0, 300, 5, "%d%%", "How much the wind moves your legs at speed.", [] { tell(); });
    ui::get(movesM)
        .info("Take Off", "Crouch, push, launch. Pressed in the air, you launch from there.", [] { return shkeys::text(shkeys::Fly); })
        .info("Hover", "Let go of everything.", [] { return std::string("let go"); })
        .info("Cruise", "Upright, leaning into it. Look up or down and you climb or sink as you go.", [] { return std::string("W / Left Stick"); })
        .info("Side Cruise", "Glide left or right while you face ahead; the far arm balances.", [] { return std::string("A D / Left Stick"); })
        .info("Back", "Fly backwards.", [] { return std::string("S / Left Stick"); })
        .info("Up and Down", "Climb and sink slowly.", [] { return shkeys::text(shkeys::Up) + ", " + shkeys::text(shkeys::Down); })
        .info("Boost", "Coil up, then long and straight, arms by your sides. You fly where you look: straight up, or head first down.", [] { return shkeys::text(shkeys::Speed) + ", hold " + shkeys::text(shkeys::Boost); })
        .info("Faster", "The same again while boosting: seven speeds, up to 2,000 mph (3,218 km/h).", [] { return shkeys::text(shkeys::Speed); })
        .info("Banked Turn", "Turn while boosting: a little left or right.", [] { return std::string("Tap A D / Stick a little"); })
        .info("Hard Turn", "Up on your edge, arms in, the inside knee tucked.", [] { return std::string("Hold A D / Stick all the way"); })
        .info("Hard Stop", "Let go of the boost: legs swing through, arms open.", [] { return std::string("let go of boost"); })
        .info("Grab a Plane", "Look at a plane or helicopter and press X: you fly up, grab it next to the cockpit and hold on. Fighters from on top, airliners by the nose.", [] { return shkeys::text(shkeys::Grab); })
        .info("Grab a Car or Boat", "The same as you fly past one. From the front you land on the hood, from behind on the roof. A car brakes under you, a boat keeps going.", [] { return shkeys::text(shkeys::Grab); })
        .info("Hit It", "Every press is another blow; after one to five of them it blows up, and you ride it down.", [] { return shkeys::text(shkeys::Grab); })
        .info("Burn It", "Your laser eyes at the cockpit until it blows up.", [] { return "Hold " + shkeys::text(shkeys::Grab); })
        .info("Jump Off", "Off it and flying again. Just before a plane hits the ground you do that by yourself.", [] { return shkeys::text(shkeys::LetGo); })
        .info("Swing", "Up behind a vehicle, hands on its end, and it stops in the air. Again: round it goes, and you with it. Once more: it flies at what the ring is on, or where you look. The stick takes you along while you hold it.", [] { return shkeys::text(shkeys::Swing); })
        .info("Lift", "Hold the Swing button as you look at a vehicle: on the ground you tear it up by its side and catch it over your head, in the air you meet it from below. Then fly with it, or come down and walk with it. Swing or Grab throws it, Let Go drops it; standing, it puts it down.", [] { return "Hold " + shkeys::text(shkeys::Swing); }).markNew("1.24.0")
        .info("Swing a Person", "The same with somebody on the ground: both ankles, up into the air, swung round and thrown.", [] { return shkeys::text(shkeys::Swing); })
        .info("Shoulder Grab", "Look at somebody: you land in front of them, take them up by the shoulder and swat the head off.", [] { return shkeys::text(shkeys::Grab); })
        .info("Pull Apart", "Look at somebody and hold it: both wrists, up into the air, a foot against them, and the arms come off.", [] { return "Hold " + shkeys::text(shkeys::Swing); }).markNew("1.25.0")
        .info("Into the Ground", "Look at somebody and hold it: up with them, let go at the top, and both fists drive them down into the street.", [] { return "Hold " + shkeys::text(shkeys::Hammer); }).markNew("1.25.0")
        .info("Burst Through", "Forearms crossed, straight through a vehicle and out on the other side.", [] { return shkeys::text(shkeys::Through); })
        .info("Hammer", "Above a vehicle, both fists together, and it goes straight down.", [] { return shkeys::text(shkeys::Hammer); })
        .info("Light Landing", "From any height: down slowly, toes first. Quiet, so nobody notices.", [] { return shkeys::text(shkeys::Fly); })
        .info("Ground Slam", "Boost straight into the ground: fist down, cracks in the ground, look up, stand.", [] { return std::string("Boost into the ground"); });
    return id;
}

void labState() {
    util::log("lab: riptide flight: phase %d broken %d weight %.2f pos %.1f %.1f %.1f vel %.1f %.1f %.1f yaw %.0f tilt %.0f bank %.0f floor %.2f water %d gear %d low %.2f hips %.2f / %.2f",
              int(g_phase), int(g_broken), g_weight, g_put.x, g_put.y, g_put.z, -g_sim.vel.x, g_sim.vel.z, g_sim.vel.y, g_sim.yaw / kD, g_sim.fl.tilt, g_sim.fl.bank,
              g_sim.floor, int(g_overWater), g_gear, g_fit.low, g_fit.hipHeight, g_fit.hips.z);
}
#ifdef KEROSENE_LAB
void labLookAt(Vector3 at) { g_labAt = at, g_labLook = true; }
void labLookEnd() { g_labPitch = 9; }
#endif
}  // namespace rfly
