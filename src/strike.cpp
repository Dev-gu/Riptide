// Riptide Motion's fighting (1.21.0): your own punches, kicks and abilities while Super Strength is on, one-to-one with the
// Riptide Motion desktop app. rfight.h is the app's engine (planted feet, weight, fists brought onto their spot); this file
// is what is around it in the game: buttons, who is hit, the ground and walls (and, in the lab build, the app's fights as a scene).
//
// With empty hands, on foot, the attack button is Riptide's: the game never gets to play its own melee moves, so there are
// no disarms, no gun snatching and no paired moves. A press picks who or what is in front of you; the move is fought in the
// target's own frame, and that frame stays on the head, chest or car side it is for until the blow lands, however they
// move. Which move it is is left to chance and to what is going on (strikes_pick.h).
// While a move plays your character is held (frozen) and moved by hand, along the ground and never through walls.
#include "strikes_pick.h"

#include "kerosene.h"
#include "persist.h"
#include "shkeys.h"
#include "sh_powers.h"
#include "superhuman.h"

#include <random>

namespace strike {
namespace {
using rfight::Fighter;
using rfight::kMove;
using rfight::V;
using strikes::Move;
using namespace rfight;  // the moves' names (m_crossR...)
constexpr double kPi = 3.14159265358979323846;
enum class Phase { Off, Move, Fading };  // Fading: the game has you again, the pose easing back into its own
enum class Kind { None, Person, Car, Thing };
struct Target { Entity e; Kind kind = Kind::None; };

bool g_smash = true, g_clap = true, g_dash = true;  // the menu's abilities
const persist::Reg kPrefs([] {
    persist::addBool("motion_ground_smash", &g_smash);
    persist::addBool("motion_thunderclap", &g_clap);
    persist::addBool("motion_dash", &g_dash);
});

Phase g_phase = Phase::Off;
Ped g_me;
double g_now = 0;
Fighter g_f;                      // the app's fighter; its world: x to the left of north, y up from the floor, z north, from g_org
Vector3 g_org{};
float g_floor = 0, g_stand = 1;   // the ground under the hips; how far over the ground the game keeps a standing ped
float g_footZ[2] = {};            // the ground under each foot
double g_yaw = 0;                 // the way the ped itself is turned: follows the fighter's, which turns at once
float g_weight = 0;               // the pose's share
Vector3 g_put{};                  // where the ped was put last
rflight::Body g_show;             // the bones as seen from the ped
flightpose::Fit g_fit;
bool g_queued = false;
Target g_aim;
int g_combo = 0;
double g_lastAt = -10, g_failSince = -1;
bool g_broken = false, g_wasAttack = true, g_wasClose = true;
double g_held = -1;               // since when an attack button is held (-1: it isn't)
strikes::Picker g_picker;
uint32_t g_hide = 0;
bool g_noJump = false;            // the jump button is a move now
std::vector<Entity> g_met;        // whoever this dash has already hit
std::string g_last;
int g_lab = -1;

Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float flat(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
float len(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vector3 way(double yaw) { return v3(float(-std::sin(yaw)), float(std::cos(yaw)), 0); }
float yawTo(Vector3 d) { return std::atan2(-d.x, d.y); }
float clampf(float v, float a, float b) { return std::max(a, std::min(b, v)); }
float smooth(float u) { u = clampf(u, 0, 1); return u * u * (3 - 2 * u); }
// The game's turns are degrees or radians by build (rfly.cpp's fromDeg); here they are radians.
float rad(float turn) { return game::rotIsDegrees() ? float(turn * rflight::kD) : turn; }
float gameTurn(double r) { return float(game::rotIsDegrees() ? r / rflight::kD : r); }
// The app's space and the game's: its left is the game's -x at yaw 0, its up is z, and its yaw turns the same way.
Vector3 toGame(const V& p) { return v3(float(g_org.x - p.x), float(g_org.y + p.z), float(g_floor + p.y)); }
V toApp(Vector3 p) { return {double(g_org.x) - p.x, double(p.z) - g_floor, double(p.y) - g_org.y}; }

void rumble(float k, int ms) {
    if (game::nativeOk(0xECA72F2AB74C7793ull)) PAD::SET_CONTROL_SHAKE(0, ms, int(clampf(k, 0, 1) * 255));
}
void shake(float k) { CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), k); }

// ---- buttons ----
struct In { bool attack = false, close = false; float x = 0, y = 0; };
In readInput(bool blocked) {
    In in;
    if (blocked) return in;
    const auto k = [](int vk) { return ui::keyDown(vk) || (GetAsyncKeyState(vk) & 0x8000) != 0; };
    util::Pad p{};
    if (!util::padState(&p)) p = util::Pad{};
    // The game's own attack buttons: left click, R, and X, which is a punch with someone to hit and a jump otherwise. Never the
    // right trigger (Dev-gu, 2026-12-24). B is the crouch and stays that (1.21.2). A button of your own from the Hotkeys page always attacks.
    using namespace shkeys;
    in.attack = k(VK_LBUTTON) || k('R') || (own(Attack) && padDown(Attack) > .3f) || (ownKey(Attack) && keyDown(Attack) > 0);
    in.close = (!ownKey(Attack) && (k(VK_SPACE) || k('X'))) || (!own(Attack) && padDown(Attack) > .3f);
    const float sx = p.lx / 32767.f, sy = p.ly / 32767.f, l = std::hypot(sx, sy);
    in.x = float(k('D')) - float(k('A')) + (l > .25f ? sx : 0), in.y = float(k('W')) - float(k('S')) + (l > .25f ? sy : 0);
    return in;
}
// The game's own melee, kept from it while the button is Riptide's.
void keepMelee() {
    static const uint32_t kIn[] = {util::joaat("INPUT_ATTACK"), util::joaat("INPUT_ATTACK2"), util::joaat("INPUT_MELEE_ATTACK"), util::joaat("INPUT_MELEE_ATTACK_LIGHT"),
                                   util::joaat("INPUT_MELEE_ATTACK_HEAVY"), util::joaat("INPUT_MELEE_GRAPPLE"), util::joaat("INPUT_MELEE_GRAPPLE_ATTACK"),
                                   util::joaat("INPUT_MELEE_COUNTER"), util::joaat("INPUT_MELEE_BLOCK")};
    for (uint32_t c : kIn) PAD::DISABLE_CONTROL_ACTION(0, c, TRUE);
}

// ---- who or what is in front of you ----
// How far `at` is from the side of a car, and the point of it that is nearest.
float carGap(const Entity& car, Vector3 at, Vector3* side) {
    alignas(16) float mn[8] = {}, mx[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, car), &mn[0], &mx[0]);  // GET_MODEL_DIMENSIONS
    float x0 = mn[0], x1 = mx[0], y0 = mn[1], y1 = mx[1];
    if (!(x1 - x0 > .3f && x1 - x0 < 6 && y1 - y0 > 1 && y1 - y0 < 25)) x0 = -.95f, x1 = .95f, y0 = -2.3f, y1 = 2.3f;
    const Vector3 l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car, at);
    *side = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car, v3(clampf(l.x, x0, x1), clampf(l.y, y0, y1), l.z));
    return flat(sub(*side, at));
}
bool wallBetween(const Ped& me, Vector3 a, Vector3 b) {
    Vector3 h, n;
    return game::rayHit(add(a, v3(0, 0, .3f)), add(b, v3(0, 0, .3f)), 1 | 16, me, nullptr, &h, &n);
}
bool gone(const Entity& e) { return !game::exists(e); }
bool person(const Entity& p) {
    return fun::fairTarget(p) && !ENTITY::IS_ENTITY_DEAD(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !(p == PLAYER::VI_GET_SECONDARY_PLAYER_PED());
}
// Lying, sitting or knocked down: their head is no higher than a table.
bool low(const Ped& p, float floor) {
    static const int kHead = hero::boneTag("SKEL_Head");
    if (PED::IS_PED_RAGDOLL(p)) return true;
    const Vector3 head = game::bone(p, kHead), c = game::coords(p);
    return (len(sub(head, c)) < 2.5f ? head.z : c.z + .65f) - floor < .85f;
}
Target pick(const Ped& me, float yaw, float reach, float carReach, float narrow) {
    const Vector3 at = game::coords(me), dir = way(yaw);
    Target best;
    float score = 1e9f;
    for (const Ped& p : game::nearbyPeds(reach + 1, 24)) {
        if (!person(p) || features::thrown(p)) continue;
        const Vector3 d = sub(game::coords(p), at);
        const float l = flat(d), dot = l > .05f ? (d.x * dir.x + d.y * dir.y) / l : 1;
        if (l > reach || std::fabs(d.z) > 1.7f || dot < (l < 1.5f ? std::min(narrow, 0.f) : narrow)) continue;
        const float s = l - dot * 1.4f;
        if (s < score && !wallBetween(me, at, add(at, d))) score = s, best = {p, Kind::Person};
    }
    for (const Vehicle& v : game::nearbyVehicles(carReach + 14, 16)) {
        if (!fun::fairTarget(v) || features::thrown(v)) continue;
        Vector3 side;
        const float l = carGap(v, at, &side);
        const Vector3 d = sub(side, at), o = sub(game::coords(v), at);
        const float ol = std::max(flat(o), .1f), dot = l > .05f ? (d.x * dir.x + d.y * dir.y) / l : (o.x * dir.x + o.y * dir.y) / ol;
        if (l > carReach || std::fabs(o.z) > 3 || dot < std::max(narrow, .35f)) continue;
        const float s = l - dot * 1.4f + 1.6f;  // people first when both are there
        if (s < score && !wallBetween(me, at, add(at, mul(d, .9f)))) score = s, best = {v, Kind::Car};
    }
    if (best.kind != Kind::None) return best;
    for (float z : {.35f, -.1f, -.55f}) {  // bins, signs, benches: what a ray straight ahead meets
        Entity e;
        Vector3 hit, n;
        const Vector3 from = add(at, v3(0, 0, z));
        if (!game::rayHit(from, add(from, mul(dir, std::min(carReach, 2.2f))), 2 | 4 | 8 | 16, me, &e, &hit, &n) || gone(e) || ENTITY::IS_ENTITY_A_PED(e)) continue;
        if (!fun::fairTarget(e) || features::thrown(e) || ENTITY::_IS_ENTITY_FROZEN(e)) continue;
        return {e, ENTITY::IS_ENTITY_A_VEHICLE(e) ? Kind::Car : Kind::Thing};
    }
    return best;
}
// The spot on the target this move is for, in the app's space: the head or chest it aims at, or the side of a car where a
// ray from your hips meets it. x and z are the surface, *high is how high it is over the floor.
bool spotOf(const Ped& me, Move m, V* at, double* high) {
    if (g_aim.kind == Kind::None || gone(g_aim.e)) return false;
    const Vector3 hips = toGame(g_f.hips);
    if (g_aim.kind == Kind::Person) {
        static const int kHead = hero::boneTag("SKEL_Head"), kChest = hero::boneTag("SKEL_Spine2");
        const bool body = m == m_kick || m == m_dash;
        const Vector3 c = game::coords(g_aim.e);
        Vector3 head = game::bone(g_aim.e, kHead), chest = game::bone(g_aim.e, kChest);
        if (len(sub(head, c)) > 2.5f || len(sub(chest, c)) > 2.5f) head = add(c, v3(0, 0, .65f)), chest = add(c, v3(0, 0, .35f));
        // a dash meets them high on the chest and a kick lower down it, both as far up a person as in the app
        const Vector3 b = body ? add(chest, mul(sub(head, chest), m == m_dash ? .65f : .2f)) : head;
        const Vector3 d = sub(b, hips);
        const float l = std::max(flat(d), .05f), deep = body ? .13f : .1f;
        *at = toApp(v3(b.x - d.x / l * deep, b.y - d.y / l * deep, g_floor));
        *high = b.z - g_floor + (m == m_uppercut ? -.07f : body ? 0.f : .02f);
    } else {
        const float z = float((m == m_kick ? .78 : .86) * g_f.rig.h / .95);
        const Vector3 from = v3(hips.x, hips.y, g_floor + z);
        Vector3 to = game::coords(g_aim.e);
        if (g_aim.kind == Kind::Car) carGap(g_aim.e, from, &to);
        to.z = from.z;
        Vector3 d = sub(to, from);
        const float l = flat(d);
        if (l > .05f) {  // the bodywork itself, not the box round it
            Entity e;
            Vector3 h, n;
            if (game::rayHit(from, add(from, mul(d, (l + 1.f) / l)), 2 | 16, me, &e, &h, &n) && e == g_aim.e) to = h;
        }
        *at = toApp(v3(to.x, to.y, g_floor)), *high = z;
    }
    *high = std::max(.3, std::min(2.1, *high));
    return std::isfinite(at->x + at->z + *high);
}

// ---- where you are ----
bool floorAt(const Ped& me, float x, float y, float near_, float* z) {
    Vector3 h, n;
    if (!game::rayHit(v3(x, y, near_ + .9f), v3(x, y, near_ - 1.3f), 1 | 16, me, nullptr, &h, &n) || n.z < .5f) return false;
    *z = h.z;
    return true;
}
// Is something in the way of the hips between here and there? Whoever is meant, and what is already flying, isn't.
bool inTheWay(const Ped& me, Vector3 from, Vector3 to) {
    const Vector3 d = v3(to.x - from.x, to.y - from.y, 0);
    const float l = flat(d);
    if (l < .0005f) return false;
    const Vector3 dir = mul(d, 1 / l);
    for (float up : {.45f, 1.f, 1.6f}) {
        Vector3 h, n;
        Entity e;
        const Vector3 a = v3(from.x, from.y, g_floor + up);
        if (!game::rayHit(a, add(a, mul(dir, l + .38f)), 1 | 2 | 16, me, &e, &h, &n) || n.z > .6f) continue;
        if (game::exists(e) && (features::thrown(e) || (!g_f.landed && e == g_aim.e))) continue;
        return true;
    }
    return false;
}

#ifdef KEROSENE_LAB
// The lab checks what the game really shows: where feet and fist were drawn, against where the engine had them.
struct Check { bool on = false; Vector3 foot[2]{}, fist{}, spot{}; bool planted[2] = {}; double w = 0; } g_check;
struct Seen { double foot = 0, fist = 0, slide = 0; Vector3 last[2]{}; bool was[2] = {}; } g_seen;
void lookBack(const Ped& me) {
    if (!g_check.on || g_weight < .99f) { g_check.on = false; return; }
    static const int kFoot[2] = {hero::boneTag("SKEL_L_Toe0"), hero::boneTag("SKEL_R_Toe0")}, kFist[2] = {hero::boneTag("SKEL_L_Finger21"), hero::boneTag("SKEL_R_Finger21")};
    for (int s = 0; s < 2; ++s) {
        const Vector3 b = game::bone(me, kFoot[s]);
        if (g_check.planted[s]) {
            g_seen.foot = std::max<double>(g_seen.foot, flat(sub(b, g_check.foot[s])));
            if (g_seen.was[s]) g_seen.slide = std::max<double>(g_seen.slide, flat(sub(b, g_seen.last[s])));
        }
        g_seen.last[s] = b, g_seen.was[s] = g_check.planted[s];
    }
    if (g_check.w > .98) g_seen.fist = std::max<double>(g_seen.fist, len(sub(game::bone(me, kFist[kMove[g_f.last].on & 1 ? 0 : 1]), g_check.spot)));
    g_check.on = false;
}
void remember() {
    for (int s = 0; s < 2; ++s) g_check.planted[s] = g_f.feet[s].on && g_f.feet[s].heel < 80, g_check.foot[s] = toGame(g_f.feet[s].p);
    V p;
    g_check.w = std::max(g_f.aim(0, &p), 0.);
    if (g_check.w <= 0) g_check.w = g_f.aim(1, &p);
    if (g_check.w > 0) g_check.spot = toGame(p);
    g_check.on = true;
}
#else
void lookBack(const Ped&) {}
void remember() {}
#endif

void put(const Ped& me) {
    // The hips are where the fighter has them; the ped stands wherever that needs it, on the ground.
    const Vector3 h = toGame(g_f.hips), ahead = way(g_yaw), right = v3(ahead.y, -ahead.x, 0);
    g_put = v3(h.x - right.x * g_fit.hips.x - ahead.x * g_fit.hips.y, h.y - right.y * g_fit.hips.x - ahead.y * g_fit.hips.y, g_floor + g_stand);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, g_put, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me, v3(0, 0, gameTurn(g_yaw)), 2, FALSE);
}
bool pose(const Ped& me, float weight) {
    if (!flightpose::show(me, g_show, 0, 0, weight, &g_fit)) {
        if (g_failSince < 0) g_failSince = g_now;
        if (g_now - g_failSince > 1 && !g_broken) g_broken = true, util::log("motion: off, the skeleton can't be posed: %s", flightpose::state().c_str());
        return false;
    }
    g_failSince = -1;
    flightpose::carry(0, 0, float(g_f.hips.y) - g_stand - g_fit.hips.z);
    flightpose::wind(false, {});
    return true;
}

