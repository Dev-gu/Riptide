// Riptide 1.19.0 - Flight animation: the whole body posed like an animation while you fly.
//
// The earlier flying poses turned bones on top of whatever the game was playing (a fall or an idle), and the two
// fought: arms twisted, wrists bent, a body that looked hurt (the owner 2026-12-21). Here the flying body is written into
// the skeleton the way the game writes its own animation: each bone's rotation is set outright, from a pose described
// as turns of a T-posed body, and the game's own animation is faded out under it.
//
// How:
//   - the pose engine is VI Emotes' (vip_pose_core.hpp, MIT): it retargets per-bone world turns from a T-pose (a
//     ".vian" clip) onto the ped's own skeleton (its bind pose), the way the VI Emotes and animacoes-gta6 mods play
//     Mixamo clips in GTA VI. Our clip is a live one-frame clip whose turns are rebuilt every frame from the poses in
//     flight_anims.ini, blended by the weights hero.cpp eases (fly, boost, rise, dive, smash);
//   - it runs on Body Shape's pose hook (bodyshape.cpp, the game's pose routine 0x04DA5740): after the game posed
//     the skeleton, the bone rotations are slerped toward ours by the master weight and the object-space transforms
//     rebuilt. No second hook on the routine.
//   - bind pose and bone parents read the way VI Emotes reads them (the skeleton's bone groups, routine 0x04DA5A50),
//     signature-checked for game build 1.0.2.1, every read under SEH; any fault switches it off for the session and
//     the old bone turns take over.
#include "kerosene.h"
#include "rfight.h"
#include "rflight.h"
#include "vip_pose_core.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace posehooks {  // both engines, yours and the one for whoever you hold (victimpose.cpp), ride on the same hooks
using Stage = void (*)(uintptr_t);
std::string add(Stage pose, Stage built, Stage cloth, Stage clothDone);
}  // namespace posehooks
#ifndef POSE_SECOND
namespace {
std::atomic<posehooks::Stage> g_also[4];
template <int I, posehooks::Stage F> void both(uintptr_t a) {
    F(a);
    if (const posehooks::Stage f = g_also[I].load(std::memory_order_acquire)) f(a);
}
}  // namespace
#endif

