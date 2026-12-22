// Riptide - Hitboxes: the game's own 3D bounds of every ped, vehicle and object around you, drawn as real
// wireframe boxes, plus ped body-part hitboxes and skeletons, and an inspector for whatever you aim at.
//
// What it stands on (each checked in game 2026-12-08, LARP, Xbox Series 1.0.2.1, lab commands dims / bones / rot / ray):
//  * GET_MODEL_DIMENSIONS takes the full 64-bit model key and two vector pointers: a ped gives
//    (-0.665, -0.270, -1.000)..(0.665, 0.250, 1.010), an object (-2.8, -2.9, -0.2)..(2.9, 3.3, 6.0).
//  * GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS gives the entity's own axes (right, forward, up), so boxes turn,
//    pitch and roll with the entity.
//  * Bones: GTA VI's bone ids are joaat(lower-case GTA V bone name) (skel_head = 885341815, as Superhuman's
//    GET_PED_LAST_DAMAGE_BONE logs showed). GET_PED_BONE_COORDS returns each bone's world position; a bone a ped
//    doesn't have returns the zero vector (skel_neck_1, ik_head, skel_head_nub on Jason).
//  * START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE + GET_SHAPE_TEST_RESULT return the entity a ray hit,
//    objects included (IS_ENTITY_AN_OBJECT). There is no object list in this build, so objects are found by a
//    few rays a frame swept across the view (a full sweep about every second), and kept while they exist.
//
// The overlay draws rectangles only: lines come from ui::line(). Points are projected with the rendered camera
// (own math, so a box half off screen still draws its visible half; edges are clipped at the near plane).
#include "kerosene.h"
#include "persist.h"

#include <unordered_map>