// ---- the moves ----
// When the next move, or walking off, may cut in: a moment after the blow, not once he has straightened up (kMove's `free`).
double freeAt(int m) {
    constexpr double k[] = {.11, .11, .11, .11, .12, .13, .24, .17, .2};  // s after it lands
    static_assert(sizeof k / sizeof *k == kMoves);
    return std::min(kMove[m].free, kMove[m].hit + k[m]);
}
bool wantsAway() {  // anything else you could do, but for the attack
    static const uint32_t kIn[] = {util::joaat("INPUT_SPRINT"), util::joaat("INPUT_DUCK"), util::joaat("INPUT_COVER"), util::joaat("INPUT_JUMP"), util::joaat("INPUT_DIVE"), util::joaat("INPUT_AIM"), util::joaat("INPUT_ENTER")};
    for (const uint32_t c : kIn) if (PAD::IS_CONTROL_PRESSED(0, c)) return true;
    return false;
}
void letGo() {  // the game has you again
    if (game::exists(g_me)) ENTITY::FREEZE_ENTITY_POSITION(g_me, FALSE);
    g_phase = Phase::Fading;
}
void stop() {
    if (g_phase == Phase::Off) return;
    if (g_phase == Phase::Move) letGo();
    flightpose::end();
    g_phase = Phase::Off, g_weight = 0, g_queued = false;
}
// The fighter takes over the body as it is: hips, feet and speed where the game has them.
void takeOver(const Ped& me) {
    const Vector3 at = game::coords(me);
    g_org = v3(at.x, at.y, 0), g_floor = at.z - g_stand;
    floorAt(me, at.x, at.y, g_floor, &g_floor);
    g_yaw = rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z);
    rfight::Rig rig = rfight::kStandIn;
    if (!flightpose::rig(me, &rig)) util::log("motion: this body can't be measured, the stand-in's sizes are used");
    static const int kHips = hero::boneTag("SKEL_Pelvis"), kToe[2] = {hero::boneTag("SKEL_L_Toe0"), hero::boneTag("SKEL_R_Toe0")};
    V hips = toApp(game::bone(me, kHips));
    if (std::hypot(hips.x, hips.z) > .6) hips = {};
    g_f.reset(rig, hips, g_yaw);
    flightfx::ready(at);  // the dust and loose stones a ground smash needs
    g_f.hips.y = clampd(hips.y, rig.h * .8, rig.h * 1.02);
    // (the SDK's GET_ENTITY_SPEED_VECTOR asks for a vector where the entity goes)
    Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);
    const float speed = flat(v), k = speed > 7 ? 7 / speed : 1;
    if (!(speed < 60) || speed > ENTITY::GET_ENTITY_SPEED(me) + 2) v = {};
    g_f.hv = {-v.x * k, 0, v.y * k};
    for (int s = 0; s < 2; ++s) {
        const V p = toApp(game::bone(me, kToe[s]));
        const double dx = p.x - hips.x, dz = p.z - hips.z, l = std::hypot(dx, dz), most = .5 * rig.h;
        if (l < 1.5) g_f.feet[s].p = {hips.x + dx * std::min(1., most / std::max(l, 1e-6)), 0, hips.z + dz * std::min(1., most / std::max(l, 1e-6))};
        g_footZ[s] = g_floor;
        const Vector3 w = toGame(g_f.feet[s].p);
        if (!floorAt(me, w.x, w.y, g_floor, &g_footZ[s]) || std::fabs(g_footZ[s] - g_floor) > .35f) g_footZ[s] = g_floor;
    }
}
void begin(const Ped& me, Move m, Target aim, float yaw) {
    if (g_phase != Phase::Move) takeOver(me);
    g_me = me, g_aim = aim, g_queued = false, g_lastAt = g_now, g_met.clear(), g_phase = Phase::Move;
    V at;
    double high = 0;
    const bool has = !kMove[m].own && spotOf(me, m, &at, &high);
    if (!has && !kMove[m].own) g_aim = {};
    g_f.begin(m, has ? &at : nullptr, yaw, high);
    superhuman::guardFor(kMove[m].len + .4);
#ifdef KEROSENE_LAB
    g_seen = Seen();
    util::log("lab: begin %s at %s", kMove[m].name, g_aim.kind == Kind::Person ? "a person" : g_aim.kind == Kind::Car ? "a vehicle" : g_aim.kind == Kind::Thing ? "a thing" : "nobody");
#endif
}
int roll(int n) {
    static std::mt19937 r{std::random_device{}()};
    return int(r() % uint32_t(n));
}
float farthest(const Target& t) { return t.kind == Kind::Person ? 9.f : 8.f; }
// The next move of the fight at `t` (or at nobody): which one is up to chance and what is going on.
void fightOn(const Ped& me, Target t, float yaw, bool within) {
    if (g_now - g_lastAt > 1.4) g_combo = 0;
    ++g_combo;
    strikes::Situation s;
    s.reach = within && t.kind != Kind::None, s.beyond = !within && t.kind != Kind::None;
    s.car = t.kind == Kind::Car, s.down = t.kind == Kind::Person && low(t.e, game::coords(me).z - g_stand);
    s.sprint = g_phase == Phase::Off && TASK::IS_PED_SPRINTING(me) != FALSE;
    s.smash = g_smash, s.clap = g_clap, s.dash = g_dash;
    const Vector3 at = game::coords(me), dir = way(t.kind != Kind::None ? yawTo(sub(game::coords(t.e), at)) : yaw);
    for (const Ped& p : game::nearbyPeds(9, 24)) {
        if (!person(p) || features::thrown(p)) continue;
        const Vector3 d = sub(game::coords(p), at);
        const float l = std::max(flat(d), .1f);
        if (std::fabs(d.z) > 2) continue;
        if (l < 5) ++s.around;
        if ((d.x * dir.x + d.y * dir.y) / l > .5f) ++s.ahead;
    }
    const Move m = g_picker.next(s, roll);
    if (!within && m != m_dash) t = {};
    begin(me, m, t, yawTo(dir));
}
void attackNext(const Ped& me, float yaw) {
    Target t = pick(me, yaw, 4, 3.1f, .1f);
    const bool within = t.kind != Kind::None;
    if (!within) t = pick(me, yaw, 9, 8, .8f);
    fightOn(me, t, yaw, within);
}

