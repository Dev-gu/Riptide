// Riptide - Superhero (1.19.0): Superman flight and Heat Vision (laser eyes).
//
// Flight. Double-tap Jump (Space / A) to take off, or press the Fly key. Then you go where the camera looks:
// W / S (left stick) forward and back, A / D sideways, Space / Ctrl (RT / LT) up and down, Shift (L3) boost. You
// hover when you let go, and you land by flying down to the ground (a fast dive lands with a superhero landing that
// throws everything round you) or with the Fly key.
//
// How (on calls proven in this game build):
//  * The body is flown by position, as No Clip flies it (noclip.cpp): held frozen, put where it should be every frame.
//    A speed set on a body in the air is mostly taken away by the game's fall (hulk.cpp's notes, 2026-12-14), so a
//    velocity can't carry it. Unlike No Clip it keeps its collision: a ray ahead stops you at walls and the ground.
//  * The look: the game has no single-clip animation call in this build (animations.cpp), so the poses are made from
//    the character's own bones. ViceHook 0.20 and newer turn a ped's bones on top of whatever the game plays
//    (pedBoneRotationSet); Riptide blends its own poses (hover, flight, boost, take-off, landing) bone by bone, every
//    frame. The poses are in Riptide\flight_poses.ini (written on first use) so they can be tuned without a build.
//    Without that ViceHook the flight works the same with the game's own standing pose.
//  * The body leans into the flight by its rotation (frozen, a ped takes SET_ENTITY_ROTATION's pitch).
//  * Running into people and cars at speed throws them, harder the faster you go (Hulk Mode's throw).
//
// Heat Vision. Hold its key: two red beams from your eyes to what the camera looks at, burning people, setting fires
// and blowing up cars that are held in the beam. Works on foot and in flight.
#include "kerosene.h"
#include "persist.h"
#include "superhuman.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace hero {
namespace {
constexpr uint64_t kTaskKnockedOut = 0xF5B6A5D706FBD80Full;   // (ped, float, BOOL permanently), as in hulk.cpp
constexpr uint64_t kActivatePhysics = 0x0F1DF8CF8EFCEE52ull;  // (entity)
constexpr uint64_t kSetEntityDynamic = 0x09931CBB0403BB8Cull; // (entity, BOOL)

// ---- settings -------------------------------------------------------------------------------------------------
struct Opts {
    bool flight = true;        // the Fly key and double jump take off
    bool doubleJump = true;    // jump, then Jump again in the air, takes off
    bool poses = true;         // Riptide's own flying poses (needs ViceHook's bone calls)
    bool lean = true;          // the body leans into the flight
    bool impacts = true;       // flying into people and cars throws them
    bool wallWalk = true;      // flying into a wall stands you on it: walk up, down and along it
    bool speedTiers = true;    // double-tap Jump while boosting: faster each time
    bool heroLanding = true;   // a fast dive to the ground lands with a superhero landing and a shockwave
    bool invincible = true;    // nothing hurts you while you fly
    bool chaseCam = true;      // Riptide's flight camera: behind and above you (the game's sits at your feet when you lie flat)
    int camDist = 100;         // % the flight camera's distance
    bool heat = true;          // Heat Vision
    bool heatFire = true;      // the beams set fires
    bool heatExplode = true;   // a car held in the beam blows up
    int speed = 30;            // m/s cruise
    int boost = 4;             // times the cruise speed
    int accel = 100;           // % how quickly the speed builds and fades
    int landForce = 100;       // % the superhero landing's shockwave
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
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
float toRad(float v) { return game::rotIsDegrees() ? v * 0.01745329252f : v; }
float fromDeg(float deg) { return game::rotIsDegrees() ? deg : deg * 0.01745329252f; }

// ---- bones (ViceHook 0.20+) ------------------------------------------------------------------------------------
// GTA VI's bone tags: (ElfHash of the upper-case name % 0xFE8F) + 0x170 (ViceHook's main.h; SKEL_HEAD is 21030,
// the head bone seen in Superhuman's punch logs).
int boneTag(const std::string& name) {
    uint32_t h = 0;
    for (char c : name) {
        h = (h << 4) + uint8_t(std::toupper(uint8_t(c)));
        const uint32_t g = h & 0xF0000000u;
        if (g) h ^= g >> 24;
        h &= ~g;
    }
    return int(h % 0xFE8Fu) + 0x170;
}

struct BoneApi {
    BOOL (*set)(Ped, int, float, float, float) = nullptr;
    void (*clear)(Ped, int) = nullptr;
    bool looked = false;
};
BoneApi& bones() {
    static BoneApi a;
    if (!a.looked) {
        a.looked = true;
        if (HMODULE vh = GetModuleHandleW(L"ViceHook.dll")) {
            a.set = reinterpret_cast<BOOL (*)(Ped, int, float, float, float)>(reinterpret_cast<void*>(GetProcAddress(vh, "pedBoneRotationSet")));
            a.clear = reinterpret_cast<void (*)(Ped, int)>(reinterpret_cast<void*>(GetProcAddress(vh, "pedBoneRotationClear")));
        }
        util::log("hero: ViceHook's bone calls %s", a.set && a.clear ? "found: Riptide's flying poses are on"
                                                                     : "missing (ViceHook older than 0.20): the game's own pose is used");
    }
    return a;
}
bool bonesOk() { const BoneApi& a = bones(); return a.set && a.clear; }

// A pose: bone name -> turn (degrees about the bone's own X, Y, Z, after the game's animation).
struct Turn { float x = 0, y = 0, z = 0; };
using Pose = std::map<std::string, Turn>;
// 1.19.1 (the owner: "not natural"): more poses, so each part of a flight has its own: rising straight up, diving head
// first, the shoulder-first smash into a car, a light touchdown, and standing on a wall.
enum PoseId { pHover, pFly, pBoost, pTakeoff, pLand, pRise, pDive, pSmash, pTouch, pWall, pCount };
const char* const kPoseNames[pCount] = {"hover", "fly", "boost", "takeoff", "land", "rise", "dive", "smash", "touch", "wall"};
Pose g_pose[pCount];
float g_tilt[pCount] = {0.f, 82.f, 88.f, 10.f, 0.f, 0.f, 90.f, 84.f, 0.f, 0.f};  // how far forward the body leans (degrees)
float g_drop[pCount] = {0.f, 0.f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f, 0.12f, 0.f};    // how far (m) the body sinks (crouches)
constexpr int kPosesVersion = 4;  // flight_poses.ini older than this is replaced by the new defaults (the old one kept)

// The defaults (tuned in game where noted in flight_poses.ini). The arms and legs are turned about each bone's own
// axes, which for GTA VI's skeleton are: X along the bone, Y and Z across it.
const char* const kDefaultPoses =
    "# Riptide's flying poses. Each line: pose.BONE = X, Y, Z  (degrees about the bone's own axes, on top of the\n"
    "# game's animation). Poses: hover, fly, boost, takeoff, land, rise, dive, smash, touch, wall. pose.tilt = how far the\n"
    "# body leans forward, pose.drop = how far (m) the body sinks (a crouch). Riptide adds small movements of its own on\n"
    "# top (breathing, legs that sway, a walk on walls).\n"
    "# Axes found in game (2026-12-21): Z+ bends a limb forward (arm raised to the front, hip up, spine and head forward),\n"
    "# a knee bends with CALF Z negative; Y+ swings an arm toward the body's left. Delete this file to get the defaults back.\n"
    "version = 3\n"
    "hover.tilt = 0\n"
    "hover.SKEL_SPINE0 = 0, 0, -4\n"
    "hover.SKEL_R_UPPERARM = 0, -10, 8\n"
    "hover.SKEL_L_UPPERARM = 0, 10, 4\n"
    "hover.SKEL_R_THIGH = 0, 5, 24\n"
    "hover.SKEL_R_FOOT = 0, 0, -30\n"
    "hover.SKEL_L_FOOT = 0, 0, -30\n"
    "hover.SKEL_L_THIGH = 0, -5, 6\n"
    "hover.SKEL_R_CALF = 0, 0, -48\n"
    "hover.SKEL_L_CALF = 0, 0, -14\n"
    "fly.tilt = 82\n"
    "fly.SKEL_R_UPPERARM = 0, -4, 162\n"
    "fly.SKEL_L_UPPERARM = 0, 14, -4\n"
    "fly.SKEL_HEAD = 0, 0, -70\n"
    "fly.SKEL_SPINE0 = 0, 0, -10\n"
    "fly.SKEL_SPINE2 = 0, 0, -6\n"
    "fly.SKEL_R_THIGH = 0, 5, -6\n"
    "fly.SKEL_L_THIGH = 0, -5, -2\n"
    "fly.SKEL_R_CALF = 0, 0, -10\n"
    "fly.SKEL_L_CALF = 0, 0, -26\n"
    "boost.tilt = 88\n"
    "boost.SKEL_R_UPPERARM = 0, -12, 168\n"
    "boost.SKEL_L_UPPERARM = 0, 12, 168\n"
    "boost.SKEL_HEAD = 0, 0, -42\n"
    "boost.SKEL_SPINE0 = 0, 0, -6\n"
    "boost.SKEL_R_THIGH = 0, 5, -4\n"
    "boost.SKEL_L_THIGH = 0, -5, -4\n"
    "boost.SKEL_R_CALF = 0, 0, -4\n"
    "boost.SKEL_L_CALF = 0, 0, -8\n"
    "takeoff.tilt = 6\n"
    "takeoff.SKEL_R_UPPERARM = 0, 8, 168\n"
    "takeoff.SKEL_L_UPPERARM = 0, 10, -18\n"
    "takeoff.SKEL_HEAD = 0, 0, -22\n"
    "takeoff.SKEL_SPINE0 = 0, 0, -6\n"
    "takeoff.SKEL_L_THIGH = 0, 0, 50\n"
    "takeoff.SKEL_L_CALF = 0, 0, -80\n"
    "takeoff.SKEL_R_CALF = 0, 0, -6\n"
    "rise.tilt = 0\n"
    "rise.SKEL_R_UPPERARM = 0, 6, 170\n"
    "rise.SKEL_L_UPPERARM = 0, 12, -10\n"
    "rise.SKEL_HEAD = 0, 0, -18\n"
    "rise.SKEL_SPINE0 = 0, 0, -6\n"
    "rise.SKEL_R_THIGH = 0, 5, -3\n"
    "rise.SKEL_L_THIGH = 0, -5, 8\n"
    "rise.SKEL_R_CALF = 0, 0, -4\n"
    "rise.SKEL_L_CALF = 0, 0, -22\n"
    "dive.tilt = 90\n"
    "dive.SKEL_R_UPPERARM = 0, -12, 160\n"
    "dive.SKEL_L_UPPERARM = 0, 12, 160\n"
    "dive.SKEL_SPINE0 = 0, 0, 14\n"
    "dive.SKEL_SPINE2 = 0, 0, 10\n"
    "dive.SKEL_HEAD = 0, 0, -10\n"
    "dive.SKEL_R_THIGH = 0, 5, -6\n"
    "dive.SKEL_L_THIGH = 0, -5, -6\n"
    "dive.SKEL_R_CALF = 0, 0, -6\n"
    "dive.SKEL_L_CALF = 0, 0, -16\n"
    "smash.tilt = 84\n"
    "smash.SKEL_R_UPPERARM = 0, -35, 125\n"
    "smash.SKEL_L_UPPERARM = 0, 35, 118\n"
    "smash.SKEL_HEAD = 0, 0, 8\n"
    "smash.SKEL_SPINE0 = 0, 0, 14\n"
    "smash.SKEL_R_THIGH = 0, 0, 20\n"
    "smash.SKEL_L_THIGH = 0, 0, 6\n"
    "smash.SKEL_R_CALF = 0, 0, -50\n"
    "smash.SKEL_L_CALF = 0, 0, -20\n"
    "touch.tilt = 0\n"
    "touch.drop = 0.12\n"
    "touch.SKEL_SPINE0 = 0, 0, 8\n"
    "touch.SKEL_R_UPPERARM = 0, -16, 10\n"
    "touch.SKEL_L_UPPERARM = 0, 16, 10\n"
    "touch.SKEL_R_THIGH = 0, 0, 22\n"
    "touch.SKEL_L_THIGH = 0, 0, 22\n"
    "touch.SKEL_R_CALF = 0, 0, -40\n"
    "touch.SKEL_L_CALF = 0, 0, -40\n"
    "wall.tilt = 0\n"
    "wall.SKEL_R_UPPERARM = 0, -8, 4\n"
    "wall.SKEL_L_UPPERARM = 0, 8, 4\n"
    "fly.SKEL_R_FOOT = 0, 0, -40\n"
    "fly.SKEL_L_FOOT = 0, 0, -40\n"
    "boost.SKEL_R_FOOT = 0, 0, -40\n"
    "boost.SKEL_L_FOOT = 0, 0, -40\n"
    "rise.SKEL_R_FOOT = 0, 0, -40\n"
    "rise.SKEL_L_FOOT = 0, 0, -40\n"
    "dive.SKEL_R_FOOT = 0, 0, -40\n"
    "dive.SKEL_L_FOOT = 0, 0, -40\n"
    "smash.SKEL_R_FOOT = 0, 0, -30\n"
    "smash.SKEL_L_FOOT = 0, 0, -30\n"
    "takeoff.SKEL_R_FOOT = 0, 0, -35\n"
    "land.tilt = 0\n"
    "land.drop = 0.5\n"
    "land.SKEL_SPINE0 = 0, 0, 28\n"
    "land.SKEL_HEAD = 0, 0, -30\n"
    "land.SKEL_R_UPPERARM = 0, 0, 48\n"
    "land.SKEL_L_UPPERARM = 0, 45, -35\n"
    "land.SKEL_R_THIGH = 0, 0, 5\n"
    "land.SKEL_R_CALF = 0, 0, -115\n"
    "land.SKEL_L_THIGH = 0, 0, 95\n"
    "land.SKEL_L_CALF = 0, 0, -95\n";

std::wstring posesPath() { return util::dataDir() + L"flight_poses.ini"; }

int g_posesFileVersion = 1;
void parsePoses(const std::string& text) {
    for (Pose& p : g_pose) p.clear();
    std::istringstream in(text);
    std::string line;
    g_posesFileVersion = 1;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.rfind("version", 0) == 0 && line.find('=') != std::string::npos) {
            g_posesFileVersion = atoi(line.c_str() + line.find('=') + 1);
            continue;
        }
        const size_t eq = line.find('='), dot = line.find('.');
        if (eq == std::string::npos || dot == std::string::npos || dot > eq) continue;
        auto trim = [](std::string s) {
            while (!s.empty() && std::isspace(uint8_t(s.back()))) s.pop_back();
            size_t i = 0;
            while (i < s.size() && std::isspace(uint8_t(s[i]))) ++i;
            return s.substr(i);
        };
        const std::string pose = util::lower(trim(line.substr(0, dot))), bone = trim(line.substr(dot + 1, eq - dot - 1));
        int id = -1;
        for (int i = 0; i < pCount; ++i)
            if (pose == kPoseNames[i]) id = i;
        if (id < 0 || bone.empty()) continue;
        const std::string val = line.substr(eq + 1);
        if (util::lower(bone) == "drop") {
            g_drop[id] = clampf(float(atof(val.c_str())), 0.f, 1.2f);
            continue;
        }
        if (util::lower(bone) == "tilt") {
            g_tilt[id] = clampf(float(atof(val.c_str())), -30.f, 100.f);
            continue;
        }
        Turn t;
        if (sscanf(val.c_str(), " %f , %f , %f", &t.x, &t.y, &t.z) < 3) continue;
        g_pose[id][bone] = t;
    }
}