namespace flightpose {
namespace {
using vip::Q;
using vip::V3;

// ---- the clip's bones (Mixamo T-pose directions in S space: right -x, forward -y, up +z) ------------------------
struct BoneDef { std::string name; int parent; int child; uint32_t flags; V3 dir; };
std::vector<BoneDef> g_bones;
std::map<std::string, int> g_boneIx;  // lower-case name -> entry
int g_hand[2] = {-1, -1};             // L, R
struct Finger { int entry; int side; int seg; bool thumb; };
std::vector<Finger> g_fingers;

int addBone(const std::string& name, const std::string& parent, uint32_t flags, V3 dir) {
    BoneDef b{name, parent.empty() ? -1 : g_boneIx.at(util::lower(parent)), -1, flags, dir};
    g_bones.push_back(b);
    const int ix = int(g_bones.size()) - 1;
    g_boneIx[util::lower(name)] = ix;
    return ix;
}
void link(const std::string& bone, const std::string& child) {
    g_bones[g_boneIx.at(util::lower(bone))].child = g_boneIx.at(util::lower(child));
}
void buildBones() {
    if (!g_bones.empty()) return;
    const V3 none{0, 0, 0}, down{0, 0, -1};
    addBone("SKEL_Pelvis", "", vip::kPelvis, none);
    // The spine doesn't hang off the hips in this game: it has its own root next to them, which has to go where they go.
    addBone("SKEL_Spine_Root", "SKEL_Pelvis", 0, none);
    addBone("SKEL_Spine0", "SKEL_Pelvis", 0, none);
    addBone("SKEL_Spine1", "SKEL_Spine0", 0, none);
    addBone("SKEL_Spine2", "SKEL_Spine1", 0, none);
    addBone("SKEL_Neck0", "SKEL_Spine2", 0, none);
    addBone("SKEL_Neck1", "SKEL_Neck0", 0, none);
    addBone("SKEL_Head", "SKEL_Neck0", 0, none);
    for (int side = 0; side < 2; ++side) {
        const std::string S = side == 0 ? "L" : "R";
        const float x = side == 0 ? 1.f : -1.f;  // the left arm points +x in the T-pose
        addBone("SKEL_" + S + "_Clavicle", "SKEL_Spine2", 0, none);
        addBone("SKEL_" + S + "_UpperArm", "SKEL_" + S + "_Clavicle", vip::kAlignChild, V3{x, 0, 0});
        addBone("SKEL_" + S + "_Forearm", "SKEL_" + S + "_UpperArm", vip::kAlignChild, V3{x, 0, 0});
        g_hand[side] = addBone("SKEL_" + S + "_Hand", "SKEL_" + S + "_Forearm", vip::kAlignChild, V3{x, 0, 0});
        link("SKEL_" + S + "_UpperArm", "SKEL_" + S + "_Forearm");
        link("SKEL_" + S + "_Forearm", "SKEL_" + S + "_Hand");
    }
    for (int side = 0; side < 2; ++side) {
        const std::string S = side == 0 ? "L" : "R";
        addBone("SKEL_" + S + "_Thigh", "SKEL_Pelvis", vip::kAlignChild, down);
        addBone("SKEL_" + S + "_Calf", "SKEL_" + S + "_Thigh", vip::kAlignChild, down);
        addBone("SKEL_" + S + "_Foot", "SKEL_" + S + "_Calf", 0, none);
        addBone("SKEL_" + S + "_Toe0", "SKEL_" + S + "_Foot", 0, none);
        link("SKEL_" + S + "_Thigh", "SKEL_" + S + "_Calf");
        link("SKEL_" + S + "_Calf", "SKEL_" + S + "_Foot");
    }
    // fingers: GTA VI has Finger00-02 (thumb) and Finger?1-?3 (the ?0 bone sits in the palm)
    for (int side = 0; side < 2; ++side) {
        const std::string S = side == 0 ? "L" : "R";
        const float x = side == 0 ? 1.f : -1.f;
        for (int f = 0; f < 5; ++f) {
            std::string prev = "SKEL_" + S + "_Hand";
            for (int k = 0; k < 3; ++k) {
                const int seg = f == 0 ? k : k + 1;
                const std::string nm = "SKEL_" + S + "_Finger" + std::to_string(f) + std::to_string(seg);
                const V3 d = f == 0 ? vip::norm(V3{x * 0.7f, -0.7f, 0}) : V3{x, 0, 0};
                const int e = addBone(nm, prev, k < 2 ? vip::kAlignChild : vip::kAlignParent, k < 2 ? d : V3{0, 0, 0});
                if (k > 0) link(prev, nm);
                g_fingers.push_back({e, side, k, f == 0});
                prev = nm;
            }
        }
        link("SKEL_" + S + "_Hand", "SKEL_" + S + "_Finger21");  // the hand itself goes on from the forearm, not only its joint
    }
}

// ---- poses: flight_anims.ini ------------------------------------------------------------------------------------
// A bone line: turns about the body's axes, applied in the order written, from the T-pose (or from another bone's
// turn with @BONE first). R = the body's right-hand axis (+ leans back / lifts forward, - leans forward / bends a
// knee back), F = forward axis (+ drops the right arm, lifts the left), U = up axis (+ swings the right arm forward,
// - the left). A bone not written follows its parent.
struct Op { char axis; float deg; };
struct BoneLine { int follow = -1; std::vector<Op> ops; };
struct PoseDef {
    std::map<int, BoneLine> lines;
    float curl[2] = {0.25f, 0.25f};  // L, R: 0 open hand, 1 fist
    float flutter = 0.f;             // legs flutter at speed (degrees)
    float breathe = 1.5f;            // chest rise (degrees)
    float sway = 0.f;                // the free arm and legs drift in the wind (degrees)
};
std::map<std::string, PoseDef> g_poses;
constexpr int kAnimsVersion = 1;

const char* const kDefaultAnims =
    "# Riptide flying animation (whole body). Delete this file to get the defaults back; in the lab: hero reload.\n"
    "version = 1\n"
    "# A pose is written as a body standing up: the flight tilts the whole body (flight_poses.ini *.tilt).\n"
    "# BONE = turns from the T-pose, applied in order: R (right axis: + back/up, - forward/down), F (forward axis:\n"
    "#   + right arm down, left arm up), U (up axis: + right arm forward, - left arm forward). @BONE first: start\n"
    "#   from that bone's turn. Bones not written follow their parent. curl = left, right (0 open, 1 fist).\n"
    "\n"
    "# Flying: right fist out in front, left arm along the side, right knee a little bent, toes pointed\n"
    "fly.SKEL_Spine0 = R 3\n"
    "fly.SKEL_Spine2 = @SKEL_Spine1, R 4\n"
    "fly.SKEL_Neck0 = @SKEL_Spine2, R 18\n"
    "fly.SKEL_Head = @SKEL_Neck0, R 36\n"
    "fly.SKEL_R_UpperArm = F -96, U 90, R -6\n"
    "fly.SKEL_L_UpperArm = F -78, R -12\n"
    "fly.SKEL_L_Forearm = @SKEL_L_UpperArm, R 12\n"
    "fly.SKEL_L_Thigh = F -3\n"
    "fly.SKEL_L_Calf = @SKEL_L_Thigh, R -6\n"
    "fly.SKEL_L_Foot = @SKEL_L_Calf, R -55\n"
    "fly.SKEL_R_Thigh = F 3, R 8\n"
    "fly.SKEL_R_Calf = @SKEL_R_Thigh, R -38\n"
    "fly.SKEL_R_Foot = @SKEL_R_Calf, R -50\n"
    "fly.curl = 0.6, 1\n"
    "fly.flutter = 4\n"
    "fly.sway = 3\n"
    "\n"
    "# Boosting: both fists out in front together, legs straight together\n"
    "boost.SKEL_Spine0 = R 3\n"
    "boost.SKEL_Spine2 = @SKEL_Spine1, R 4\n"
    "boost.SKEL_Neck0 = @SKEL_Spine2, R 18\n"
    "boost.SKEL_Head = @SKEL_Neck0, R 38\n"
    "boost.SKEL_R_UpperArm = F -98, U 90, R -5\n"
    "boost.SKEL_L_UpperArm = F 98, U -90, R -5\n"
    "boost.SKEL_L_Thigh = F -3\n"
    "boost.SKEL_L_Calf = @SKEL_L_Thigh, R -4\n"
    "boost.SKEL_L_Foot = @SKEL_L_Calf, R -60\n"
    "boost.SKEL_R_Thigh = F 3\n"
    "boost.SKEL_R_Calf = @SKEL_R_Thigh, R -6\n"
    "boost.SKEL_R_Foot = @SKEL_R_Calf, R -60\n"
    "boost.curl = 1, 1\n"
    "boost.flutter = 2\n"
    "boost.sway = 1.5\n"
    "\n"
    "# Flying straight up: standing tall, right fist up, left arm down, head up\n"
    "rise.SKEL_Neck0 = @SKEL_Spine2, R 6\n"
    "rise.SKEL_Head = @SKEL_Neck0, R 14\n"
    "rise.SKEL_R_UpperArm = F -92, U 90, R -4\n"
    "rise.SKEL_L_UpperArm = F -80, R -8\n"
    "rise.SKEL_L_Forearm = @SKEL_L_UpperArm, R 10\n"
    "rise.SKEL_L_Thigh = F -3\n"
    "rise.SKEL_L_Calf = @SKEL_L_Thigh, R -5\n"
    "rise.SKEL_L_Foot = @SKEL_L_Calf, R -45\n"
    "rise.SKEL_R_Thigh = F 3, R 6\n"
    "rise.SKEL_R_Calf = @SKEL_R_Thigh, R -24\n"
    "rise.SKEL_R_Foot = @SKEL_R_Calf, R -45\n"
    "rise.curl = 0.6, 1\n"
    "rise.flutter = 3\n"
    "rise.sway = 3\n"
    "\n"
    "# Diving: both arms out ahead, head up toward where you're going\n"
    "dive.SKEL_Spine0 = R 2\n"
    "dive.SKEL_Neck0 = @SKEL_Spine2, R 20\n"
    "dive.SKEL_Head = @SKEL_Neck0, R 40\n"
    "dive.SKEL_R_UpperArm = F -100, U 90, R -8\n"
    "dive.SKEL_L_UpperArm = F 100, U -90, R -8\n"
    "dive.SKEL_L_Thigh = F -3\n"
    "dive.SKEL_L_Calf = @SKEL_L_Thigh, R -4\n"
    "dive.SKEL_L_Foot = @SKEL_L_Calf, R -60\n"
    "dive.SKEL_R_Thigh = F 3\n"
    "dive.SKEL_R_Calf = @SKEL_R_Thigh, R -4\n"
    "dive.SKEL_R_Foot = @SKEL_R_Calf, R -60\n"
    "dive.curl = 1, 1\n"
    "dive.flutter = 3\n"
    "dive.sway = 1\n"
    "\n"
    "# Smashing into a car: shoulder first, arms tucked in front of the chest, knees up\n"
    "smash.SKEL_Spine0 = R -8\n"
    "smash.SKEL_Spine2 = @SKEL_Spine1, R -6\n"
    "smash.SKEL_Head = @SKEL_Neck0, R -10\n"
    "smash.SKEL_R_UpperArm = F 55, U 70\n"
    "smash.SKEL_R_Forearm = @SKEL_R_UpperArm, U 95\n"
    "smash.SKEL_L_UpperArm = F -55, U -70\n"
    "smash.SKEL_L_Forearm = @SKEL_L_UpperArm, U -95\n"
    "smash.SKEL_L_Thigh = R 45\n"
    "smash.SKEL_L_Calf = @SKEL_L_Thigh, R -85\n"
    "smash.SKEL_L_Foot = @SKEL_L_Calf, R -30\n"
    "smash.SKEL_R_Thigh = R 30\n"
    "smash.SKEL_R_Calf = @SKEL_R_Thigh, R -70\n"
    "smash.SKEL_R_Foot = @SKEL_R_Calf, R -30\n"
    "smash.curl = 1, 1\n";

std::wstring animsPath() { return util::dataDir() + L"flight_anims.ini"; }
int g_fileVersion = 0;
bool g_loaded = false;

void parse(const std::string& text) {
    buildBones();
    g_poses.clear();
    g_fileVersion = 0;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = util::trim(line.substr(0, eq)), val = util::trim(line.substr(eq + 1));
        if (key == "version") { g_fileVersion = atoi(val.c_str()); continue; }
        const size_t dot = key.find('.');
        if (dot == std::string::npos) continue;
        const std::string pose = util::lower(key.substr(0, dot)), what = util::lower(key.substr(dot + 1));
        PoseDef& P = g_poses[pose];
        if (what == "curl") { sscanf(val.c_str(), " %f , %f", &P.curl[0], &P.curl[1]); continue; }
        if (what == "flutter") { P.flutter = float(atof(val.c_str())); continue; }
        if (what == "breathe") { P.breathe = float(atof(val.c_str())); continue; }
        if (what == "sway") { P.sway = float(atof(val.c_str())); continue; }
        auto it = g_boneIx.find(what);
        if (it == g_boneIx.end()) { util::log("flightpose: unknown bone '%s' in flight_anims.ini", what.c_str()); continue; }
        BoneLine L;
        std::stringstream parts(val);
        std::string part;
        while (std::getline(parts, part, ',')) {
            part = util::trim(part);
            if (part.empty()) continue;
            if (part[0] == '@') {
                auto f = g_boneIx.find(util::lower(util::trim(part.substr(1))));
                if (f != g_boneIx.end()) L.follow = f->second;
                continue;
            }
            const char ax = char(toupper(static_cast<unsigned char>(part[0])));
            if (ax != 'R' && ax != 'F' && ax != 'U') continue;
            L.ops.push_back({ax, float(atof(part.c_str() + 1))});
        }
        P.lines[it->second] = L;
    }
}

Q axisQ(char ax, float deg) {
    const V3 a = ax == 'R' ? V3{-1, 0, 0} : ax == 'F' ? V3{0, -1, 0} : V3{0, 0, 1};
    const float h = deg * 0.0087266463f;
    const float s = std::sin(h);
    return Q{a.x * s, a.y * s, a.z * s, std::cos(h)};
}

// The world turn of every clip bone for one pose at time t (seconds), at a speed (m/s).
void poseRow(const PoseDef& P, float t, float speed, std::vector<Q>& row) {
    const size_t n = g_bones.size();
    row.assign(n, Q{});
    const float fast = std::fmin(1.f, std::fmax(0.f, (speed - 6.f) / 30.f));
    for (size_t e = 0; e < n; ++e) {
        auto it = P.lines.find(int(e));
        Q base = g_bones[e].parent >= 0 ? row[g_bones[e].parent] : Q{};
        if (it != P.lines.end()) {
            base = it->second.follow >= 0 && it->second.follow < int(e) ? row[it->second.follow] : Q{};
            Q local{};
            for (const Op& o : it->second.ops) local = vip::qnorm(vip::mul(axisQ(o.axis, o.deg), local));
            base = vip::qnorm(vip::mul(base, local));
        }
        // life: breathing in the chest, the legs fluttering in the wind at speed, the free arm drifting
        const std::string& nm = g_bones[e].name;
        Q extra{};
        if (nm == "SKEL_Spine2") extra = axisQ('R', P.breathe * std::sin(t * 1.7f));
        else if (nm == "SKEL_L_Calf" || nm == "SKEL_R_Calf") {
            const float ph = nm[5] == 'L' ? 0.f : 2.1f;
            extra = axisQ('R', -(P.flutter * fast) * (0.5f + 0.5f * std::sin(t * 7.5f + ph)));
        } else if (nm == "SKEL_L_Thigh" || nm == "SKEL_R_Thigh") {
            const float ph = nm[5] == 'L' ? 0.6f : 2.4f;
            extra = axisQ('R', P.sway * std::sin(t * 1.3f + ph));
        } else if (nm == "SKEL_L_UpperArm") {
            extra = axisQ('R', P.sway * std::sin(t * 1.1f + 1.f));
        }
        if (extra.w < 0.99999f) base = vip::qnorm(vip::mul(base, extra));
        row[e] = base;
    }
    // fingers: a hand from open to a fist. The T-pose palm faces down: curling turns the fingers down (left: about
    // +y, right: about -y), each joint a little more than the one before.
    for (const Finger& f : g_fingers) {
        const float c = std::fmin(1.f, std::fmax(0.f, P.curl[f.side]));
        static const float kFist[3] = {85.f, 185.f, 245.f}, kOpen[3] = {12.f, 24.f, 32.f};
        static const float kThumbFist[3] = {25.f, 55.f, 80.f}, kThumbOpen[3] = {5.f, 10.f, 14.f};
        const float deg = f.thumb ? kThumbOpen[f.seg] + (kThumbFist[f.seg] - kThumbOpen[f.seg]) * c
                                  : kOpen[f.seg] + (kFist[f.seg] - kOpen[f.seg]) * c;
        const float h = deg * 0.0087266463f * (f.side == 0 ? 1.f : -1.f);
        const Q curl{0, std::sin(h), 0, std::cos(h)};
        row[f.entry] = vip::qnorm(vip::mul(row[g_hand[f.side]], curl));
    }
}

// ---- the engine ------------------------------------------------------------------------------------------------
constexpr uint64_t kParentOfRva = 0x04DA5A50u;
constexpr uint8_t kParentOfSig[10] = {0x4C, 0x8B, 0x41, 0x18, 0x8B, 0x81, 0xD0, 0x01, 0x00, 0x00};
using ParentOfFn = int (*)(void* state, int bone);

bool isPtr(const void* p) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return a >= 0x10000u && a < 0x00007FFFFFFFFFFFull;
}
bool sehSig(uint64_t base, uint64_t rva, const uint8_t* sig, size_t len) {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(base + rva), sig, len) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool sehCopy(void* to, uint64_t from, size_t n) {
    __try {
        std::memcpy(to, reinterpret_cast<const void*>(from), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// From VI Emotes (MIT): the bone count and bind pose, from the skeleton's bone groups.
int sehBoneCount(const uint8_t* state) {
    __try {
        if (!isPtr(state)) return -1;
        const uint32_t groups = *reinterpret_cast<const uint32_t*>(state + 0x14);
        if (groups == 0 || groups > 64) return -1;
        int n = 0;
        for (uint32_t gi = 0; gi < groups; ++gi) {
            const uint8_t* grp = *reinterpret_cast<uint8_t* const*>(state + 0x18 + 8 * gi);
            if (!isPtr(grp)) return -1;
            n += *reinterpret_cast<const uint16_t*>(grp + 0x6C);
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}
bool sehReadBind(const uint8_t* state, int n, float* rot4, float* pos3, int* parent, ParentOfFn parentOf) {
    __try {
        const uint32_t groups = *reinterpret_cast<const uint32_t*>(state + 0x14);
        int b = 0;
        for (uint32_t gi = 0; gi < groups; ++gi) {
            const uint8_t* grp = *reinterpret_cast<uint8_t* const*>(state + 0x18 + 8 * gi);
            if (!isPtr(grp)) return false;
            const int cnt = *reinterpret_cast<const uint16_t*>(grp + 0x6C);
            const uint8_t* def = *reinterpret_cast<uint8_t* const*>(grp + 0x28);
            if (cnt > 0 && !isPtr(def)) return false;
            for (int i = 0; i < cnt && b < n; ++i, ++b) {
                const float* r = reinterpret_cast<const float*>(def + 0x50 * i);
                std::memcpy(rot4 + 4 * b, r, 16);
                std::memcpy(pos3 + 3 * b, r + 4, 12);
            }
        }
        for (int i = 0; i < n; ++i) parent[i] = parentOf(const_cast<uint8_t*>(state), i);
        return b == n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

constexpr size_t kMove = 0x178, kMoveFloats = 12;  // in a spring solver: the speed it's told for a body that was moved
struct Engine {
    std::mutex mtx;
    std::atomic<uintptr_t> target{0};   // the skeleton posed
    std::atomic<float> weight{0.f};     // how much of the body is ours
    std::atomic<int> fault{0};
    ParentOfFn parentOf = nullptr;
    vip::Clip clip;
    vip::Skeleton skel;
    vip::Retarget rt;
    bool prepared = false, failed = false;
    std::vector<int> entryBone;
    std::vector<Q> outRot;
    std::vector<V3> outPos;
    std::vector<Q> row;                 // the turns to show (written by the script fiber)
    bool rowNew = false;
    uint32_t frames = 0;
    std::string why;                    // why it isn't running
    // Riptide Flight (show): the hips are ours too, held at the rig's own place plus `lift` (m, up), and so is what's
    // above them (the root), so nothing the game plays underneath shows through.
    bool hips = false;
    float lift = 0.f;                   // carry(): the whole skeleton higher by this (m)...
    Q lean{};                           // ...and leaned by this about the hips (model space)
    std::vector<int> above;             // the bones between the hips and the root, the root too
    int spineRoot = -1;
    std::atomic<float> faceTurn{0.f};   // turns the posed body round in the rig (deg): 180 where nothing over the hips does it
    bool backwards = false;             // the rig was made facing the other way (its left is on the right)
    Q round{};                          // how the game itself turns the topmost bone to face the way the character goes
    float foot[2] = {}, toe[2] = {};    // how high the ankle and toe joints are over the sole, standing
    float hipHeight = 0.f;              // the hips over the sole, standing
    float hipZ = 0.f;                   // the hips over the ped's own origin
    rfight::Rig rig{};                  // where the joints sit from each other, for moves that plant feet and land fists
    bool measured = false;
    // the animation frame (applyFrame): which numbers in it are each bone's
    struct Track { int bone; int rot, pos; };
    std::vector<Track> tracks, helpers; // ours; the muscle and roll bones on the arms
    const uint8_t* records = nullptr;   // the map `tracks` was read from
    int prefix = 0;                     // bones of the body itself (what's worn and carried comes after)
    std::atomic<double> framedAt{-10};  // when the pose last went into a frame
    std::atomic<int> settle{0};         // cloth jobs left to start from rest (a new pose, not a swing into it)
    uint8_t* rested[16] = {};           // the spring solvers told to, until their job is done
    std::atomic<bool> windOn{false};    // hair and clothes feel `wind` as how fast the body moves, not its real speed
    std::atomic<float> wind[3] = {};    // world, m/s
    struct Blown { uint8_t* solver; float was[kMoveFloats]; } blown[16] = {};  // the solvers it's written in, until their job is done
    std::atomic<uint32_t> blew{0};
    std::atomic<uint32_t> built{0}, cloth{0}, wroteRot{0}, stale{0};
    struct Mark { uint32_t bits[4]; } marks[16] = {};  // what we last wrote, so a half-blended frame isn't blended twice
    int markNext = 0;
};
Engine g;
std::string g_hookWhy;                  // "" in place, else why not (once a session)
bool g_hookTried = false;
uint64_t g_pedObj = 0;

void makeClip() {
    vip::Clip& c = g.clip;
    c = vip::Clip{};
    c.version = 2, c.fps = 30.f, c.frames = 1, c.loop = true;
    c.body = vip::from_columns({-1, 0, 0}, {0, -1, 0}, {0, 0, 1});
    c.entries.resize(g_bones.size());
    for (size_t e = 0; e < g_bones.size(); ++e) {
        vip::Entry& en = c.entries[e];
        en.tag = util::joaat(g_bones[e].name.c_str());
        en.parent_entry = g_bones[e].parent;
        en.child_entry = g_bones[e].child;
        en.flags = g_bones[e].flags;
        en.dir = g_bones[e].dir;
    }
    c.data.assign(c.stride(), 0.f);
    for (size_t e = 0; e < g_bones.size(); ++e) c.data[3 + 4 * e + 3] = 1.f;
}

// Where every joint of this skeleton sits from its parent when Riptide's own T-pose is on it, in the app's axes: what
// rfight.h works out legs, planted feet and fists with (the app's body.js measures its characters the same way).
void measureLocked() {
    const rflight::Q w = rflight::axis({0, 1, 0}, g.faceTurn.load());
    const Q whole = vip::qnorm(Q{float(w.x), float(-w.z), float(w.y), float(w.w)});
    const std::vector<float> was = g.clip.data;
    for (size_t e = 0; e < g.clip.entries.size(); ++e) {
        float* q = &g.clip.data[3 + 4 * e];
        q[0] = whole.x, q[1] = whole.y, q[2] = whole.z, q[3] = whole.w;
    }
    g.rt.evaluate(g.clip, g.skel, 0.f, g.outRot, g.outPos);
    g.clip.data = was;
    // From the hips up and down; the spine's root is where the hips are (placesLocked).
    const size_t n = g.skel.parent.size();
    std::vector<V3> at(n, V3{});
    std::vector<Q> turn(n, Q{});
    std::vector<char> on(n, 0);
    for (size_t b = 0; b < n; ++b) {
        const int p = g.skel.parent[b];
        if (int(b) == g.rt.pelvis || int(b) == g.spineRoot) { on[b] = 1, turn[b] = g.rt.world[b]; continue; }
        if (p < 0 || !on[p]) continue;
        on[b] = 1, at[b] = at[p] + vip::rotate(turn[p], g.skel.bind_pos[b]);
        turn[b] = g.rt.in_write[b] ? g.rt.world[b] : vip::qnorm(vip::mul(turn[p], g.skel.bind_rot[b]));
    }
    bool all = g.hipHeight > .5f && g.hipHeight < 1.6f;
    const auto place = [&](const char* name) {
        const auto it = g_boneIx.find(name);
        const int b = it == g_boneIx.end() ? -1 : g.entryBone[it->second];
        if (b < 0 || size_t(b) >= n || !on[b]) { all = false; return rflight::V{}; }
        const V3 m = vip::rotate(g.round, at[b]);  // right, ahead, up
        return rflight::V{-double(m.x), double(m.z), double(m.y)};
    };
    using rfight::sub;
    const rflight::V s0 = place("skel_spine0"), s1 = place("skel_spine1"), s2 = place("skel_spine2"), cl = place("skel_l_clavicle"), ua = place("skel_l_upperarm"), fa = place("skel_l_forearm"),
                     ha = place("skel_l_hand"), kn = place("skel_l_finger21"), th = place("skel_l_thigh"), ca = place("skel_l_calf"), fo = place("skel_l_foot"), to = place("skel_l_toe0");
    rfight::Rig r{};
    r.h = g.hipHeight, r.ankle = g.foot[0], r.ball = sub(to, fo), r.hip = th, r.thigh = rflight::length(sub(ca, th)), r.calf = rflight::length(sub(fo, ca));
    r.spine0 = s0, r.spine1 = sub(s1, s0), r.spine2 = sub(s2, s1), r.clav = sub(cl, s2), r.upper = sub(ua, cl);
    r.arm = rflight::length(sub(fa, ua)), r.fore = rflight::length(sub(ha, fa)), r.fist = rflight::length(sub(kn, ha)) + .015;
    g.measured = all && r.hip.x > .02 && r.ball.z > .03 && r.thigh > .2 && r.calf > .2 && r.arm > .1 && r.fore > .1 && r.fist > .03 && r.fist < .25;
    if (g.measured) g.rig = r;
    util::log("flightpose: body %s: hips %.3f, ankle %.3f, ball %.3f %.3f %.3f, thigh %.3f + %.3f at %.3f %.3f %.3f, shoulder %.3f %.3f %.3f, arm %.3f + %.3f, fist %.3f", g.measured ? "measured" : "NOT measured", r.h, r.ankle,
              r.ball.x, r.ball.y, r.ball.z, r.thigh, r.calf, r.hip.x, r.hip.y, r.hip.z, ua.x, ua.y, ua.z, r.arm, r.fore, r.fist);
}

// Game thread, inside the pose hook (under its SEH). Our pose on top of the game's, by the weight.
bool prepareLocked(uintptr_t skel) {
    const uint8_t* st = reinterpret_cast<const uint8_t*>(skel);
    const int n = sehBoneCount(st);
    if (n <= 0 || n > 1024) { g.why = "bone count " + std::to_string(n); return false; }
    std::vector<float> rot(4 * size_t(n)), pos(3 * size_t(n));
    std::vector<int> parent(n);
    if (!sehReadBind(st, n, rot.data(), pos.data(), parent.data(), g.parentOf)) { g.why = "bind pose unreadable"; return false; }
    g.skel.parent = parent;
    g.skel.bind_rot.resize(n);
    g.skel.bind_pos.resize(n);
    for (int b = 0; b < n; ++b) {
        g.skel.bind_rot[b] = {rot[4 * b], rot[4 * b + 1], rot[4 * b + 2], rot[4 * b + 3]};
        g.skel.bind_pos[b] = {pos[3 * b], pos[3 * b + 1], pos[3 * b + 2]};
        if (parent[b] >= b) { g.why = "bones not parents-first"; return false; }
    }
    g.skel.entry_bone = g.entryBone;
    for (int& b : g.skel.entry_bone)
        if (b >= n) b = -1;
    if (!g.rt.prepare(g.clip, g.skel)) { g.why = "retarget: " + g.rt.note; return false; }
    g.rt.configure_grounding(g.clip, g.skel, {}, {}, {}, false);  // the bind pose's own facing
    g.records = nullptr;
    g.prefix = 0;
    if (const uint8_t* first = *reinterpret_cast<uint8_t* const*>(st + 0x18)) sehCopy(&g.prefix, reinterpret_cast<uint64_t>(first) + 0x6C, 2);
    g.spineRoot = g.entryBone[g_boneIx.at("skel_spine_root")];
    g.above.clear();
    for (int b = g.skel.parent[g.rt.pelvis], guard = 0; b >= 0 && guard < 64; b = g.skel.parent[b], ++guard) g.above.push_back(b);
    const auto& at = g.rt.bind_world_pos;
    const int lf = g.rt.leg_bones[2], lt = g.rt.leg_bones[3], rf = g.rt.leg_bones[6], rt = g.rt.leg_bones[7];
    g.hipZ = at[g.rt.pelvis].z;
    g.hipHeight = 0.f;
    if (lf >= 0 && rf >= 0) {
        // The toe joint sits about 2.5 cm over the sole; without one, the ankle about 9 cm.
        const float sole = lt >= 0 && rt >= 0 ? std::fmin(at[lt].z, at[rt].z) - 0.025f : std::fmin(at[lf].z, at[rf].z) - 0.09f;
        g.foot[0] = at[lf].z - sole, g.foot[1] = at[rf].z - sole;
        g.toe[0] = lt >= 0 ? at[lt].z - sole : 0.f, g.toe[1] = rt >= 0 ? at[rt].z - sole : 0.f;
        g.hipHeight = g.hipZ - sole;
    }
    // Which way the rig itself faces. GTA VI's is made facing backwards, and its animations turn the topmost bone round.
    // The pose has to leave that turn where it is: made with the hips instead, easing in and out spun the whole body round,
    // and whatever else hangs off the top bone ended up on the wrong side.
    const int l = g.rt.leg_bones[0], r = g.rt.leg_bones[4];
    g.backwards = l >= 0 && r >= 0 && at[l].x > at[r].x;
    g.round = Q{};
    float now = 0.f;
    if (!g.above.empty()) {
        const int top = g.above.back(), slots = *reinterpret_cast<const int32_t*>(st + 0x1D8);
        const uintptr_t buf = *reinterpret_cast<const uintptr_t*>(st);
        const int slot = buf && slots > 0 && slots <= 2048 ? reinterpret_cast<const int16_t*>(buf + size_t(2 * slots + 1) * 48)[top] : -1;
        if (slot >= 0 && slot < slots) {
            const float* d = reinterpret_cast<const float*>(buf + size_t(slot) * 48);
            const Q by = vip::qnorm(vip::mul(vip::qnorm(Q{d[0], d[1], d[2], d[3]}), vip::conj(vip::qnorm(g.skel.bind_rot[top]))));
            now = 2.f * std::atan2(by.z, by.w) * 57.29578f;
            if (now > 180.f) now -= 360.f;
            if (now < -180.f) now += 360.f;
            if (std::fabs(now) > 90.f) g.round = Q{0, 0, 1, 0};
        }
    }
    g.faceTurn.store(g.backwards && g.round.w > .5f ? 180.f : 0.f);
    util::log("flightpose: the rig faces %s, the game has its top bone turned %.0f deg: %s", g.backwards ? "backwards" : "forwards", now,
              g.round.w < .5f ? "kept" : g.backwards ? "the hips are turned instead" : "nothing to turn");
    measureLocked();
    return true;
}

// How far the lowest point of the legs is below the hips (m, below is negative), in the turns just worked out, with the
// whole body leaning by `lean`.
float lowestLocked(const Q& lean) {
    static std::vector<V3> at;
    at.assign(g.skel.parent.size(), V3{});
    const int hips = g.rt.pelvis;
    for (int b : g.rt.leg_chain) {
        const int p = g.skel.parent[b];
        if (b == hips || p < 0 || !g.rt.in_write[b]) continue;  // the hips are the middle; what's above them doesn't move
        at[b] = at[p] + vip::rotate(g.rt.world[p], g.skel.bind_pos[b]);
    }
    const Q all = vip::mul(lean, g.round);
    float low = 9.f;
    for (int s = 0; s < 2; ++s) {
        const int calf = g.rt.leg_bones[s * 4 + 1], foot = g.rt.leg_bones[s * 4 + 2], toe = g.rt.leg_bones[s * 4 + 3];
        if (foot >= 0) low = std::fmin(low, vip::rotate(all, at[foot]).z - g.foot[s]);
        if (toe >= 0) low = std::fmin(low, vip::rotate(all, at[toe]).z - g.toe[s]);
        if (calf >= 0) low = std::fmin(low, vip::rotate(all, at[calf]).z - 0.065f);  // a knee on the ground
    }
    return low;
}

// The pose's turns from the row, into outRot. The caller holds the lock.
void evaluateLocked() {
    if (g.rowNew && g.row.size() == g.clip.entries.size()) {
        for (size_t e = 0; e < g.row.size(); ++e) {
            float* q = &g.clip.data[3 + 4 * e];
            q[0] = g.row[e].x, q[1] = g.row[e].y, q[2] = g.row[e].z, q[3] = g.row[e].w;
        }
        g.rowNew = false;
    }
    g.rt.evaluate(g.clip, g.skel, 0.f, g.outRot, g.outPos);
}

// Where the bones over the hips go, and the hips and the spine's root: the rig's own places, the topmost one carrying the
// whole skeleton (carry). Everything the body has hangs off that one, so nothing can come apart.
struct Place { int bone; bool turn; Q rot; V3 pos; };
int placesLocked(Place (&out)[16]) {
    int n = 0;
    const int hips = g.rt.pelvis;
    for (int b : g.above) {
        if (n >= 13) break;
        Place p{b, true, g.skel.bind_rot[b], g.skel.bind_pos[b]};
        if (g.skel.parent[b] < 0) {
            const V3 h = vip::rotate(g.round, g.rt.bind_world_pos[hips]);
            p.rot = vip::qnorm(vip::mul(g.lean, vip::mul(g.round, p.rot)));
            p.pos = h + vip::rotate(g.lean, vip::rotate(g.round, p.pos) - h) + V3{0, 0, g.lift};
        }
        out[n++] = p;
    }
    out[n++] = {hips, false, Q{}, g.skel.bind_pos[hips]};
    if (g.spineRoot >= 0) out[n++] = {g.spineRoot, false, Q{}, g.skel.bind_pos[g.spineRoot]};
    return n;
}

void stage(uintptr_t skel) {
    if (skel == 0 || skel != g.target.load(std::memory_order_acquire) || g.fault.load()) return;
    const float w = g.weight.load(std::memory_order_relaxed);
    if (w < 0.002f) return;
    std::lock_guard<std::mutex> lk(g.mtx);  // held for microseconds elsewhere; skipping a frame would flicker
    if (g.failed) return;
    if (!g.prepared) {
        if (!prepareLocked(skel)) { g.failed = true; return; }
        g.prepared = true;
    }
    // Half way in or out, the frame this skeleton came from has that half already.
    if (w < 0.999f && util::now() - g.framedAt.load() < 0.1) return;
    if (g.rowNew || !g.hips) evaluateLocked();
    const uintptr_t buf = *reinterpret_cast<const uintptr_t*>(skel);
    const int slots = *reinterpret_cast<const int32_t*>(skel + 0x1D8);
    if (!buf || slots <= 0 || slots > 2048) return;
    const auto* slotTab = reinterpret_cast<const int16_t*>(buf + size_t(2 * slots + 1) * 48);
    const int nb = int(g.skel.parent.size());
    bool wrote = false;
    for (size_t i = 0; i < g.rt.write.size() && i < g.outRot.size(); ++i) {
        const int b = g.rt.write[i];
        if (b < 0 || b >= nb) continue;
        const int slot = slotTab[b];
        if (slot < 0 || slot >= slots) continue;
        float* d = reinterpret_cast<float*>(buf + size_t(slot) * 48);
        const Q cur = vip::qnorm(Q{d[0], d[1], d[2], d[3]});
        const Q o = w >= 0.999f ? g.outRot[i] : vip::slerp(cur, g.outRot[i], w);
        if (!std::isfinite(o.x + o.y + o.z + o.w)) continue;
        d[0] = o.x, d[1] = o.y, d[2] = o.z, d[3] = o.w;
        wrote = true;
    }
    if (g.hips && wrote) {
        auto local = [&](int b, const Q* turn, V3 pos) {
            const int slot = b >= 0 && b < nb ? slotTab[b] : -1;
            if (slot < 0 || slot >= slots) return;
            float* d = reinterpret_cast<float*>(buf + size_t(slot) * 48);
            if (turn) {
                const Q o = vip::slerp(vip::qnorm(Q{d[0], d[1], d[2], d[3]}), vip::qnorm(*turn), w);
                if (std::isfinite(o.x + o.y + o.z + o.w)) d[0] = o.x, d[1] = o.y, d[2] = o.z, d[3] = o.w;
            }
            const V3 to{d[4] + (pos.x - d[4]) * w, d[5] + (pos.y - d[5]) * w, d[6] + (pos.z - d[6]) * w};
            if (std::isfinite(to.x + to.y + to.z)) d[4] = to.x, d[5] = to.y, d[6] = to.z;
        };
        Place at[16];
        for (int i = 0, n = placesLocked(at); i < n; ++i) local(at[i].bone, at[i].turn ? &at[i].rot : nullptr, at[i].pos);
    }
    if (wrote) {
        bodyshape::rebuildSkeleton(skel);
        ++g.frames;
    }
}
void stageGuarded(uintptr_t skel) {
    __try {
        stage(skel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g.fault.store(1);
        g.target.store(0);
    }
}

// ---- the animation frame ----------------------------------------------------------------------------------------
// The skeleton is posed last. Hair, clothes and the bones that keep muscles and joints in shape are worked out before
// that, from the frame of numbers the game's animation was blended into: a pose put only on the skeleton leaves all of
// them following a body that isn't there. So the pose goes into the frame too, as soon as it's built and again before
// hair and clothes are worked out, the way VI Emotes does it (kerosene_addon/src/pose_engine.cpp, MIT, (c) 2026 VI Emotes
// Contributors: the jobs, where they keep their frame, and the check that a bone map belongs to it).
constexpr uint64_t kSkelTypeRva = 0x0AB7F600u;
struct Frame { uintptr_t skel = 0; float* at = nullptr; const uint8_t* records = nullptr; int bones = 0; size_t bytes = 0; uint8_t* solver = nullptr; };
uint64_t mapStamp(uint64_t a, uint64_t b) {
    constexpr uint64_t k = 0x9DDFEA08EB382D69ull;
    uint64_t h = ((a + 0x651E95C4D06FBFB1ull) ^ b) * k;
    h = ((h >> 47) ^ b ^ h) * k;
    return ((h >> 47) ^ h) * k;
}
// Which skeleton a job is for, and its frame. Only ours are looked into further.
bool openJob(uintptr_t job, bool cloth, uintptr_t want, Frame& f) {
    const auto at = [](uintptr_t p) { return *reinterpret_cast<const uintptr_t*>(p); };
    const auto ok = [](uintptr_t p) { return p >= 0x10000u && p < 0x00007FFFFFFFFFFFull && (p & 7) == 0; };
    if (!ok(job)) return false;
    const uintptr_t frame = at(job + 0x28), owner = at(job + (cloth ? 0x38 : 0x30));
    if (!ok(frame) || !ok(owner)) return false;
    const uintptr_t parts = at(owner + 0x98);
    if (!ok(parts)) return false;
    const uint8_t type = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uint64_t>(getGameBase()) + kSkelTypeRva);
    const uint8_t slot = *reinterpret_cast<const uint8_t*>(parts + 0xC0 + type);
    if (slot == 0xFF) return false;
    const uintptr_t comp = at(parts + 0x10 + size_t(slot) * 8);
    if (!ok(comp) || at(comp + 0x60) != want) return false;
    const uintptr_t desc = cloth ? at(job + 0x30) : owner + 8, map = at(owner + 0x88);
    if (!ok(desc) || !ok(map)) return false;
    f.bytes = cloth ? *reinterpret_cast<const uint32_t*>(desc + 0x34) : *reinterpret_cast<const uint16_t*>(desc + 0x34);
    if (f.bytes < 16 || f.bytes > 0x100000) return false;
    if (at(map) != mapStamp(at(desc + 0x28), at(want + 0x1B8))) { ++g.stale; return false; }  // the map of another layout
    f.bones = int(*reinterpret_cast<const uint32_t*>(map + 0x18) / 12);
    if (f.bones <= 0 || f.bones > 4096) return false;
    f.skel = want, f.at = reinterpret_cast<float*>(frame), f.records = reinterpret_cast<const uint8_t*>(map + 0x20);
    if (cloth) {
        const uintptr_t s = at(job + 0x40);
        if (ok(s) && ok(at(s + 0x60))) f.solver = reinterpret_cast<uint8_t*>(s);
    }
    return true;
}
// Where in the frame each bone's turn and place are: only numbers that are that bone's alone.
void readTracksLocked(const Frame& f) {
    g.records = f.records;
    g.tracks.clear(), g.helpers.clear();
    const int n = std::min(int(g.skel.parent.size()), f.bones);
    const auto rec = [&](int b, int which) { return int(*reinterpret_cast<const uint16_t*>(f.records + 12 * b + which)); };
    std::map<int, int> users[2];
    for (int b = 0; b < f.bones; ++b) ++users[0][rec(b, 2) & 0x7FFF], ++users[1][rec(b, 0) & 0x7FFF];
    const auto own = [&](int b, int which) {
        const int r = rec(b, which), ix = r & 0x7FFF;
        const bool fine = !(r & 0x8000) && (ix & 3) == 0 && ix < 0x7FFC && (size_t(ix) + 4) * 4 <= f.bytes && users[which == 0][ix] == 1;
        return fine ? ix : -1;
    };
    for (int b : g.rt.write)
        if (b < n) g.tracks.push_back({b, own(b, 2), -1});
    for (int b : g.above)
        if (b < n) g.tracks.push_back({b, -1, -1});
    // The muscle and roll bones on the arms (not what's carried or worn).
    std::vector<int> held;
    for (const char* name : {"PH_L_Hand", "PH_R_Hand", "IK_L_Hand", "IK_R_Hand"}) held.push_back(bodyshape::boneIndexOf(f.skel, name));
    std::vector<char> on(size_t(n), 0);
    for (int b = 0; b < n && b < g.prefix; ++b) {
        if (g.rt.in_write[b]) continue;
        const int p = g.skel.parent[b];
        bool arm = p >= 0 && on[p];
        for (int s = 0; s < 2 && p >= 0; ++s) arm |= p == g.rt.arm_clav[s] || p == g.rt.arm_bones[s][0] || p == g.rt.arm_bones[s][1] || p == g.rt.arm_bones[s][2];
        for (int h : held) arm &= b != h;
        if (arm) on[b] = 1, g.helpers.push_back({b, own(b, 2), own(b, 0)});
    }
}
bool empty(const float* c) {  // "the rig's own"
    uint32_t b[4];
    std::memcpy(b, c, 16);
    return (b[0] & b[1] & b[2] & b[3]) == 0xFFFFFFFFu;
}
void putTurn(float* c, const Q& bind, Q to, float w) {
    if (w < 0.999f) to = vip::slerp(empty(c) ? bind : vip::qnorm(Q{c[0], c[1], c[2], c[3]}), to, w);
    if (vip::qdot(to, bind) < 0.f) to = {-to.x, -to.y, -to.z, -to.w};  // the side of the rig's own turn: helper bones read the sign
    if (std::isfinite(to.x + to.y + to.z + to.w)) c[0] = to.x, c[1] = to.y, c[2] = to.z, c[3] = to.w;
}
void putPlace(float* c, const V3& bind, const V3& to, float w) {
    const bool own = empty(c);
    const V3 from = own ? bind : V3{c[0], c[1], c[2]}, p = from + (to - from) * w;
    if (!std::isfinite(p.x + p.y + p.z)) return;
    c[0] = p.x, c[1] = p.y, c[2] = p.z;
    if (own) c[3] = 0.f;
}
void applyFrameLocked(const Frame& f, float w) {
    if (g.records != f.records) readTracksLocked(f);
    if (g.rowNew) evaluateLocked();
    if (g.outRot.size() != g.rt.write.size()) return;
    float* mark = nullptr;
    for (const auto& t : g.tracks)
        if (t.rot >= 0 && g.skel.parent[t.bone] >= 0) { mark = f.at + t.rot; break; }
    if (!mark) return;
    if (w < 0.999f)  // this frame, or the one it was copied from, has the blend already
        for (const auto& m : g.marks)
            if (std::memcmp(m.bits, mark, 16) == 0) return;
    for (size_t i = 0; i < g.rt.write.size() && i < g.tracks.size(); ++i)
        if (const auto& t = g.tracks[i]; t.rot >= 0) putTurn(f.at + t.rot, g.skel.bind_rot[t.bone], g.outRot[i], w);
    if (g.hips) {
        const int n = std::min(int(g.skel.parent.size()), f.bones);
        Place at[16];
        for (int i = 0, k = placesLocked(at); i < k; ++i) {
            if (at[i].bone >= n) continue;
            const uint16_t r = *reinterpret_cast<const uint16_t*>(f.records + 12 * at[i].bone + 2), p = *reinterpret_cast<const uint16_t*>(f.records + 12 * at[i].bone);
            const auto fine = [&](uint16_t v) { return !(v & 0x8000) && (v & 3) == 0 && (size_t(v) + 4) * 4 <= f.bytes; };
            if (at[i].turn && fine(r)) putTurn(f.at + r, g.skel.bind_rot[at[i].bone], at[i].rot, w);
            if (fine(p)) putPlace(f.at + p, g.skel.bind_pos[at[i].bone], at[i].pos, w);
        }
    }
    std::memcpy(g.marks[g.markNext].bits, mark, 16);
    g.markNext = (g.markNext + 1) % 16;
    ++g.wroteRot;
    g.framedAt.store(util::now());
}
// A muscle or roll bone far from its place tears the skin: held within reach of it.
void holdHelpersLocked(const Frame& f, float w) {
    if (g.records != f.records) return;
    for (const auto& t : g.helpers) {
        if (t.rot >= 0) {
            float* c = f.at + t.rot;
            if (!empty(c)) {
                const Q bind = vip::qnorm(g.skel.bind_rot[t.bone]), is = vip::qnorm(Q{c[0], c[1], c[2], c[3]});
                const float off = 2.f * std::acos(std::fmin(1.f, std::fabs(vip::qdot(bind, is)))) * 57.29578f;
                if (off > 75.f) putTurn(c, bind, vip::slerp(bind, is, 75.f / off), w);
            }
        }
        if (t.pos >= 0) {
            float* c = f.at + t.pos;
            const V3 bind = g.skel.bind_pos[t.bone], off = V3{c[0], c[1], c[2]} - bind;
            const float d = vip::len(off);
            if (!empty(c) && d > 0.08f) putPlace(c, bind, bind + off * (0.08f / d), w);
        }
    }
}
uintptr_t mine(float* w) {
    const uintptr_t skel = g.target.load(std::memory_order_acquire);
    *w = g.weight.load(std::memory_order_relaxed);
    return skel && *w >= 0.002f && !g.fault.load() ? skel : 0;
}
void onJob(uintptr_t job, bool cloth) {
    float w;
    const uintptr_t skel = mine(&w);
    Frame f;
    if (!skel || !openJob(job, cloth, skel, f)) return;
    // Clothes in the wind (1.20.5). The solver takes the body's speed from how far it came since the last frame, and wind
    // on the cloth is the weather's less that speed. Flying is hundreds of metres a second, in steps that aren't quite even:
    // the springs can't follow it. With bit 2 set (the solver's own, for a body that was moved rather than walked) it goes
    // by the speed it keeps at kMove (velocity and turning, in the world, then of a point of the body) instead of by the
    // way come, and clears the bit. So that speed is a wind clothes can stand.
    if (cloth && f.solver && g.windOn.load()) {
        std::lock_guard<std::mutex> lk(g.mtx);
        for (auto& b : g.blown)
            if (!b.solver || b.solver == f.solver) {
                float* move = reinterpret_cast<float*>(f.solver + kMove);
                if (!b.solver) std::memcpy(b.was, move, sizeof b.was);
                b.solver = f.solver;
                std::memset(move, 0, sizeof b.was);
                for (int i = 0; i < 3; ++i) move[i] = g.wind[i].load();
                f.solver[0x205] |= 2;
                ++g.blew;
                break;
            }
    }
    if (cloth && f.solver) {  // bit 0x10: the springs in hair and clothes start from where the body is now
        const bool rest = g.settle.load() > 0 && !(f.solver[0x207] & 0x10);
        if (g.settle.load() > 0) --g.settle;
        if (rest) {
            std::lock_guard<std::mutex> lk(g.mtx);
            for (uint8_t*& s : g.rested)
                if (!s) { s = f.solver, f.solver[0x207] |= 0x10; break; }
        }
    }
    std::lock_guard<std::mutex> lk(g.mtx);
    if (!g.prepared || g.failed) return;
    applyFrameLocked(f, w);
    ++(cloth ? g.cloth : g.built);
}
void onClothDone(uintptr_t job) {
    float w;
    const uintptr_t skel = mine(&w);
    Frame f;
    if (!skel || !openJob(job, true, skel, f)) return;
    std::lock_guard<std::mutex> lk(g.mtx);
    for (uint8_t*& s : g.rested)
        if (s && s == f.solver) s[0x207] &= uint8_t(~0x10), s = nullptr;
    for (auto& b : g.blown)
        if (b.solver && b.solver == f.solver) std::memcpy(f.solver + kMove, b.was, sizeof b.was), b.solver = nullptr;
    if (g.prepared && !g.failed) holdHelpersLocked(f, w);
}
template <void (*F)(uintptr_t)> void guarded(uintptr_t job) {
    __try {
        F(job);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g.fault.store(2);
        g.target.store(0);
    }
}
void onBuilt(uintptr_t job) { onJob(job, false); }
void onCloth(uintptr_t job) { onJob(job, true); }

bool hookUp() {
    if (g_hookTried) return g_hookWhy.empty();
    g_hookTried = true;
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    if (!base || !sehSig(base, kParentOfRva, kParentOfSig, sizeof kParentOfSig)) {
        g_hookWhy = "the game's bone routine isn't what 1.0.2.1 has";
    } else {
        g.parentOf = reinterpret_cast<ParentOfFn>(base + kParentOfRva);
#ifdef POSE_SECOND
        g_hookWhy = posehooks::add(&stageGuarded, &guarded<&onBuilt>, &guarded<&onCloth>, &guarded<&onClothDone>);
#else
        g_hookWhy = bodyshape::useExtraPoseStage(&both<0, &stageGuarded>);
#endif
        if (!g_hookWhy.empty()) {  // what's at the pose routine (another hook's jump?) and whose module it points into
            uint8_t b[24] = {};
            sehCopy(b, base + 0x04DA5740u, sizeof b);
            char hex[80] = {};
            for (int i = 0; i < 24; ++i) snprintf(hex + i * 3, 4, "%02X ", b[i]);
            uint64_t to = 0;
            if (b[0] == 0xFF && b[1] == 0x25) std::memcpy(&to, b + 6, 8);
            else if (b[0] == 0xE9) { int32_t rel; std::memcpy(&rel, b + 1, 4); to = base + 0x04DA5740u + 5 + int64_t(rel); }
            wchar_t mod[MAX_PATH] = L"?";
            HMODULE hm = nullptr;
            if (to && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                         reinterpret_cast<LPCWSTR>(to), &hm))
                GetModuleFileNameW(hm, mod, MAX_PATH);
            util::log("flightpose: pose routine bytes %s-> %p (%ls)", hex, reinterpret_cast<void*>(to), mod);
        }
    }
    util::log("flightpose: %s", g_hookWhy.empty() ? "pose stage in place" : ("off: " + g_hookWhy).c_str());
#ifndef POSE_SECOND
    if (g_hookWhy.empty()) {
        const std::string why = bodyshape::useFrameStages(&both<1, &guarded<&onBuilt>>, &both<2, &guarded<&onCloth>>, &both<3, &guarded<&onClothDone>>);
        util::log("flightpose: hair, clothes and muscles %s", why.empty() ? "follow the pose" : ("follow the game's animation, not the pose: " + why).c_str());
    }
#endif
    return g_hookWhy.empty();
}

// Points the engine at this ped's skeleton (when it changed).
bool aim(const Ped& me) {
    if (!hookUp() || g.fault.load()) return false;
    const uint64_t obj = metaped::pedObject(me);
    if (!obj) return false;
    const uintptr_t skel = bodyshape::skeletonOf(obj);
    if (!skel) return false;
    if (obj == g_pedObj && skel == g.target.load()) return !g.failed;
    std::vector<int> bones(g_bones.size(), -1);
    for (size_t e = 0; e < g_bones.size(); ++e) bones[e] = bodyshape::boneIndexOf(skel, g_bones[e].name.c_str());
    {
        std::lock_guard<std::mutex> lk(g.mtx);
        g.entryBone = bones;
        if (g.clip.entries.size() != g_bones.size()) makeClip();
        g.prepared = false, g.failed = false, g.frames = 0, g.why.clear();
        g.target.store(skel, std::memory_order_release);
    }
    g_pedObj = obj;
    int found = 0;
    for (int b : bones) found += b >= 0;
    util::log("flightpose: posing skeleton %p (%d of %zu bones found)", reinterpret_cast<void*>(skel), found, bones.size());
    return true;
}
}  // namespace

bool load(bool force) {
    if (g_loaded && !force) return true;
    buildBones();
    std::string text;
    {
        std::ifstream f(animsPath(), std::ios::binary);
        if (f) text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    parse(text);
    if (text.empty() || g_fileVersion < kAnimsVersion) {
        if (!text.empty()) CopyFileW(animsPath().c_str(), (util::dataDir() + L"flight_anims.old.ini").c_str(), FALSE);
        util::writeFile(animsPath(), kDefaultAnims);
        parse(kDefaultAnims);
    }
    g_loaded = true;
    util::log("flightpose: %zu flying animations loaded (%zu bones)", g_poses.size(), g_bones.size());
    return true;
}

bool known(const std::string& pose) {
    load();
    return g_poses.count(util::lower(pose)) != 0;
}

void mix(const Ped& me, const std::vector<std::pair<std::string, float>>& weights, float master, float speed) {
    load();
    master = std::fmin(1.f, std::fmax(0.f, master));
    if (master < 0.002f) {
        g.weight.store(0.f);
        return;
    }
    if (!aim(me)) {
        g.weight.store(0.f);
        return;
    }
    // the poses blended by their weights (each one slerped in by its share of what came before)
    const float t = float(util::now());
    std::vector<Q> acc, one;
    float sum = 0.f;
    for (const auto& [name, wt] : weights) {
        if (wt < 0.001f) continue;
        auto it = g_poses.find(util::lower(name));
        if (it == g_poses.end()) continue;
        poseRow(it->second, t, speed, one);
        sum += wt;
        if (acc.empty()) acc = one;
        else
            for (size_t e = 0; e < acc.size(); ++e) acc[e] = vip::slerp(acc[e], one[e], wt / sum);
    }
    if (acc.empty()) {
        g.weight.store(0.f);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(g.mtx);
        g.row = std::move(acc);
        g.rowNew = true;
        g.hips = false;
    }
    g.weight.store(master, std::memory_order_relaxed);
}

namespace {

// The app's bones (rflight::Body) in the order of g_bones, turned from the app's space (Y up, facing +Z, left +X) to the
// clip's (right -x, forward -y, up +z): the same body, so only the axes swap names.
void bodyRow(const rflight::Body& b, const rflight::Q& whole, std::vector<Q>& row) {
    std::vector<const rflight::Q*> src;
    src.reserve(g_bones.size());
    for (const rflight::Q* q : {&b.pelvis, &b.pelvis, &b.spine[0], &b.spine[1], &b.spine[2], &b.neck, &b.neck, &b.head}) src.push_back(q);
    for (const rflight::Side& s : b.side)
        for (const rflight::Q* q : {&s.clavicle, &s.upperArm, &s.straight, &s.hand}) src.push_back(q);
    for (const rflight::Side& s : b.side)
        for (const rflight::Q* q : {&s.thigh, &s.calf, &s.foot, &s.toe}) src.push_back(q);
    for (const rflight::Side& s : b.side)
        for (int f = 0; f < 5; ++f)
            for (int k = 0; k < 3; ++k) src.push_back(f == 0 ? &s.thumb[k] : &s.fingers[k]);
    row.assign(g_bones.size(), Q{});
    for (size_t e = 0; e < row.size() && e < src.size(); ++e) {
        const rflight::Q q = rflight::mul(whole, *src[e]);
        row[e] = vip::qnorm(Q{float(q.x), float(-q.z), float(q.y), float(q.w)});
    }
    row[6] = vip::slerp(row[5], row[7], 0.5f);  // the game's neck has two bones: the bend is shared between them
}
// The whole body's lean about its hips, in the model's own axes (right +x, ahead +y, up +z): bank outside, tilt inside, as
// the app turns it.
vip::Q leaning(double tilt, double bank) {
    using namespace rflight;
    const rflight::Q q = rflight::mul(axis({0, 0, 1}, -bank), axis({1, 0, 0}, tilt));
    return vip::qnorm(vip::Q{float(-q.x), float(q.z), float(q.y), float(q.w)});
}
}  // namespace

bool show(const Ped& me, const rflight::Body& body, double tilt, double bank, float master, Fit* fit) {
    load();
    if (!aim(me)) {
        g.weight.store(0.f);
        return false;
    }
    using namespace rflight;
    const rflight::Q whole = axis({0, 1, 0}, g.faceTurn.load());
    std::vector<vip::Q> row;
    bodyRow(body, whole, row);
    {
        std::lock_guard<std::mutex> lk(g.mtx);
        if (g.failed) return false;
        if (!g.prepared) {
            if (!prepareLocked(g.target.load())) {
                g.failed = true;
                util::log("flightpose: %s", g.why.c_str());
                return false;
            }
            g.prepared = true;
            util::log("flightpose: ready: hips %.2f m over the soles, %.2f m over the origin; up %.2f %.2f %.2f; arms and legs %.0f deg off", g.hipHeight,
                      g.hipZ, g.rt.up_axis.x, g.rt.up_axis.y, g.rt.up_axis.z, g.rt.axes_median_deg);
        }
        g.row = std::move(row);
        g.rowNew = true;
        evaluateLocked();
        g.hips = true;
        if (fit) {
            fit->low = lowestLocked(leaning(tilt, bank));
            fit->hipHeight = g.hipHeight > 0.5f && g.hipHeight < 1.6f ? g.hipHeight : -fit->low;
            const V3 h = vip::rotate(g.round, g.rt.bind_world_pos[g.rt.pelvis]);
            fit->hips = game::vec(h.x, h.y, h.z);
        }
    }
    if (g.weight.load() < 0.002f) g.settle.store(8);  // the first of a flight
    g.weight.store(std::fmin(1.f, std::fmax(0.f, master)), std::memory_order_relaxed);
    return true;
}

bool rig(const Ped& me, rfight::Rig* out) {
    load();
    if (!aim(me)) return false;
    std::lock_guard<std::mutex> lk(g.mtx);
    if (g.failed) return false;
    if (!g.prepared) {
        if (!prepareLocked(g.target.load())) { g.failed = true; return false; }
        g.prepared = true;
    }
    if (g.measured) *out = g.rig;
    return g.measured;
}

void carry(double tilt, double bank, float up) {
    std::lock_guard<std::mutex> lk(g.mtx);
    g.lean = leaning(tilt, bank);
    g.lift = up;
}
void turnRound() { g.faceTurn.store(g.faceTurn.load() > 90.f ? 0.f : 180.f); }
void wind(bool on, Vector3 v) {
    if (on) g.wind[0].store(v.x), g.wind[1].store(v.y), g.wind[2].store(v.z);
    g.windOn.store(on);
}


void end() {
    g.weight.store(0.f);
    g.windOn.store(false);
}

bool running() {
    return g_hookWhy.empty() && g_hookTried && !g.fault.load() && !g.failed && g.target.load() != 0;
}

std::string state() {
    char b[400];
    snprintf(b, sizeof b, "hook %s, target %p, weight %.2f, prepared %d failed %d (%s), mapped %d, write %zu, frames %u, fault %d, animation frames %u, cloth %u (in the wind %u), written %u, other maps %u, helpers %zu",
             g_hookTried ? (g_hookWhy.empty() ? "ok" : g_hookWhy.c_str()) : "untried", reinterpret_cast<void*>(g.target.load()),
             g.weight.load(), g.prepared ? 1 : 0, g.failed ? 1 : 0, g.why.c_str(), g.rt.mapped, g.rt.write.size(), g.frames,
             g.fault.load(), g.built.load(), g.cloth.load(), g.blew.load(), g.wroteRot.load(), g.stale.load(), g.helpers.size());
    return b;
}

}  // namespace flightpose
#ifndef POSE_SECOND
#include "victimpose.h"
namespace flightpose {
bool showOther(const Ped& who, const rflight::Body& body, float master, Fit* fit) {
    victimpose::Fit f;
    if (!victimpose::show(who, body, 0, 0, master, &f)) return false;
    if (fit) fit->low = f.low, fit->hipHeight = f.hipHeight, fit->hips = f.hips;
    return true;
}
bool rigOther(const Ped& who, rfight::Rig* out) { return victimpose::rig(who, out); }
void endOther() { victimpose::end(); }
}  // namespace flightpose
std::string posehooks::add(Stage pose, Stage built, Stage cloth, Stage clothDone) {
    if (!flightpose::hookUp()) return flightpose::g_hookWhy.empty() ? "the pose hook isn't in place" : flightpose::g_hookWhy;
    const Stage all[4] = {pose, built, cloth, clothDone};
    for (int i = 0; i < 4; ++i) g_also[i].store(all[i], std::memory_order_release);
    return "";
}
#endif