// ---- what a blow does ----
features::Blow blow(Move m, Kind k) {  // the app's throws (fights.js) with strength on Super; the strength setting scales them
    features::Blow b;
    const Throw& w = kThrow[m];
    const double side = m == m_hookL ? -.55 : m == m_hookR ? .55 : 0, yaw = g_f.yaw;
    V d{std::sin(yaw), 0, std::cos(yaw)};
    d = {d.x + d.z * side, 0, d.z - d.x * side};
    const double l = length(d);
    b.dx = float(-d.x / l), b.dy = float(d.z / l);
    b.part = m == m_kick || m == m_dash ? 0 : 1, b.height = float(g_f.high);
    const bool car = k != Kind::Person;
    b.power = car ? 1.f : float(w.ahead / 20), b.up = car ? 4.2f / 13 : float(w.up / w.ahead);
    if (k == Kind::Thing) b.power = .65f;  // objects go by a person's speeds
    const float over = car ? 3.2f : float(w.over);
    b.turnX = -b.dy * over, b.turnY = b.dx * over, b.turnZ = car ? .7f : float(-side * 9);  // up x the way it goes
    return b;
}
void felt(float k, Kind on) {  // a blow that met something
    shake(.28f * k * (.7f + .3f * float(features::strengthLevel()))), rumble(.75f * k, 130);
    const float rate = .95f + float(roll(100)) * .001f;  // never twice quite the same
    if (on == Kind::None) flightsound::play(flightsound::Wall, .8f * k, rate);  // a wall: it breaks as the ground does
    else if (on == Kind::Person) flightsound::play(flightsound::Punch, k, rate);
    else flightsound::play(flightsound::Car, .95f * k, rate);
}
void wallCrack(const Ped& me) {
    Vector3 h, n;
    const Vector3 at = toGame(g_f.hips), from = v3(at.x, at.y, g_floor + 1.35f), dir = way(g_f.yaw);
    if (!game::rayHit(from, add(from, mul(dir, 1.35f)), 1, me, nullptr, &h, &n) || std::fabs(n.z) > .6f) return;
    if (features::strengthLevel() > 0) flightfx::mark(0x22C8711Du, h, n, v3(0, 0, 1), 1.1f, 1.1f, 15.f, .9f);
    felt(.8f, Kind::None);
    g_last = "hit a wall";
}
// A ground smash or a thunderclap: everyone and everything near (a clap: in front) is thrown, as in the app.
void wave(const Ped& me, bool clap) {
    const Vector3 at = toGame(g_f.hips), dir = way(g_f.yaw);
    const float lv = float(features::strengthLevel()), strong = .7f + .3f * lv, reach = (clap ? 14 : 8) * (.8f + .2f * lv);
    int n = 0;
    const auto hit = [&](const Entity& e, float half) {
        if (!fun::fairTarget(e) || e == me) return;
        const Vector3 d = sub(game::coords(e), at);
        const float l = std::max(flat(d), .1f);
        if (l - half > reach || std::fabs(d.z) > 4 || (clap && (d.x * dir.x + d.y * dir.y) / l < .5f)) return;
        const float k = clampf(1.25f - l / 14, .4f, 1) * strong;
        hero::throwAt(e, v3(d.x / l * 13 * k, d.y / l * 13 * k, 5.5f * k),
                      v3(-d.y / l * 4.5f * k, d.x / l * 4.5f * k, 0)), ++n;  // tipped over backwards, as in the app
    };
    for (const Ped& p : game::nearbyPeds(reach + 2, 40)) hit(p, 0);
    for (const Vehicle& v : game::nearbyVehicles(reach + 4, 24)) hit(v, 1);
    if (clap) flightsound::play(flightsound::Clap, 1.f);
    else flightsound::play(flightsound::Land, 1.f, .97f + float(roll(100)) * .001f);
    shake(clap ? .8f : 1.f), rumble(1, clap ? 260 : 350);
    const Vector3 fx = add(at, mul(dir, .5f));
    flightfx::hit(v3(fx.x, fx.y, g_floor), v3(0, 0, 1), clap ? .16f : .42f, true, g_now, clap ? 0.f : .8f);
    g_last = util::fmt("%s: %d thrown", clap ? "thunderclap" : "ground smash", n);
    util::log("motion: %s", g_last.c_str());
}
// The blow lands: on who it was meant for, or whoever is there instead.
void land(const Ped& me) {
    const Move m = g_f.last;
    if (m == m_smash || m == m_clap) return wave(me, m == m_clap);
    const Vector3 fist = toGame({g_f.spot().x, g_f.high, g_f.spot().z});
    V now;
    double high = 0;
    double off = 9;
    if (g_aim.kind != Kind::None && !gone(g_aim.e) && spotOf(me, m, &now, &high)) off = std::hypot(now.x - g_f.spot().x, now.z - g_f.spot().z);
    if (off > .5) {  // they got away: is anybody else where the fist is?
        const Target t = pick(me, float(g_f.yaw), 1.9f, 1.4f, .5f);
        g_aim = t;
        off = 9;
        if (t.kind != Kind::None && spotOf(me, m, &now, &high)) off = std::hypot(now.x - g_f.spot().x, now.z - g_f.spot().z);
        if (off > .75) g_aim = {};
    }
    if (g_aim.kind == Kind::None) return wallCrack(me);
    g_met.push_back(g_aim.e);
    const bool met = features::strike(me, g_aim.e, blow(m, g_aim.kind));
    if (met) felt(1, g_aim.kind);
    g_last = util::fmt("%s: a %s", kMove[m].name, g_aim.kind == Kind::Person ? "person" : g_aim.kind == Kind::Car ? "vehicle" : "thing");
    util::log("motion: %s%s, %.1f cm from its spot, the fist %.1f cm (at %.2f %.2f %.2f)", g_last.c_str(), met ? "" : " (already thrown)", off * 100, g_f.miss * 100, fist.x, fist.y, fist.z);
}
// A dash takes along whoever else stands in the way.
void dashThrough(const Ped& me) {
    const Vector3 at = toGame(g_f.hips), dir = way(g_f.yaw);
    for (const Ped& p : game::nearbyPeds(4, 16)) {
        if (p == g_aim.e || !person(p) || features::thrown(p) || std::find(g_met.begin(), g_met.end(), p) != g_met.end()) continue;
        const Vector3 d = sub(game::coords(p), at);
        const float ahead = d.x * dir.x + d.y * dir.y, off = d.x * dir.y - d.y * dir.x;
        if (ahead < -.3f || ahead > 1.1f || std::fabs(off) > .7f || std::fabs(d.z) > 1.6f) continue;
        g_met.push_back(p);
        features::Blow b = blow(m_dash, Kind::Person);
        const float out = off > 0 ? .35f : -.35f;  // off to their side of you
        b.dx = dir.x + dir.y * out, b.dy = dir.y - dir.x * out;
        if (features::strike(me, p, b)) felt(.8f, Kind::Person);
    }
}