void loadPoses(bool fresh) {
    std::string text;
    {
        std::ifstream f(posesPath(), std::ios::binary);
        if (f && !fresh) text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    if (text.empty()) {
        text = kDefaultPoses;
        std::ofstream o(posesPath(), std::ios::binary | std::ios::trunc);
        o << text;
    }
    parsePoses(text);
    if (g_posesFileVersion < kPosesVersion) {  // an older file: the new poses, the old file kept beside them
        CopyFileW(posesPath().c_str(), (util::dataDir() + L"flight_poses.old.ini").c_str(), FALSE);
        std::ofstream o(posesPath(), std::ios::binary | std::ios::trunc);
        o << kDefaultPoses;
        parsePoses(kDefaultPoses);
        util::log("hero: flight_poses.ini was an older one: new poses written (the old file is flight_poses.old.ini)");
    }
    util::log("hero: flying poses loaded (%zu hover, %zu fly, %zu boost, %zu take-off, %zu landing bones)", g_pose[pHover].size(),
              g_pose[pFly].size(), g_pose[pBoost].size(), g_pose[pTakeoff].size(), g_pose[pLand].size());
}

// The bones Riptide turned on this ped, to give back exactly those.
Ped g_posed;
std::map<int, Turn> g_applied;
float g_weight[pCount] = {};  // how much of each pose shows now (eased)
std::map<std::string, Turn> g_life;  // small movements added on top each frame (breathing, swaying legs, the wall walk)
bool g_labHold = false;
bool g_labSteer = false;      // lab: fly toward a set heading and pitch instead of the camera's
float g_labYaw = 0.f, g_labPitch = 0.f;  // degrees      // lab: a pose held on (pose / posefly) until unfly or clear
bool g_release = false;       // flight over: the poses fade out on foot instead of snapping back
float g_speedNow = 0.f;       // flight speed this frame (m/s), for the animation's wind
// 1.19.0: these poses are whole-body animations (flightpose.cpp, flight_anims.ini) when the pose stage runs; the
// bone turns of flight_poses.ini are the fallback. Hover, take-off, landings and the wall stay bone turns.
const int kAnimPoses[] = {pFly, pBoost, pRise, pDive, pSmash};
bool isAnimPose(int i) {
    for (int a : kAnimPoses) if (a == i) return true;
    return false;
}

void clearPose() {
    if (g_posed.valid() && bonesOk() && game::exists(g_posed))
        for (const auto& [tag, t] : g_applied) bones().clear(g_posed, tag);
    g_applied.clear();
    g_posed = Ped{};
    for (float& w : g_weight) w = 0.f;
    g_life.clear();
    g_release = false;
    flightpose::end();
}

// Blends the poses by g_weight and puts the result on the ped (only the bones that changed).
void applyPose(const Ped& me) {
    if (!g_o.poses || !bonesOk()) {
        if (!g_applied.empty()) clearPose();
        flightpose::end();
        return;
    }
    if (g_posed.valid() && g_posed != me) clearPose();
    g_posed = me;
    // the whole-body animation takes the flying poses
    std::vector<std::pair<std::string, float>> anim;
    float master = 0.f;
    for (int i : kAnimPoses)
        if (g_weight[i] > 0.001f && flightpose::known(kPoseNames[i])) anim.push_back({kPoseNames[i], g_weight[i]}), master += g_weight[i];
    flightpose::mix(me, anim, master, g_speedNow);
    const bool animOn = master > 0.001f && flightpose::running();
    const float lifeShare = animOn ? std::max(0.f, 1.f - master) : 1.f;
    std::map<int, Turn> want;
    for (int i = 0; i < pCount; ++i) {
        if (g_weight[i] < 0.001f) continue;
        if (animOn && isAnimPose(i) && flightpose::known(kPoseNames[i])) continue;
        for (const auto& [name, t] : g_pose[i]) {
            Turn& w = want[boneTag(name)];
            w.x += t.x * g_weight[i], w.y += t.y * g_weight[i], w.z += t.z * g_weight[i];
        }
    }
    for (const auto& [name, t] : g_life) {
        Turn& w = want[boneTag(name)];
        w.x += t.x * lifeShare, w.y += t.y * lifeShare, w.z += t.z * lifeShare;
    }
    for (const auto& [tag, t] : want) {
        auto it = g_applied.find(tag);
        if (it != g_applied.end() && std::fabs(it->second.x - t.x) < 0.2f && std::fabs(it->second.y - t.y) < 0.2f &&
            std::fabs(it->second.z - t.z) < 0.2f)
            continue;
        if (bones().set(me, tag, t.x, t.y, t.z)) g_applied[tag] = t;
    }
    for (auto it = g_applied.begin(); it != g_applied.end();) {  // a bone no pose turns any more goes back
        if (!want.count(it->first)) {
            bones().clear(me, it->first);
            it = g_applied.erase(it);
        } else {
            ++it;
        }
    }
}

// Eases every pose's weight toward `target` (1 for the one wanted, 0 for the rest).
void easePoses(int target, float dt, float rate) {  // target -1: every pose fades out
    const float k = 1.f - std::exp(-rate * dt);
    for (int i = 0; i < pCount; ++i) g_weight[i] = lerp(g_weight[i], i == target ? 1.f : 0.f, k);
}
float dropNow() {
    float d = 0.f;
    for (int i = 0; i < pCount; ++i) d += g_drop[i] * g_weight[i];
    return g_o.poses && bonesOk() ? d : 0.f;
}
float tiltNow() {
    float t = 0.f, sum = 0.f;
    for (int i = 0; i < pCount; ++i) t += g_tilt[i] * g_weight[i], sum += g_weight[i];
    return sum > 0.01f ? t / std::max(1.f, sum) : 0.f;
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

// ---- flight ----------------------------------------------------------------------------------------------------
enum class Phase { Off, Takeoff, Flying, Landing };
Phase g_phase = Phase::Off;
Ped g_me;
Vector3 g_pos{}, g_vel{};       // where we hold the body, and the flight's speed (m/s)
double g_phaseAt = 0;
float g_yaw = 0.f;               // radians, the way the body faces
float g_takeoffFromZ = 0.f;
bool g_boosting = false;
std::string g_last;
double g_lastJumpTap = 0;
bool g_jumpWas = false;
float g_standAbove = 1.0f;       // the game's "height above ground" while standing (about 1 m for a person)
int g_wallHits = 0;
bool g_tiltLogged = false;
float g_leanNow = 0.f;
int g_tier = 0;                  // double-tapping Jump while boosting: each tap pair faster (0..4)
double g_tierTapAt = -10, g_tierAt = -10;
bool g_tierJumpWas = false;
float g_smash = 0.f;             // 0..1: tucking a shoulder in to hit the car ahead
double g_smashUntil = 0;
bool g_wallOn = false;           // standing on a wall (Wall Walk)
Vector3 g_wallN{};               // the wall's outward normal
float g_walkPhase = 0.f;
Vector3 g_lastHitN{0, 0, 1};     // the surface the last sweep stopped at
bool g_groundHit = false;        // coming down, something below stopped the body last frame
Vector3 g_hitVel{};              // the speed just before it did           // the lean shown last frame (degrees)

float stick(SHORT v) {
    const float f = float(v) / 32767.f;
    return std::fabs(f) < 0.18f ? 0.f : f;
}

void hold(const Ped& me) {
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    if (g_o.invincible) superhuman::guardFor(0.6);
}

void startFlight(const Ped& me, bool fromGround) {
    if (!game::exists(me) || !PED::IS_PED_ON_FOOT(me) || ENTITY::IS_ENTITY_DEAD(me)) return;
    g_me = me;
    g_pos = game::coords(me);
    g_vel = v3(0, 0, 0);
    const Vector3 cam = CAM::GET_GAMEPLAY_CAM_ROT(2);
    g_yaw = toRad(cam.z);
    g_phase = fromGround ? Phase::Takeoff : Phase::Flying;
    g_phaseAt = g_now;
    g_takeoffFromZ = g_pos.z;
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
    PED::SET_PED_CAN_RAGDOLL(me, FALSE);
    hold(me);
    g_last = fromGround ? "Took off" : "Flying";
    util::log("hero: %s at %.1f %.1f %.1f (poses %s)", fromGround ? "take-off" : "flight from the air", g_pos.x, g_pos.y, g_pos.z,
              g_o.poses && bonesOk() ? "on" : "off");
}

void flightCam(const Ped& me, float dt, float speed, bool on);
// Back on your feet: unfrozen, upright, the poses given back. `landed`: on the ground (else dropped mid-air).
void endFlight(bool landed) {
    const Ped me = g_me;
    g_phase = Phase::Off;
    g_vel = v3(0, 0, 0);
    g_leanNow = 0.f;
    if (game::exists(me)) {
        ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
        ENTITY::SET_ENTITY_ROTATION(me, v3(0, 0, fromDeg(g_yaw * 57.2957795f)), 2, FALSE);
        ENTITY::SET_ENTITY_HEADING(me, g_yaw);
        PED::SET_PED_CAN_RAGDOLL(me, TRUE);
        if (!landed) superhuman::guardFor(6.0);  // dropped from the sky: lands unhurt
        ENTITY::SET_ENTITY_VELOCITY(me, v3(0, 0, 0));
    }
    // The bones fade back to the game's own animation over a moment (snapping them back looked like the limbs
    // teleported, the owner 2026-12-21).
    g_life.clear();
    g_release = landed && !g_applied.empty();
    if (!g_release) clearPose();
    g_tier = 0;
    g_wallOn = false;
    flightCam(me, 0.f, 0.f, false);
    g_me = Ped{};
}

// The superhero landing: a crouch on one knee for a moment, everything round you thrown out.
void heroLanding(const Ped& me, float speed) {
    g_phase = Phase::Landing;
    g_phaseAt = g_now;
    if (!g_o.heroLanding) return;
    const Vector3 at = game::coords(me);
    const Vector3 ground = v3(at.x, at.y, at.z - g_standAbove);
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

// The flight camera: lying flat, the body's legs reach back into the game's camera (tested 2026-12-21: the feet were
// all it showed), so while flying a camera of Riptide's own follows behind and above, looking where the game's camera
// looks. The game's camera still turns with the mouse and the right stick underneath (as Free Cam uses it), so steering
// is the same. It pulls back and widens with speed, and stops short of walls.
int g_cam = -1;
Vector3 g_camOff{};  // the camera's place relative to the body (smoothed: the camera keeps up at any speed)
float g_camFov = 60.f;
void flightCam(const Ped& me, float dt, float speed, bool on) {
    if (!on) {
        if (g_cam >= 0) {
            CAM::SET_CAM_ACTIVE(g_cam, FALSE);
            CAM::RENDER_SCRIPT_CAMS(FALSE, TRUE, 400, TRUE, FALSE, 0);
            CAM::DESTROY_CAM(g_cam, FALSE);
            g_cam = -1;
        }
        return;
    }
    const Vector3 dir = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
    const Vector3 body = game::coords(me);
    const float k = float(g_o.camDist) / 100.f;
    const float back = (3.4f + clampf(speed, 0.f, 120.f) * 0.012f) * k;
    Vector3 want = add(sub(body, mul(dir, back)), v3(0, 0, 0.75f * k));
    Vector3 hitAt{}, n{};
    Entity hitEnt;
    if (game::rayHit(body, want, 1 | 16, me, &hitEnt, &hitAt, &n)) want = add(hitAt, mul(norm(sub(body, hitAt)), 0.35f));
    if (g_cam < 0) {
        g_cam = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
        if (g_cam < 0) return;
        g_camOff = sub(want, body);
        g_camFov = 60.f;
        CAM::SET_CAM_ACTIVE(g_cam, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, TRUE, 400, TRUE, FALSE, 0);
    }
    g_camOff = add(g_camOff, mul(sub(sub(want, body), g_camOff), 1.f - std::exp(-dt * 9.f)));
    const Vector3 g_camEye = add(body, g_camOff);
    g_camFov = lerp(g_camFov, 58.f + clampf(speed / 100.f, 0.f, 1.f) * 20.f, 1.f - std::exp(-dt * 3.f));
    const Vector3 at = add(add(body, mul(dir, 6.f)), v3(0, 0, 0.4f * k));
    const float dx = at.x - g_camEye.x, dy = at.y - g_camEye.y, dz = at.z - g_camEye.z;
    const float pitch = std::atan2(dz, std::sqrt(dx * dx + dy * dy)), yaw = std::atan2(-dx, dy);
    const float u = game::rotIsDegrees() ? 57.2957795f : 1.f;
    CAM::SET_CAM_COORD(g_cam, g_camEye, FALSE);
    CAM::SET_CAM_ROT(g_cam, v3(pitch * u, 0.f, yaw * u), 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, g_camFov);
}

// What the flight controls ask for: x right, y forward, z up, each -1..1; boost.
struct Input { float fwd = 0, side = 0, up = 0; bool boost = false; };
Input readInput() {
    Input in;
    if (!ui::textInputActive() && !ui::capturingKey()) {
        in.fwd += (ui::keyDown('W') ? 1.f : 0.f) - (ui::keyDown('S') ? 1.f : 0.f);
        in.side += (ui::keyDown('D') ? 1.f : 0.f) - (ui::keyDown('A') ? 1.f : 0.f);
        in.up += (ui::keyDown(VK_SPACE) ? 1.f : 0.f) - ((ui::keyDown(VK_CONTROL) || ui::keyDown(VK_LCONTROL)) ? 1.f : 0.f);
        in.boost = ui::keyDown(VK_SHIFT);
    }
    util::Pad pad;
    if (util::padState(&pad)) {
        in.fwd += stick(pad.ly);
        in.side += stick(pad.lx);
        in.up += float(pad.rightTrigger) / 255.f - float(pad.leftTrigger) / 255.f;
        if (pad.buttons & 0x0040) in.boost = true;  // L3
        if (pad.buttons & 0x1000) in.up += 1.f;     // A: up as well
    }
    in.fwd = clampf(in.fwd, -1.f, 1.f), in.side = clampf(in.side, -1.f, 1.f), in.up = clampf(in.up, -1.f, 1.f);
    return in;
}

// Moves the held position by `step`, stopping short of what's in the way. Returns how much of the step was taken.
// One sweep of the held position along `step`, stopping short of what's in the way; *normal: the surface hit.
float sweep(const Ped& me, Vector3 step, Vector3* normal) {
    const float l = len(step);
    if (l < 1e-4f) return 1.f;
    const Vector3 dir = mul(step, 1.f / l);
    const float pad = 0.55f;
    // Two rays: through the body's middle and its feet, so a kerb or a roof edge doesn't let the legs through.
    float best = l;
    for (float dz : {0.f, -0.8f}) {
        Vector3 hitAt{}, n{};
        Entity hitEnt;
        const Vector3 from = v3(g_pos.x, g_pos.y, g_pos.z + dz);
        if (game::rayHit(from, add(from, mul(dir, l + pad)), 1 | 16, me, &hitEnt, &hitAt, &n)) {
            const float d = std::max(0.f, len(sub(hitAt, from)) - pad);
            if (d < best) best = d, *normal = n, g_lastHitN = n;
        }
    }
    g_pos = add(g_pos, mul(dir, best));
    return best / l;
}
// Moves the held position by `step`. What's hit at a glancing angle (the ground skimmed, a wall brushed) is slid
// along; only a head-on hit stops you. Returns how much of the step was taken (1 when it slid on).
float moveChecked(const Ped& me, Vector3 step) {
    Vector3 n = v3(0, 0, 1);
    const float took = sweep(me, step, &n);
    if (took >= 0.999f) return 1.f;
    const Vector3 rest = mul(step, 1.f - took);
    n = norm(n);
    const float into = rest.x * n.x + rest.y * n.y + rest.z * n.z;
    const Vector3 slide = sub(rest, mul(n, into));
    const float head = len(rest) > 1e-4f ? -into / len(rest) : 1.f;  // 1: straight at it
    if (head < 0.6f && len(slide) > 1e-3f) {
        Vector3 n2 = n;
        sweep(me, slide, &n2);
        // Keep the speed along the surface, lose the part into it.
        const float vi = g_vel.x * n.x + g_vel.y * n.y + g_vel.z * n.z;
        if (vi < 0.f) g_vel = sub(g_vel, mul(n, vi));
        return 1.f;
    }
    return took;
}

void throwWhatWeHit(const Ped& me, float speed) {
    if (!g_o.impacts || speed < 9.f) return;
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
            g_smashUntil = g_now + 0.25;
            g_last = "Smashed a car";
        }
    }
    (void)me;
}

void tickFlight(const Ped& me, float dt) {
    if (!game::exists(me) || ENTITY::IS_ENTITY_DEAD(me) || !PED::IS_PED_ON_FOOT(me)) {
        endFlight(false);
        return;
    }
    // Something else moved you (a teleport, a cutscene): carry on from there.
    const Vector3 at = game::coords(me);
    if (len(sub(at, g_pos)) > 6.f) g_pos = at;
    hold(me);
    pads::block(VH_BLOCK_KEYBOARD | (ui::isOpen() ? VH_BLOCK_PAD_NAV : 0));  // WASD and Space must not walk or jump
    pads::keepCameraPad(false);  // nor the left stick and triggers; the right stick still turns the camera

    const Vector3 camRot = CAM::GET_GAMEPLAY_CAM_ROT(2);
    const float yaw = g_labSteer ? g_labYaw / 57.2957795f : toRad(camRot.z), pitch = g_labSteer ? g_labPitch / 57.2957795f : toRad(camRot.x);
    const Vector3 fwd = v3(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    const Vector3 right = v3(std::cos(yaw), std::sin(yaw), 0.f);
    Input in = ui::isOpen() ? Input{} : readInput();
    if (g_phase == Phase::Landing) in = Input{};

    float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
    if (!(above > -50.f && above < 5000.f)) above = 50.f;
    const float clear = above - g_standAbove;  // the feet's height above the ground (about)

    // Double-tapping Jump (Space / A) while boosting: faster again each time (the owner, 2026-12-21), up to 4 times. Letting
    // go of the boost or slowing right down starts again from the plain boost.
    {
        util::Pad pad;
        const bool padA = util::padState(&pad) && (pad.buttons & 0x1000);
        const bool jump = !ui::isOpen() && ((!ui::textInputActive() && ui::keyDown(VK_SPACE)) || padA);
        if (jump && !g_tierJumpWas && g_phase == Phase::Flying) {
            if (g_now - g_tierTapAt < 0.35 && g_boosting && g_o.speedTiers && g_tier < 4) {
                ++g_tier;
                g_tierAt = g_now;
                g_tierTapAt = -10;
                CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), 0.35f + 0.1f * float(g_tier));
                FIRE::ADD_EXPLOSION(sub(g_pos, mul(norm(g_vel), 3.f)), 3, 0.f, TRUE, TRUE, 0.f);  // the bang of it
                g_last = util::fmt("Speed %d", g_tier + 1);
            } else {
                g_tierTapAt = g_now;
            }
        }
        g_tierJumpWas = jump;
        if (g_tier > 0 && (!g_boosting || len(g_vel) < 8.f) && g_now - g_tierAt > 0.6) g_tier = 0;
    }

    // Take-off: up and a little forward for 0.45 s, then flying.
    if (g_phase == Phase::Takeoff) {
        const float t = float(g_now - g_phaseAt);
        g_vel = add(mul(v3(-std::sin(yaw), std::cos(yaw), 0.f), 3.f), v3(0, 0, lerp(18.f, 6.f, clampf(t / 0.45f, 0.f, 1.f))));
        if (t > 0.45f) g_phase = Phase::Flying;
    } else if (g_phase == Phase::Flying && g_wallOn) {
        // Standing on a wall (Wall Walk): W / S walk up and down it, A / D along it, Jump pushes off into flight.
        const Vector3 n = g_wallN;
        const Vector3 along = norm(v3(-n.y, n.x, 0.f));  // sideways along the wall
        const float walk = 3.2f * (g_boosting ? 2.f : 1.f);
        Vector3 want = add(v3(0, 0, in.fwd * walk), mul(along, -in.side * walk));
        g_vel = add(g_vel, mul(sub(want, g_vel), 1.f - std::exp(-dt * 10.f)));
        g_walkPhase += len(g_vel) * dt * 2.2f;
        // Stay on it: the wall a little behind the feet.
        Vector3 hitAt{}, hn{};
        Entity he;
        const Vector3 from = add(g_pos, mul(n, 0.2f));
        const bool still = game::rayHit(from, sub(from, mul(n, 2.6f)), 1 | 16, me, &he, &hitAt, &hn) && std::fabs(hn.z) < 0.5f;
        if (still) {
            g_wallN = norm(hn);
            g_pos = add(hitAt, mul(g_wallN, g_standAbove));
        }
        const bool push = in.up > 0.5f;  // Jump / A: off the wall
        if (!still || push) {
            g_wallOn = false;
            g_vel = add(mul(n, push ? 9.f : 3.f), v3(0, 0, still ? 2.f : 6.f));  // over the top, or a push away
            g_last = still ? "Off the wall" : "Over the top";
        } else if (clear < 0.3f && in.fwd < -0.2f) {  // walked down to the ground
            g_wallOn = false;
            g_phase = Phase::Landing;
            g_phaseAt = g_now;
            g_last = "Landed";
        }
    } else if (g_phase == Phase::Flying) {
        g_boosting = in.boost && (in.fwd > 0.2f);
        const float tierK = 1.f + 0.6f * float(g_tier);
        const float top = float(g_o.speed) * (g_boosting ? float(g_o.boost) * tierK : 1.f);
        Vector3 want = add(add(mul(fwd, in.fwd), mul(right, in.side)), v3(0, 0, in.up));
        if (len(want) > 1.f) want = norm(want);
        want = mul(want, top);
        // Speed builds and fades with weight: quicker to brake than to speed up, a boost builds slowest.
        const float tc = (len(want) < len(g_vel) ? 0.35f : g_boosting ? 0.9f : 0.55f) * 100.f / float(std::max(10, g_o.accel));
        g_vel = add(g_vel, mul(sub(want, g_vel), 1.f - std::exp(-dt / tc)));
        // Skimming the ground (the camera looks a little down, so W alone sinks you slowly): held just above it. Only a
        // real descent (Ctrl, or diving at it) lands.
        const bool goingDown = g_vel.z < -3.f || in.up < -0.3f;
        if (!goingDown && clear < 1.2f) {
            if (clear < 0.7f) g_pos.z += std::min(0.7f - clear, 8.f * dt);
            if (g_vel.z < 0.f) g_vel.z = 0.f;
        }
        // (1.6 m: the feet's ray stops the body about 1.3 m above the ground, tested in game.)
        if (goingDown && (clear < 1.6f || g_groundHit) && len2d(g_vel) < 22.f) {
            // The speed it came down at: when the ground stopped the body last frame, the speed from before that stop.
            const Vector3 v = g_groundHit ? g_hitVel : g_vel;
            const float speed = len(v);
            g_vel = v;
            if (speed > 10.f && v.z < -6.f) heroLanding(me, speed);
            else {
                g_phase = Phase::Landing;
                g_phaseAt = g_now;
                g_last = "Landed";
            }
            util::log("hero: %s at %.1f m/s (down %.1f m/s)", g_last.c_str(), speed, -g_vel.z);
            g_vel = v3(0, 0, 0);
        }
    } else if (g_phase == Phase::Landing) {
        g_vel = v3(0, 0, 0);
        if (clear > 0.05f) g_pos.z -= std::min(clear - 0.05f, 6.f * dt);  // settle the feet onto the ground
        const bool super = g_o.heroLanding && g_last.rfind("Superhero", 0) == 0;
        const double hold = super ? 1.15 : 0.42;
        if (g_now - g_phaseAt > hold) {
            endFlight(true);
            return;
        }
    }

    // A car straight ahead at speed: a shoulder goes in first (the smash pose), and it's thrown hard on contact.
    const float speed = len(g_vel);
    g_speedNow = speed;
    if (g_phase == Phase::Flying && !g_wallOn && g_o.impacts && speed > 12.f) {
        Vector3 hitAt{}, hn{};
        Entity he;
        const float look = 2.5f + speed * 0.32f;
        if (game::rayHit(g_pos, add(g_pos, mul(norm(g_vel), look)), 2, me, &he, &hitAt, &hn) && he.valid() &&
            ENTITY::IS_ENTITY_A_VEHICLE(he))
            g_smashUntil = g_now + 0.35;
    }
    g_smash += ((g_now < g_smashUntil ? 1.f : 0.f) - g_smash) * (1.f - std::exp(-dt * (g_now < g_smashUntil ? 14.f : 5.f)));

    // Move, stopping at walls; a wall hit at speed stops you dead and shakes the camera.
    const Vector3 before = g_vel;
    const float took = g_wallOn ? 1.f : moveChecked(me, mul(g_vel, dt));
    if (g_wallOn) g_pos = add(g_pos, mul(g_vel, dt));
    g_groundHit = took < 0.99f && before.z < -1.f && g_phase == Phase::Flying;
    if (g_groundHit) g_hitVel = before;
    if (took < 0.99f && !g_groundHit && g_phase == Phase::Flying) {
        // Into a wall: Wall Walk stands you on it (unless you came in very fast), else a stop.
        const Vector3 n = norm(g_lastHitN);
        if (g_o.wallWalk && std::fabs(n.z) < 0.45f && speed < 45.f) {
            g_wallOn = true;
            g_wallN = norm(v3(n.x, n.y, 0.f));
            g_vel = v3(0, 0, 0);
            g_last = "On the wall";
            if (speed > 20.f) CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), 0.4f);
            util::log("hero: on a wall (normal %.2f %.2f %.2f) at %.1f m/s", n.x, n.y, n.z, speed);
        } else if (speed > 4.f) {
            if (speed > 35.f) CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), clampf(speed / 60.f, 0.4f, 1.6f));
            g_vel = mul(g_vel, 0.15f);
            ++g_wallHits;
        }
    }
    // Hovering: a slow bob.
    Vector3 shown = g_pos;
    if (g_phase == Phase::Flying && !g_wallOn && speed < 2.5f) shown.z += 0.07f * std::sin(float(g_now) * 1.9f);
    shown.z -= dropNow();  // a crouch sinks the body (its bones bend, the body's middle stays put)
    game::teleport(me, shown);
    throwWhatWeHit(me, speed);

    // Facing: the way you fly, else the camera; on a wall, into it.
    const float flatSpeed = len2d(g_vel);
    float wantYaw = flatSpeed > 1.5f && (in.fwd >= -0.2f) ? std::atan2(-g_vel.x, g_vel.y) : yaw;
    if (g_wallOn) wantYaw = std::atan2(g_wallN.x, -g_wallN.y);  // facing the wall: -n
    float dy = wantYaw - g_yaw;
    while (dy > 3.14159265f) dy -= 6.2831853f;
    while (dy < -3.14159265f) dy += 6.2831853f;
    g_yaw += dy * (1.f - std::exp(-dt * (g_wallOn ? 14.f : 8.f)));

    // The pose for what you're doing, blended in smoothly.
    const float climb = speed > 1.f ? std::asin(clampf(g_vel.z / speed, -1.f, 1.f)) * 57.2957795f : 0.f;
    int pose = pHover;
    float rate = 4.5f;
    if (g_phase == Phase::Takeoff) pose = pTakeoff, rate = 7.f;
    else if (g_phase == Phase::Landing) {
        const bool super = g_last.rfind("Superhero", 0) == 0;
        const float t = float(g_now - g_phaseAt);
        if (super) pose = t < 0.7f ? pLand : -1, rate = t < 0.7f ? 16.f : 4.f;   // slam down, then rise out of it
        else pose = t < 0.16f ? pTouch : -1, rate = t < 0.16f ? 12.f : 6.f;      // knees give a little, then stand
    } else if (g_wallOn) pose = pWall, rate = 8.f;
    else if (g_smash > 0.3f) pose = pSmash, rate = 12.f;
    else if (speed > 4.f && climb > 55.f) pose = pRise;
    else if (speed > 8.f && climb < -50.f) pose = pDive;
    else if (speed > 6.f && in.fwd > 0.1f) pose = g_boosting ? pBoost : pFly;
    easePoses(pose, dt, rate);

    // Small movements of its own on top, so it never looks frozen: breathing, legs that sway in the air, a flutter at
    // speed, and on a wall a walk.
    g_life.clear();
    const float t = float(g_now);
    if (g_wallOn) {
        const float w = clampf(len(g_vel) / 2.f, 0.f, 1.f), ph = g_walkPhase;
        g_life["SKEL_R_THIGH"] = Turn{0, 0, 28.f * std::sin(ph) * w};
        g_life["SKEL_L_THIGH"] = Turn{0, 0, -28.f * std::sin(ph) * w};
        g_life["SKEL_R_CALF"] = Turn{0, 0, -30.f * std::max(0.f, std::sin(ph + 1.4f)) * w};
        g_life["SKEL_L_CALF"] = Turn{0, 0, -30.f * std::max(0.f, -std::sin(ph + 1.4f)) * w};
        g_life["SKEL_R_UPPERARM"] = Turn{0, 0, -18.f * std::sin(ph) * w};
        g_life["SKEL_L_UPPERARM"] = Turn{0, 0, 18.f * std::sin(ph) * w};
    } else if (g_phase == Phase::Flying) {
        const float hov = g_weight[pHover], fast = clampf(speed / 60.f, 0.f, 1.f);
        g_life["SKEL_SPINE0"] = Turn{0, 0, 1.5f * std::sin(t * 1.6f)};
        g_life["SKEL_R_THIGH"] = Turn{0, 0, (5.f * std::sin(t * 1.3f)) * hov};
        g_life["SKEL_L_THIGH"] = Turn{0, 0, (5.f * std::sin(t * 1.3f + 1.7f)) * hov};
        g_life["SKEL_R_CALF"] = Turn{0, 0, (-4.f * (0.5f + 0.5f * std::sin(t * 1.3f + 0.6f))) * hov + 3.f * std::sin(t * 9.f) * fast};
        g_life["SKEL_L_CALF"] = Turn{0, 0, (-4.f * (0.5f + 0.5f * std::sin(t * 1.3f + 2.3f))) * hov + 3.f * std::sin(t * 9.f + 1.f) * fast};
        g_life["SKEL_R_UPPERARM"] = Turn{0, 2.f * std::sin(t * 1.1f) * hov, 0};
        g_life["SKEL_L_UPPERARM"] = Turn{0, -2.f * std::sin(t * 1.1f + 0.8f) * hov, 0};
        g_life["SKEL_HEAD"] = Turn{0, 0, 1.5f * std::sin(t * 0.7f)};
    }
    applyPose(me);

    // Lean: the body tips with the flight, by its rotation (held frozen, a ped keeps it). Flying up, the body stands up
    // with it (all the way, straight up); diving, it lies flat and the dive pose bends it head first (past flat the
    // rotation turns the body onto its back: the "bench" the owner saw).
    float lean = g_o.lean ? tiltNow() : 0.f;
    if (g_phase == Phase::Flying && !g_wallOn) {
        const float flyW = g_weight[pFly] + g_weight[pBoost] + g_weight[pSmash];
        if (climb > 0.f) lean -= climb / 90.f * lean * clampf(flyW, 0.f, 1.f);
        lean += 10.f * clampf(flatSpeed / 8.f, 0.f, 1.f) * g_weight[pHover];  // drifting along: a little lean into it
        lean = clampf(lean, -10.f, 90.f);
    }
    g_leanNow += (lean - g_leanNow) * (1.f - std::exp(-dt * 7.f));
    float bank = g_o.lean ? clampf(-in.side * 25.f * clampf(speed / 20.f, 0.f, 1.f), -30.f, 30.f) : 0.f;
    bank += 60.f * g_smash;  // the shoulder goes in first
    float pitchShown = -g_leanNow;
    if (g_wallOn) pitchShown = 88.f, bank = 0.f;  // standing out from the wall, head up it
    ENTITY::SET_ENTITY_ROTATION(me, v3(fromDeg(pitchShown), fromDeg(bank), fromDeg(g_yaw * 57.2957795f)), 2, FALSE);
    flightCam(me, dt, speed, g_o.chaseCam && g_phase != Phase::Landing);
    if (!g_tiltLogged && lean > 30.f) {
        g_tiltLogged = true;
        const Vector3 r = ENTITY::GET_ENTITY_ROTATION(me, 2);
        util::log("hero: lean %.0f asked, the body reads rotation (%.2f, %.2f, %.2f)", lean, r.x, r.y, r.z);
    }
    if (g_o.invincible) superhuman::guardFor(0.6);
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
    const Vector3 camPos = CAM::GET_GAMEPLAY_CAM_COORD();
    const Vector3 dir = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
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