namespace hitbox {
namespace {
// ---- settings (options.ini through persist) ------------------------------------------------------
bool g_on = false;                    // Show Hitboxes
bool g_peds = true, g_vehicles = true, g_objects = true, g_self = false;
int g_pedStyle = 3;                   // 0 bounding box, 1 body parts, 2 skeleton, 3 box + skeleton
int g_range = 60, g_maxPeds = 12, g_maxVehs = 10, g_maxObjs = 16, g_detailed = 6;
bool g_labels = true, g_inspector = true;
int g_thick = 2;
const std::vector<std::string> kPedStyles = {"Bounding Box", "Body Parts", "Skeleton", "Box + Skeleton"};

// Colours (0xRRGGBBAA)
constexpr uint32_t kColPed = 0x3EE0F0FF, kColCop = 0x4A90FFFF, kColGang = 0xFF4848FF, kColAnimal = 0x4CE06AFF,
                   kColVeh = 0xFFC233FF, kColObj = 0xFF6BC8B4, kColObjDim = 0xFF6BC880, kColSelf = 0x7CFF7AFF, kColAim = 0xFFFFFFFF,
                   kColHead = 0xFF5050FF;

// ---- frame camera ----------------------------------------------------------------------------------
struct Cam {
    Vector3 pos{}, right{}, up{}, fwd{};
    float tx = 0.5f, ty = 0.5f;  // tan(half fov) across and up
    uint64_t frame = ~0ull;
} g_cam;
uint64_t g_frame = 0;

Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector3 cross(Vector3 a, Vector3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
float len(Vector3 a) { return std::sqrt(dot(a, a)); }
Vector3 unit(Vector3 a) {
    const float l = len(a);
    return l > 1e-5f ? mul(a, 1.f / l) : v3(0, 0, 0);
}

void camUpdate() {
    if (g_cam.frame == g_frame) return;
    g_cam.frame = g_frame;
    g_cam.pos = CAM::GET_FINAL_RENDERED_CAM_COORD();
    const Vector3 rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    float fov = CAM::GET_FINAL_RENDERED_CAM_FOV();
    if (!(fov > 1.f && fov < 170.f)) fov = 50.f;
    const float k = game::rotIsDegrees() ? 0.01745329252f : 1.0f;
    const float yaw = rot.z * k, pitch = rot.x * k, roll = rot.y * k;
    g_cam.fwd = v3(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    g_cam.right = v3(std::cos(yaw), std::sin(yaw), 0.f);
    g_cam.up = cross(g_cam.right, g_cam.fwd);
    if (std::fabs(roll) > 1e-4f) {  // Riptide Flight's camera tips in turns
        const Vector3 r = g_cam.right, u = g_cam.up;
        g_cam.right = sub(mul(r, std::cos(roll)), mul(u, std::sin(roll)));
        g_cam.up = add(mul(r, std::sin(roll)), mul(u, std::cos(roll)));
    }
    g_cam.ty = std::tan(fov * 0.5f * 0.01745329252f);
    g_cam.tx = g_cam.ty * ui::winAspect();
}

constexpr float kNear = 0.15f;
Vector3 toCam(Vector3 w) {
    const Vector3 d = sub(w, g_cam.pos);
    return v3(dot(d, g_cam.right), dot(d, g_cam.up), dot(d, g_cam.fwd));
}
void camToScreen(Vector3 c, float* x, float* y) {
    *x = 0.5f + c.x / (c.z * g_cam.tx) * 0.5f;
    *y = 0.5f - c.y / (c.z * g_cam.ty) * 0.5f;
}

// A 3D segment on the overlay, clipped at the camera's near plane.
void line3(Vector3 a, Vector3 b, uint32_t col, float thick) {
    Vector3 ca = toCam(a), cb = toCam(b);
    if (ca.z < kNear && cb.z < kNear) return;
    if (ca.z < kNear) ca = add(ca, mul(sub(cb, ca), (kNear - ca.z) / (cb.z - ca.z)));
    else if (cb.z < kNear) cb = add(cb, mul(sub(ca, cb), (kNear - cb.z) / (ca.z - cb.z)));
    float x0, y0, x1, y1;
    camToScreen(ca, &x0, &y0);
    camToScreen(cb, &x1, &y1);
    ui::line(x0, y0, x1, y1, thick, col);
}

bool project(Vector3 w, float* x, float* y) {
    const Vector3 c = toCam(w);
    if (c.z < kNear) return false;
    camToScreen(c, x, y);
    return *x >= -0.1f && *x <= 1.1f && *y >= -0.1f && *y <= 1.1f;
}

// ---- model bounds -----------------------------------------------------------------------------------
struct Bounds { Vector3 mn{}, mx{}; bool ok = false; };
std::unordered_map<uint64_t, Bounds> g_bounds;

const Bounds& modelBounds(uint64_t key) {
    auto it = g_bounds.find(key);
    if (it != g_bounds.end()) return it->second;
    Bounds b;
    if (key) {
        alignas(16) float mn[4] = {}, mx[4] = {};
        nativeInit(0x2FAB58182347222Aull);  // GET_MODEL_DIMENSIONS(model key, &min, &max)
        nativePush64(key);
        nativePush64(reinterpret_cast<uint64_t>(mn));
        nativePush64(reinterpret_cast<uint64_t>(mx));
        nativeCall();
        b.mn = v3(mn[0], mn[1], mn[2]);
        b.mx = v3(mx[0], mx[1], mx[2]);
        // A real model has some size on every axis and a sane one (the biggest planes are under 100 m).
        b.ok = mx[0] > mn[0] && mx[1] > mn[1] && mx[2] > mn[2] && mx[0] - mn[0] < 200.f && mx[1] - mn[1] < 200.f && mx[2] - mn[2] < 200.f;
    }
    if (g_bounds.size() > 4096) g_bounds.clear();
    return g_bounds.emplace(key, b).first->second;
}

// The entity's axes in the world: origin, right, forward, up (unit vectors, from the game's own transform).
struct Basis { Vector3 o, r, f, u; };
Basis basisOf(const Entity& e) {
    Basis b;
    b.o = game::coords(e);
    b.r = unit(sub(game::offset(e, 1.f, 0.f, 0.f), b.o));
    b.f = unit(sub(game::offset(e, 0.f, 1.f, 0.f), b.o));
    b.u = unit(cross(b.r, b.f));
    if (len(b.r) < 0.5f || len(b.f) < 0.5f) {  // never seen; a flat box by heading rather than nothing
        const float h = game::heading(e);
        b.f = v3(-std::sin(h), std::cos(h), 0.f);
        b.r = v3(std::cos(h), std::sin(h), 0.f);
        b.u = v3(0, 0, 1);
    }
    return b;
}
Vector3 at(const Basis& b, float x, float y, float z) { return add(b.o, add(mul(b.r, x), add(mul(b.f, y), mul(b.u, z)))); }

// The 8 corners of a box (bit 0: x max, bit 1: y max, bit 2: z max) and its 12 edges.
void boxCorners(const Basis& b, Vector3 mn, Vector3 mx, Vector3 c[8]) {
    for (int i = 0; i < 8; ++i) c[i] = at(b, i & 1 ? mx.x : mn.x, i & 2 ? mx.y : mn.y, i & 4 ? mx.z : mn.z);
}
void drawCorners(const Vector3 c[8], uint32_t col, float thick) {
    for (int i = 0; i < 8; ++i)
        for (int bit = 1; bit < 8; bit <<= 1)
            if (!(i & bit)) line3(c[i], c[i | bit], col, thick);
}

// ---- ped bones --------------------------------------------------------------------------------------
enum Bone {
    B_PELVIS, B_SPINE0, B_SPINE2, B_SPINE3, B_NECK0, B_HEAD,
    B_LCLAV, B_LUARM, B_LFARM, B_LHAND, B_LFING, B_RCLAV, B_RUARM, B_RFARM, B_RHAND, B_RFING,
    B_LTHIGH, B_LCALF, B_LFOOT, B_LTOE, B_RTHIGH, B_RCALF, B_RFOOT, B_RTOE, B_COUNT
};
const char* const kBoneNames[B_COUNT] = {
    "skel_pelvis", "skel_spine0", "skel_spine2", "skel_spine3", "skel_neck0", "skel_head",
    "skel_l_clavicle", "skel_l_upperarm", "skel_l_forearm", "skel_l_hand", "skel_l_finger00",
    "skel_r_clavicle", "skel_r_upperarm", "skel_r_forearm", "skel_r_hand", "skel_r_finger00",
    "skel_l_thigh", "skel_l_calf", "skel_l_foot", "skel_l_toe0", "skel_r_thigh", "skel_r_calf", "skel_r_foot", "skel_r_toe0",
};
int g_boneId[B_COUNT];
void initBones() {
    static bool done = false;
    if (done) return;
    done = true;
    for (int i = 0; i < B_COUNT; ++i) g_boneId[i] = int(util::joaat(kBoneNames[i]));
}
// Every bone's world position; `have` is false for a bone the ped doesn't have (the game gives back zero).
void readBones(const Entity& p, Vector3 out[B_COUNT], bool have[B_COUNT]) {
    initBones();
    const Vector3 o = game::coords(p);
    for (int i = 0; i < B_COUNT; ++i) {
        out[i] = PED::GET_PED_BONE_COORDS(p, g_boneId[i], v3(0, 0, 0));
        have[i] = !(out[i].x == 0.f && out[i].y == 0.f && out[i].z == 0.f) && len(sub(out[i], o)) < 4.f;
    }
}

const int kSkeleton[][2] = {
    {B_PELVIS, B_SPINE0}, {B_SPINE0, B_SPINE2}, {B_SPINE2, B_SPINE3}, {B_SPINE3, B_NECK0}, {B_NECK0, B_HEAD},
    {B_SPINE3, B_LCLAV}, {B_LCLAV, B_LUARM}, {B_LUARM, B_LFARM}, {B_LFARM, B_LHAND}, {B_LHAND, B_LFING},
    {B_SPINE3, B_RCLAV}, {B_RCLAV, B_RUARM}, {B_RUARM, B_RFARM}, {B_RFARM, B_RHAND}, {B_RHAND, B_RFING},
    {B_PELVIS, B_LTHIGH}, {B_LTHIGH, B_LCALF}, {B_LCALF, B_LFOOT}, {B_LFOOT, B_LTOE},
    {B_PELVIS, B_RTHIGH}, {B_RTHIGH, B_RCALF}, {B_RCALF, B_RFOOT}, {B_RFOOT, B_RTOE},
};

// Body parts: a box around a bone-to-bone segment, half-widths across (w) and through (d) the body.
struct Part { int a, b; float w, d; float extA, extB; };
const Part kParts[] = {
    {B_PELVIS, B_SPINE2, 0.17f, 0.12f, 0.06f, 0.0f},   // lower torso and hips
    {B_SPINE2, B_NECK0, 0.19f, 0.13f, 0.0f, 0.0f},     // chest
    {B_LUARM, B_LFARM, 0.055f, 0.055f, 0.02f, 0.0f},   // upper arms
    {B_RUARM, B_RFARM, 0.055f, 0.055f, 0.02f, 0.0f},
    {B_LFARM, B_LHAND, 0.045f, 0.045f, 0.0f, 0.0f},    // forearms
    {B_RFARM, B_RHAND, 0.045f, 0.045f, 0.0f, 0.0f},
    {B_LHAND, B_LFING, 0.045f, 0.025f, 0.0f, 0.05f},   // hands
    {B_RHAND, B_RFING, 0.045f, 0.025f, 0.0f, 0.05f},
    {B_LTHIGH, B_LCALF, 0.085f, 0.085f, 0.03f, 0.0f},  // thighs
    {B_RTHIGH, B_RCALF, 0.085f, 0.085f, 0.03f, 0.0f},
    {B_LCALF, B_LFOOT, 0.065f, 0.065f, 0.0f, 0.02f},   // calves
    {B_RCALF, B_RFOOT, 0.065f, 0.065f, 0.0f, 0.02f},
    {B_LFOOT, B_LTOE, 0.05f, 0.045f, 0.04f, 0.05f},    // feet
    {B_RFOOT, B_RTOE, 0.05f, 0.045f, 0.04f, 0.05f},
};

void drawSkeletonOf(const Vector3 bones[B_COUNT], const bool have[B_COUNT], uint32_t col, float thick) {
    for (const auto& s : kSkeleton)
        if (have[s[0]] && have[s[1]]) line3(bones[s[0]], bones[s[1]], col, thick);
}

// A capsule (the shape the game's ragdoll bounds give each limb): rings at both ends and the middle, four lines
// along it, and half-circle caps in two planes.
void capsule(Vector3 a, Vector3 b, float r, uint32_t col, float thick) {
    Vector3 ax = sub(b, a);
    const float l = len(ax);
    ax = l < 0.001f ? v3(0, 0, 1) : mul(ax, 1.f / l);
    Vector3 s = std::fabs(ax.z) < 0.9f ? cross(ax, v3(0, 0, 1)) : cross(ax, v3(1, 0, 0));
    s = unit(s);
    const Vector3 t = unit(cross(ax, s));
    constexpr int kSeg = 14;
    constexpr float kPi = 3.14159265f;
    auto ringPt = [&](Vector3 c, int i) {
        const float an = 2.f * kPi * float(i) / kSeg;
        return add(c, add(mul(s, r * std::cos(an)), mul(t, r * std::sin(an))));
    };
    const Vector3 mid = add(a, mul(ax, l * 0.5f));
    for (const Vector3& c : {a, b, mid})
        for (int i = 0; i < kSeg; ++i) line3(ringPt(c, i), ringPt(c, i + 1), col, thick);
    for (int i = 0; i < kSeg; i += kSeg / 4) line3(ringPt(a, i), ringPt(b, i), col, thick);
    // Caps: half circles over each end, across s and across t.
    for (const Vector3& side : {s, t})
        for (int end = 0; end < 2; ++end) {
            const Vector3 c = end ? b : a;
            const Vector3 out = end ? ax : mul(ax, -1.f);
            Vector3 prev = add(c, mul(side, r));
            for (int i = 1; i <= kSeg / 2; ++i) {
                const float an = kPi * float(i) / (kSeg / 2);
                const Vector3 q = add(c, add(mul(side, r * std::cos(an)), mul(out, r * std::sin(an))));
                line3(prev, q, col, thick);
                prev = q;
            }
        }
}

// A wheel: a short cylinder around `axis` (the car's right).
void cylinder(Vector3 c, Vector3 axis, float r, float halfW, uint32_t col, float thick) {
    axis = unit(axis);
    Vector3 s = unit(std::fabs(axis.z) < 0.9f ? cross(axis, v3(0, 0, 1)) : cross(axis, v3(1, 0, 0)));
    const Vector3 t = unit(cross(axis, s));
    constexpr int kSeg = 16;
    constexpr float kPi = 3.14159265f;
    const Vector3 ends[2] = {sub(c, mul(axis, halfW)), add(c, mul(axis, halfW))};
    auto pt = [&](int e, int i) {
        const float an = 2.f * kPi * float(i) / kSeg;
        return add(ends[e], add(mul(s, r * std::cos(an)), mul(t, r * std::sin(an))));
    };
    for (int i = 0; i < kSeg; ++i) {
        line3(pt(0, i), pt(0, i + 1), col, thick);
        line3(pt(1, i), pt(1, i + 1), col, thick);
        if (i % 4 == 0) line3(pt(0, i), pt(1, i), col, thick);
    }
}

// A vehicle's wheels, where its wheel bones are ("wheel_lf" ...): each a cylinder from the bone down to the ground
// line of its box. Returns how many were found.
int drawWheels(const Entity& v, const Basis& b, float bottomZ, uint32_t col, float thick) {
    static const char* const kWheels[] = {"wheel_lf", "wheel_rf", "wheel_lm1", "wheel_rm1", "wheel_lr", "wheel_rr"};
    int n = 0;
    for (const char* name : kWheels) {
        const int bone = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(v, int(util::joaat(name)));  // GTA VI takes the name's hash
        if (bone < 0) continue;
        const Vector3 w = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(v, bone);
        const Vector3 d = sub(w, b.o);
        if (len(d) > 8.f || (w.x == 0.f && w.y == 0.f)) continue;
        float r = dot(d, b.u) - bottomZ;
        if (r < 0.15f || r > 1.6f) continue;
        // Model bounds reach a little below the tyres (suspension travel): a car tyre is rarely over 0.42 m, a truck's 0.6.
        r = std::min(r * 0.9f, r > 0.75f ? 0.6f : 0.42f);
        cylinder(w, b.r, r, 0.13f, col, thick);
        ++n;
    }
    return n;
}

// Body parts as capsules along the bones (their radius is the larger half-width of the part) and a sphere on the head.
void drawPartsOf(const Basis& b, const Vector3 bones[B_COUNT], const bool have[B_COUNT], uint32_t col, float thick) {
    (void)b;
    for (const Part& p : kParts) {
        if (!have[p.a] || !have[p.b]) continue;
        Vector3 ax = sub(bones[p.b], bones[p.a]);
        const float l = len(ax);
        if (l < 0.01f) continue;
        ax = mul(ax, 1.f / l);
        const float r = std::max(p.w, p.d);
        // The capsule's caps reach r past its end points: pull them in so the limb's length stays right.
        const float inA = std::max(0.f, r - p.extA), inB = std::max(0.f, r - p.extB);
        if (l <= inA + inB) { capsule(bones[p.a], bones[p.b], r, col, thick); continue; }
        capsule(add(bones[p.a], mul(ax, inA)), sub(bones[p.b], mul(ax, inB)), r, col, thick);
    }
    if (have[B_HEAD]) {
        const Vector3 up = have[B_NECK0] ? unit(sub(bones[B_HEAD], bones[B_NECK0])) : v3(0, 0, 1);
        const Vector3 c = add(bones[B_HEAD], mul(up, 0.07f));
        capsule(sub(c, mul(up, 0.02f)), add(c, mul(up, 0.02f)), 0.11f, kColHead, thick);
    }
}

// ---- what is around (refreshed 4 times a second) ---------------------------------------------------
struct Seen { Entity e; double lastSeen; };
std::vector<Ped> g_pedList;
std::vector<Vehicle> g_vehList;
std::vector<Seen> g_objs;
double g_nextScan = 0;

void addObject(const Entity& e, double now) {
    for (Seen& s : g_objs)
        if (s.e == e) { s.lastSeen = now; return; }
    g_objs.push_back({e, now});
}

// One synchronous ray; the entity it hit (or none) and where.
bool probe(Vector3 from, Vector3 to, Entity* hitEnt, Vector3* hitAt) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, game::me(), 7);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, normal, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    if (hitAt) memcpy(hitAt, end, sizeof(Vector3));
    if (hitEnt) { hitEnt->a = ent[0]; hitEnt->b = ent[1]; }
    return true;
}

// The sweep: a grid of directions across the view, a few a frame.
constexpr int kGridX = 12, kGridY = 7, kRaysPerFrame = 3;
int g_gridAt = 0;
void sweep(double now) {
    camUpdate();
    const float range = float(g_range);
    for (int n = 0; n < kRaysPerFrame; ++n) {
        const int i = g_gridAt++ % (kGridX * kGridY);
        const float gx = (float(i % kGridX) + 0.5f) / kGridX * 2.f - 1.f, gy = (float(i / kGridX) + 0.5f) / kGridY * 2.f - 1.f;
        const Vector3 dir = unit(add(g_cam.fwd, add(mul(g_cam.right, gx * g_cam.tx), mul(g_cam.up, -gy * g_cam.ty))));
        Entity e;
        if (!probe(g_cam.pos, add(g_cam.pos, mul(dir, range)), &e, nullptr)) continue;
        if (e.valid() && game::exists(e) && ENTITY::IS_ENTITY_AN_OBJECT(e)) addObject(e, now);
    }
}

// ---- labels and the inspector -------------------------------------------------------------------------
std::string nameOfModel(const Entity& e, uint64_t key) {
    if (ENTITY::IS_ENTITY_A_PED(e)) {
        const models::Model* m = models::find(models::PEDS, key);
        return m ? models::prettyName(m->name) : "Ped";
    }
    if (ENTITY::IS_ENTITY_A_VEHICLE(e)) {
        const models::Model* m = models::find(models::VEHICLES, key);
        return m ? models::prettyName(m->name) : "Vehicle";
    }
    return util::fmt("Object %08X", uint32_t(key >> 32));
}
std::string metres(float d) { return d >= 1000.f ? util::fmt("%.1f km", d / 1000.f) : util::fmt("%.0f m", d); }

void label(const std::string& s, float x, float y, uint32_t col) {
    const float size = 0.0125f;
    ui::text(s, x + ui::PX(1), y + ui::PY(1), size, 0x000000C0, 1);
    ui::text(s, x, y, size, col, 1);
}

uint32_t pedColour(const Entity& p) {
    if (p == game::me()) return kColSelf;
    const models::Model* m = models::find(models::PEDS, game::modelOf(p));
    if (!m) return kColPed;
    if (models::isCopCategory(m->category)) return kColCop;
    if (m->category == "Gangs") return kColGang;
    if (models::isAnimalCategory(m->category)) return kColAnimal;
    return kColPed;
}

// The box to draw for an entity: a ped's is fitted to its skeleton as it stands now (crouched, lying, mid-punch),
// which is far closer than its model's bounds (those are generous, and some story models report about 6 m: cloth
// and hair); a ped without a usable skeleton, and anything else, gets its model's bounds.
void fitBounds(const Entity& e, bool isPed, const Bounds& bd, const Basis& b, Vector3* outMn, Vector3* outMx) {
    Vector3 mn = bd.mn, mx = bd.mx;
    if (isPed) {
        Vector3 bones[B_COUNT];
        bool have[B_COUNT];
        readBones(e, bones, have);
        Vector3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        int n = 0;
        for (int i = 0; i < B_COUNT; ++i) {
            if (!have[i]) continue;
            const Vector3 d = sub(bones[i], b.o);
            const float x = dot(d, b.r), y = dot(d, b.f), z = dot(d, b.u);
            lo = v3(std::min(lo.x, x), std::min(lo.y, y), std::min(lo.z, z));
            hi = v3(std::max(hi.x, x), std::max(hi.y, y), std::max(hi.z, z));
            ++n;
        }
        if (n >= 8) {
            // Bones are joint centres: the body reaches past them (shoulders, belly, the top of the head, the soles).
            mn = v3(lo.x - 0.12f, lo.y - 0.12f, lo.z - 0.08f);
            mx = v3(hi.x + 0.12f, hi.y + 0.12f, hi.z + 0.20f);
        }
    }
    *outMn = mn;
    *outMx = mx;
}

// One entity's hitbox, drawn now. Returns false when it has no usable bounds.
bool drawOne(const Entity& e, uint32_t col, int pedStyle, float thick, bool detailed) {
    if (!game::exists(e)) return false;
    const uint64_t key = game::modelOf(e);
    const Bounds& bd = modelBounds(key);
    const Basis b = basisOf(e);
    // Something the camera is inside or within 0.6 m of (a guard pressed against the lens, the car you're in) would be drawn as lines
    // across the whole screen: leave it out.
    if (bd.ok) {
        const Vector3 d = sub(g_cam.pos, b.o);
        const float lx = dot(d, b.r), ly = dot(d, b.f), lz = dot(d, b.u);
        constexpr float m = 0.6f;
        if (lx > bd.mn.x - m && lx < bd.mx.x + m && ly > bd.mn.y - m && ly < bd.mx.y + m && lz > bd.mn.z - m && lz < bd.mx.z + m)
            return true;
    }
    const bool isPed = ENTITY::IS_ENTITY_A_PED(e) != FALSE;
    if (isPed && pedStyle != 0 && detailed) {
        Vector3 bones[B_COUNT];
        bool have[B_COUNT];
        readBones(e, bones, have);
        int n = 0;
        for (bool h : have) n += h ? 1 : 0;
        if (n >= 8) {
            if (pedStyle == 1) drawPartsOf(b, bones, have, col, thick);
            if (pedStyle == 2 || pedStyle == 3) drawSkeletonOf(bones, have, col, thick);
            if (pedStyle != 3) return true;
        }
    }
    if (!bd.ok) return false;
    Vector3 mn, mx;
    fitBounds(e, isPed, bd, b, &mn, &mx);
    Vector3 c[8];
    if (!isPed && detailed && ENTITY::IS_ENTITY_A_VEHICLE(e)) {
        // The body sits on its wheels: the box from the wheel centres up, and the wheels themselves under it.
        Vector3 m2 = mn;
        int found = 0;
        float hubZ = 0;
        static const char* const kHubs[] = {"wheel_lf", "wheel_rf", "wheel_lr", "wheel_rr"};
        for (const char* name : kHubs) {
            const int bone = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, int(util::joaat(name)));
            if (bone < 0) continue;
            const Vector3 w = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, bone);
            const float z = dot(sub(w, b.o), b.u);
            if (z > mn.z && z < mx.z) hubZ += z, ++found;
        }
        if (found >= 2 && drawWheels(e, b, mn.z, col, thick) >= 2) {
            m2.z = hubZ / float(found);
            boxCorners(b, m2, mx, c);
            drawCorners(c, col, thick);
            return true;
        }
    }
    boxCorners(b, mn, mx, c);
    drawCorners(c, col, thick);
    return true;
}

