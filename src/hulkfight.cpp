// Riptide Motion's Hulk (1.26.0): what Hulk Mode's buttons do, one-to-one with the Riptide Motion desktop app. rhulk.h is the
// app's body (hulk.js: the hunch, the weight, arms that go round his legs, whoever is in his hands); this file is what is
// around it in the game: who is hit, the ground, walls and water, and handing people and cars back to the game's physics.
//
// As in strike.cpp the character is held (frozen) while a move plays and moved by hand, with the app's body written into his
// skeleton. The super jump is flown the same way from the moment he leaves the ground: the app's throw (27 m/s up, 34 m/s
// forward), over the ground that is really there, down to the landing. What he throws goes at once to the game's physics.
#include "hulkfight.h"

#include "rhulk.h"
#include "sh_powers.h"
#include "superhuman.h"

#include <random>

namespace hulkfight {
namespace {
using namespace rhulk;
constexpr double kPi = 3.14159265358979323846;
enum class Phase { Off, Move, Fading };  // Fading: the game has him again, the pose easing back into its own
enum class Kind { None, Person, Car, Thing };
struct Target { Entity e; Kind kind = Kind::None; };

Options g_o;
Phase g_phase = Phase::Off;
Ped g_me;
double g_now = 0;
Brute g_f;                     // its world: x to the left of north, y up from the floor, z north, from g_org
rhulk::Jump g_jump;
V g_want;                      // the way he jumped, for when a wall stopped him
bool g_walled = false;
Vector3 g_org{}, g_put{};
float g_floor = 0, g_stand = 1.7f;
float g_big = 1;               // how much bigger than his skeleton he is drawn (Kyle: about 1.7)
float g_lift = 0;              // how far the ped itself is over standing height
float g_footZ[2] = {};
double g_yaw = 0;
float g_weight = 0;
rflight::Body g_show;
flightpose::Fit g_fit;
Target g_aim;
int g_last = -1;
double g_lastAt = -10, g_failSince = -1, g_held = -1;
bool g_broken = false, g_left = false, g_hitDone = false, g_queued = false;
float g_from = 0;              // the height he jumped or fell from
int g_ask = -1;
double g_askAt = 0;
std::string g_said;
std::vector<Entity> g_met;     // whoever this charge has already hit

// Somebody in his hands.
Grip g_grip;
struct Victim { Ped who; bool owned = false, limp = false; Rig rig; float shown = 0; int rounds = 0; } g_man;
// Let go of: shown falling by our own limp body until the game's ragdoll has them, which starts from how they lie then.
struct Loose { Ped who; Rag body; int frames = 0, pushed = 0; } g_loose;
// A car in his hands: where its model's own middle is from the middle of its underside, and how far off it was when he took it.
struct Lifted { Vehicle e; bool owned = false, set = false; V middle, off; } g_car;
struct Later { Ped who; double at; bool kill; };  // somebody he hit: hurt once they are flying (killed at once they don't fly)
std::vector<Later> g_later;

// ---- falling without having jumped ----
struct Fall { bool on = false; float top = 0; double at = 0; Vector3 was{}; double wasAt = 0; features::QuickLand land; } g_fall;

Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
using rhulk::sub;
float flat(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
float len(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vector3 way(double yaw) { return v3(float(-std::sin(yaw)), float(std::cos(yaw)), 0); }
float yawTo(Vector3 d) { return std::atan2(-d.x, d.y); }
float clampf(float v, float a, float b) { return std::max(a, std::min(b, v)); }
float smooth(float u) { u = clampf(u, 0, 1); return u * u * (3 - 2 * u); }
float rad(float turn) { return game::rotIsDegrees() ? float(turn * rflight::kD) : turn; }
float gameTurn(double r) { return float(game::rotIsDegrees() ? r / rflight::kD : r); }
// The app's space and the game's: its left is the game's -x at yaw 0, its up is z, and its yaw turns the same way.
Vector3 toGame(const V& p) { return v3(float(g_org.x - p.x), float(g_org.y + p.z), float(g_floor + p.y)); }
V toApp(Vector3 p) { return {double(g_org.x) - p.x, double(p.z) - g_floor, double(p.y) - g_org.y}; }
Vector3 dirGame(const V& d) { return v3(float(-d.x), float(d.z), float(d.y)); }
V dirApp(Vector3 d) { return {-double(d.x), double(d.z), double(d.y)}; }
int roll(int n) {
    static std::mt19937 r{std::random_device{}()};
    return int(r() % uint32_t(n));
}
double chance() { return roll(100000) / 100000.; }
void say(const std::string& s) { g_said = s, util::log("hulk: %s", s.c_str()); }

void rumble(float k, int ms) {
    if (game::nativeOk(0xECA72F2AB74C7793ull)) PAD::SET_CONTROL_SHAKE(0, ms, int(clampf(k, 0, 1) * 255));
}
void shake(float k) { if (g_o.shake) CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), clampf(k, 0, 2.4f)); }
float nearly(float k) { return k * (.96f + float(roll(100)) * .0008f); }  // never twice quite the same sound

// How the ped has to be turned for its own axes to point the way q says (the game's order: pitch inside roll inside turn).
Vector3 turnOf(const Q& q) {
    const Vector3 right = dirGame(rot(q, {-1, 0, 0})), ahead = dirGame(rot(q, {0, 0, 1})), up = dirGame(rot(q, {0, 1, 0}));
    const double pitch = std::asin(clampd(ahead.z, -1, 1));
    double bank = 0, turn = 0;
    if (std::fabs(ahead.z) < .9999998f) bank = std::atan2(-right.z, up.z), turn = std::atan2(-ahead.x, ahead.y);
    else turn = std::atan2(right.y, right.x);
    return v3(gameTurn(pitch), gameTurn(bank), gameTurn(turn));
}
// And how something in the game is turned now.
Q turnedNow(const Entity& e) {
    const Vector3 o = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, v3(0, 0, 0));
    const V x = unit(dirApp(sub(o, ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, v3(1, 0, 0))))),
            z = unit(dirApp(sub(ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, v3(0, 1, 0)), o))), y = cross(z, x);
    const double t = x.x + y.y + z.z;
    Q q;
    if (t > 0) { const double s = std::sqrt(t + 1) * 2; q.w = s / 4, q.x = (y.z - z.y) / s, q.y = (z.x - x.z) / s, q.z = (x.y - y.x) / s; }
    else if (x.x > y.y && x.x > z.z) { const double s = std::sqrt(1 + x.x - y.y - z.z) * 2; q.w = (y.z - z.y) / s, q.x = s / 4, q.y = (y.x + x.y) / s, q.z = (z.x + x.z) / s; }
    else if (y.y > z.z) { const double s = std::sqrt(1 + y.y - x.x - z.z) * 2; q.w = (z.x - x.z) / s, q.x = (y.x + x.y) / s, q.y = s / 4, q.z = (z.y + y.z) / s; }
    else { const double s = std::sqrt(1 + z.z - x.x - y.y) * 2; q.w = (x.y - y.x) / s, q.x = (z.x + x.z) / s, q.y = (z.y + y.z) / s, q.z = s / 4; }
    return q;
}