void play(const Ped& me, float dt, const In& in) {
    const Move m = g_f.last;
    const MoveInfo& M = kMove[m];
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    lookBack(me);

    // The target moves: the whole move goes with it until the blow lands.
    V at;
    double high = 0;
    if (g_aim.kind != Kind::None && !g_f.landed && !M.own && spotOf(me, m, &at, &high)) {
        const double dx = at.x - g_f.spot().x, dz = at.z - g_f.spot().z, l = std::hypot(dx, dz), most = (m == m_dash ? 40 : 14) * dt, c = l > most ? most / l : 1;
        g_f.follow({g_f.spot().x + dx * c, 0, g_f.spot().z + dz * c}, high);
    }
    // Walls, cars that didn't budge, and edges: the move stays on this side of them.
    if (!g_f.done) {
        const V next = g_f.ahead(dt);
        const Vector3 a = toGame(g_f.hips), b = toGame(next);
        float z = g_floor;
        const bool blocked = inTheWay(me, a, b), ground = floorAt(me, b.x, b.y, g_floor, &z);
        if (blocked || (!ground && m != m_dash)) {
            g_f.shift(g_f.hips.x - next.x, g_f.hips.z - next.z);
            if (blocked && m == m_dash && !g_f.landed) g_f.landed = true, wallCrack(me);  // up against it: nothing left to hit
        } else if (ground) {
            const float up = clampf(z - g_floor, -3.f * dt, 3.f * dt);  // steps and slopes
            g_floor += up, g_f.high -= up;
        }
    }
    for (int s = 0; s < 2; ++s) {  // each foot on its own bit of ground; one that stands never moves
        Foot& o = g_f.feet[s];
        const Vector3 w = toGame(o.p);
        float z = g_floor;
        if (!o.on) {
            if (!floorAt(me, w.x, w.y, g_floor, &z) || std::fabs(z - g_floor) > .35f) z = g_floor;
            g_footZ[s] += clampf(z - g_footZ[s], -4.f * dt, 4.f * dt);
        }
        o.g = clampf(g_footZ[s] - g_floor, -.35f, .35f);
    }
    const bool was = g_f.landed;
    g_f.step(dt);
    if (g_f.landed && !was) land(me);
    if (m == m_dash && g_f.t > .27 && g_f.t < .75) dashThrough(me);

    g_yaw += std::remainder(g_f.yaw - g_yaw, 2 * kPi) * (1 - std::exp(-26. * dt));
    g_show = g_f.body;
    Fighter::turnBody(g_show, axis({0, 1, 0}, -g_yaw / rflight::kD));
    g_weight = std::min(1.f, g_weight + dt / .07f);
    if (!pose(me, g_weight)) { if (g_broken) stop(); return; }
    put(me);
    remember();

    const bool moving = std::hypot(in.x, in.y) > .5f;
    if (g_f.done || g_f.t > M.len - .1 || (g_f.t > freeAt(m) && (moving || wantsAway()) && !g_queued)) {
#ifdef KEROSENE_LAB
        util::log("lab: motion: %s as drawn: planted foot %.1f cm off, slid %.1f cm in a frame, fist %.1f cm off its spot", M.name, g_seen.foot * 100, g_seen.slide * 100, g_seen.fist * 100);
#endif
        letGo();
        if (moving) ENTITY::SET_ENTITY_VELOCITY(me, mul(way(g_yaw), 3.f));
        float z;
        const Vector3 h = toGame(g_f.hips);
        if (!floorAt(me, h.x, h.y, g_floor, &z)) superhuman::guardFor(6);  // off an edge: you fall, unhurt
    }
}