// Where to put a label: above the top centre of the box.
bool labelSpot(const Entity& e, float* x, float* y) {
    const Bounds& bd = modelBounds(game::modelOf(e));
    const Basis b = basisOf(e);
    float h = bd.ok ? bd.mx.z : 0.95f;
    if (ENTITY::IS_ENTITY_A_PED(e) && bd.ok && bd.mx.z - bd.mn.z > 2.4f) h = 1.0f;  // an oversized model box (see drawOne)
    const Vector3 top = at(b, 0.f, 0.f, h + 0.15f);
    return project(top, x, y);
}

// Inspector: the centre-screen ray, every frame while on.
Entity g_aim;
Vector3 g_aimAt{};
double g_aimSeen = 0;
void inspect(double now) {
    // Only while you aim (a gun, or the look button without one) or fly the Free Cam: the middle of the screen
    // is otherwise just past your own back.
    const bool aiming = PLAYER::IS_PLAYER_FREE_AIMING(game::player()) || CAM::IS_AIM_CAM_ACTIVE() || freecam::active();
    if (!aiming) {
        g_aim = Entity{};
        return;
    }
    camUpdate();
    Entity e;
    Vector3 hitAt;
    if (probe(g_cam.pos, add(g_cam.pos, mul(g_cam.fwd, 250.f)), &e, &hitAt) && e.valid() && game::exists(e)) {
        g_aim = e;
        g_aimAt = hitAt;
        g_aimSeen = now;
        if (ENTITY::IS_ENTITY_AN_OBJECT(e)) addObject(e, now);
    } else if (now - g_aimSeen > 0.4) {
        g_aim = Entity{};
    }
}