// ---- who or what is near ----
struct Box { float x0 = -.95f, x1 = .95f, y0 = -2.3f, y1 = 2.3f, z0 = -.6f, z1 = .9f; bool known = false; };
Box boxOf(const Entity& e) {
    alignas(16) float mn[8] = {}, mx[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e), &mn[0], &mx[0]);  // GET_MODEL_DIMENSIONS
    if (!(mx[0] - mn[0] > .3f && mx[0] - mn[0] < 6 && mx[1] - mn[1] > 1 && mx[1] - mn[1] < 25 && mx[2] - mn[2] > .3f && mx[2] - mn[2] < 8)) return {};
    return {mn[0], mx[0], mn[1], mx[1], mn[2], mx[2], true};
}
float carGap(const Entity& car, Vector3 at, Vector3* side) {  // how far off its side is, and the nearest point of it
    const Box b = boxOf(car);
    const Vector3 l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car, at);
    *side = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car, v3(clampf(l.x, b.x0, b.x1), clampf(l.y, b.y0, b.y1), l.z));
    return flat(sub(*side, at));
}
bool wallBetween(const Ped& me, Vector3 a, Vector3 b) {
    Vector3 h, n;
    return game::rayHit(add(a, v3(0, 0, .3f)), add(b, v3(0, 0, .3f)), 1 | 16, me, nullptr, &h, &n);
}
bool gone(const Entity& e) { return !game::exists(e); }
bool dead(const Ped& p) { return (ENTITY::IS_ENTITY_DEAD(p) & 0xff) != 0; }
bool person(const Entity& p) {
    return fun::fairTarget(p) && !dead(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !(p == PLAYER::VI_GET_SECONDARY_PLAYER_PED());
}
bool flying(const Entity& e) { return features::thrown(e) || (ENTITY::GET_ENTITY_SPEED(e) > 6.f && (!ENTITY::IS_ENTITY_A_PED(e) || PED::IS_PED_RAGDOLL(e))); }
bool low(const Ped& p, float floor) {  // lying, sitting or knocked down
    static const int kHead = hero::boneTag("SKEL_Head");
    if (PED::IS_PED_RAGDOLL(p)) return true;
    const Vector3 head = game::bone(p, kHead), c = game::coords(p);
    return (len(sub(head, c)) < 2.5f ? head.z : c.z + .65f) - floor < .85f;
}
// around: right next to him any side will do.
Target pick(const Ped& me, float yaw, float reach, float carReach, float narrow, bool around) {
    const Vector3 at = game::coords(me), dir = way(yaw);
    const float ground = at.z - g_stand;
    Target best;
    float score = 1e9f;
    if (reach > 0) for (const Ped& p : game::nearbyPeds(reach + 1, 24)) {
        if (!person(p) || flying(p)) continue;
        const Vector3 d = sub(game::coords(p), at);
        const float l = flat(d), dot = l > .05f ? (d.x * dir.x + d.y * dir.y) / l : 1;
        if (l > reach || std::fabs(game::coords(p).z - 1 - ground) > 1.7f || (dot < narrow && !(around && l < 3.3f))) continue;
        const float s = l - dot * 1.4f + (dot < 0 ? 1.5f : 0);
        if (s < score && !wallBetween(me, at, add(at, d))) score = s, best = {p, Kind::Person};
    }
    if (carReach > 0) for (const Vehicle& v : game::nearbyVehicles(carReach + 14, 16)) {
        if (!fun::fairTarget(v) || flying(v)) continue;
        Vector3 side;
        const float l = carGap(v, at, &side);
        const Vector3 d = sub(side, at), o = sub(game::coords(v), at);
        const float ol = std::max(flat(o), .1f), dot = l > .05f ? (d.x * dir.x + d.y * dir.y) / l : (o.x * dir.x + o.y * dir.y) / ol;
        if (l > carReach || std::fabs(o.z) > 3.5f || dot < std::max(narrow, .35f)) continue;
        const float s = l - dot * 1.4f + 1.6f;  // people first when both are there
        if (s < score && !wallBetween(me, at, add(at, mul(d, .9f)))) score = s, best = {v, Kind::Car};
    }
    return best;
}
Target thingAhead(const Ped& me, float yaw) {  // bins, signs, benches
    const Vector3 at = game::coords(me), dir = way(yaw);
    for (float z : {-.1f, -.55f, -1.f}) {
        Entity e;
        Vector3 hit, n;
        const Vector3 from = add(at, v3(0, 0, z));
        if (!game::rayHit(from, add(from, mul(dir, 2.6f)), 2 | 4 | 8 | 16, me, &e, &hit, &n) || gone(e) || ENTITY::IS_ENTITY_A_PED(e)) continue;
        if (!fun::fairTarget(e) || flying(e) || ENTITY::_IS_ENTITY_FROZEN(e)) continue;
        if (ENTITY::IS_ENTITY_A_VEHICLE(e)) { if (g_o.cars) return {e, Kind::Car}; continue; }
        return {e, Kind::Thing};
    }
    return {};
}
// The spot on it this move is for, in the app's space, and how high that is (0: as high as the move is by itself).
bool spotOf(const Ped& me, int m, V* at, double* high) {
    if (g_aim.kind == Kind::None || gone(g_aim.e)) return false;
    const Vector3 hips = toGame(g_f.hips);
    if (g_aim.kind == Kind::Person) {
        static const int kHead = hero::boneTag("SKEL_Head"), kChest = hero::boneTag("SKEL_Spine2");
        const Vector3 c = game::coords(g_aim.e);
        Vector3 b = game::bone(g_aim.e, m == h_squeeze ? kHead : kChest);
        if (len(sub(b, c)) > 2.5f) b = c;
        const Vector3 d = sub(b, hips);
        const float l = std::max(flat(d), .05f), deep = m == h_boot ? .13f : m == h_thrash || m == h_squeeze || m == h_hurl ? 0.f : .1f;
        *at = toApp(v3(b.x - d.x / l * deep, b.y - d.y / l * deep, g_floor));
        *high = low(g_aim.e, g_floor) ? clampd(b.z - g_floor + .1, .45, 1.2) : 0;
    } else {
        const float z = float(.8 * g_f.rig.h / .95);
        const Vector3 from = v3(hips.x, hips.y, g_floor + z);
        Vector3 to = game::coords(g_aim.e);
        if (g_aim.kind == Kind::Car) carGap(g_aim.e, from, &to);
        to.z = from.z;
        const Vector3 d = sub(to, from);
        const float l = flat(d);
        if (l > .05f && m != h_hurl) {  // the bodywork itself, not the box round it
            Entity e;
            Vector3 h, n;
            if (game::rayHit(from, add(from, mul(d, (l + 1.f) / l)), 2 | 16, me, &e, &h, &n) && e == g_aim.e) to = h;
        }
        *at = toApp(v3(to.x, to.y, g_floor)), *high = z;
    }
    return std::isfinite(at->x + at->z + *high);
}

// ---- where he is ----
bool floorAt(const Ped& me, float x, float y, float near_, float* z) {
    Vector3 h, n;
    if (!game::rayHit(v3(x, y, near_ + 1.1f), v3(x, y, near_ - 1.5f), 1 | 16, me, nullptr, &h, &n) || n.z < .5f) return false;
    *z = h.z;
    return true;
}
bool inTheWay(const Ped& me, Vector3 from, Vector3 to, bool wide = false) {  // wide: his shoulders and his head too, leaning forward
    const Vector3 d = v3(to.x - from.x, to.y - from.y, 0);
    const float l = flat(d);
    if (l < .0005f) return false;
    const Vector3 dir = mul(d, 1 / l);
    for (float side : {0.f, -.5f, .5f}) for (float up : {.5f, 1.1f, 1.8f}) {
        if (side != 0 && !wide) return false;
        Vector3 h, n;
        Entity e;
        const Vector3 a = v3(from.x + dir.y * side, from.y - dir.x * side, g_floor + up);
        if (!game::rayHit(a, add(a, mul(dir, l + (wide ? .85f : .5f))), 1 | 2 | 16, me, &e, &h, &n) || n.z > .6f) continue;
        if (game::exists(e) && (flying(e) || e == g_car.e || (!g_hitDone && e == g_aim.e))) continue;
        return true;
    }
    return false;
}
bool waterAt(Vector3 p, float* z) {
    if (p.z > 300 || !game::nativeOk(0x5D9D3FC0230C96F5ull)) return false;
    alignas(16) float w[4] = {};
    if (!WATER::GET_WATER_HEIGHT_NO_WAVES(v3(p.x, p.y, std::max(p.z, 0.f) + 3), reinterpret_cast<Any>(w)) || !std::isfinite(w[0]) || w[0] < -20.f || w[0] > 300.f) return false;
    return *z = w[0], true;
}

void put(const Ped& me) {  // the hips are where the body has them; the ped stands wherever that needs it
    const Vector3 h = toGame(g_f.hips), ahead = way(g_yaw), right = v3(ahead.y, -ahead.x, 0);
    g_put = v3(h.x - right.x * g_fit.hips.x - ahead.x * g_fit.hips.y, h.y - right.y * g_fit.hips.x - ahead.y * g_fit.hips.y, g_floor + g_stand + g_lift);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, g_put, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(me, v3(0, 0, gameTurn(g_yaw)), 2, FALSE);
}
bool pose(const Ped& me, float weight) {
    if (!flightpose::show(me, g_show, 0, 0, weight, &g_fit)) {
        if (g_failSince < 0) g_failSince = g_now;
        if (g_now - g_failSince > 1 && !g_broken) g_broken = true, util::log("hulk: his moves are off, the skeleton can't be posed: %s", flightpose::state().c_str());
        return false;
    }
    g_failSince = -1;
    g_fit.hips = mul(g_fit.hips, g_big);  // the skeleton is made at a person's size and drawn bigger
    flightpose::carry(0, 0, (float(g_f.hips.y) - g_stand - g_lift - g_fit.hips.z) / g_big);
    flightpose::wind(g_jump.on, dirGame(g_jump.v));
    return true;
}

// ---- what is hit ----
void bleed(const Ped& e, bool lots) {
    if (!g_o.blood) return;
    PED::APPLY_PED_DAMAGE_PACK(e, util::joaat("BigHitByVehicle"), 0.f, 1.f);
    if (!lots) return;
    PED::APPLY_PED_DAMAGE_PACK(e, util::joaat("Explosion_Large"), 0.f, 1.f);
    PED::APPLY_PED_DAMAGE_PACK(e, util::joaat("SCR_Torture"), 0.f, 1.f);
}
void kill(const Ped& who) {
    if (gone(who) || dead(who)) return;
    ENTITY::SET_ENTITY_HEALTH(who, 0, g_me, FALSE, FALSE);
    PED::APPLY_DAMAGE_TO_PED(who, 10000, 0, g_me, FALSE, 0x5595784Fu);  // unarmed
    if (g_o.blood) GRAPHICS::_ADD_BLOOD_POOLS_FOR_PED(who);
}
void tickLater() {  // somebody killed on their feet never goes limp: first they fly, then it does what it does
    for (size_t i = 0; i < g_later.size();) {
        Later& l = g_later[i];
        if (gone(l.who) || dead(l.who)) { g_later.erase(g_later.begin() + long(i)); continue; }
        if (!(g_now > l.at && (PED::IS_PED_RAGDOLL(l.who) || g_now > l.at + 1))) { ++i; continue; }
        if (l.kill) kill(l.who);
        else ENTITY::SET_ENTITY_HEALTH(l.who, std::max(1, ENTITY::GET_ENTITY_HEALTH(l.who) * 55 / 100), g_me, FALSE, FALSE);
        g_later.erase(g_later.begin() + long(i));
    }
}
void hurtSoon(const Ped& who, bool lots, bool kills) {
    bleed(who, lots);
    for (const Later& l : g_later) if (l.who == who) return;
    if (g_later.size() < 64) g_later.push_back({who, g_now + .22, kills});
}
// Off he, she or it goes, at v (m/s), turning over backwards.
void send(const Entity& e, Vector3 v, float over, bool lots, bool kills) {
    const float k = float(g_o.force) / 100.f, l = std::max(flat(v), .1f);
    if (ENTITY::IS_ENTITY_A_PED(e)) {
        if (g_loose.who == e) return;
        hurtSoon(e, lots, kills);
    }
    hero::throwAt(e, mul(v, k), v3(-v.y / l * over, v.x / l * over, 0));
}
void felt(float k, Kind on) {
    shake(.55f * k), rumble(.9f * k, 160);
    if (on == Kind::None) flightsound::play(flightsound::Wall, .9f * k, nearly(.9f));
    else if (on == Kind::Person) flightsound::play(flightsound::Punch, 1.1f * k, nearly(.82f));
    else flightsound::play(flightsound::Car, 1.1f * k, nearly(.88f));
}
void ground(Vector3 at, float dust, float crack) {
    flightfx::hit(v3(at.x, at.y, g_floor), v3(0, 0, 1), dust, true, g_now, g_o.cracks ? crack : 0.f);
}
void wallCrack(const Ped& me) {
    Vector3 h, n;
    const Vector3 at = toGame(g_f.hips), from = v3(at.x, at.y, g_floor + float(g_f.hips.y) + .6f), dir = way(g_f.yaw);
    if (!game::rayHit(from, add(from, mul(dir, 1.9f)), 1, me, nullptr, &h, &n) || std::fabs(n.z) > .6f) return;
    if (g_o.cracks) flightfx::mark(0x22C8711Du, h, n, v3(0, 0, 1), 1.7f, 1.7f, 15.f, .9f);
    felt(.9f, Kind::None);
    g_said = "hit a wall";
}
void hitOne(const Ped& me, const Target& t, int m, float more) {
    const Hurt& h = kHurt[m];
    const Vector3 d = way(g_f.yaw), left = v3(-d.y, d.x, 0);
    Vector3 v = add(add(mul(d, float(h.ahead)), mul(left, float(h.left))), v3(0, 0, float(h.up)));
    v = mul(v, more);
    const bool person = t.kind == Kind::Person;
    if (t.kind == Kind::Car) {
        if (g_o.dents) features::dentCar(me, t.e, 1.f);
        send(t.e, v3(v.x * .8f, v.y * .8f, std::max(4.f, v.z)), 3.6f, false, false);
    } else {
        if (person && low(t.e, g_floor) && v.z < 1) v.z = 3;  // already on the ground: up off it
        send(t.e, person ? v : v3(v.x * .8f, v.y * .8f, std::max(3.f, v.z)), m == h_hammer ? 1.5f : 4.5f, m == h_hammer || m == h_ram, g_o.kills);
    }
    g_met.push_back(t.e);
    felt(m == h_ram || m == h_hammer ? 1.15f : 1, t.kind);
}
void land(const Ped& me) {  // the blow lands: on who it was meant for, or whoever is there instead
    const int m = g_f.last;
    g_hitDone = true;
    const Vector3 at = toGame(g_f.hips), dir = way(g_f.yaw);
    if (m == h_pound) return ground(add(at, mul(dir, 1.1f)), .5f, 1.f), wave(me, "Ground pound", 11, 1.5f, false, false);
    if (m == h_clap) return ground(add(at, mul(dir, 1.2f)), .5f, 0), wave(me, "Thunderclap", 32, 2.6f, true, false);
    if (m == h_roar) {
        flightsound::play(flightsound::Blast, .9f, .55f), rumble(1, 900), AUDIO::PLAY_PAIN(me, 2, 0.f, FALSE, FALSE);
        return wave(me, "Roar", 16, 1.5f, false, false, true);
    }
    if (m == h_thrash || m == h_squeeze || m == h_hurl) return;
    V now;
    double high = 0, off = 9;
    if (g_aim.kind != Kind::None && spotOf(me, m, &now, &high)) off = std::hypot(now.x - static_cast<const Fighter&>(g_f).spot().x, now.z - static_cast<const Fighter&>(g_f).spot().z);
    if (off > .8) {  // they got away: is anybody else where the fist is?
        g_aim = pick(me, float(g_f.yaw), 2.7f, g_o.cars ? 2.2f : 0, .5f, false);
        if (g_aim.kind == Kind::None) g_aim = thingAhead(me, float(g_f.yaw));
    }
    if (m == h_hammer) ground(add(at, mul(dir, 1.2f)), .22f, g_aim.kind == Kind::None || g_aim.kind == Kind::Person ? .5f : 0);  // both fists: the ground feels it too
    if (g_aim.kind == Kind::None) return wallCrack(me);
    hitOne(me, g_aim, m, 1);
    // A swing that wide takes along whoever stands next to them.
    int also = 0;
    if (m != h_scoop) for (const Ped& p : game::nearbyPeds(3.4f, 12)) {
        if (p == g_aim.e || !person(p) || flying(p) || std::find(g_met.begin(), g_met.end(), p) != g_met.end()) continue;
        const Vector3 d = sub(game::coords(p), at);
        const float l = std::max(flat(d), .1f);
        if (l > 2.6f || (d.x * dir.x + d.y * dir.y) / l < (m == h_sweepL || m == h_sweepR ? .25f : .7f)) continue;
        hitOne(me, {p, Kind::Person}, m, .85f), ++also;
    }
    say(util::fmt("%s: a %s%s", kHulk[m].name, g_aim.kind == Kind::Person ? "person" : g_aim.kind == Kind::Car ? "vehicle" : "thing", also ? util::fmt(" and %d more", also).c_str() : ""));
}
void ramThrough(const Ped& me) {  // a charge takes along whoever else stands in the way
    const Vector3 at = toGame(g_f.hips), dir = way(g_f.yaw);
    for (const Ped& p : game::nearbyPeds(4, 16)) {
        if (p == g_aim.e || !person(p) || flying(p) || std::find(g_met.begin(), g_met.end(), p) != g_met.end()) continue;
        const Vector3 d = sub(game::coords(p), at);
        const float ahead = d.x * dir.x + d.y * dir.y, off = d.x * dir.y - d.y * dir.x;
        if (ahead < -.3f || ahead > 1.4f || std::fabs(off) > .95f || std::fabs(d.z) > 2) continue;
        g_met.push_back(p);
        const float out = off > 0 ? .4f : -.4f;
        send(p, v3((dir.x + dir.y * out) * 30, (dir.y - dir.x * out) * 30, 9), 4.5f, true, g_o.kills);
        felt(.8f, Kind::Person);
    }
}

// ---- somebody in his hands ----
bool readJoints(const Ped& who, Rag::Points* out) {
    using R = Rag;
    static const int kTag[] = {hero::boneTag("SKEL_L_Thigh"), hero::boneTag("SKEL_R_Thigh"), 0, hero::boneTag("SKEL_L_UpperArm"), hero::boneTag("SKEL_R_UpperArm"), hero::boneTag("SKEL_Head"), hero::boneTag("SKEL_L_Calf"), hero::boneTag("SKEL_R_Calf"),
                               hero::boneTag("SKEL_L_Foot"), hero::boneTag("SKEL_R_Foot"), hero::boneTag("SKEL_L_Forearm"), hero::boneTag("SKEL_R_Forearm"), hero::boneTag("SKEL_L_Hand"), hero::boneTag("SKEL_R_Hand")};
    const Vector3 c = game::coords(who);
    R::Points p;
    for (int i = 0; i < R::kPts; ++i) {
        if (i == R::mid) continue;
        const Vector3 b = game::bone(who, kTag[i]);
        if (len(sub(b, c)) > 2.6f) return false;
        p[i] = toApp(b);
    }
    const V hips = (p[R::Lhip] + p[R::Rhip]) * .5, top = (p[R::Lsh] + p[R::Rsh]) * .5;
    p[R::mid] = hips + sub(top, hips) * .42;
    p[R::head] = p[R::head] + unit(sub(p[R::head], top)) * .1;
    *out = p;
    return true;
}
void showLimp(const Ped& who, const Rag& r, float much, bool freeze) {  // our own limp body on their bones
    rflight::Body b = r.bones;
    Fighter::turnBody(b, conj(r.bones.pelvis));
    flightpose::Fit fit;
    if (!flightpose::showOther(who, b, much, &fit)) return;
    const Q& whole = r.bones.pelvis;
    const Vector3 right = dirGame(rot(whole, {-1, 0, 0})), ahead = dirGame(rot(whole, {0, 0, 1})), up = dirGame(rot(whole, {0, 1, 0})), h = fit.hips;
    if (freeze) ENTITY::FREEZE_ENTITY_POSITION(who, TRUE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(who, sub(toGame(r.hips), add(add(mul(right, h.x), mul(ahead, h.y)), mul(up, h.z))), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(who, turnOf(whole), 2, FALSE);
}
void endLoose() {
    if (!g_loose.who.a) return;
    if (g_loose.pushed == 0) flightpose::endOther();
    if (game::exists(g_loose.who)) ENTITY::SET_ENTITY_VELOCITY(g_loose.who, dirGame(g_loose.body.v[Rag::mid]));
    g_loose = Loose{};
}
void takeMan(const Ped& who) {
    endLoose();
    g_man = Victim{};
    g_man.who = who, g_man.owned = ENTITY::IS_ENTITY_A_MISSION_ENTITY(who) != FALSE;
    if (!g_man.owned) ENTITY::SET_ENTITY_AS_MISSION_ENTITY(who, TRUE, TRUE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(who, TRUE);
    TASK::CLEAR_PED_TASKS(who, FALSE, FALSE);
    if (!flightpose::rigOther(who, &g_man.rig)) g_man.rig = rfight::kStandIn;
    ENTITY::SET_ENTITY_VELOCITY(who, v3(0, 0, 0));
    ENTITY::FREEZE_ENTITY_POSITION(who, TRUE);
}
void letManGo() {  // the game's ragdoll has them from here on, at the speed they have
    if (!g_man.who.a) return;
    const Victim m = g_man;
    g_man = Victim{};
    if (gone(m.who)) return flightpose::endOther();
    ENTITY::FREEZE_ENTITY_POSITION(m.who, FALSE);
    ENTITY::SET_ENTITY_COLLISION(m.who, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(m.who, g_me, FALSE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(m.who, FALSE);
    if (m.limp) {
        PED::SET_PED_CAN_RAGDOLL(m.who, TRUE);
        vh::invoke<void>(0xF5B6A5D706FBD80Full, m.who, 1.f, FALSE);  // limp from here: their tasks aren't cleared, or they'd stand up for a frame
        g_loose = Loose{m.who, g_grip.man};
        g_loose.body.unpin(), g_loose.body.limp();
    } else flightpose::endOther();
    if (!m.owned) ENTITY::SET_ENTITY_AS_MISSION_ENTITY(m.who, FALSE, TRUE);
}
void tickLoose(double dt) {
    Loose& l = g_loose;
    if (!l.who.a) return;
    if (gone(l.who)) return flightpose::endOther(), (void)(l = Loose{});
    const bool isDead = dead(l.who), limp = (PED::IS_PED_RAGDOLL(l.who) & 0xff) != 0;
    const V speed = l.body.v[Rag::mid];
    if (l.pushed == 0 && !limp && ++l.frames < (isDead ? 300 : 14)) {  // (someone dead takes long, or never does by himself: he falls by ours till he lies)
        Vector3 h, n;
        const Vector3 c = toGame(l.body.hips);
        l.body.floor = game::rayHit(add(c, v3(0, 0, .3f)), add(c, v3(0, 0, -6)), 1 | 16, l.who, nullptr, &h, &n) ? double(h.z) - g_floor : -1e4;
        l.body.step(dt);
        if (l.frames % 5 == 0) PED::SET_PED_CAN_RAGDOLL(l.who, TRUE), vh::invoke<void>(0xF5B6A5D706FBD80Full, l.who, 1.f, FALSE);
        const bool lies = l.body.p[Rag::mid].y < l.body.floor + .5;
        if (!(isDead && lies && l.frames > 280 && length(speed) < 1)) return showLimp(l.who, l.body, 1, false);
    }
    if (l.pushed == 0) flightpose::endOther(), util::log("hulk: the game has them after %d frames%s, %.0f m/s", l.frames, limp ? "" : ", not limp", length(speed));
    ENTITY::SET_ENTITY_VELOCITY(l.who, dirGame(speed));
    if (++l.pushed >= 4) l = Loose{};
}

// ---- a car in his hands ----
bool liftable(const Entity& v) {  // not hitched to anything, no trailer behind it, and no longer than a bus
    if (ENTITY::IS_ENTITY_ATTACHED(v)) return false;
    Entity trailer{};
    if (VEHICLE::GET_VEHICLE_TRAILER_VEHICLE(v, reinterpret_cast<Any>(&trailer)) && game::exists(trailer)) return false;
    const Box b = boxOf(v);
    return b.known && b.y1 - b.y0 < 13.5f && b.x1 - b.x0 < 4.2f;
}
int riders(const Vehicle& v, bool out, bool setDown) {
    int n = 0;
    for (int seat = -1; seat < 7; ++seat) {
        const Ped r = VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, seat);
        if (gone(r) || r == g_me) continue;
        ++n;
        if (setDown) ENTITY::SET_ENTITY_COORDS(r, ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(v, v3(seat & 1 ? -2.6f : 2.6f, 0, 0)), FALSE, FALSE, FALSE, FALSE, 0.f);
        else if (out) TASK::TASK_LEAVE_ANY_VEHICLE(r, 0, 16);  // straight out, no door animation
    }
    return n;
}
void takeCar(const Vehicle& v) {
    g_car = Lifted{};
    g_car.e = v, g_car.owned = ENTITY::IS_ENTITY_A_MISSION_ENTITY(v) != FALSE;
    if (!g_car.owned) ENTITY::SET_ENTITY_AS_MISSION_ENTITY(v, TRUE, TRUE);
    const Box b = boxOf(v);
    g_car.middle = {-(b.x0 + b.x1) * .5, b.z0, (b.y0 + b.y1) * .5};
    g_grip.carTurn = turnedNow(v), g_grip.carAt = toApp(game::coords(v)) + rot(g_grip.carTurn, g_car.middle);
    // From the side, or from the end he stands at.
    const Vector3 l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(v, toGame(g_f.hips));
    const bool end = l.y > b.y1 - .2f || l.y < b.y0 + .2f;
    g_grip.half = (end ? b.y1 - b.y0 : b.x1 - b.x0) * .5;
    if (const int n = riders(v, true, false)) util::log("hulk: %d out of it first", n);
}
void placeCar() {
    if (gone(g_car.e) || !g_car.set) return;
    const double u = 1 - ease((g_f.t - kLiftAt) / .4);  // into the middle of his hands
    const V at = g_grip.carAt + g_car.off * u;
    ENTITY::FREEZE_ENTITY_POSITION(g_car.e, TRUE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_car.e, toGame(sub(at, rot(g_grip.carTurn, g_car.middle))), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(g_car.e, turnOf(g_grip.carTurn), 2, FALSE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(g_car.e, g_me, FALSE);
}
void letCarGo(bool thrown) {
    if (!g_car.e.a) return;
    const Lifted c = g_car;
    g_car = Lifted{};
    if (gone(c.e)) return;
    ENTITY::FREEZE_ENTITY_POSITION(c.e, FALSE);
    ENTITY::SET_ENTITY_COLLISION(c.e, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(c.e, g_me, FALSE);
    if (thrown) {
        const Vector3 d = way(g_f.yaw);
        superhuman::guardFor(2);
        send(c.e, v3(d.x * 38, d.y * 38, 11), 4.2f, false, false);
    } else if (c.set) hero::throwAt(c.e, v3(0, 0, -.5f));
    if (c.owned) return;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(c.e, FALSE, TRUE);
    Entity e = c.e;
    ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&e));
}

void beforeGrip(double dt) {
    if (g_grip.what < 0) return;
    if (g_grip.car) {
        if (gone(g_car.e)) return g_grip.drop(g_f);
        if (!g_car.set) {
            if (g_f.t > .3) riders(g_car.e, false, true);  // still in there: set down beside it
            g_grip.carTurn = turnedNow(g_car.e), g_grip.carAt = toApp(game::coords(g_car.e)) + rot(g_grip.carTurn, g_car.middle);
        }
        const V was = g_grip.carAt;
        g_grip.before(g_f, dt, nullptr);
        if (g_grip.events & w_grab) {
            g_car.set = true, g_car.off = sub(was, g_grip.carAt);
            flightsound::play(flightsound::Car, .7f, nearly(.7f)), rumble(.6f, 200);
        }
        return;
    }
    if (g_man.who.a && gone(g_man.who)) g_man = Victim{}, flightpose::endOther(), g_grip.drop(g_f);
    if (g_grip.what < 0) return;
    if (!g_grip.has && !readJoints(g_man.who, &g_grip.they)) {
        util::log("hulk: their joints can't be read: let go");
        return g_grip.drop(g_f), letManGo();
    }
    g_grip.before(g_f, dt, &g_man.rig);
    if (g_grip.events & w_grab) {
        g_man.limp = true;
        PED::SET_PED_CAN_RAGDOLL(g_man.who, FALSE);
        ENTITY::SET_ENTITY_COLLISION(g_man.who, FALSE, FALSE, FALSE);
        flightsound::play(flightsound::Punch, .6f, 1.05f), rumble(.4f, 120);
    }
}
// The round for the head is sent while he still holds them: it is seen a tenth of a second after, as the hands get there.
void headOff(const Ped& me, double at, int from) {
    Victim& m = g_man;
    if (!g_o.heads || !m.who.a || gone(m.who) || g_f.t < at - .1 || g_f.t > at + .1 || m.rounds >= 4 || g_f.t < at - .1 + .045 * m.rounds) return;
    if (m.rounds && dead(m.who)) return;
    ENTITY::SET_ENTITY_COLLISION(m.who, TRUE, TRUE, FALSE);
    features::burstHeadOf(me, m.who, (from + m.rounds) % 2);
    ++m.rounds;
}
void afterGrip(const Ped& me, float dt) {
    if (g_grip.what < 0) return;
    const int before = g_grip.events;
    g_grip.after(g_f, dt);
    const int ev = g_grip.events | before;
    if (g_grip.car) {
        placeCar();
        if (ev & w_throw) letCarGo(true), flightsound::play(flightsound::Whoosh, 1.f, .7f), flightsound::play(flightsound::TakeOff, .7f, .8f), rumble(1, 260), shake(.5f), say("Threw a vehicle");
        return;
    }
    if (g_grip.what == h_thrash) headOff(me, kSlams[2], 0);
    if (g_grip.what == h_squeeze) headOff(me, kShut, 1);
    if (g_man.who.a && g_grip.has) g_man.shown = std::min(1.f, g_man.shown + dt / .1f), showLimp(g_man.who, g_grip.man, g_man.shown, true);
    if (ev & w_slam) {
        const bool lastOne = (ev & w_last) != 0;
        const Vector3 at = toGame(g_grip.man.p[Rag::mid]);
        flightsound::play(flightsound::Land, lastOne ? 1.f : .8f, nearly(lastOne ? .85f : 1.f)), flightsound::play(flightsound::Punch, 1.f, nearly(.75f));
        shake(lastOne ? 1.2f : .8f), rumble(1, lastOne ? 380 : 220);
        ground(at, lastOne ? .5f : .3f, lastOne ? .9f : .55f);
        if (game::exists(g_man.who)) bleed(g_man.who, true);
        if (lastOne) say("Rag doll");
    }
    if (ev & w_shut) flightsound::play(flightsound::Punch, 1.1f, .6f), shake(.7f), rumble(1, 260), say("Skull crush");
    if (ev & w_throw) for (V& v : g_grip.man.v) v = v * (g_o.force / 100. * 1.45);  // (the app throws them 30 m/s)
    if (ev & w_throw) flightsound::play(flightsound::Whoosh, 1.f, .85f), rumble(.8f, 200), shake(.35f), say("Threw somebody");
    if (ev & (w_drop | w_shut | w_throw)) {
        const Ped who = g_man.who;
        if (game::exists(who)) {
            bleed(who, true);
            if (ev & w_throw) hurtSoon(who, true, g_o.kills);
            else if (!dead(who)) util::log("hulk: the head stayed on after %d rounds", g_man.rounds), g_later.push_back({who, g_now + .1, true});
        }
        letManGo();
    }
}

// ---- the moves ----
void letGo() {  // the game has him again
    if (game::exists(g_me)) {
        ENTITY::FREEZE_ENTITY_POSITION(g_me, FALSE);
        if (g_jump.on) ENTITY::SET_ENTITY_VELOCITY(g_me, dirGame(g_jump.v));
    }
    flightpose::wind(false, {});
    g_phase = Phase::Fading, g_jump.on = false, g_f.flown = false;
}
void stop() {
    letManGo(), letCarGo(false);
    g_grip.drop(g_f);
    if (g_phase == Phase::Off) return;
    if (g_phase == Phase::Move) letGo();
    flightpose::end();
    g_phase = Phase::Off, g_weight = 0, g_queued = false, g_lift = 0;
}
// Kyle's skeleton is an ordinary person's and the game draws all of him bigger. How much: his bones as they are in the
// world against the skeleton's own (a bone is as long in any pose).
float bigness(const Ped& me, const Rig& rig) {
    static const int kLimb[4][3] = {{hero::boneTag("SKEL_L_Thigh"), hero::boneTag("SKEL_L_Calf"), hero::boneTag("SKEL_L_Foot")}, {hero::boneTag("SKEL_R_Thigh"), hero::boneTag("SKEL_R_Calf"), hero::boneTag("SKEL_R_Foot")},
                                    {hero::boneTag("SKEL_L_UpperArm"), hero::boneTag("SKEL_L_Forearm"), hero::boneTag("SKEL_L_Hand")}, {hero::boneTag("SKEL_R_UpperArm"), hero::boneTag("SKEL_R_Forearm"), hero::boneTag("SKEL_R_Hand")}};
    float k[8];
    for (int l = 0; l < 4; ++l) {
        const Vector3 a = game::bone(me, kLimb[l][0]), b = game::bone(me, kLimb[l][1]), c = game::bone(me, kLimb[l][2]);
        k[l * 2] = len(sub(b, a)) / float(l < 2 ? rig.thigh : rig.arm), k[l * 2 + 1] = len(sub(c, b)) / float(l < 2 ? rig.calf : rig.fore);
    }
    std::sort(k, k + 8);
    const float m = (k[3] + k[4]) / 2;
    return m > .5f && m < 3 && k[5] - k[2] < .15f * m ? (std::fabs(m - 1) < .04f ? 1.f : m) : g_big;
}
Rig scaled(Rig r, double k) {
    r.h *= k, r.ankle *= k, r.ball = r.ball * k, r.hip = r.hip * k, r.thigh *= k, r.calf *= k, r.spine0 = r.spine0 * k, r.spine1 = r.spine1 * k, r.spine2 = r.spine2 * k;
    r.clav = r.clav * k, r.upper = r.upper * k, r.arm *= k, r.fore *= k, r.fist *= k;
    return r;
}
void takeOver(const Ped& me) {  // the body as it is: hips, feet and speed where the game has them
    const Vector3 at = game::coords(me);
    g_org = v3(at.x, at.y, 0), g_floor = at.z - g_stand, g_lift = 0;
    floorAt(me, at.x, at.y, g_floor, &g_floor);
    g_yaw = rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z);
    Rig rig = rfight::kStandIn;
    static bool told = false;
    if (!flightpose::rig(me, &rig)) util::log("hulk: this body can't be measured, the stand-in's sizes are used");
    else g_big = bigness(me, rig);
    rig = scaled(rig, g_big);
    if (!told) told = true, util::log("hulk: his body, drawn %.3f times as big: hips %.2f m, legs %.2f + %.2f, arms %.2f + %.2f, stands %.2f", g_big, rig.h, rig.thigh, rig.calf, rig.arm, rig.fore, g_stand);
    static const int kHips = hero::boneTag("SKEL_Pelvis"), kToe[2] = {hero::boneTag("SKEL_L_Toe0"), hero::boneTag("SKEL_R_Toe0")};
    V hips = toApp(game::bone(me, kHips));
    if (std::hypot(hips.x, hips.z) > .8) hips = {};
    g_f = Brute();
    g_f.reset(rig, hips, g_yaw);
    flightfx::ready(at);
    g_f.hips.y = clampd(hips.y, rig.h * .68, rig.h * 1.02);
    Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);
    const float speed = flat(v), k = speed > 7 ? 7 / speed : 1;
    if (!(speed < 60) || speed > ENTITY::GET_ENTITY_SPEED(me) + 2) v = {};
    g_f.hv = {-v.x * k, 0, v.y * k};
    for (int s = 0; s < 2; ++s) {
        const V p = toApp(game::bone(me, kToe[s]));
        const double dx = p.x - hips.x, dz = p.z - hips.z, l = std::hypot(dx, dz), most = .5 * rig.h;
        if (l < 1.8) g_f.feet[s].p = {hips.x + dx * std::min(1., most / std::max(l, 1e-6)), 0, hips.z + dz * std::min(1., most / std::max(l, 1e-6))};
        g_footZ[s] = g_floor;
        const Vector3 w = toGame(g_f.feet[s].p);
        if (!floorAt(me, w.x, w.y, g_floor, &g_footZ[s]) || std::fabs(g_footZ[s] - g_floor) > .35f) g_footZ[s] = g_floor;
    }
}
void begin(const Ped& me, int m, Target aim, float yaw) {
    g_me = me;
    if (g_phase != Phase::Move) takeOver(me);
    letManGo(), letCarGo(false), g_grip.drop(g_f);
    g_jump.on = false, g_f.flown = false;
    g_aim = aim, g_lastAt = g_now, g_met.clear(), g_phase = Phase::Move, g_left = g_hitDone = g_queued = false, g_last = m;
    const bool grabs = m == h_thrash || m == h_squeeze || m == h_hurl;
    if (grabs) {
        g_grip.begin(m, aim.kind == Kind::Car);
        if (aim.kind == Kind::Car) takeCar(aim.e);
        else takeMan(aim.e);
    }
    V at;
    double high = 0;
    const bool has = !kHulk[m].own && spotOf(me, m, &at, &high);
    if (!has) g_aim = {};
    g_f.begin(m, has ? &at : nullptr, yaw, high);
    superhuman::guardFor(kHulk[m].len + .4);
    util::log("hulk: begins %s%s", kHulk[m].name, g_aim.kind == Kind::Person ? " at a person" : g_aim.kind == Kind::Car ? " at a vehicle" : g_aim.kind == Kind::Thing ? " at a thing" : "");
}
void hitNext(const Ped& me, float yaw) {
    Target t = pick(me, yaw, 3.6f, g_o.cars ? 3.3f : 0, .1f, true);
    if (t.kind == Kind::None) t = thingAhead(me, yaw);
    double away = 0, off = 0;
    if (t.kind == Kind::None && g_o.ram) {
        t = pick(me, yaw, 9, g_o.cars ? 8.f : 0, .8f, false);
        if (t.kind != Kind::None) away = 9;
    }
    const Vector3 at = game::coords(me);
    float to = yaw;
    if (t.kind != Kind::None) {
        to = yawTo(sub(game::coords(t.e), at));
        off = std::remainder(to - (g_phase == Phase::Move ? g_f.yaw : double(rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z))), 2 * kPi) / rflight::kD;
    }
    int m = choose(g_now - g_lastAt < 6 ? g_last : -1, away, off, chance());
    if (t.kind == Kind::Person && m != h_ram && low(t.e, at.z - g_stand)) {  // somebody on the ground: from above
        const int all[] = {h_hammer, h_maulR, h_maulL};
        do m = all[roll(3)]; while (m == g_last);
    }
    begin(me, m, t, to);
}
void start(const Ped& me, int act, float yaw, bool moving) {
    if (act == Hit) return hitNext(me, yaw);
    if (act == Jump) return g_from = game::coords(me).z - g_stand, begin(me, moving ? h_leap : h_hop, {}, yaw);
    if (act == Pound || act == Clap || act == Roar) return begin(me, act == Pound ? h_pound : act == Clap ? h_clap : h_roar, {}, yaw);
    Target t = pick(me, yaw, 4.2f, act == Hurl && g_o.cars ? 3.6f : 0, 0, true);
    if (t.kind == Kind::Person && !PED::IS_PED_HUMAN(t.e)) t = {};
    if (t.kind == Kind::Car && !liftable(t.e)) return say("That one can't be lifted");
    if (t.kind == Kind::None) return say(act == Hurl ? "Nobody, and no car, in reach" : "Nobody in reach");
    begin(me, act == RagDoll ? h_thrash : act == Crush ? h_squeeze : h_hurl, t, yawTo(sub(game::coords(t.e), game::coords(me))));
}

// ---- the super jump ----
void lowerGround(double by) {  // the floor everything is measured from is `by` lower now
    g_floor -= float(by), g_jump.ground(g_f, by);
    g_footZ[0] = g_footZ[1] = g_floor;
}
// His body in the air, for whatever is solid: this far round the hips, and this far over them.
constexpr float kRound = .85f, kHead = 1.55f;
// What a ray meets that doesn't budge. A car, a bin or a sign does: it is knocked out of his way.
bool solid(const Ped& me, Vector3 from, Vector3 to, Vector3* h, Vector3* n) {
    Entity e;
    if (!game::rayHit(from, to, 1 | 2 | 16, me, &e, h, n)) return false;
    if (!game::exists(e) || ENTITY::IS_ENTITY_A_PED(e) || !fun::fairTarget(e) || ENTITY::_IS_ENTITY_FROZEN(e)) return true;
    const bool car = ENTITY::IS_ENTITY_A_VEHICLE(e) != FALSE;
    if ((!car || g_o.cars) && !flying(e) && std::find(g_met.begin(), g_met.end(), e) == g_met.end()) {
        const Vector3 v = dirGame(g_jump.v);
        g_met.push_back(e);
        if (car && g_o.dents) features::dentCar(me, e, 1.f);
        send(e, v3(v.x * .8f, v.y * .8f, std::max(4.f, v.z * .4f)), 3.6f, false, false);
        felt(.9f, car ? Kind::Car : Kind::Thing);
    }
    return game::rayHit(from, to, 1, me, nullptr, h, n);  // and is there a wall behind it?
}
bool upright(Vector3* n) {  // a wall's own way out, level. Floors and ceilings are somebody else's
    if (std::fabs(n->z) > .45f) return false;
    const float l = flat(*n);
    return *n = v3(n->x / l, n->y / l, 0), true;
}
// He is a body, not a point: feet, hips, chest and head, as wide as his shoulders, all the way from where he was to where
// he will be. A wall stops him dead, and he drops down along it. One that only his shins would catch he clears.
void against(const Ped& me, double dt) {
    const float feet = float(-g_jump.low(g_f)), at[4] = {feet + .35f, -.45f, .35f, 1.15f};
    const auto meets = [&](Vector3 go, float extra, Vector3* where, Vector3* out, bool* high) {
        const float l = flat(go);
        const Vector3 c = toGame(g_jump.p), dir = mul(go, 1 / l);
        float nearest = 1e9f;
        for (int i = 0; i < 4; ++i) for (float side : {0.f, -.6f, .6f}) {
            Vector3 h, n;
            const Vector3 a = add(c, v3(dir.y * side, -dir.x * side, at[i]));
            if (!solid(me, a, add(a, mul(dir, float(l * dt) + kRound + extra)), &h, &n) || !upright(&n)) continue;
            const float into = -(dir.x * n.x + dir.y * n.y), gap = (c.x - h.x) * n.x + (c.y - h.y) * n.y;
            if (into < .05f || gap - into * float(l * dt) > kRound + extra) continue;
            if (i > 1) *high = true;
            if (gap < nearest) nearest = gap, *where = h, *out = n;
        }
        return nearest < 1e8f;
    };
    Vector3 h, n;
    bool high = false;
    if (g_walled) {  // on his way up over an edge: on forward as soon as he is clear of it
        if (g_jump.v.y < -1 || g_jump.slam) g_walled = false;
        else if (!meets(dirGame({g_want.x, 0, g_want.z}), .15f, &h, &n, &high)) g_walled = false, g_jump.v.x = g_want.x, g_jump.v.z = g_want.z;
    }
    for (int pass = 0; pass < 3; ++pass) {
        const Vector3 v = dirGame(g_jump.v);
        if (flat(v) < .3f || !meets(v3(v.x, v.y, 0), 0, &h, &n, &(high = false))) break;
        const float into = -(v.x * n.x + v.y * n.y), gap = (toGame(g_jump.p).x - h.x) * n.x + (toGame(g_jump.p).y - h.y) * n.y;
        g_jump.p = g_jump.p + dirApp(mul(n, clampf(kRound - gap, -2, .5f)));  // right up against it
        if (into > 4 && !g_jump.slam) {
            Vector3 top, tn;
            const Vector3 in = sub(h, mul(n, .5f));
            const float hips = toGame(g_jump.p).z;
            const bool edge = !high && g_jump.v.y > -14 && game::rayHit(v3(in.x, in.y, hips + .3f), v3(in.x, in.y, hips + feet), 1 | 16, me, nullptr, &top, &tn) && tn.z > .5f;
            if (edge || g_jump.up < .06) {  // over the edge, or he stood against the wall when he jumped: up along it first
                if (edge) g_jump.v.y = std::max(g_jump.v.y, std::sqrt(2 * g_jump.g * std::max(.1, double(top.z - hips - feet) + .25)));
                g_want = {g_jump.v.x, 0, g_jump.v.z}, g_walled = true, g_jump.stopped();
                break;
            }
            g_walled = false;
            flightfx::hit(h, n, clampf(into / 34, .3f, 1), true, g_now, 0.f);
            if (g_o.cracks) flightfx::mark(0x22C8711Du, h, n, v3(0, 0, 1), 2.4f, 2.4f, 15.f, .9f);
            felt(clampf(into / 24, .6f, 1.4f), Kind::None), say(util::fmt("Into a wall at %.0f m/s", into));
            g_jump.v = dirApp(mul(add(v3(v.x, v.y, 0), mul(n, into)), .6f)) + dirApp(mul(n, std::min(2.5f, into * .1f))) + V{0, g_jump.v.y > 0 ? g_jump.v.y * .3 : g_jump.v.y, 0};
        } else g_jump.v = g_jump.v + dirApp(mul(n, into + .01f));  // along it
    }
    // And nothing pokes into him from the side, or as he drops past it.
    static int turn = 0;
    const float z = at[++turn % 4];
    for (int i = 0; i < 8; ++i) {
        const Vector3 c = toGame(g_jump.p), a = add(c, v3(0, 0, z)), dir = way(i * kPi / 4);
        if (!game::rayHit(a, add(a, mul(dir, kRound)), 1, me, nullptr, &h, &n) || !upright(&n)) continue;
        const float gap = (c.x - h.x) * n.x + (c.y - h.y) * n.y;
        if (gap < 0 || gap > kRound - .02f) continue;
        g_jump.p = g_jump.p + dirApp(mul(n, std::min(kRound - gap, .35f)));
        const Vector3 v = dirGame(g_jump.v);
        if (const float into = -(v.x * n.x + v.y * n.y); into > 0) g_jump.v = g_jump.v + dirApp(mul(n, into));
    }
}
// The ground where he will come down: along the way he flies, piece by piece.
bool landing(const Ped& me, float* z) {
    const double lowest = g_jump.low(g_f), drop = g_jump.p.y + 220, most = (g_jump.v.y + std::sqrt(std::max(0., g_jump.v.y * g_jump.v.y + 2 * g_jump.g * drop))) / g_jump.g;
    const auto feet = [&](double q) { V p = g_jump.at(q); p.y -= lowest; return toGame(p); };
    Vector3 a = add(feet(0), v3(0, 0, .4f));
    constexpr int kParts = 12;
    for (int i = 1; i <= kParts; ++i) {
        const Vector3 b = feet(most * i / kParts);
        Vector3 h, n;
        if (game::rayHit(a, b, 1 | 16, me, nullptr, &h, &n)) {
            if (n.z >= .45f) return *z = h.z, true;
            const Vector3 back = add(h, mul(n, kRound));  // a wall: he comes down at the foot of it
            if (n.z > -.3f && game::rayHit(add(back, v3(0, 0, .5f)), add(back, v3(0, 0, -200)), 1 | 16, me, nullptr, &h, &n) && n.z >= .45f) return *z = h.z, true;
            return false;
        }
        a = b;
    }
    return false;
}
void touchDown(const Ped& me) {
    const Vector3 at = toGame(g_f.hips);
    const float fell = std::max(0.f, g_from - g_floor);
    const bool slam = g_jump.slam;
    g_f.flown = false, g_hitDone = true;
    util::log("hulk: down after %.2f s, %.0f m on, %.1f m %s where he left%s", g_jump.up, flat(sub(at, g_org)), std::fabs(g_from - g_floor), fell > 0 ? "under" : "over", slam ? " (slammed)" : "");
    ground(at, slam ? .9f : .7f, slam ? 1.3f : 1.f);
    if (g_o.landing || slam) wave(me, slam ? "Super slam" : "Landing", slam ? 16.f : 9.f, slam ? 2.f : 1.4f, false, slam);
    else flightsound::play(flightsound::Land, 1.f, .9f), shake(1), rumble(1, 350);
}
// One frame of it, before the body's own step. False: water, or no world to land on: the game has him.
bool flyOn(const Ped& me, double dt, bool* down) {
    float z;
    if (landing(me, &z)) {
        if (std::fabs(g_floor - z) > .02f) lowerGround(double(g_floor) - z);
    } else if (g_jump.v.y < 0 && g_jump.until(g_f) < .3) lowerGround(12);  // nothing there yet: further down
    const Vector3 at = toGame(g_jump.p);
    against(me, dt);
    if (g_jump.v.y > 0) {
        Vector3 h, n;
        const Vector3 c = toGame(g_jump.p), dir = way(g_f.yaw);
        for (float ahead : {0.f, .5f, -.4f})  // a roof over his head
            if (const Vector3 a = add(c, mul(dir, ahead)); game::rayHit(a, add(a, v3(0, 0, float(kHead + g_jump.v.y * dt))), 1 | 16, me, nullptr, &h, &n) && n.z < -.45f) {
                if (g_jump.v.y > 8) felt(1, Kind::None);
                g_jump.v.y = 0, g_jump.p.y = std::max(g_jump.low(g_f), std::min(g_jump.p.y, double(h.z) - kHead - g_floor));
            }
    } else {
        float w;
        if (waterAt(at, &w) && w > g_floor + .8f && at.z - g_jump.low(g_f) < w + .2f) return say("Into the water"), false;
        if (g_jump.up > 25) return false;
    }
    *down = g_jump.fly(g_f, dt);
    return true;
}
void slamDown(const Ped& me) {
    if (g_phase != Phase::Move) {  // falling: the game had him
        const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);
        g_from = std::max(g_fall.top, game::coords(me).z) - g_stand;
        begin(me, h_hop, {}, rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z));
        g_floor = game::coords(me).z - g_stand, g_left = true;
        g_jump.fall(g_f, dirApp(v)), g_want = {}, g_walled = false;
        g_fall = Fall{};
    }
    g_jump.down(g_o.slam);
    say("Slams down");
}
// A fall he didn't jump into ends on his feet, and the ground feels it.
void tickFall(const Ped& me) {
    const Vector3 at = game::coords(me);
    const float over = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) - g_stand;
    if (!g_fall.on) {
        if (!PED::IS_PED_FALLING(me) || over < 2) return;
        const float v = ENTITY::GET_ENTITY_SPEED(me);
        g_fall = Fall{}, g_fall.on = true, g_fall.top = at.z + std::min(40.f, v * v / 19.6f), g_fall.at = g_now, g_fall.was = at, g_fall.wasAt = g_now;
        return;
    }
    superhuman::guardFor(.8);
    const float dt = float(g_now - g_fall.wasAt);
    const Vector3 v = dt > 0 && dt < .2f ? mul(sub(at, g_fall.was), 1 / dt) : v3(0, 0, 0);
    g_fall.top = std::max(g_fall.top, at.z), g_fall.was = at, g_fall.wasAt = g_now;
    features::quickLand(me, g_fall.land, v.x, v.y, v.z, std::max(0.f, g_stand - 1.f));
    if (ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me) || (over > .6f && std::fabs(v.z) > .4f)) {
        if (g_now - g_fall.at > 30) g_fall.on = false;
        return;
    }
    const float fell = g_fall.top - at.z;
    g_fall.on = false;
    util::log("hulk: fell %.1f m, on his feet", fell);
    if (!g_o.landing || fell < 8 || PED::IS_PED_SWIMMING(me)) return;
    g_floor = at.z - g_stand, g_me = me;
    flightfx::ready(at), ground(at, .7f, 1.f);
    wave(me, "Landing", 9, 1.4f, false, false);
}