Vector3 boneAt(const Ped& p, const char* name) { return PED::GET_PED_BONE_COORDS(p, boneTag(name), v3(0, 0, 0)); }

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

// ---- Controls pages (Hulk Mode's rows) ---------------------------------------------------------------------------
int g_waiting = -1;
// ForestHue's GTA VI Superpowers mod (Superhero.asi, loaded by ViceHook beside Riptide): it flies on the same
// double-tapped Jump and fires its beams on the Heat Vision key Riptide gives it, so while it's loaded Riptide's own flight
// and Heat Vision stay out of its way unless asked (Use Riptide's Own Flight).
bool g_useOwnFlight = false;
bool superpowersLoaded(double now) {
    static double next = -1;
    static bool on = false;
    if (now >= next) {
        next = now + 3.0;
        const bool was = on;
        on = GetModuleHandleW(L"Superhero.asi") != nullptr || GetModuleHandleW(L"Superpowers.asi") != nullptr;
        if (on != was) util::log("hero: the Superpowers mod is %s", on ? "loaded: Riptide's flight leaves the flying to it" : "not loaded");
    }
    return on;
}
bool g_superpowers = false;

// Its controls file (Superhero_Controls.ini beside Superhero.asi): the mod reads it again within a second of a save.
// Its defaults sit on Riptide's keys under VODKA (F1 clean recording, F3 Free Cam, F4 the menu, F11 No Clip, Home and
// End teleports, RB + d-pad left the menu), so those lines (only while they still hold the mod's own defaults) move to
// free keys: Riptide fits it in, and what a player picked themselves stays.
std::wstring spIniPath() {
    HMODULE m = GetModuleHandleW(L"Superhero.asi");
    if (!m) m = GetModuleHandleW(L"Superpowers.asi");
    if (!m) return L"";
    wchar_t p[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(m, p, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    std::wstring s(p, n);
    return s.substr(0, s.find_last_of(L"\\/") + 1) + L"Superhero_Controls.ini";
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
// Its powers go off on every reload of the plugins (ViceHook's Insert, Riptide's Install Update) and with its toggle key,
// and its double-tapped Jump only flies with them on: Riptide keeps them on (the owner, 2026-12-21: "flight doesn't work").
bool g_spAlwaysOn = true;
// Riptide's touches on its flight (the owner, 2026-12-21: "If I point my camera up, it won't go up", "I can't even go up using
// RT", Riptide's own floating idle stance, and not its double-tapped X on a controller).
bool g_spPitch = true;    // climb and dive where the camera points while you fly forward (and RT climbs)
bool g_spStance = true;   // Riptide's floating stance while you hover
bool g_spPadFly = true;   // Riptide's Fly key (d-pad left / Caps Lock) and A tapped in the air take off and land through it
int g_spLabMode = 0;      // lab: how the climb is given (0: moved up, 1: its velocity)
// Flight only (the owner, 2026-12-21: "I only want the flight. You can remove all the other abilities"): its powers come on
// just for a flight and go off once you've landed, so its super speed, super jump and 5000 health are never on while you
// walk about (its Superhero.ini can't turn them down: it writes its own back each time it loads).
bool g_spFlightOnly = true;
// Upright while flying (the owner, 2026-12-21: "just use the idle animation but still flying, so it looks kind of cinematic"):
// Riptide's floating stance, leaning a little into the move, until you go really fast; then its Superman pose.
bool g_spUpright = true;
int g_spFastSpeed = 45;   // m/s: from here on its own flat flying pose
// Its notices ("Superhero ON", "Superhero OFF - ...") and the controls panel it shows for a moment as its powers come on
// (the owner: "I don't like the superhuman message pop-ups", "a little tiny menu flashes"): Riptide keeps them off screen.
bool g_spQuiet = true;
// The thin white wind lines it draws across the screen in flight (the owner: "remove the air stripes when flying").
bool g_spNoStreaks = true;
// Its command file (Superhero.command beside Superhero.asi): it reads it every 0.25 s, and a new save of "on" turns its
// powers on (0.3).
bool spCommand(const char* text) {
    std::wstring path = spIniPath();
    if (path.empty()) return false;
    path = path.substr(0, path.find_last_of(L"\\/") + 1) + L"Superhero.command";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string line = std::string(text) + "\r\n";
    DWORD wrote = 0;
    const BOOL ok = WriteFile(h, line.data(), DWORD(line.size()), &wrote, nullptr);
    CloseHandle(h);
    return ok && wrote == line.size();
}
// Its calls into ViceHook go through its import table: three of them pass through Riptide's quiet versions while Quiet
// is on (notices dropped; its panel's text and boxes dropped for the moment after its powers come on).
using VhNotifyFn = void (*)(const char*);
using VhRectFn = void (*)(float, float, float, float, uint32_t);
using VhTextFn = void (*)(const char*, float, float, float, uint32_t, int);
VhNotifyFn g_vhNotify = nullptr;
VhRectFn g_vhRect = nullptr;
VhTextFn g_vhText = nullptr;
std::atomic<bool> g_spQuietNow{true};
std::atomic<uint64_t> g_spHideDrawUntil{0};
std::atomic<bool> g_spNoRectsNow{false};  // flying with Flight Only: the wind lines are all it draws with boxes then
void spQuietNotify(const char* t) {
    if (g_spQuietNow.load()) return;
    if (g_vhNotify) g_vhNotify(t);
}
void spQuietRect(float x, float y, float w, float h, uint32_t c) {
    if (g_spNoRectsNow.load()) return;
    if (g_spQuietNow.load() && GetTickCount64() < g_spHideDrawUntil.load()) return;
    if (g_vhRect) g_vhRect(x, y, w, h, c);
}
void spQuietText(const char* t, float x, float y, float size, uint32_t c, int align) {
    if (g_spQuietNow.load() && GetTickCount64() < g_spHideDrawUntil.load()) return;
    if (g_vhText) g_vhText(t, x, y, size, c, align);
}
HMODULE g_spPatched = nullptr;
struct SpSlot { void** at; void* was; };
std::vector<SpSlot> g_spSlots;
int spPatchImports(HMODULE m) {
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (!m || !vh) return 0;
    g_vhNotify = reinterpret_cast<VhNotifyFn>(GetProcAddress(vh, "showNotification"));
    g_vhRect = reinterpret_cast<VhRectFn>(GetProcAddress(vh, "drawRect"));
    g_vhText = reinterpret_cast<VhTextFn>(GetProcAddress(vh, "drawText"));
    auto* base = reinterpret_cast<uint8_t*>(m);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return 0;
    int n = 0;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "ViceHook.dll") != 0) continue;
        for (auto* t = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk); t->u1.Function; ++t) {
            void* f = reinterpret_cast<void*>(t->u1.Function);
            void* to = f == reinterpret_cast<void*>(g_vhNotify) ? reinterpret_cast<void*>(&spQuietNotify)
                     : f == reinterpret_cast<void*>(g_vhRect)   ? reinterpret_cast<void*>(&spQuietRect)
                     : f == reinterpret_cast<void*>(g_vhText)   ? reinterpret_cast<void*>(&spQuietText) : nullptr;
            if (!to) continue;
            DWORD old = 0;
            if (!VirtualProtect(&t->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) continue;
            g_spSlots.push_back({reinterpret_cast<void**>(&t->u1.Function), f});
            t->u1.Function = reinterpret_cast<ULONGLONG>(to);
            VirtualProtect(&t->u1.Function, sizeof(void*), old, &old);
            ++n;
        }
    }
    return n;
}
std::string spTrim(const std::string& v) {
    const size_t a = v.find_first_not_of(" \t"), b = v.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}