// Someone or a vehicle right in front of you, so X (Space) hits them instead of jumping.
bool besideYou(const Ped& me, float yaw) { return pick(me, yaw, 1.8f, 1.1f, .4f).kind != Kind::None; }

bool canFight(const Ped& me) {
    return !g_broken && superhuman::strengthOn() && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_RAGDOLL(me) && !PED::IS_PED_SWIMMING(me) &&
           !PED::IS_PED_CLIMBING(me) && !PED::_IS_PED_CLIMBING_LADDER(me) && PED::GET_PED_PARACHUTE_STATE(me) <= 0 && !PED::IS_PED_GETTING_INTO_A_VEHICLE(me) &&
           !PED::IS_PED_ON_VEHICLE(me, FALSE) && PED::IS_PED_HUMAN(me) && game::modelOf(me) != util::modelKey("cs_kyle_monster") && features::bareHanded(me);
}

// Once a move plays, only this ends it early: standing on a car's bonnet or by a ledge for a moment doesn't.
bool canGoOn(const Ped& me) {
    return !g_broken && superhuman::strengthOn() && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_RAGDOLL(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE);
}

#ifdef KEROSENE_LAB
// ---- the lab's fight scene: the app's fights, in the game, to compare the two ----
bool g_sceneCam = true, g_sceneSlow = false, g_sceneLoop = false;
struct SceneRun {
    enum { Off, Making, Waiting, Playing, Over } state = Off;
    int which = -1, turn = 0, job = 0;      // which: -1 people to fight yourself
    double t = 0, next = 0, over = 0, madeAt = 0;
    Vector3 at{};                           // the ground you stand on
    float yaw = 0;
    std::vector<Entity> foes;
    bool wanted = false;                    // the police were after you before it began
} g_scene;
int g_sceneCamera = -1;
Vector3 g_look{};
constexpr const char* kLeft = "RIPTIDE_FIGHT_SCENE";  // for the next copy of Riptide after a reload, which removes them
void noteFoes() {
    std::string v;
    for (const Entity& e : g_scene.foes) v += util::fmt("%llx:%llx,", (unsigned long long)e.a, (unsigned long long)e.b);
    SetEnvironmentVariableA(kLeft, v.empty() ? nullptr : v.c_str());
}
void dropSceneCam() {
    if (g_sceneCamera < 0) return;
    CAM::SET_CAM_ACTIVE(g_sceneCamera, FALSE);
    CAM::RENDER_SCRIPT_CAMS(FALSE, TRUE, 500, TRUE, FALSE, 0);
    CAM::DESTROY_CAM(g_sceneCamera, FALSE);
    g_sceneCamera = -1;
}
void clearFoes() {
    for (Entity& e : g_scene.foes)
        if (game::exists(e)) game::deleteEntity(e);
    g_scene.foes.clear();
    noteFoes();
}
void endScene() {
    ++g_scene.job;
    clearFoes(), dropSceneCam();
    world::holdSpeed(0);
    g_scene.state = SceneRun::Off;
}
// The app's place (metres to your left and ahead) in the game.
Vector3 inScene(double x, double z) {
    const V p = Fighter::world({x, 0, z}, {}, g_scene.yaw);
    return v3(float(g_scene.at.x - p.x), float(g_scene.at.y + p.z), g_scene.at.z);
}
std::vector<FoeAt> sceneFoes(int which) {
    const Scene& s = kScene[std::max(which, 0)];
    std::vector<FoeAt> v(s.foes, s.foes + s.nFoes);
    if (which < 0) v.push_back({-4.2, 3.2, true, .5}), v.push_back({4.5, 5.5, true, -1.1});  // to fight yourself: two cars as well
    return v;
}
void startScene(int which, bool again) {
    const Ped me = game::me();
    if (!superhuman::strengthOn()) return util::notify("Turn Super Strength on first (Superhuman)");
    if (!game::exists(me) || !PED::IS_PED_ON_FOOT(me)) return util::notify("Get on foot first");
    if (!features::bareHanded(me)) return util::notify("Put your weapon away first");
    stop();
    SceneRun& s = g_scene;
    const bool fresh = s.state == SceneRun::Off || (!again && flat(sub(game::coords(me), s.at)) > 25);
    ++s.job;
    clearFoes();
    if (fresh) {
        const Vector3 p = game::coords(me);
        s.yaw = rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z), s.at = v3(p.x, p.y, p.z - g_stand);
        floorAt(me, p.x, p.y, s.at.z, &s.at.z);
        s.wanted = PLAYER::GET_PLAYER_WANTED_LEVEL(me) > 0;
    }
    s.which = which, s.state = SceneRun::Making, s.t = s.over = 0, s.turn = 0;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, add(s.at, v3(0, 0, g_stand)), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me, v3(0, 0, gameTurn(s.yaw)), 2, FALSE);
    ENTITY::SET_ENTITY_VELOCITY(me, v3(0, 0, 0));
    g_look = add(s.at, v3(0, 0, .95f));
    const int job = s.job;
    if (!jobs::post("Fight scene", [job, which] {
        static std::vector<uint64_t> people, cars;
        if (people.empty() || cars.empty()) {
            for (const models::Model& m : models::list(models::PEDS)) if (m.state > 0 && (m.category == "Ambient Male" || m.category == "Ambient Female")) people.push_back(m.key);
            for (const models::Model& m : models::list(models::VEHICLES)) if (m.state > 0 && m.category == "Coupes & Sedans") cars.push_back(m.key);
        }
        const std::vector<FoeAt> foes = sceneFoes(which);
        std::vector<Entity> made;
        const auto keep = [&](const Entity& e) { made.push_back(e), g_scene.foes.push_back(e), noteFoes(); };
        for (const FoeAt& f : foes) {
            const std::vector<uint64_t>& pool = f.car ? cars : people;
            Entity e;
            for (int tries = 0; tries < 6 && !pool.empty() && !game::exists(e); ++tries) {
                const uint64_t key = pool[size_t(roll(int(pool.size())))];
                if (!game::loadModel(key, 3000)) continue;
                if (job != g_scene.job) return game::releaseModel(key);
                const Vector3 at = inScene(f.x, f.z);
                if (f.car) {
                    Vehicle v;
                    if (game::createVehicle(key, add(at, v3(0, 0, .6f)), float(g_scene.yaw + f.yaw + kPi / 2), &v)) e = v;
                } else {
                    Ped p;
                    if (game::createPed(key, add(at, v3(0, 0, 1.f)), yawTo(sub(g_scene.at, at)), &p)) e = p;
                }
                game::releaseModel(key);
            }
            if (!game::exists(e)) { keep(e); continue; }
            keep(e);
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
            if (f.car) VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(e, TRUE, 0, FALSE);
            else {
                PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
                PED::SET_PED_KEEP_TASK(e, TRUE);
                TASK::TASK_STAND_STILL(e, -1);
            }
        }
        if (job != g_scene.job) {  // another scene began meanwhile
            for (Entity& e : made) if (game::exists(e)) game::deleteEntity(e);
            return;
        }
        int there = 0;
        for (const Entity& e : made) there += game::exists(e);
        g_scene.state = SceneRun::Waiting, g_scene.madeAt = g_now;
        util::log("motion: scene %s: %d of %zu made at %.1f %.1f %.1f", which < 0 ? "free" : kScene[which].id, there, foes.size(), g_scene.at.x, g_scene.at.y, g_scene.at.z);
        if (!there) util::notify("Nobody could be made for the scene here");
    })) s.state = SceneRun::Off;
}
Target foeAt(int i) {
    if (i < 0 || size_t(i) >= g_scene.foes.size() || !game::exists(g_scene.foes[size_t(i)])) return {};
    const Entity& e = g_scene.foes[size_t(i)];
    return {e, ENTITY::IS_ENTITY_A_PED(e) ? Kind::Person : Kind::Car};
}
// The app's fighting cameras: where they stand is fixed to the scene, what they look at follows the hips.
void sceneCamera(const Ped& me, float dt, const Scene& s) {
    const double az = (s.wide ? 58 : 112) * rflight::kD, el = (s.wide ? 13 : 8) * rflight::kD, away = s.wide ? 6.4 : 4.7, a = g_scene.yaw + kPi + az;
    const bool mine = g_phase == Phase::Move;
    const Vector3 hips = mine ? toGame(g_f.hips) : add(game::coords(me), v3(0, 0, .95f - g_stand)), lead = mul(way(g_scene.yaw), float(s.lead));
    const float ground = mine ? g_floor : hips.z - .95f;
    const Vector3 want = v3(hips.x + lead.x, hips.y + lead.y, ground + .95f + std::max(0.f, hips.z - ground - 1.05f) * .6f);
    g_look = add(g_look, mul(sub(want, g_look), 1 - std::exp(-7 * dt)));
    if (const Vector3 behind = sub(want, g_look); len(behind) > .9f) g_look = sub(want, mul(behind, .9f / len(behind)));  // a dash is quicker than that: he stays in the picture
    const Vector3 out = v3(float(-std::sin(a) * std::cos(el)), float(std::cos(a) * std::cos(el)), float(std::sin(el)));
    float d = float(away);
    Vector3 h, n;
    if (game::rayHit(g_look, add(g_look, mul(out, d + .3f)), 1, me, nullptr, &h, &n)) d = std::max(1.f, len(sub(h, g_look)) - .3f);
    const Vector3 eye = add(g_look, mul(out, d)), dir = sub(g_look, eye);
    if (g_sceneCamera < 0) {
        g_sceneCamera = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
        if (g_sceneCamera < 0) return;
        CAM::SET_CAM_ACTIVE(g_sceneCamera, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, TRUE, 350, TRUE, FALSE, 0);
    }
    CAM::SET_CAM_COORD(g_sceneCamera, eye, FALSE);
    CAM::SET_CAM_ROT(g_sceneCamera, v3(gameTurn(std::atan2(dir.z, flat(dir))), 0, gameTurn(yawTo(dir))), 2, FALSE);
    CAM::SET_CAM_FOV(g_sceneCamera, 42);
}
// Plays the scene's moves by the app's clock (fights.js, Fight.step).
void tickScene(const Ped& me, float dt, bool can, bool ground) {
    SceneRun& s = g_scene;
    if (s.state == SceneRun::Off || s.state == SceneRun::Making) return;
    if (flat(sub(game::coords(me), s.at)) > 90 || ENTITY::IS_ENTITY_DEAD(me)) return endScene();
    if (!s.wanted && PLAYER::GET_PLAYER_WANTED_LEVEL(me) > 0) PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
    if (s.which < 0) return;
    const Scene& S = kScene[s.which];
    world::holdSpeed(g_sceneSlow && s.state != SceneRun::Over ? .2f : 0);
    if (g_sceneCam && s.state != SceneRun::Over) sceneCamera(me, dt, S);
    else dropSceneCam();
    if (s.state == SceneRun::Waiting) {
        if (g_now - s.madeAt < 1.2) return;  // they and the cars come to rest
        s.state = SceneRun::Playing, s.t = 0, s.next = S.mix ? .7 : S.script[0].wait;
    }
    if (s.state == SceneRun::Over) {
        if (g_sceneLoop && g_now - s.over > 1) startScene(s.which, true);
        return;
    }
    s.t += dt;
    const bool idle = g_phase != Phase::Move;
    if (s.t < s.next || !can || !(idle ? ground : g_f.t >= kMove[g_f.last].free)) return;
    const Vector3 at = game::coords(me);
    if (S.mix) {
        Target t;
        float best = 14;
        for (size_t i = 0; i < s.foes.size(); ++i) {
            const Target q = foeAt(int(i));
            if (q.kind == Kind::None || features::thrown(q.e) || ENTITY::IS_ENTITY_DEAD(q.e) || PED::IS_PED_RAGDOLL(q.e)) continue;
            const float d = flat(sub(game::coords(q.e), at));
            if (d < best) best = d, t = q;
        }
        if (t.kind != Kind::None) {
            fightOn(me, t, yawTo(sub(game::coords(t.e), at)), best <= 4);
            s.next = s.t + kMove[g_f.last].free, ++s.turn;
            return;
        }
    } else if (s.turn < S.nScript) {
        const Turn& q = S.script[s.turn++];
        const Target t = foeAt(q.foe);
        begin(me, q.move, kMove[q.move].own ? Target{} : t, kMove[q.move].own || t.kind == Kind::None ? s.yaw : yawTo(sub(game::coords(t.e), at)));
        s.next = s.t + (s.turn < S.nScript ? std::max(S.script[s.turn].wait, kMove[q.move].free) : kMove[q.move].free);
        return;
    }
    if (idle && s.t > s.next + 2) s.state = SceneRun::Over, s.over = g_now;
}
#endif
}  // namespace