void drawInspector() {
    if (!g_aim.valid() || !game::exists(g_aim)) return;
    const float thick = float(g_thick) + 1.f;
    drawOne(g_aim, kColAim, g_pedStyle == 0 ? 0 : 3, thick, true);
    const uint64_t key = game::modelOf(g_aim);
    const Bounds& bd = modelBounds(key);
    const bool ped = ENTITY::IS_ENTITY_A_PED(g_aim) != FALSE, veh = !ped && ENTITY::IS_ENTITY_A_VEHICLE(g_aim) != FALSE;
    const float d = game::dist(game::coords(g_aim), game::coords(game::me()));
    std::vector<std::string> lines;
    lines.push_back(nameOfModel(g_aim, key));
    lines.push_back(std::string(ped ? "Ped" : veh ? "Vehicle" : "Object") + "  " + metres(d));
    if (bd.ok) lines.push_back(util::fmt("Size %.1f x %.1f x %.1f m", bd.mx.x - bd.mn.x, bd.mx.y - bd.mn.y, bd.mx.z - bd.mn.z));
    const int hp = ENTITY::GET_ENTITY_HEALTH(g_aim), mx = ENTITY::GET_ENTITY_MAX_HEALTH(g_aim, FALSE);
    if (mx > 0) lines.push_back(util::fmt("Health %d / %d", hp, mx));
    const float sp = ENTITY::GET_ENTITY_SPEED(g_aim);
    if (sp > 0.3f) lines.push_back(util::fmt("Speed %.0f km/h", sp * 3.6f));
    lines.push_back(util::fmt("Model 0x%016llX", (unsigned long long)key));
    // Panel to the right of the screen centre.
    const float size = 0.0135f, lh = size * 1.45f, padX = ui::PX(10), padY = ui::PY(8);
    float w = 0.f;
    for (const std::string& l : lines) w = std::max(w, float(util::utf8Len(l)) * size * 0.56f / ui::winAspect());
    w += padX * 2;
    const float h = lh * float(lines.size()) + padY * 2;
    const float x = 0.5f + ui::PX(40), y = 0.5f - h * 0.5f;
    ui::rect(x, y, w, h, 0x0B0F1AD0);
    ui::rect(x, y, ui::PX(3), h, ui::accent());
    for (size_t i = 0; i < lines.size(); ++i)
        ui::text(lines[i], x + padX, y + padY + lh * (float(i) + 0.5f), size, i == 0 ? 0xFFFFFFFF : 0xC8CDD8FF, 0);
}