bool spSame(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (tolower(uint8_t(a[i])) != tolower(uint8_t(b[i]))) return false;
    return true;
}
struct SpLine { std::string section, name, value; };
std::vector<std::string> spRead(const std::wstring& f) {
    std::vector<std::string> out;
    std::ifstream in(f, std::ios::binary);
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
    }
    return out;
}
// "Name = value    ; note" -> name and value (false: a comment, a section or blank)
bool spSplit(const std::string& l, std::string* name, std::string* value, size_t* valueFrom, size_t* valueTo) {
    const std::string t = spTrim(l);
    if (t.empty() || t[0] == ';' || t[0] == '[') return false;
    const size_t eq = l.find('=');
    if (eq == std::string::npos) return false;
    size_t end = l.find(';', eq);
    if (end == std::string::npos) end = l.size();
    *name = spTrim(l.substr(0, eq));
    *value = spTrim(l.substr(eq + 1, end - eq - 1));
    if (valueFrom) *valueFrom = eq + 1;
    if (valueTo) *valueTo = end;
    return true;
}
std::map<std::string, std::string> g_spKeys;  // "Keyboard.Heat" -> "B"
double g_spReadAt = -100;
const std::map<std::string, std::string>& spKeys() {
    if (g_now - g_spReadAt > 1.0) {
        g_spReadAt = g_now;
        g_spKeys.clear();
        std::string sec;
        for (const std::string& l : spRead(spIniPath())) {
            const std::string t = spTrim(l);
            if (!t.empty() && t[0] == '[') { sec = t.substr(1, t.find(']') - 1); continue; }
            std::string n, v;
            if (spSplit(l, &n, &v, nullptr, nullptr)) g_spKeys[sec + "." + n] = v;
        }
    }
    return g_spKeys;
}
std::string spKey(const char* action) {
    const auto& k = spKeys();
    const auto kb = k.find(std::string("Keyboard.") + action), pad = k.find(std::string("Controller.") + action);
    std::string a = kb == k.end() ? "-" : kb->second, b = pad == k.end() ? "-" : pad->second;
    if (spSame(a, "None")) a = "-";
    if (spSame(b, "None")) b = "-";
    return a + " / " + b;
}
// Moves the mod's default keys that land on Riptide's (or VODKA's) onto free ones. Returns how many lines changed (-1: no file).
int spFitKeys() {
    const std::wstring f = spIniPath();
    if (f.empty()) return -1;
    std::vector<std::string> lines = spRead(f);
    if (lines.empty()) return -1;
    bool f2Taken = false;
    for (int h = 0; h < int(ui::Hotkey::Count); ++h) if (ui::hotkey(ui::Hotkey(h)) == VK_F2) f2Taken = true;
    struct Fit { const char* section; const char* name; const char* from; const char* to; };
    const Fit fits[] = {
        {"Keyboard", "PowersToggle", "F1", "None"},  // F1: Riptide's clean recording (F9 is VODKA's overlay); Riptide keeps them on
        {"Keyboard", "PowersOff", "End", "None"},   // End: Riptide's teleport to the waypoint
        {"Keyboard", "Help", "Home", "O"},          // Home: Riptide's teleport to where you look
        {"Keyboard", "Shout", "F4", "Y"},           // F4: Riptide's menu
        {"Keyboard", "Heat", "F3", "B"},            // F3: Riptide's Free Cam; B is Riptide's own Heat Vision key, which waits for it
        {"Keyboard", "Ki", "F11", "Z"},             // F11: Riptide's No Clip (F10 is VODKA's menu)
        {"Keyboard", "Saber", "J", "None"},         // its saber is switched off in 0.3
        {"Keyboard", "SaberThrow", "H", "None"},    // H: the car's headlights
        {"Keyboard", "Flight", "F2", f2Taken ? "None" : "F2"},  // F2: Riptide's Ghost Mode on VODKA, unless moved (double-tap Space still flies)
        {"Controller", "PowersToggle", "RB+DpadLeft", "None"},  // RB + d-pad left: Riptide's menu (Keep Its Powers On does it)
        {"Controller", "Down", "B", "B, LT"},       // descend: LT too, like Riptide's own flight (Ctrl on the keyboard)
        {"Controller", "Boost", "A", "A, LS"},      // boost: a left stick click too, like Riptide's own flight (Shift)
        {"Controller", "Saber", "RB+RS", "None"},
        {"Controller", "SaberThrow", "RB+A", "None"},
    };
    int changed = 0;
    std::string sec, said;
    for (std::string& l : lines) {
        const std::string t = spTrim(l);
        if (!t.empty() && t[0] == '[') { sec = t.substr(1, t.find(']') - 1); continue; }
        std::string n, v;
        size_t a = 0, b = 0;
        if (!spSplit(l, &n, &v, &a, &b)) continue;
        for (const Fit& x : fits) {
            if (sec != x.section || !spSame(n, x.name) || !spSame(v, x.from) || spSame(v, x.to)) continue;
            l = l.substr(0, a) + " " + x.to + (b < l.size() ? "    " + l.substr(b) : std::string());  // the note kept
            ++changed;
            said += std::string(said.empty() ? "" : ", ") + x.section + " " + x.name + " " + x.from + " -> " + x.to;
        }
    }
    if (!changed) return 0;
    const std::wstring tmp = f + L".riptide-tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        for (const std::string& l : lines) out << l << "\r\n";
        if (!out) return -1;
    }
    if (!MoveFileExW(tmp.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING)) return -1;
    g_spReadAt = -100;
    util::log("hero: Superpowers mod keys fitted around Riptide's: %s", said.c_str());
    return changed;
}