bool active() { return g_phase == Phase::Move; }
uint32_t hiddenButtons() { return g_hide; }
// Ground Smash, Thunderclap or Dash Punch from a button of its own: as soon as he is free for it.
int g_ask = -1;
double g_askAt = 0;
void askFor(bool blocked) {
    static const int kOf[3][2] = {{shkeys::Smash, m_smash}, {shkeys::Clap, m_clap}, {shkeys::Dash, m_dash}};
    for (const auto& a : kOf) if (shkeys::pressed(a[0]) && !blocked) g_ask = a[1], g_askAt = g_now;
    if (g_now - g_askAt > .8) g_ask = -1;
}
void doAsked(const Ped& me, float yaw) {
    const Move m = Move(g_ask);
    g_ask = -1;
    Target t = pick(me, yaw, 4, 3.1f, .1f);
    if (t.kind == Kind::None || m == m_dash) if (const Target away = pick(me, yaw, 9, 8, .8f); away.kind != Kind::None) t = away;
    begin(me, m, t, t.kind != Kind::None ? yawTo(sub(game::coords(t.e), game::coords(me))) : yaw);
}

void tick(const Ped& me, double now, float dt, float stand, bool flying, bool blocked) {
    g_now = now, g_hide = 0;
    askFor(blocked || flying);
    dt = clampf(dt * world::speed(), 0, .05f);
    if (flying) {  // the flight has the body: whatever was playing gives it up at once
        stop();
#ifdef KEROSENE_LAB
        if (g_scene.state != SceneRun::Off) endScene();
#endif
        g_wasAttack = g_wasClose = true;
        restricted::ownInputs(false, false);
        return features::ownMoves(true);
    }
    if (g_phase == Phase::Move && (!(me == g_me) || !canGoOn(me) || flat(sub(game::coords(me), g_put)) > 4.f)) {
#ifdef KEROSENE_LAB
        util::log("lab: motion: %s cut off at t %.2f: can %d ragdoll %d on a vehicle %d getting in %d climbing %d bare hands %d, %.1f m away", kMove[g_f.last].name, g_f.t, canFight(me), PED::IS_PED_RAGDOLL(me),
                  PED::IS_PED_ON_VEHICLE(me, FALSE), PED::IS_PED_GETTING_INTO_A_VEHICLE(me), PED::IS_PED_CLIMBING(me), features::bareHanded(me), flat(sub(game::coords(me), g_put)));
#endif
        stop();
    }
    if (g_phase == Phase::Fading) {
        g_weight -= dt / .15f;
        if (g_weight <= 0 || !(me == g_me) || !pose(me, smooth(g_weight))) stop();
    }
    const bool can = g_phase == Phase::Move || canFight(me);
    features::ownMoves(can);
    if (!can) restricted::ownInputs(false, false);
    const In in = readInput(blocked);
    const bool attack = in.attack && !g_wasAttack, close = in.close && !g_wasClose;
    g_wasAttack = in.attack || blocked, g_wasClose = in.close || blocked;  // held as the menu closes: let go first
    if (!in.attack && !in.close) g_held = -1;
    else if (g_held < 0) g_held = now;
    const bool ground = !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) && !PED::IS_PED_JUMPING(me);