void steps(const V& was0, const V& was1, bool on0, bool on1, bool jumped) {  // his feet come down hard
    (void)was0, (void)was1;
    const bool on[2] = {on0, on1};
    for (int s = 0; s < 2; ++s)
        if (g_f.feet[s].on && !on[s] && !jumped) {
            flightsound::play(flightsound::Step, .75f, nearly(.72f)), shake(.1f);
            flightfx::softly(v3(toGame(g_f.feet[s].p).x, toGame(g_f.feet[s].p).y, g_footZ[s]), v3(0, 0, 1), .22f, g_now);
        }
}

void play(const Ped& me, float dt, const In& in) {
    const int m = g_f.last;
    const MoveInfo& M = kHulk[m];
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    superhuman::guardFor(.6);
    const bool leap = m == h_leap || m == h_hop;
    if (leap && !g_left && g_f.t >= M.arc.t0) {
        g_left = true, g_jump.begin(g_f, g_o.jump / 100.), g_want = g_jump.v, g_walled = false, g_met.clear();
        ground(toGame(g_f.hips), .8f, .7f);
        flightsound::play(flightsound::TakeOff, 1.f, .8f), flightsound::play(flightsound::Land, .8f, .9f), shake(.9f), rumble(1, 300);
        util::log("hulk: super jump%s (%d%%)", m == h_leap ? ", running" : "", g_o.jump);
    }
    bool down = false;
    if (g_jump.on) {
        if (!flyOn(me, dt, &down)) return letGo();
    } else {
        // The target moves: the whole move goes with it until the blow lands.
        V at;
        double high = 0;
        if (g_aim.kind != Kind::None && !g_f.landed && !M.own && g_grip.what < 0 && spotOf(me, m, &at, &high)) {
            const double dx = at.x - static_cast<const Fighter&>(g_f).spot().x, dz = at.z - static_cast<const Fighter&>(g_f).spot().z, l = std::hypot(dx, dz), most = (m == h_ram ? 30 : 12) * dt, c = l > most ? most / l : 1;
            g_f.follow({static_cast<const Fighter&>(g_f).spot().x + dx * c, 0, static_cast<const Fighter&>(g_f).spot().z + dz * c}, high);
        }
        if (!g_f.done) {  // walls, cars that didn't budge, and edges: the move stays on this side of them
            const V next = static_cast<const Fighter&>(g_f).ahead(dt);
            const Vector3 a = toGame(g_f.hips), b = toGame(next);
            float z = g_floor;
            const bool blocked = inTheWay(me, a, b, leap), floor = floorAt(me, b.x, b.y, g_floor, &z);
            if (blocked || (!floor && m != h_ram && !leap)) {
                static_cast<Fighter&>(g_f).shift(g_f.hips.x - next.x, g_f.hips.z - next.z);
                if (blocked && m == h_ram && !g_f.landed) g_f.landed = true, g_hitDone = true, wallCrack(me);
            } else if (floor) {
                const float up = clampf(z - g_floor, -3.f * dt, 3.f * dt);  // steps and slopes
                g_floor += up, g_f.high -= up;
                if (g_grip.has && !g_grip.car) for (V& p : g_grip.man.p) p.y -= up;
            }
        }
        for (int s = 0; s < 2; ++s) {  // each foot on its own bit of ground; one that stands never moves
            auto& o = g_f.feet[s];
            const Vector3 w = toGame(o.p);
            float z = g_floor;
            if (!o.on) {
                if (!floorAt(me, w.x, w.y, g_floor, &z) || std::fabs(z - g_floor) > .35f) z = g_floor;
                g_footZ[s] += clampf(z - g_footZ[s], -4.f * dt, 4.f * dt);
            }
            o.g = clampf(g_footZ[s] - g_floor, -.35f, .35f);
        }
        beforeGrip(dt);
    }
    const bool was = g_f.landed, on0 = g_f.feet[0].on, on1 = g_f.feet[1].on, inAir = g_jump.on || down;
    g_f.step(dt);
    if (down) touchDown(me);
    else if (g_f.landed && !was && !leap && !g_hitDone) land(me);
    steps(g_f.feet[0].p, g_f.feet[1].p, on0, on1, inAir);
    if (m == h_ram && g_f.t > .3 && g_f.t < 1.3) ramThrough(me);
    if (m == h_roar && g_f.t > M.hit && g_f.t < 2) {
        static double next = 0;
        if (g_now > next) next = g_now + .16, shake(.35f);
        PLAYER::SET_ALL_RANDOM_PEDS_FLEE_THIS_FRAME(me);
    }

    g_yaw += std::remainder(g_f.yaw - g_yaw, 2 * kPi) * (1 - std::exp(-26. * dt));
    g_show = g_f.body;
    Fighter::turnBody(g_show, axis({0, 1, 0}, -g_yaw / rflight::kD));
    g_weight = std::min(1.f, g_weight + dt / .09f);
    const float over = g_jump.on ? std::max(0.f, float(g_f.hips.y - g_jump.low(g_f))) : 0;
    g_lift = g_jump.on ? over : g_lift * std::exp(-18.f * dt);
    if (g_lift < .002f) g_lift = 0;
    if (!pose(me, g_weight)) { if (g_broken) stop(); return; }
    put(me);
    afterGrip(me, dt);
    if (g_jump.on) return;

    const bool moving = std::hypot(in.x, in.y) > .5f;
    if (g_f.done || g_f.t > M.len - .1 || (g_f.t > M.free && moving && !g_queued && g_ask < 0)) {
        letManGo(), letCarGo(false), g_grip.drop(g_f);
        letGo();
        if (moving) ENTITY::SET_ENTITY_VELOCITY(me, mul(way(g_yaw), 3.f));
    }
}
}  // namespace