bool g_wasOn = false;
}  // namespace

// The screen rectangle that holds an entity's box (window fractions, may reach past the edges): for the ESP, which
// sizes boxes from the real model instead of a guessed person height. False when it's behind the camera or off
// screen entirely, or has no usable bounds.
bool screenRect(const engine::Handle& h, float* x0, float* y0, float* x1, float* y1) {
    const Entity e = toEntity(h);
    if (!game::exists(e)) return false;
    camUpdate();
    const Bounds& bd = modelBounds(game::modelOf(e));
    if (!bd.ok) return false;
    const Basis b = basisOf(e);
    Vector3 mn, mx;
    fitBounds(e, ENTITY::IS_ENTITY_A_PED(e) != FALSE, bd, b, &mn, &mx);
    Vector3 c[8];
    boxCorners(b, mn, mx, c);
    // Every edge of the box, cut where it passes behind the camera (so a car you stand beside gets the part of its box
    // in front of you, not lines across the whole screen); the screen extent of what is left.
    Vector3 k[8];
    for (int i = 0; i < 8; ++i) k[i] = toCam(c[i]);
    float lx = 1e9f, ly = 1e9f, hx = -1e9f, hy = -1e9f;
    int pts = 0;
    auto add = [&](Vector3 q) {
        float x, y;
        camToScreen(q, &x, &y);
        lx = std::min(lx, x); hx = std::max(hx, x);
        ly = std::min(ly, y); hy = std::max(hy, y);
        ++pts;
    };
    constexpr float kClip = 0.3f;
    for (int i = 0; i < 8; ++i) {
        if (k[i].z >= kClip) add(k[i]);
        for (int bit = 1; bit < 8; bit <<= 1) {
            if (i & bit) continue;
            const Vector3 a = k[i], q = k[i | bit];
            if ((a.z >= kClip) == (q.z >= kClip)) continue;
            const float t = (kClip - a.z) / (q.z - a.z);
            add(v3(a.x + (q.x - a.x) * t, a.y + (q.y - a.y) * t, kClip));
        }
    }
    if (!pts) return false;
    if (hx < 0.f || lx > 1.f || hy < 0.f || ly > 1.f) return false;
    // Kept on screen, so the box's corners show even for something filling the view.
    *x0 = std::max(lx, 0.f); *y0 = std::max(ly, 0.f); *x1 = std::min(hx, 1.f); *y1 = std::min(hy, 1.f);
    return true;
}