#ifdef KEROSENE_LAB
    tickScene(me, dt, can, ground);
    {   // every press, and every melee move the game starts by itself, with what was going on
        static bool gameMelee = false;
        const bool m = PED::IS_PED_PERFORMING_MELEE_ACTION(me, -1, 0) != FALSE;
        if (attack || close)
            util::log("lab: press %s: can %d blocked %d ground %d phase %d move %s t %.2f melee %d bare %d ragdoll %d", attack ? "attack" : "close", can, blocked, ground, int(g_phase), kMove[g_f.last].name, g_f.t, m,
                      features::bareHanded(me), PED::IS_PED_RAGDOLL(me));
        if (m && !gameMelee)
            util::log("lab: the game's own melee starts: can %d blocked %d ground %d phase %d attack %d close %d, last press %.2f s ago", can, blocked, ground, int(g_phase), in.attack, in.close, g_held < 0 ? -1. : now - g_held);
        static double gameAt = 0;
        if (m && !gameMelee) gameAt = now;
        if (!m && gameMelee) util::log("lab: the game's own melee over after %.2f s, phase %d", now - gameAt, int(g_phase));
        gameMelee = m;
    }
#endif
    if (!can) { g_lab = -1; return; }
    flightsound::ready();
    restricted::ownInputs(true, g_noJump);
    keepMelee();  // with the menu open too: a click there would start the game's own
    if (blocked && ui::isOpen() && g_phase == Phase::Off && PED::IS_PED_IN_MELEE_COMBAT(me) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
    if (g_phase == Phase::Off) g_stand = stand;

    // Where you mean to hit: the way you push the stick, else the way you face.
    float yaw = g_phase == Phase::Move ? float(g_f.yaw) : rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z);
    if (std::hypot(in.x, in.y) > .5f) yaw = rad(CAM::GET_GAMEPLAY_CAM_ROT(2).z) + std::atan2(-in.x, in.y);
    const bool fighting = now - g_lastAt < 3;
    static double nextLook = 0;
    static bool someone = false, beside = false, away = false;
    if (now >= nextLook) nextLook = now + .1, someone = pick(me, yaw, 4, 1.6f, .3f).kind != Kind::None, beside = someone && besideYou(me, yaw), away = g_dash && pick(me, yaw, 9, 8, .8f).kind != Kind::None;
    // X (Space) is the game's jump too: it is a punch with someone right in front, and on a controller in a fight also for the
    // next one, as far as a dash goes. With nobody to hit it jumps.
    const bool brawl = fighting || PED::IS_PED_IN_MELEE_COMBAT(me);
    const bool mine = beside || g_phase == Phase::Move || (ui::usingPad() && brawl && (someone || away));
    if (!blocked) {
        if (shkeys::own(shkeys::Attack) ? someone || fighting || g_phase == Phase::Move : mine) g_hide |= shkeys::padBit(shkeys::Attack);
        for (const int a : {shkeys::Smash, shkeys::Clap, shkeys::Dash}) g_hide |= shkeys::padBit(a);
    }
    g_noJump = !blocked && mine;
    if (g_noJump) restricted::ownInputs(true, true), PAD::DISABLE_CONTROL_ACTION(0, util::joaat("INPUT_JUMP"), TRUE);
    // X on a keyboard is the game's draw/holster key too: it brought a gun out behind a punch, and the next press was the game's own.
    if (g_noJump) PAD::DISABLE_CONTROL_ACTION(0, util::joaat("INPUT_TOGGLE_HOLSTER"), TRUE);

    // A press is good for a moment, so one that comes as you land or get up still counts; held down, it starts as soon as
    // there is someone to hit.
    static double pressed = -1;
    const bool holding = g_held >= 0 && now - g_held > .3 && ((in.attack && someone) || (in.close && mine && (someone || away)));
    if (attack || (close && mine) || (holding && g_phase != Phase::Move)) pressed = now;
    bool want = pressed >= 0 && now - pressed < .25;
    // The game started a punch of its own all the same (a key of its own, a counter): one of Riptide's takes its place.
    static bool wasMelee = false;
    const bool melee = PED::IS_PED_PERFORMING_MELEE_ACTION(me, -1, 0) != FALSE;  // IS_PED_RUNNING_MELEE_TASK never says so in this game
    if (melee && !wasMelee && !blocked && ground && g_phase == Phase::Off && (in.attack || in.close || (!ui::usingPad() && PAD::IS_CONTROL_PRESSED(0, 0x07CE1E61u)))) {
        TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
        want = true;
        util::log("motion: the game's own punch, replaced");
    }
    // Or under a move that plays: unseen until the move ends, and then it is the game's punch you get.
    else if (melee && !blocked && g_phase == Phase::Move) {
        TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
        if (!wasMelee) util::log("motion: the game's own punch under a move, cancelled");
    }
    wasMelee = melee;
    if (g_phase == Phase::Move) {
        const double free = freeAt(g_f.last);
        if (want && g_f.t > kMove[g_f.last].hit * .6) g_queued = true, pressed = -1;
        // Held down, it goes on for as long as there is someone left to hit.
        if (g_held >= 0 && now - g_held > .3 && g_f.t >= free && !g_queued)
            g_queued = pick(me, yaw, 4, 3.1f, .1f).kind != Kind::None || (g_dash && pick(me, yaw, 9, 8, .8f).kind != Kind::None);
        if (g_ask >= 0 && g_f.t >= free) doAsked(me, yaw);
        else if (g_queued && g_f.t >= free) attackNext(me, yaw);
    } else if (g_lab >= 0 && ground) {
        Target t = pick(me, yaw, 4, 3.1f, .1f);
        if (t.kind == Kind::None || g_lab == m_dash) if (const Target away = pick(me, yaw, 9, 8, .8f); away.kind != Kind::None) t = away;
        begin(me, g_lab, t, yaw), g_lab = -1;
    } else if (g_ask >= 0 && ground) doAsked(me, yaw);
    else if (want && ground) pressed = -1, attackNext(me, yaw);
    if (g_phase == Phase::Move) play(me, dt, in);
}