Options& options() { return g_o; }
bool broken() { return g_broken; }
bool personNear(const Ped& me) {
    static double next = 0;
    static bool near_ = false;
    if (g_now >= next || next > g_now + 1) next = g_now + .1, near_ = pick(me, rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z), 4.4f, 0, 0, true).kind != Kind::None;
    return near_;
}
bool busy() { return g_phase == Phase::Move; }
bool airborne() { return g_jump.on || g_fall.on; }
std::string last() { return g_said; }

bool can(const Ped& me) {
    return !g_broken && PED::IS_PED_ON_FOOT(me) && !dead(me) && !PED::IS_PED_RAGDOLL(me) && !PED::IS_PED_SWIMMING(me) && !PED::IS_PED_CLIMBING(me) &&
           !PED::_IS_PED_CLIMBING_LADDER(me) && PED::GET_PED_PARACHUTE_STATE(me) <= 0 && !PED::IS_PED_GETTING_INTO_A_VEHICLE(me) && PED::IS_PED_HUMAN(me) && features::bareHanded(me);
}

void wave(const Ped& me, const char* what, float reach, float strong, bool onlyAhead, bool big, bool voice) {
    const Vector3 at = g_phase == Phase::Move ? toGame(g_f.hips) : game::coords(me), dir = g_phase == Phase::Move ? way(g_f.yaw) : way(rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z));
    reach *= float(g_o.radius) / 100.f;
    int n = 0;
    const auto hit = [&](const Entity& e, bool car) {
        if (!fun::fairTarget(e) || e == me || e == g_man.who || e == g_car.e) return;
        const Vector3 d = sub(game::coords(e), at);
        const float l = std::max(flat(d), .1f);
        if (l - (car ? 1.f : 0) > reach || std::fabs(d.z) > std::max(5.f, reach * .3f) || (onlyAhead && (d.x * dir.x + d.y * dir.y) / l < .5f)) return;
        if (!car && !person(e)) return;
        const float k = clampf(1.25f - .65f * l / reach, .6f, 1) * strong, up = std::min(k, 1 + (k - 1) * .6f);  // more of it goes out than up
        if (car) send(e, v3(d.x / l * 9 * k, d.y / l * 9 * k, 5 * up), 2.4f * std::min(k, 1.8f), false, false);
        else send(e, v3(d.x / l * 14 * k, d.y / l * 14 * k, 7 * up), 4.5f * std::min(k, 1.8f), false, g_o.kills && !voice && (big || l < (onlyAhead ? 10 : 4)));
        ++n;
    };
    for (const Ped& p : game::nearbyPeds(reach + 2, 60)) hit(p, false);
    if (g_o.cars) for (const Vehicle& v : game::nearbyVehicles(reach + 4, 24)) hit(v, true);
    if (voice) return say(util::fmt("%s: %d thrown", what, n));  // its own sound, and it shakes as long as it lasts
    if (onlyAhead) flightsound::play(flightsound::Clap, 1.3f, nearly(.75f)), flightsound::play(flightsound::Blast, .8f, .8f);
    else flightsound::play(flightsound::Land, 1.2f, nearly(.85f));
    if (big) flightsound::play(flightsound::Boom, .8f, .8f);
    shake(big ? 2.f : onlyAhead ? 1.8f : 1.4f), rumble(1, big ? 600 : onlyAhead ? 450 : 420);
    say(util::fmt("%s: %d thrown", what, n));
}