// ---- public -------------------------------------------------------------------------------------------
bool bounds(uint64_t model, engine::Vec3* mn, engine::Vec3* mx) {
    const Bounds& b = modelBounds(model);
    if (mn) *mn = toVec3(b.mn);
    if (mx) *mx = toVec3(b.mx);
    return b.ok;
}

void drawEntity(const engine::Handle& h, uint32_t rgba, int style, float thick) {
    camUpdate();
    drawOne(toEntity(h), rgba, style, thick, true);
}

bool projectPoint(engine::Vec3 w, float* x, float* y) {
    camUpdate();
    return project(toVector3(w), x, y);
}

void drawLine3(engine::Vec3 a, engine::Vec3 b, uint32_t rgba, float thick) {
    camUpdate();
    line3(toVector3(a), toVector3(b), rgba, thick);
}

void tick(double now) {
    ++g_frame;
    if (!g_on) {
        if (g_wasOn) { g_pedList.clear(); g_vehList.clear(); g_objs.clear(); g_aim = Entity{}; g_wasOn = false; }
        return;
    }
    g_wasOn = true;
    if (!game::exists(game::me())) return;
    if (now >= g_nextScan) {
        g_nextScan = now + 0.25;
        const float r = float(g_range);
        g_pedList = g_peds ? game::nearbyPeds(r, g_maxPeds) : std::vector<Ped>{};
        g_vehList = g_vehicles ? game::nearbyVehicles(r, g_maxVehs) : std::vector<Vehicle>{};
        // Objects: forget what's gone, out of range, or unseen for 20 s; keep the nearest.
        const Vector3 me = game::coords(game::me());
        g_objs.erase(std::remove_if(g_objs.begin(), g_objs.end(), [&](const Seen& s) {
                         return !game::exists(s.e) || now - s.lastSeen > 20.0 || game::dist(game::coords(s.e), me) > r;
                     }), g_objs.end());
        std::sort(g_objs.begin(), g_objs.end(), [&](const Seen& a, const Seen& b) {
            return game::dist(game::coords(a.e), me) < game::dist(game::coords(b.e), me);
        });
        if (int(g_objs.size()) > g_maxObjs * 2) g_objs.resize(size_t(g_maxObjs * 2));
    }
    if (g_objects) sweep(now);
    if (g_inspector) inspect(now);
}