// Flight only (the owner, 2026-12-21: "I only want the flight"): every key of its other powers off, its RB combos off (RB
// held back from the game while held), and on a controller no double-tapped X: Riptide's d-pad left and A take off and
// land, RT climbs, LT descends, a left stick click boosts. Returns how many lines changed (-1: no file).
int spFlightOnly() {
    const std::wstring f = spIniPath();
    if (f.empty()) return -1;
    std::vector<std::string> lines = spRead(f);
    if (lines.empty()) return -1;
    struct Set { const char* section; const char* name; const char* to; };
    static const char* const kOff[] = {"PowersToggle", "PowersOff", "Help", "Shout", "Heat", "Cold", "Ki", "Punch", "Wait",
                                       "FastTravel", "Saber", "SaberThrow"};
    std::vector<Set> sets;
    for (const char* sec : {"Keyboard", "Controller"})
        for (const char* n : kOff) sets.push_back({sec, n, "None"});
    sets.push_back({"Controller", "Flight", "None"});
    sets.push_back({"Controller", "Up", "None"});
    sets.push_back({"Controller", "Down", "LT, B"});
    sets.push_back({"Controller", "Boost", "LS"});
    int changed = 0;
    std::string sec;
    for (std::string& l : lines) {
        const std::string t = spTrim(l);
        if (!t.empty() && t[0] == '[') { sec = t.substr(1, t.find(']') - 1); continue; }
        std::string n, v;
        size_t a = 0, b = 0;
        if (!spSplit(l, &n, &v, &a, &b)) continue;
        for (const Set& x : sets) {
            if (sec != x.section || !spSame(n, x.name) || spSame(v, x.to)) continue;
            l = l.substr(0, a) + " " + x.to + (b < l.size() ? "    " + l.substr(b) : std::string());
            ++changed;
        }
    }
    if (!changed) return 0;
    const std::wstring tmp = f + L".riptide-tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        for (const std::string& l : lines) out << l << "\r\n";
        if (!out) return -1;
    }
    if (!MoveFileExW(tmp.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING)) return -1;
    g_spReadAt = -100;
    util::log("hero: Superpowers mod: flight only (%d of its key lines changed)", changed);
    return changed;
}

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
    persist::addBool("hero_own_flight_with_superpowers", &g_useOwnFlight);
    persist::addBool("hero_superpowers_always_on", &g_spAlwaysOn);
    persist::addBool("hero_superpowers_flight_only", &g_spFlightOnly);
    persist::addBool("hero_superpowers_pitch", &g_spPitch);
    persist::addBool("hero_superpowers_upright", &g_spUpright);
    persist::addInt("hero_superpowers_fast_speed", &g_spFastSpeed, 15, 150);
    persist::addBool("hero_superpowers_quiet", &g_spQuiet);
    persist::addBool("hero_superpowers_no_streaks", &g_spNoStreaks);
    persist::addBool("hero_superpowers_stance", &g_spStance);
    persist::addBool("hero_superpowers_pad_fly", &g_spPadFly);
    persist::addBool("hero_poses", &g_o.poses);
    persist::addBool("hero_lean", &g_o.lean);
    persist::addBool("hero_impacts", &g_o.impacts);
    persist::addBool("hero_wall_walk", &g_o.wallWalk);
    persist::addBool("hero_speed_tiers", &g_o.speedTiers);
    persist::addBool("hero_landing", &g_o.heroLanding);
    persist::addBool("hero_invincible", &g_o.invincible);
    persist::addBool("hero_chase_cam", &g_o.chaseCam);
    persist::addInt("hero_cam_dist", &g_o.camDist, 50, 250);
    persist::addBool("hero_heat", &g_o.heat);
    persist::addBool("hero_heat_fire", &g_o.heatFire);
    persist::addBool("hero_heat_explode", &g_o.heatExplode);
    persist::addInt("hero_speed", &g_o.speed, 5, 120);
    persist::addInt("hero_boost", &g_o.boost, 2, 10);
    persist::addInt("hero_accel", &g_o.accel, 25, 400);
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
bool g_posesLoaded = false;
}  // namespace