void tick(const Ped& me, double now, float dt, float stand, const In& in) {
    g_now = now;
    dt = clampf(dt * world::speed(), 0, .05f);
    tickLater(), tickLoose(dt);
    if (g_phase == Phase::Move && (!(me == g_me) || dead(me) || PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) || len(sub(game::coords(me), g_put)) > 6.f + (g_jump.on ? 6.f : 0))) {
        util::log("hulk: %s cut off at %.2f s", kHulk[g_f.last].name, g_f.t);
        stop();
    }
    if (g_phase == Phase::Fading) {
        g_weight -= dt / .2f;
        g_lift = 0;
        if (g_weight <= 0 || !(me == g_me) || !pose(me, smooth(g_weight))) stop();
    }
    if (g_phase != Phase::Move) {
        g_stand = stand;
        tickFall(me);
    }
    if (!in.held) g_held = -1;
    else if (g_held < 0) g_held = now;
    const bool ready_ = g_phase == Phase::Move || can(me);
    if (!ready_) { g_ask = -1; return; }
    flightsound::ready();
    if (in.pressed[Pound] && g_o.on[Pound] && (g_jump.on ? !g_jump.slam : g_phase != Phase::Move && g_fall.on && ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) - g_stand > 2)) slamDown(me);
    else if (!g_jump.on) for (int a = 0; a < Count; ++a) if (in.pressed[a] && g_o.on[a]) g_ask = a, g_askAt = now;
    if (g_ask >= 0 && now - g_askAt > (g_phase == Phase::Move ? .9 : .35)) g_ask = -1;

    // Where he means to hit: the way the stick is pushed, else the way he faces.
    const bool moving = std::hypot(in.x, in.y) > .5f || ENTITY::GET_ENTITY_SPEED(me) > 1.5f;
    float yaw = g_phase == Phase::Move ? float(g_f.yaw) : rad(ENTITY::GET_ENTITY_ROTATION(me, 2).z);
    if (std::hypot(in.x, in.y) > .5f) yaw = rad(CAM::GET_GAMEPLAY_CAM_ROT(2).z) + std::atan2(-in.x, in.y);
    const auto inReach = [&] {  // looked for ten times a second, not every frame
        static double next = 0;
        if (now < next && next < now + 1) return false;
        next = now + .1;
        return pick(me, yaw, 3.6f, g_o.cars ? 3.3f : 0, .1f, true).kind != Kind::None;
    };
    const bool holding = g_o.on[Hit] && g_held >= 0 && now - g_held > .35;
    if (g_phase == Phase::Move) {
        const double free = kHulk[g_f.last].free;
        const bool over = !g_jump.on && g_f.t >= free;
        g_queued = g_ask >= 0;
        if (over && g_ask >= 0) { const int a = g_ask; g_ask = -1, start(me, a, yaw, moving); }
        else if (over && holding && inReach()) hitNext(me, yaw);
    } else if (g_ask >= 0 && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me)) { const int a = g_ask; g_ask = -1, start(me, a, yaw, moving); }
    else if (holding && !in.blocked && !g_fall.on && inReach()) hitNext(me, yaw);
    if (g_phase == Phase::Move) play(me, dt, in);
}

void reset() {
    stop(), endLoose();
    g_later.clear(), g_fall = Fall{}, g_ask = -1, g_held = -1;
}

void labMove(const std::string& name) {
    static const char* const kNames[Count] = {"hit", "jump", "ragdoll", "crush", "pound", "hurl", "clap", "roar"};
    for (int a = 0; a < Count; ++a) if (name == kNames[a]) g_ask = a, g_askAt = g_now + .3;
}
void labState() {
    util::log("lab: hulk moves: phase %d move %s t %.2f weight %.2f yaw %.0f hips %.2f %.2f %.2f floor %.2f stand %.2f lift %.2f jump %d (%.1f %.1f %.1f) fall %d grip %d can %d broken %d last '%s'", int(g_phase),
              g_f.last < 0 ? "-" : kHulk[g_f.last].name, g_f.t, g_weight, g_yaw / rflight::kD, toGame(g_f.hips).x, toGame(g_f.hips).y, toGame(g_f.hips).z, g_floor, g_stand, g_lift, g_jump.on, g_jump.v.x, g_jump.v.y,
              g_jump.v.z, g_fall.on, g_grip.what, int(can(game::me())), g_broken, g_said.c_str());
}
}  // namespace hulkfight