void draw() {
    if (!g_on || ui::hidden()) return;
    camUpdate();
    const float thick = float(g_thick);
    const Vector3 me = game::coords(game::me());
    // Labels never sit on top of each other: one that would overlap a label already drawn (nearer things are drawn
    // first) moves up a line, twice at most, and is left out if there's still no room.
    struct Placed { float x, y, hw; };
    std::vector<Placed> placed;
    const float lineH = ui::PY(15);
    auto tag = [&](const Entity& e, uint32_t col, const std::string& name) {
        if (!g_labels) return;
        float x, y;
        if (!labelSpot(e, &x, &y)) return;
        const std::string s = name + "  " + metres(game::dist(game::coords(e), me));
        const float hw = float(s.size()) * ui::PX(3.4f) + ui::PX(4);
        for (int tries = 0; tries < 3; ++tries, y -= lineH) {
            bool clash = false;
            for (const Placed& q : placed)
                if (std::fabs(q.y - y) < lineH && std::fabs(q.x - x) < q.hw + hw) { clash = true; break; }
            if (clash) continue;
            placed.push_back({x, y, hw});
            label(s, x, y, col);
            return;
        }
    };
    int detailed = 0;
    for (const Ped& p : g_pedList) {
        if (!game::exists(p) || p == g_aim || peds::isPreview(p)) continue;  // the spawner draws its own preview
        const uint32_t col = pedColour(p);
        drawOne(p, col, g_pedStyle, thick, detailed++ < g_detailed);
        if (!PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) tag(p, col, nameOfModel(p, game::modelOf(p)));  // riders: the vehicle's label
    }
    if (g_self && game::exists(game::me())) drawOne(game::me(), kColSelf, g_pedStyle, thick, true);
    for (const Vehicle& v : g_vehList) {
        if (!game::exists(v) || v == g_aim || vehicles::isPreview(v)) continue;
        drawOne(v, kColVeh, 0, thick, true);
        tag(v, kColVeh, nameOfModel(v, game::modelOf(v)));
    }
    if (g_objects) {
        int n = 0;
        for (const Seen& s : g_objs) {
            if (n >= g_maxObjs) break;
            if (!game::exists(s.e) || s.e == g_aim) continue;
            if (drawOne(s.e, kColObjDim, 0, std::max(1.f, thick - 1.f), false)) ++n;  // quieter than peds and cars
        }
    }
    if (g_inspector && !builder::active()) drawInspector();  // Builder shows its own hitbox on what you point at
}