bool flying() { return g_phase != Phase::Off; }
// Superhuman's Super Jump waits while the Superpowers mod flies, and (not Flight Only) while its powers are on.
// Before Riptide unloads: the Superpowers mod's import table back as it was (it may outlive Riptide by a moment).
void spUnpatch() {
    HMODULE m = GetModuleHandleW(L"Superhero.asi");
    if (m && m == g_spPatched)
        for (const SpSlot& sl : g_spSlots) {
            DWORD old = 0;
            if (VirtualProtect(sl.at, sizeof(void*), PAGE_READWRITE, &old)) {
                *sl.at = sl.was;
                VirtualProtect(sl.at, sizeof(void*), old, &old);
            }
        }
    g_spSlots.clear();
    g_spPatched = nullptr;
}
bool superpowersJumps() { return g_superpowers && !g_useOwnFlight && (g_spFlying || (g_spPowers && !g_spFlightOnly)); }

namespace {
// While the Superpowers mod flies you: the camera's pitch and RT climb (it flies level, and on a controller only its
// Down moved you up or down), and Riptide's floating stance while you hover. True while Riptide poses you.
bool g_spLateRot = false;   // the late script sets the body upright this frame
Ped g_spLateMe;
float g_spLateLean = 0.f;    // degrees into the move, eased
float g_spUp = 0.f;          // 0..1, steady: the way from its flat flying to Riptide's upright stance (and back)
float g_spUpShown = 0.f;     // the same with a soft start and end: limbs and body turn by this together
bool g_spFast = false;       // going too fast to stand up (with a margin, so it doesn't flicker at the limit)
int g_spTier = 0;          // A double-tapped while boosting (left stick held in): faster each time, up to 4
double g_spTierAt = -10, g_spBoostOffAt = -10;
float g_spClimb = 0.f, g_spLevel = 0.f;  // g_spLevel: level speed, from where it moves you (it holds you frozen: no velocity)
double g_spFlyAt = -1;
bool g_spPosed = false;
Vector3 g_spPrev{};
bool g_spHavePrev = false;
bool tickSpFlight(const Ped& me, float dt, bool menuOpen) {
    if (!g_spFlying || ENTITY::IS_ENTITY_DEAD(me) || !PED::IS_PED_ON_FOOT(me)) {
        g_spLateRot = false;
        g_spClimb = 0.f;
        g_spFlyAt = -1;
        if (g_spPosed) g_spPosed = false, g_release = true;  // the stance fades back out (tick's landing fade)
        return false;
    }
    if (g_spFlyAt < 0) {
        g_spFlyAt = g_now, g_spHavePrev = false, g_spLevel = 0.f, g_spTier = 0;
        g_spUp = g_spUpShown = g_spLateLean = 0.f, g_spFast = false;
        const uint64_t soon = GetTickCount64() + 500;  // its panel goes as the flight starts
        if (g_spHideDrawUntil.load() > soon) g_spHideDrawUntil = soon;
    }
    const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);
    {
        const Vector3 at = game::coords(me);
        if (g_spHavePrev && dt > 0.001f) {
            const float dx = at.x - g_spPrev.x, dy = at.y - g_spPrev.y;
            const float inst = std::min(200.f, std::sqrt(dx * dx + dy * dy) / dt);
            g_spLevel = lerp(g_spLevel, std::max(inst, std::sqrt(v.x * v.x + v.y * v.y)), 1.f - std::exp(-10.f * dt));
        }
        g_spPrev = at, g_spHavePrev = true;
    }
    const float level = g_spLevel;
    float fwdIn = 0.f, sideIn = 0.f, rt = 0.f;
    if (!menuOpen && !ui::textInputActive() && !ui::capturingKey()) {
        fwdIn = (ui::keyDown('W') ? 1.f : 0.f) - (ui::keyDown('S') ? 1.f : 0.f);
        sideIn = (ui::keyDown('D') ? 1.f : 0.f) - (ui::keyDown('A') ? 1.f : 0.f);
    }
    util::Pad pad;
    if (!menuOpen && util::padState(&pad)) {
        fwdIn += stick(pad.ly);
        sideIn += stick(pad.lx);
        rt = float(pad.rightTrigger) / 255.f;
    }
    float want = 0.f;
    if (g_spPitch) {
        const float pitch = toRad(CAM::GET_GAMEPLAY_CAM_ROT(2).x);
        if (fwdIn > 0.25f && level > 3.f && g_now - g_spFlyAt > 0.6) {
            const float dead = 0.09f;  // about 5 degrees: level stays level
            const float p = std::fabs(pitch) < dead ? 0.f : pitch - std::copysign(dead, pitch);
            want = clampf(level * std::tan(clampf(p, -1.25f, 1.25f)), -90.f, 90.f);
        }
        if (rt > 0.12f) want += rt * (level > 15.f ? 22.f : 12.f);
    }
    // A take-off near the ground lifts you clear first (it would hover at standing height).
    const float aboveNow = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
    if (g_now - g_spFlyAt < 0.9 && aboveNow > -50.f && aboveNow < 4.f) want = std::max(want, 9.f);
    g_spClimb = lerp(g_spClimb, want, 1.f - std::exp(-7.f * dt));
    float climb = g_spClimb;
    if (climb < 0.f) {  // not into the ground: its own Down and landing do the last few metres
        const float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        if (above < 4.f) climb *= clampf((above - 2.f) / 2.f, 0.f, 1.f);
    }
    if (std::fabs(climb) > 0.05f) {
        const Vector3 at = game::coords(me);
        const float dz = climb * dt;
        Vector3 hitAt{}, n{};
        Entity hitEnt;
        const float reach = climb > 0.f ? 1.2f : -1.4f;  // the head going up, the feet going down
        if (!game::rayHit(at, v3(at.x, at.y, at.z + dz + reach), 1 | 16, me, &hitEnt, &hitAt, &n)) {
            if (g_spLabMode == 1) ENTITY::SET_ENTITY_VELOCITY(me, v3(v.x, v.y, climb));
            else ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, v3(at.x, at.y, at.z + dz), FALSE, FALSE, FALSE, 0.f);
            g_spPrev.z = at.z + dz;  // the next frame's speed is its own move, not this
        } else {
            g_spClimb = 0.f;
        }
    }
    // Faster and faster: each tier carries you on by another 60% of its own speed, the way you're going.
    {
        const bool boostHeld = !menuOpen && util::padState(&pad) && (pad.buttons & 0x0040);
        if (boostHeld) g_spBoostOffAt = g_now;
        if (g_spTier > 0 && (g_now - g_spBoostOffAt > 0.6 || level < 8.f) && g_now - g_spTierAt > 0.8) g_spTier = 0;
        if (g_spTier > 0 && level > 1.f) {
            const Vector3 at = game::coords(me);
            const Vector3 fwd = norm(v3(-std::sin(toRad(CAM::GET_GAMEPLAY_CAM_ROT(2).z)), std::cos(toRad(CAM::GET_GAMEPLAY_CAM_ROT(2).z)), 0.f));
            const float extra = level * 0.6f * float(g_spTier) * dt;
            Vector3 hitAt{}, n{};
            Entity hitEnt;
            const Vector3 to = add(at, mul(fwd, extra));
            if (!game::rayHit(at, add(to, mul(fwd, 2.f)), 1 | 16, me, &hitEnt, &hitAt, &n)) {
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, to, FALSE, FALSE, FALSE, 0.f);
                g_spPrev.x += to.x - at.x, g_spPrev.y += to.y - at.y;
            } else {
                g_spTier = 0;
            }
        }
    }
    // Upright: Riptide's floating stance while you hover and while you fly below "really fast", leaning a little into the
    // move; really fast, its own flat Superman pose.
    const bool still = std::fabs(fwdIn) < 0.2f && std::fabs(sideIn) < 0.2f && level < 4.f;
    // Upright whenever you're not boosting (the owner: "still be upright when flying without boost").
    g_spFast = level > float(g_spFastSpeed) * (g_spFast ? 0.8f : 1.f);
    const bool boosting = (!menuOpen && !ui::textInputActive() && ui::keyDown(VK_SHIFT)) || (!menuOpen && (pad.buttons & 0x0040)) ||
                          g_spTier > 0 || g_spFast;
    const bool hover = g_spStance && g_o.poses && bonesOk() && g_now - g_spFlyAt > 0.4 && (still || (g_spUpright && !boosting));
    // Between the two, one eased move (the owner: "make the transition between flying and idling flying a little smoother"):
    // the limbs and the body's lean turn together, slow at both ends, instead of the body snapping up and the limbs after it.
    const float step = dt / (hover ? 0.75f : 0.55f);  // seconds: standing up, lying flat
    g_spUp = clampf(g_spUp + (hover ? step : -step), 0.f, 1.f);
    g_spUpShown = g_spUp * g_spUp * g_spUp * (g_spUp * (g_spUp * 6.f - 15.f) + 10.f);
    const float leanTo = clampf(level / 30.f, 0.f, 1.f) * 10.f;  // degrees into the move: upright again as you slow down
    g_spLateLean = lerp(g_spLateLean, leanTo, 1.f - std::exp(-3.5f * dt));
    // The body's lean is set from Riptide's late script, after its own each frame (both set it: one after the other
    // in the same frame shook the body, the owner: "the slow flying is pretty jittery").
    g_spLateMe = me;
    g_spLateRot = g_spUpShown > 0.001f;
    for (int i = 0; i < pCount; ++i) g_weight[i] = i == pHover ? g_spUpShown : 0.f;
    float sum = 0.f;
    for (float w : g_weight) sum += w;
    if (sum > 0.02f) {
        applyPose(me);
        g_spPosed = true;
    } else if (g_spPosed) {
        clearPose();
        g_spPosed = false;
    }
    return g_spPosed;
}
// Riptide's late script: registered once the Superpowers mod is loaded, so it runs after the mod's own script each
// frame and the body's lean it sets is the one shown.
float g_spLateSaw = 0.f;  // lab: the pitch it found (the mod's, when it runs after it)
void spLateMain() {
    for (;;) {
        if (g_spLateRot && game::exists(g_spLateMe)) {
            const Vector3 r = ENTITY::GET_ENTITY_ROTATION(g_spLateMe, 2);
            g_spLateSaw = r.x;
            const float w = clampf(g_spUpShown, 0.f, 1.f);  // r: the lean its own flight set this frame
            ENTITY::SET_ENTITY_ROTATION(g_spLateMe, v3(lerp(r.x, fromDeg(-g_spLateLean), w), lerp(r.y, 0.f, w), r.z), 2, FALSE);
        }
        WAIT(0);
    }
}
bool g_spLateOn = false;
void spStartLate() {
    if (g_spLateOn) return;
    g_spLateOn = true;
    HMODULE self = nullptr, vh = GetModuleHandleW(L"ViceHook.dll");
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&spLateMain), &self);
    using RegFn = void (*)(HMODULE, void (*)());
    auto reg = vh ? reinterpret_cast<RegFn>(GetProcAddress(vh, "scriptRegisterAdditionalThread")) : nullptr;
    if (reg && self) reg(self, &spLateMain);
    util::log("hero: Superpowers mod: Riptide's late script %s", reg && self ? "started (the upright lean)" : "not available");
}
// Space pressed again in the air within 1.2 s of the last press (with its powers off it can't hear it itself).
bool g_spSpaceWas = false;
double g_spSpaceAt = -10;
bool spSpaceTappedInAir(const Ped& me) {
    const bool sp = !ui::isOpen() && !ui::textInputActive() && !ui::capturingKey() && !builder::active() && ui::keyDown(VK_SPACE);
    const bool edge = sp && !g_spSpaceWas;
    g_spSpaceWas = sp;
    if (!edge) return false;
    const double since = g_now - g_spSpaceAt;
    g_spSpaceAt = g_now;
    const bool air = PED::IS_PED_JUMPING(me) || ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me);
    return air && since < 1.2;
}
// A on a controller: tapped in the air (after a jump with X, a fall), or double-tapped in flight.
double g_spATapAt = -10, g_spADownAt = -10;
bool g_spAWas = false;
bool spPadATapped(const Ped& me) {
    // Only a real double tap (the owner, 2026-12-21: "if I click A and then hold, it still triggers"): two short presses,
    // each let go within 0.25 s, the second let go within 0.45 s of the first. A held, or a tap and a hold, does nothing.
    util::Pad pad;
    const bool a = !ui::isOpen() && util::padState(&pad) && (pad.buttons & 0x1000);
    bool twice = false;
    if (a && !g_spAWas) g_spADownAt = g_now;
    if (!a && g_spAWas) {
        if (g_now - g_spADownAt < 0.25) {
            if (g_now - g_spATapAt < 0.45) twice = true, g_spATapAt = -10;
            else g_spATapAt = g_now;
        } else {
            g_spATapAt = -10;
        }
    }
    g_spAWas = a;
    if (!twice) return false;
    if (g_spFlying) return true;
    return PED::IS_PED_JUMPING(me) || ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me);  // in the air: take off
}