void reset() {
    stop();
#ifdef KEROSENE_LAB
    if (g_scene.state != SceneRun::Off || !g_scene.foes.empty()) endScene();
#endif
    restricted::ownInputs(false, false);
}

void allMoves() { g_smash = g_clap = g_dash = true; }

int buildMenu() {
#ifdef KEROSENE_LAB
    // people and cars a copy unloaded by Insert left
    char was[4096];
    const DWORD n = GetEnvironmentVariableA(kLeft, was, sizeof was);
    SetEnvironmentVariableA(kLeft, nullptr);
    if (n && n < sizeof was)
        for (const char* p = was; p && *p;) {
            unsigned long long a = 0, b = 0;
            if (sscanf(p, "%llx:%llx", &a, &b) != 2) break;
            Entity e;
            e.a = a, e.b = b;
            if (game::exists(e)) game::deleteEntity(e);
            p = strchr(p, ',');
            if (p) ++p;
        }
#endif
    const int id = ui::create("Fighting Moves", "motion_fighting");
    ui::get(id)
        .info("Status", "With empty hands, attacking plays " PRODUCT "'s own moves instead of the game's: no disarms, no guns snatched. On whenever Super Strength is.",
              [] { return std::string(g_broken ? "not on this game version" : superhuman::strengthOn() ? "on" : "Super Strength is off"); })
        .info("Attack", "Tap for one move after another, or hold it to keep going. Which move comes is random, and suits what's going on.",
              [] { return shkeys::own(shkeys::Attack) || shkeys::ownKey(shkeys::Attack) ? shkeys::text(shkeys::Attack) + ", Left Click" : std::string("Left Click / X"); })
        .link("Hotkeys", shkeys::menu(), "Your own attack button, and one each for Ground Smash, Thunderclap and Dash Punch if you want.").markNew("1.21.2")
        .toggle("Ground Smash", &g_smash, "Mixed in by itself, more often with people round you: both fists into the ground, and everything near is thrown.")
        .toggle("Thunderclap", &g_clap, "Mixed in by itself, more often with several in front of you: a clap that blows them all away.")
        .toggle("Dash Punch", &g_dash, "Mixed in by itself when the next one, person or car, is out of reach, or when you sprint: a rush at them, fist first.");
    return id;
}

// lab: hero move NAME | scene_ID | scene_free | scene_clear | scene_slow | scene_cam
void labMove(const std::string& name) {
    for (int m = 0; m < kMoves; ++m)
        if (name == kMove[m].name) g_lab = m;
#ifdef KEROSENE_LAB
    for (int i = 0; i < kScenes; ++i)
        if (name == std::string("scene_") + kScene[i].id) startScene(i, false);
    if (name == "scene_free") startScene(-1, false);
    if (name == "scene_clear") endScene();
    if (name == "scene_slow") g_sceneSlow = !g_sceneSlow;
    if (name == "scene_cam") g_sceneCam = !g_sceneCam;
    util::log("lab: motion: phase %d move %s t %.2f weight %.2f yaw %.0f hips %.2f %.2f %.2f floor %.2f stand %.2f fit %.2f %.2f %.2f can %d scene %d/%d last '%s'", int(g_phase), kMove[g_f.last].name, g_f.t,
              g_weight, g_yaw / rflight::kD, toGame(g_f.hips).x, toGame(g_f.hips).y, toGame(g_f.hips).z, g_floor, g_stand, g_fit.hips.x, g_fit.hips.y, g_fit.hips.z, int(canFight(game::me())), g_scene.which,
              int(g_scene.state), g_last.c_str());
#endif
}
}  // namespace strike