void reset() {
    g_on = false;
    g_pedList.clear();
    g_vehList.clear();
    g_objs.clear();
    g_aim = Entity{};
}

bool active() { return g_on; }

int buildMenu() {
    const int id = ui::create("Hitboxes", "hitboxes");
    ui::get(id)
        .toggle("Show Hitboxes", &g_on, "The game's own 3D hitbox of everything around you, turning with it. Peds show "
                "their body parts (red: the head), vehicles and objects their full bounds.")
        .toggle("Aim Inspector", &g_inspector, "While you aim (or fly the Free Cam), whatever is in the middle of your screen "
                "gets a white hitbox and a panel: name, type, size, health, speed and model.")
        .toggle("Peds", &g_peds, "Hitboxes on people and animals (blue: police, red: gangs, green: animals, cyan: everyone else).")
        .list("Ped Hitbox Style", &g_pedStyle, kPedStyles, "Bounding Box: the ped's whole box. Body Parts: a capsule along each limb and the "
              "torso and the head, as bullets see them. Skeleton: lines along the bones. Box + Skeleton: both.")
        .integer("Detailed Peds", &g_detailed, 1, 24, 1, "%d", "How many of the nearest peds get body parts or a skeleton "
                 "(the rest get their box). Fewer is lighter on the overlay.")
        .toggle("Vehicles", &g_vehicles, "Hitboxes on cars, bikes, boats and aircraft (orange).")
        .toggle("Objects", &g_objects, "Hitboxes on props in view: crates, signs, poles, barriers (pink). Found by rays swept "
                "across your view, so they appear within about a second of coming into sight.")
        .toggle("Your Own Hitbox", &g_self, "Draw yours too (green).")
        .toggle("Labels", &g_labels, "Name and distance above each hitbox.")
        .integer("Range", &g_range, 10, 200, 10, "%d m", "How far out hitboxes are drawn.")
        .integer("Max Peds", &g_maxPeds, 1, 40, 1, "%d", "The nearest this many peds.")
        .integer("Max Vehicles", &g_maxVehs, 1, 30, 1, "%d", "The nearest this many vehicles.")
        .integer("Max Objects", &g_maxObjs, 1, 40, 1, "%d", "The nearest this many objects.")
        .integer("Line Thickness", &g_thick, 1, 4, 1, "%d px", "Thicker lines read better from far away.");
    return id;
}

const persist::Reg kPrefs([] {
    persist::addBool("hitbox_on", &g_on);
    persist::addBool("hitbox_peds", &g_peds);
    persist::addBool("hitbox_vehicles", &g_vehicles);
    persist::addBool("hitbox_objects", &g_objects);
    persist::addBool("hitbox_self", &g_self);
    persist::addBool("hitbox_labels", &g_labels);
    persist::addBool("hitbox_inspector", &g_inspector);
    persist::addInt("hitbox_ped_style", &g_pedStyle, 0, 3);
    persist::addInt("hitbox_detailed", &g_detailed, 1, 24);
    persist::addInt("hitbox_range", &g_range, 10, 200);
    persist::addInt("hitbox_max_peds", &g_maxPeds, 1, 40);
    persist::addInt("hitbox_max_vehicles", &g_maxVehs, 1, 30);
    persist::addInt("hitbox_max_objects", &g_maxObjs, 1, 40);
    persist::addInt("hitbox_thickness", &g_thick, 1, 4);
});
}  // namespace hitbox