// Take-off and landing through its command file (it reads it every 0.25 s and acts on a new save): "on" / "off" its
// powers, "flight-on" (powers on, not flying) and "flight-off" (flying).
enum class SpStep { Idle, WantOn, WantFly };
SpStep g_spStep = SpStep::Idle;
double g_spStepAt = 0, g_spLastSend = -10, g_spGroundSince = -1;
void spSend(const char* c) {
    if (!std::strcmp(c, "on")) g_spHideDrawUntil = GetTickCount64() + 8500;  // its controls panel shows 8 s after "on"
    const bool ok = spCommand(c);
    g_spLastSend = g_now;
    util::log("hero: Superpowers mod: \"%s\"%s", c, ok ? "" : " (could not write Superhero.command)");
}
void tickSpTakeoff(const Ped& me, bool flyKey) {
    const bool dead = ENTITY::IS_ENTITY_DEAD(me), onFoot = PED::IS_PED_ON_FOOT(me);
    const bool tapA = g_spPadFly && spPadATapped(me);
    const bool tapSpace = g_spFlightOnly && !g_spPowers && spSpaceTappedInAir(me);  // its powers on: it hears Space itself
    const bool key = g_spPadFly && flyKey;
    util::Pad pad;
    // Held, or let go a moment ago: with the taps the stick click often slips (owner's log: A landed the flight 0.2 s after).
    const bool boostHeld = !ui::isOpen() && ((util::padState(&pad) && (pad.buttons & 0x0040)) || g_now - g_spBoostOffAt < 0.6);
    if (tapA && g_spFlying && boostHeld) {  // double-tapped A while boosting: faster again, not a landing
        if (g_spTier < 4) {
            ++g_spTier;
            g_spTierAt = g_now;
            CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), 0.35f + 0.1f * float(g_spTier));
            util::log("hero: Superpowers mod: speed %d", g_spTier + 1);
        }
        return;
    }
    if (!dead && onFoot && (key || tapA || tapSpace)) {
        util::log("hero: Superpowers mod: %s (%s)", g_spFlying ? "land" : "take off", key ? "Fly key" : tapA ? "A tapped" : "Space tapped in the air");
        if (g_spFlying) spSend("flight-off");
        else if (g_spPowers) spSend("flight-on"), g_spStep = SpStep::WantFly, g_spStepAt = g_now;
        else if (g_spFlightOnly) spSend("on"), g_spStep = SpStep::WantOn, g_spStepAt = g_now;
    }
    if (!g_spFlightOnly) {
        g_spStep = SpStep::Idle;
        return;
    }
    // Waiting for it (a quarter to a half second): you hang in the air instead of falling back down.
    if (g_spStep != SpStep::Idle && !dead && onFoot && (ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_JUMPING(me) || PED::IS_PED_FALLING(me))) {
        const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);
        if (v.z < 1.5f) ENTITY::SET_ENTITY_VELOCITY(me, v3(v.x * 0.9f, v.y * 0.9f, 1.5f));
    }
    switch (g_spStep) {
    case SpStep::WantOn:
        if (g_spPowers) spSend("flight-on"), g_spStep = SpStep::WantFly, g_spStepAt = g_now;
        else if (g_now - g_spStepAt > 2.5) g_spStep = SpStep::Idle, util::log("hero: Superpowers mod: its powers didn't come on");
        else if (g_now - g_spLastSend > 0.8) spSend("on");
        break;
    case SpStep::WantFly:
        if (g_spFlying) g_spStep = SpStep::Idle;
        else if (g_now - g_spStepAt > 2.5) g_spStep = SpStep::Idle, util::log("hero: Superpowers mod: it didn't take off");
        else if (g_now - g_spLastSend > 0.8) spSend("flight-on");
        break;
    case SpStep::Idle: {
        // Landed (its landing done: on your feet a moment) or in a car: its powers off again.
        const bool ground = onFoot && !dead && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) && !PED::IS_PED_JUMPING(me) &&
                            !PED::IS_PED_RAGDOLL(me);
        if (!g_spPowers || g_spFlying || !(ground || (!onFoot && !dead))) {
            g_spGroundSince = -1;
        } else if (g_spGroundSince < 0) {
            g_spGroundSince = g_now;
        } else if (g_now - g_spGroundSince > 1.5 && g_now - g_spLastSend > 1.0) {
            spSend("off");
            g_spGroundSince = g_now;
        }
        break;
    }
    }
}
}  // namespace


void tick(double now, float dt) {
    g_now = now;
    if (!g_posesLoaded) {
        g_posesLoaded = true;
        loadPoses(false);
    }
    dt = clampf(dt, 0.f, 0.1f);
    tickLaunches();
    const Ped me = game::me();
    if (!game::exists(me)) return;
    // Typing, the menu, Builder Mode (its own X, N, B, G keys) and a vehicle (N is Drivetrain's neutral) keep the keys.
    const bool typing = ui::textInputActive() || ui::capturingKey() || ui::isOpen() || builder::active() || game::vehicle().valid();
    const bool fly = pressed(aFly) && !typing;
    g_superpowers = superpowersLoaded(now);
    static bool spFitted = false;
    if (g_superpowers && !spFitted) {  // once a session: its keys off Riptide's (lines a player changed stay)
        spFitted = true;
        const int n = spFitKeys();
        if (n > 0) util::notify("Superpowers mod: %d of its keys moved off Riptide's (Flight Settings > Superpowers Mod)", n);
    }
    const bool yieldPowers = g_superpowers && !g_useOwnFlight;  // the Superpowers mod flies and fires the beams (same keys)
    spReadState();
    g_spQuietNow = g_spQuiet;
    g_spNoRectsNow = g_spNoStreaks && g_spFlightOnly && g_spFlying;
    if (g_superpowers) {
        HMODULE m = GetModuleHandleW(L"Superhero.asi");
        if (!m) m = GetModuleHandleW(L"Superpowers.asi");
        if (m && m != g_spPatched) {
            g_spSlots.clear();
            const int n = spPatchImports(m);
            g_spPatched = m;
            util::log("hero: Superpowers mod: %d of its notice and drawing calls go through Riptide (Quiet Its Pop-Ups)", n);
        }
    }
    // Its keys wait while Riptide's menu, a text box, a key capture or Builder Mode has the keyboard: it reads
    // FOREST_HUE_TYPING (any value) as "someone is typing".
    static bool spTyping = false;
    const bool wantTyping = g_superpowers && (ui::isOpen() || ui::textInputActive() || ui::capturingKey() || builder::active());
    if (wantTyping != spTyping) {
        spTyping = wantTyping;
        SetEnvironmentVariableW(L"FOREST_HUE_TYPING", wantTyping ? L"1" : nullptr);
    }
    static double spNextAsk = 0;
    static int spAsks = 0;
    if (g_spPowers) spAsks = 0;
    else if (yieldPowers && !g_spFlightOnly && g_spAlwaysOn && now >= spNextAsk && !ENTITY::IS_ENTITY_DEAD(me) && !ui::isOpen()) {
        const bool ok = spCommand("on");
        if (spAsks < 3) util::log("hero: Superpowers mod: its powers are off: asked them on (%s)", ok ? "Superhero.command" : "could not write Superhero.command");
        ++spAsks;
        spNextAsk = now + (spAsks < 5 ? 4.0 : 30.0);  // it refuses while the world loads: ask again, then less often
    }
    // Riptide's Fly key (d-pad left / Caps Lock), A and (Flight Only) Space in the air take off and land through it.
    if (yieldPowers) tickSpTakeoff(me, fly), spStartLate();
    const bool spPosing = yieldPowers && tickSpFlight(me, dt, ui::isOpen());
    // Riptide's Heat Vision waits only while the mod's own beams have a key (Flight Only turns them off).
    const bool spBeams = yieldPowers && spKey("Heat") != "- / -";
    const bool heatHeld = (down(aHeat) && !typing && !spBeams) || g_labHeat;
    (void)pressed(aHeat);

    // The game's standing height above the ground, learnt while you stand still.
    if (g_phase == Phase::Off && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) &&
        !PED::IS_PED_JUMPING(me) && ENTITY::GET_ENTITY_SPEED(me) < 3.f) {
        const float a = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        if (a > 0.5f && a < 3.f) g_standAbove += (a - g_standAbove) * 0.2f;
    }

    const bool ownFlight = g_o.flight && !yieldPowers;
    if (g_phase == Phase::Off) {
        const bool tapped = ownFlight && g_o.doubleJump && jumpTappedInAir(me);
        if (ownFlight && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_DEAD(me) && (fly || tapped)) {
            const bool air = ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me) || PED::IS_PED_JUMPING(me);
            startFlight(me, !air);
        }
    } else {
        (void)jumpTappedInAir(me);
        if (fly && g_phase == Phase::Flying) {
            // The Fly key in flight: straight down to land (or drop, high up).
            float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
            if (above - g_standAbove < 3.f) {  // near the ground: set down
                g_phase = Phase::Landing;
                g_phaseAt = now;
                g_last = "Landed";
            } else {
                endFlight(false);
                g_last = "Dropped";
            }
        }
        if (g_phase != Phase::Off) tickFlight(me, dt);
    }
    tickHeat(me, heatHeld);
    if (g_phase == Phase::Off && g_labHold) {
        applyPose(me);
    } else if (g_phase == Phase::Off && !spPosing) {
        if (g_release) {  // just landed: the flying poses fade back into the game's own animation
            easePoses(-1, dt, 6.f);
            float sum = 0.f;
            for (float w : g_weight) sum += w;
            if (sum < 0.02f) clearPose();
            else applyPose(me);
        } else if (!g_applied.empty()) clearPose();
    }
}

void draw() {
    // No key bar while flying (the owner, 2026-12-21: it should be intuitive); How to Fly in the menu says the controls.
    drawBeam();
}

void reset() {
    if (g_phase != Phase::Off) endFlight(false);
    clearPose();
    g_beam.on = false;
    g_labHeat = false;
    g_launches.clear();
}

void labState() {
    const Ped me = game::me();
    util::log("lab: hero: phase %d pos (%.1f %.1f %.1f) vel (%.1f %.1f %.1f) yaw %.2f stand %.2f above %.2f bones %s posed %zu "
              "weights %.2f/%.2f/%.2f/%.2f/%.2f wall hits %d last '%s'",
              int(g_phase), g_pos.x, g_pos.y, g_pos.z, g_vel.x, g_vel.y, g_vel.z, g_yaw, g_standAbove,
              game::exists(me) ? ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) : 0.f, bonesOk() ? "yes" : "no", g_applied.size(),
              g_weight[0], g_weight[1], g_weight[2], g_weight[3], g_weight[4], g_wallHits, g_last.c_str());
    if (game::exists(me)) {
        const Vector3 r = ENTITY::GET_ENTITY_ROTATION(me, 2);
        util::log("lab: hero: rotation (%.2f %.2f %.2f) frozen-held %d", r.x, r.y, r.z, int(g_phase != Phase::Off));
        for (const char* b : {"SKEL_PELVIS", "SKEL_SPINE0", "SKEL_HEAD", "SKEL_NECK_1", "SKEL_R_UPPERARM", "SKEL_R_FOREARM", "SKEL_R_HAND",
                              "SKEL_L_UPPERARM", "SKEL_L_THIGH", "SKEL_L_CALF", "SKEL_R_THIGH", "SKEL_R_CALF"})
            util::log("lab: hero: bone %-16s tag %5d index %d", b, boneTag(b), PED::GET_PED_BONE_INDEX(me, boneTag(b)));
    }
}

// lab: hero [fly|land|heat on|heat off|reload|pose NAME|turn BONE X Y Z|clear]
void labAct(const std::string& a, const std::string& b, const std::string& c, const std::string& d, const std::string& e) {
    const Ped me = game::me();
    if (a == "fly") { if (g_phase == Phase::Off) startFlight(me, !(ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me))); }
    else if (a == "land") g_labPress = aFly;
    else if (a == "spmode") g_spLabMode = atoi(b.c_str()), util::log("lab: hero: Superpowers climb mode %d", g_spLabMode);
    else if (a == "spcmd") util::log("lab: hero: Superhero.command '%s': %d", b.c_str(), int(spCommand(b.c_str())));
    else if (a == "sponly") util::log("lab: hero: flight only: %d lines", spFlightOnly());
    else if (a == "spstate") {
        const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE), at = game::coords(me);
        util::log("lab: hero: sp powers %d flying %d climb %.2f level %.1f posed %d at %.1f %.1f %.2f vel %.1f %.1f %.1f above %.2f hover w %.2f",
                  g_spPowers, g_spFlying, g_spClimb, g_spLevel, int(g_spPosed), at.x, at.y, at.z, v.x, v.y, v.z,
                  ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE), g_weight[pHover]);
        util::log("lab: hero: late script %d upright %d lean %.1f saw pitch %.2f now pitch %.2f", int(g_spLateOn), int(g_spLateRot),
                  g_spLateLean, g_spLateSaw, ENTITY::GET_ENTITY_ROTATION(me, 2).x);
    }
    else if (a == "heat") g_labHeat = b == "on";
    else if (a == "reload") loadPoses(false), flightpose::load(true);
    else if (a == "anim") util::log("lab: hero anim: %s", flightpose::state().c_str());
    else if (a == "defaults") loadPoses(true);
    else if (a == "pose") {  // hold one pose fully on, standing where you are
        for (int i = 0; i < pCount; ++i) g_weight[i] = (b == kPoseNames[i]) ? 1.f : 0.f;
        g_labHold = true;
        applyPose(me);
    } else if (a == "turn" && bonesOk()) {
        const int tag = boneTag(b);
        const BOOL ok = bones().set(me, tag, float(atof(c.c_str())), float(atof(d.c_str())), float(atof(e.c_str())));
        g_applied[tag] = Turn{float(atof(c.c_str())), float(atof(d.c_str())), float(atof(e.c_str()))};
        g_posed = me;
        util::log("lab: hero turn %s (tag %d) %s %s %s: %d", b.c_str(), tag, c.c_str(), d.c_str(), e.c_str(), int(ok));
    } else if (a == "posefly") {  // posefly NAME LEAN: held 1.5 m up, leaning, that pose fully on (for pose pictures)
        const Vector3 at = game::coords(me);
        ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
        game::teleport(me, v3(at.x, at.y, at.z + 1.5f));
        const float h = ENTITY::GET_ENTITY_HEADING(me);
        ENTITY::SET_ENTITY_ROTATION(me, v3(fromDeg(-float(atof(c.c_str()))), 0.f, fromDeg(h)), 2, FALSE);
        for (int i = 0; i < pCount; ++i) g_weight[i] = (b == kPoseNames[i]) ? 1.f : 0.f;
        g_labHold = true;
        applyPose(me);
    } else if (a == "unfly") {  // back down after posefly
        g_labHold = false;
        clearPose();
        ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
        const float h = ENTITY::GET_ENTITY_HEADING(me);
        ENTITY::SET_ENTITY_ROTATION(me, v3(0, 0, fromDeg(h)), 2, FALSE);
    } else if (a == "steer") {  // steer YAW PITCH (degrees) | steer off
        g_labSteer = b != "off";
        g_labYaw = float(atof(b.c_str())), g_labPitch = float(atof(c.c_str()));
    } else if (a == "clear") g_labHold = false, clearPose();
    labState();
}

int g_flightMenuId = -1;
bool* flightOn() { return &g_o.flight; }
int flightMenu() { return g_flightMenuId; }
std::string howToFly() {
    return "Take off: double-tap Jump (Space / A), or press Fly (Caps Lock / d-pad left). Fly: W / S or the left stick, "
           "forward is where the camera looks; A / D or the stick to the sides. Up and down: Space and Ctrl, or RT and LT. "
           "Boost: hold Shift, or click the left stick; double-tap Jump while boosting to go faster each time. Hover: let "
           "go of everything. Fly into a wall to stand on it (Wall Walk). Land: fly down to the ground (dive fast for a "
           "superhero landing), or press Fly again.";
}

int buildMenu() {
    const int id = ui::create("Superhero", "hero");
    const int flightM = ui::create("Flight Settings", "hero_flight");
    g_flightMenuId = flightM;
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
    const int spM = ui::create("Superpowers Mod", "hero_superpowers");
    ui::get(spM)
        .info("Superpowers Mod", "ForestHue's GTA VI Superpowers (Superhero.asi): flight, heat vision, cold breath, ki blasts, "
              "Fus Ro Dah, super speed, jump and punches, Wait and Fast Travel. Put Superhero.asi in the mods folder beside "
              "Riptide (keep Riptide's ViceHook.dll). Riptide fits its keys around its own and leaves the flying to it.",
              [] { return std::string(g_superpowers ? "loaded" : "not installed"); })
        .info("Its Powers", "Flight Only: on just while you fly. Take off: double-tap Space (d-pad left, or A tapped in the air, "
              "on a controller).",
              [] { return std::string(!g_superpowers ? "-" : g_spFlying ? "on, flying" : g_spPowers ? "on" : "off"); })
        .toggle("Flight Only", &g_spFlightOnly, "On: its powers come on just for a flight and go off once you've landed, so its "
                "super speed, super jump, punches and extra health never are; Riptide's own work the rest of the time. Off: its "
                "powers stay on.")
        .toggle("Keep Its Powers On", &g_spAlwaysOn, "With Flight Only off: its powers go off when the mods reload and with its "
                "own toggle key, and Riptide turns them back on within a few seconds.")
        .action("Turn Off Its Other Keys", "Turns off the keys of its other powers (beams, ki, shout, punches, Wait, Fast Travel) and its "
                "RB combos; on a controller its double-tapped X goes too (d-pad left or A takes off, RT climbs, LT descends, a "
                "left stick click boosts). Its speed, jump height and health are in its own Superhero.ini.", [] {
            const int n = spFlightOnly();
            if (n < 0) util::notify("The Superpowers mod isn't loaded (no Superhero_Controls.ini)");
            else if (n == 0) util::notify("Already flight only");
            else util::notify("Flight only: %d of its keys turned off or moved", n);
        })
        .toggle("Climb Where You Look", &g_spPitch, "Flying forward, you climb and dive where the camera points; RT climbs "
                "too. Off: only its own Up and Down keys.")
        .toggle("Floating Stance", &g_spStance, "Hovering: Riptide's floating stance in place of its own.")
        .toggle("Upright Flying", &g_spUpright, "Flying: Riptide's floating stance too, leaning a little into the move, until "
                "you go really fast (Superman Pose From); then its flat Superman pose.")
        .integer("Superman Pose From", &g_spFastSpeed, 15, 150, 5, "%d m/s", "From this speed on, its flat flying pose.")
        .toggle("Quiet Its Pop-Ups", &g_spQuiet, "Its notices (Superhero ON / OFF) and the controls panel that flashes as its "
                "powers come on stay off screen.")
        .toggle("No Wind Lines", &g_spNoStreaks, "The thin white air lines it draws across the screen in flight stay off "
                "(with Flight Only on).")
        .toggle("Fly With D-Pad Left / A", &g_spPadFly, "Riptide's Fly key (d-pad left, Caps Lock) takes off and lands, and so "
                "does A tapped in the air (double-tapped in flight).")
        .toggle("Use Riptide's Own Flight", &g_useOwnFlight, "Off: with the Superpowers mod loaded it does the flying and the "
                "heat vision, and Riptide's own flight and Heat Vision wait. On: Riptide's own work too (they share keys).")
        .info("Powers On / Off", "Turns its powers on or off (keyboard / controller).", [] { return spKey("PowersToggle"); })
        .info("Flight On / Off", "Also: double-tap Space (keyboard); d-pad left, or A twice in the air (controller).", [] { return spKey("Flight"); })
        .info("Climb / Super Jump", "Hold to climb while flying; move and press it for a super jump.", [] { return spKey("Up"); })
        .info("Descend", "Down while flying.", [] { return spKey("Down"); })
        .info("Boost", "Faster while flying.", [] { return spKey("Boost"); })
        .info("Heat Vision", "Hold: red beams from the eyes where the camera looks.", [] { return spKey("Heat"); })
        .info("Cold Breath", "Hold: freezes people and cars.", [] { return spKey("Cold"); })
        .info("Ki Blast", "Hold to charge (two seconds for the big one), let go to fire.", [] { return spKey("Ki"); })
        .info("Fus Ro Dah", "The shout that throws everything in front of you.", [] { return spKey("Shout"); })
        .info("Super Punch / Kick", "Unarmed.", [] { return spKey("Punch"); })
        .info("Show Its Controls", "Its own help on screen.", [] { return spKey("Help"); })
        .info("Wait", "Skip 1 to 24 hours.", [] { return spKey("Wait"); })
        .info("Fast Travel", "On the map, with a waypoint set.", [] { return spKey("FastTravel"); })
        .action("Fit Its Keys Around Riptide's", "Moves the mod's keys that land on Riptide's (or VODKA's) to free ones. "
                "Only keys still at the mod's defaults change. It reads them again within a second.", [] {
            const int n = spFitKeys();
            if (n < 0) util::notify("The Superpowers mod isn't loaded (no Superhero_Controls.ini)");
            else if (n == 0) util::notify("Its keys already fit around Riptide's");
            else util::notify("Moved %d of its keys off Riptide's", n);
        });
    ui::get(flightM)
        .link("Superpowers Mod", spM, "ForestHue's Superpowers mod, in Riptide: its controls, and whether Riptide's own flight "
              "waits for it.")
        .toggle("Flight", &g_o.flight, "Fly like Superman: double-tap Jump (Space / A) to take off.")
        .info("How to Fly", howToFly(), [] { return std::string("Space Space / A A"); })
        .info("Flying Poses Work", "Riptide's poses are made from your character's bones. They need ViceHook 0.20 or newer.",
              [] { return std::string(bonesOk() ? "yes" : "needs a newer ViceHook"); })
        .integer("Flying Speed", &g_o.speed, 5, 120, 5, "%d m/s", "How fast you fly. 30 m/s is about 108 km/h.")
        .integer("Boost", &g_o.boost, 2, 10, 1, "x%d", "Hold Shift (L3) while flying forward: this many times faster.")
        .integer("Acceleration", &g_o.accel, 25, 400, 25, "%d%%", "How quickly the speed builds and fades. Lower feels heavier.")
        .toggle("Double-Tap Jump to Fly", &g_o.doubleJump, "Double-tap Jump (Space / A) to take off.")
        .toggle("Faster and Faster", &g_o.speedTiers, "While boosting (Shift / click the left stick), double-tap Jump (Space / A) "
                "to go faster, again and again: up to 4 times. Letting go of the boost goes back to the plain boost.")
        .toggle("Wall Walk", &g_o.wallWalk, "Fly into the side of a building to land on it, then walk up, down and along "
                "it: W / S (left stick) up and down, A / D along. Jump pushes off; walk over the top onto the roof.")
        .toggle("Flying Poses", &g_o.poses, "Riptide's own poses: fist forward, both arms at full boost, standing tall "
                "flying up, head first diving, a shoulder first into cars, light landings and the superhero landing. "
                "Off: the game's own pose. Tune them in Riptide\\flight_poses.ini.")
        .toggle("Lean Into the Flight", &g_o.lean, "The body tips forward as you fly and banks when you turn.")
        .toggle("Fly Into Things", &g_o.impacts, "Fly into cars and people at speed: you turn a shoulder into a car, smash "
                "its glass and body in and throw it, and fly on through. Harder the faster you go.")
        .toggle("Superhero Landing", &g_o.heroLanding, "A fast dive to the ground lands on one knee and throws everything round you.")
        .integer("Landing Shockwave", &g_o.landForce, 0, 400, 25, "%d%%", "How hard the superhero landing throws things.")
        .toggle("Can't Be Hurt While Flying", &g_o.invincible, "Nothing hurts you in the air.")
        .toggle("Flight Camera", &g_o.chaseCam, "A camera behind and above you while you fly, that pulls back and widens with "
                "speed. Off: the game's own camera (lying flat, it sits at your feet).")
        .integer("Camera Distance", &g_o.camDist, 50, 250, 10, "%d%%", "How far behind you the flight camera follows.")
        .action("Reload Poses", "Reads Riptide\\flight_poses.ini again (after editing it).", [] {
            loadPoses(false);
            util::notify("Flying poses reloaded");
        });
    ui::get(heatM)
        .toggle("Sets Fires", &g_o.heatFire, "The beams set people and the ground on fire.")
        .toggle("Blows Up Cars", &g_o.heatExplode, "A car held in the beams for a second and a half blows up.")
        .integer("Range", &g_o.heatRange, 50, 1000, 50, "%d m", "How far the beams reach.")
        .integer("Beam Width", &g_o.beamWidth, 25, 300, 25, "%d%%", "How thick the beams are drawn.");
    bindRows(ui::get(keysM), false);
    bindRows(ui::get(padM), true);
    return id;
}
}  // namespace hero
