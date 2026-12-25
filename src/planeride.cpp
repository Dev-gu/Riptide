// Riptide Motion (1.21.0): grabbing vehicles. In flight, X locks on to the plane, helicopter, boat, car or truck you look at:
// you fly up to it, grab it next to the cockpit (the nose of an airliner, the back of a fighter) and hold on; on a car or a
// boat you land on the hood in front of the windshield, or on the roof when you come from behind. Every press is a blow,
// after a few of them it blows up; holding X burns it with the laser eyes. You ride the burning thing down until you jump
// off, or until it hits the ground.
//
// The body is rride.h, the same as in the Riptide Motion desktop app (tests/rride_test.cpp holds the two together); this
// file is the app's rides.js in the game. Any plane will do: what you hold on to is found on its real shape with rays, once
// for each model and side. From the lock on Riptide carries the plane itself, frozen and moved every frame, as the
// flight carries you, so that you, the plane and the camera are always in the same place at the same time.
// Once a plane or helicopter blows up in the air it falls by the game's physics (fall()). While you hold on, that is done by a
// hidden copy of it, the double: the game moves the double, and the plane you see, you, the fires and the camera are all put
// where the double was at one and the same look. As you let go the plane itself takes the double's place and is the game's.
#include "planeride.h"

#include "rlift.h"
#include "rtoss.h"

#include "sh_powers.h"
#include "superhuman.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <random>
#include <utility>
#include <thread>

namespace planeride {
namespace {
using namespace rride;
using rfight::Fighter;
constexpr double kPi = 3.14159265358979323846;
enum class Stage { Off, In, On, Out };  // flying up to it, on it, jumping off it

Vector3 v3(double x, double y, double z) { return game::vec(float(x), float(y), float(z)); }
// The flight's space (Y up, +X left, +Z ahead) and the game's.
Vector3 toGame(const V& v) { return v3(-v.x, v.z, v.y); }
V toSim(Vector3 v) { return {-double(v.x), double(v.z), double(v.y)}; }
float turnOf(double rad) { return float(game::rotIsDegrees() ? rad / kD : rad); }
int roll(int n) {
    static std::mt19937 r{std::random_device{}()};
    return int(r() % uint32_t(n));
}

// ---- a plane, or whatever it is ----
enum class Kind { None, Plane, Heli, Road, Boat };
struct Axes { V o, x, y, z; V out(const V& p) const { return o + x * p.x + y * p.y + z * p.z; } V dir(const V& p) const { return x * p.x + y * p.y + z * p.z; } V in(const V& v) const { return {rflight::dot(v, x), rflight::dot(v, y), rflight::dot(v, z)}; } };
Axes axesOf(const Entity& e) {  // as the game has it now
    Axes a;
    a.o = toSim(game::coords(e));
    const auto way = [&](float x, float y, float z) { return unit(sub(toSim(game::offset(e, x, y, z)), a.o)); };
    a.x = way(-1, 0, 0), a.y = way(0, 0, 1), a.z = way(0, 1, 0);
    return a;
}
// The rays that find its shape. Option 4: windows count as hull, or a hand would go into the cockpit.
bool lineHit(const Entity& plane, const Ped& me, const V& from, const V& to, V* at, V* n) {
    Vector3 a = toGame(from);
    const Vector3 b = toGame(to);
    for (int i = 0; i < 4; ++i) {
        alignas(16) uint64_t hit[2] = {}, end[2] = {}, nrm[2] = {}, ent[2] = {};
        const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(a, b, 2, me, 4);
        if (vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, nrm, ent, FALSE) != 2 || !(hit[0] & 0xFF)) return false;
        Vector3 p, q;
        memcpy(&p, end, sizeof p), memcpy(&q, nrm, sizeof q);
        Entity e;
        e.a = ent[0], e.b = ent[1];
        if (e == plane) return *at = toSim(p), *n = toSim(q), true;
        const V on = toSim(p), left = sub(to, on);  // another one in between: on from there
        const double l = length(left);
        if (l < .06) return false;
        a = toGame(on + left * (.05 / l));
    }
    return false;
}
bool planeRay(const Entity& plane, const Ped& me, const Axes& ax, const V& from, const V& to, Hit* h) {
    const auto cast = [&](const V& a, const V& b, Hit* q) {
        V p, n;
        if (!lineHit(plane, me, ax.out(a), ax.out(b), &p, &n)) return false;
        q->p = ax.in(sub(p, ax.o)), q->n = unit(ax.in(n));
        return true;
    };
    if (!cast(from, to, h)) return false;
    h->room = 9;
    if (std::fabs(from.x) < 8.9 || std::fabs(to.x) > .01) return true;
    // From far outside straight in: a strut, a float or an engine can be in front of the hull. What counts is the last thing
    // with air in front of it, and how much air that is.
    const V way = unit(sub(to, from));
    for (int i = 0; i < 4; ++i) {
        Hit next, back;
        if (!cast(h->p + way * .05, to, &next)) break;
        const V start = next.p + way * -.03;
        if (rflight::dot(next.n, way) >= 0 || !cast(start, h->p, &back)) break;
        const double air = length(sub(back.p, next.p));
        if (air < .25) break;
        *h = next, h->room = air;
    }
    return true;
}

// Finding the holds takes several hundred rays and some thinking: the thinking is done on a thread of its own, the rays are
// cast here, for a moment every frame while you fly up.
struct Search {
    std::atomic<int> state{0};  // 0 thinking, 1 a ray is wanted, 2 there it is, 3 done
    std::atomic<bool> dropped{false};
    V from, to, eye;
    Hit hit;
    double side = 1, k = 1, nose = 99;  // nose: how far its box reaches ahead
    int way = 1;                 // -1: facing the tail, on a hood
    bool got = false, top = false, ok = false;
    bool plain = false;          // the rays as they are, no looking behind struts
    bool cab = false;            // a car or truck: never lower than the driver's head when it's the roof
    int rays = 0, met = 0;  // met: how many of them hit it
    Holds holds;
};
V about(const V& v) { return {-v.x, v.y, -v.z}; }  // seen by someone who faces the tail
void think(std::shared_ptr<Search> s) {
    const bool back = s->way < 0;
    const Ray ray = [&](const V& from, const V& to, Hit* h) {
        if (s->dropped) return false;
        s->from = back ? about(from) : from, s->to = back ? about(to) : to, s->state.store(1, std::memory_order_release);
        for (int i = 0; s->state.load(std::memory_order_acquire) != 2; ++i) {
            if (s->dropped) return false;
            if (i < 4000) std::this_thread::yield();
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        s->state.store(0, std::memory_order_release);
        if (s->got) *h = s->hit;
        if (s->got && back) h->p = about(h->p), h->n = about(h->n);
        return s->got;
    };
    const auto onCab = [&](const V& eye, Holds* out) {
        for (const double d : {1.4, .9, 1.9}) {
            Holds q;
            if (holds(ray, eye + V{0, 0, d}, 1, s->k, true, &q) && q.o.y > eye.y + .1) return *out = q, true;
        }
        return false;
    };
    if (back) {
        const V eye = about(s->eye);
        Holds& h = s->holds;
        s->ok = holds(ray, eye, 1, s->k, true, &h);
        if (!s->ok || -h.o.z > s->nose - .45) {  // no hood, or all he found is the grille of a truck: on the roof
            Holds roof;
            if (s->cab && onCab(eye, &roof)) h = roof, s->ok = true;
            else if (holds(ray, eye + V{0, 0, 2.6}, 1, s->k, true, &roof)) h = roof, s->ok = true;
        }
        h.o = about(h.o), h.x = about(h.x), h.y = about(h.y), h.z = about(h.z);
    } else {
        s->ok = holds(ray, s->eye, s->side, s->k, s->top, &s->holds);
        Holds roof;  // a flatbed or a pickup: behind the cab he'd be down between it and the load
        if (s->cab && (!s->ok || s->holds.o.y < s->eye.y) && onCab(s->eye, &roof)) s->holds = roof, s->ok = true;
    }
    s->state.store(3, std::memory_order_release);
}
bool plainRay(const Entity& e, const Ped& me, const Axes& ax, const V& from, const V& to, Hit* h);
bool serve(Search& s, const Entity& plane, const Ped& me, double ms) {  // true: it is done
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const Axes ax = axesOf(plane);
    for (;;) {
        const int st = s.state.load(std::memory_order_acquire);
        if (st == 3) return true;
        if (std::chrono::duration<double, std::milli>(Clock::now() - start).count() > ms) return false;
        if (st != 1) { std::this_thread::yield(); continue; }
        s.got = (s.plain ? plainRay : planeRay)(plane, me, ax, s.from, s.to, &s.hit), ++s.rays, s.met += s.got;
        s.state.store(2, std::memory_order_release);
    }
}
struct Known { double k = 0; bool ok = false; Holds holds; };
std::map<std::pair<uint64_t, int>, Known> g_known;  // by model and side (slot())

// The game's particles on a plane, in its axes; until 0: as long as it burns. A burst (what isn't 0) stays where it goes off
// and the plane doesn't: set off for longer than a frame it would leave a row of puffs behind.
struct Fire { int h = 0; V at; double until = 0; uint32_t what = 0; float size = 1; };
// A plane Riptide carries: level, with a little weather; once it is blown up it goes down (rides.js, drift).
// A car brakes under you, a boat goes on; blown up they jump, spin and roll to a stop along the ground (roll()).
struct Carried {
    Entity e;
    Kind kind = Kind::Plane;
    V pos, vel, acc, low, high;   // low, high: its box, in its own axes
    double yaw = 0, pitch = 0, roll = 0, rollV = 0, v = 0, kick = 0, t = 0, dead = -1, climb = 0, side = 1, len = 10;
    double yaw0 = 0, pitch0 = 0, roll0 = 0;  // how it flew when it was taken
    V vel0;
    bool air = true, wreck = false, mine = false, owned = false, loose = false;  // owned: something else had claimed it before; loose: the game still drives it
    double course = 0, ride = 0, leanP = 0, leanR = 0, vy = 0, spin = 0, tip = 0, tipV = 0, sunk = 0;  // on the ground or the water: which way it goes, how high it sits, how it sits, up and down, turning, nodding
    int way = 1;
    Q q, q0;                      // q0: at the last look, as the game had it
    double turned = 0;            // radians, this frame
    double shake = 0;             // degrees about its nose
    double wreckAt = 0, left = 0;
    // Blown up in the air (1.21.2): the game's physics has it from then on, Riptide only looks where it is.
    bool falling = false, doubled = false, letGo = false;  // doubled: it follows its double; letGo: it blew up this frame
    int looks = 0;
    V turning, was;               // radians/s about the world's axes; its speed the frame before
    Axes at0; bool has0 = false;  // where its hull was at the last look
    double still = 0;             // s it has lain still
    std::string touched;          // what of it hit
    double dtWas = 0, gap = 0;    // gap: the most the hull was away from where you held on to it, m
    bool whole = false;           // thrown or hammered down (airmoves.inc)
    Entity foe;                   // what it was thrown at
    // Its own way through the air (1.24.0): it flies on as it did, turns, climbs and comes down again, and leans into its turns.
    double slam = 0;  // hammered out of the air: driven down up to this speed at first, and never caught again by its own lift
    V sent;           // the speed it was sent off with
    bool ours = false, lies = false; V pace; double eyed = 0;  // ours: too far off for the game to move it, so Riptide does; eyed: s it has had the game's focus
    double landing = 0, waits = 0;  // s of focus to come down with, on top of eyed; s it has waited for the ground to be there
    bool coming = false;            // on its way down: the focus stays with it to the end
    bool strayed = false;           // you went on without it: its focus is over
    Axes hull0; bool hasHull = false;  // where its hull was the frame before (keepOut)
    bool thrown = false, met = false; double metAt = 0, slow = 0;  // sent off whole: the game's physics has it, and it isn't blown up (1.24.0)
    std::vector<Entity> near_, struck; double lookedAt = -10;  // the vehicles in its way, and those it has run into
    struct Route { bool on = false; double bank = 0, climb = 0, next = 0, cruise = 0, up = 0, side = 1; } route;
    std::vector<Fire> fires;
    Axes axes() const { Axes a; a.o = pos, a.x = rot(q, {1, 0, 0}), a.y = rot(q, {0, 1, 0}), a.z = rot(q, {0, 0, 1}); return a; }
};

// The double: a second one of the same model, unseen and touching neither you nor the plane. Made as you lock on, so that it is
// there when the plane blows up.
struct Double { Entity e; uint64_t model = 0; bool out = false; double moved = 0; };  // out: it falls, and the plane follows it
Double g_double;
int g_doubleTurn = 0;  // which ride asked for it
constexpr const char* kLeft = "RIPTIDE_PLANE_DOUBLE";  // for the next copy of Riptide after a reload, which removes it

bool g_on = true, g_heatKey = false;
Stage g_stage = Stage::Off;
double g_now = 0, g_began = 0, g_t = 0;
Carried g_plane;
std::vector<Carried> g_wrecks;    // blown up and left behind
std::shared_ptr<Search> g_search;
uint64_t g_model = 0;
bool g_checked = false;           // the hold was looked at again from close by
int g_wrong = 0;                  // how often it was not where it should be
bool g_found = false, g_none = false;  // its holds are known; there are none
int g_way = 1;                    // on top of something: 1 facing its nose, -1 its tail (on a hood)
// Out of a boost he brakes hard first, or he would shoot far past it: his speed towards it, `far_` m away.
V braked(const V& v, double far_, double dt) {
    const double fast = length(v), most = 90 + far_ * 1.2;
    return fast > most ? v * ((most + (fast - most) * std::exp(-16 * dt)) / fast) : v;
}
double g_side = 1, g_k = 1, g_left = 0, g_burnt = 0, g_fuse = 0, g_after = 0, g_held = -1, g_caught = -1;
V g_eye;                          // the pilot's head, in the plane's axes
Rig g_rig;
Rider g_he;
Holds g_hold;
V g_pos, g_vel, g_fast, g_spot, g_o, g_freeV;  // you: the hips and their speed; what pushes them; where the beams go; the spot you let go of
Axes g_frame;                     // the hold's frame as you let go of something that falls: it tumbles on without you
bool g_keep = false;
bool g_free = false, g_was = true, g_burning = false, g_locked = false;
int g_blows = 3, g_asked = 0, g_hits = 0, g_lastMove = -1;
std::string g_last;
double g_shake = 0, g_retry = 0;
#ifdef KEROSENE_LAB
int g_labBlows = 0, g_labJump = 0, g_labAfter = 0, g_labX = 0, g_labY = 0, g_labPress = 0, g_labHold = 0;
bool g_labHit = false;
// What the game really shows: where hands and feet were drawn, against where they hold on.
struct Seen { double hand = 0, foot = 0, sum = 0; int n = 0; bool was[2] = {}; } g_seen;
#endif

// ---- which plane ----
bool fighter(uint64_t model) {
    static const char* const kNames[] = {"lazer", "hydra", "besra", "strikeforce", "raiju", "f16", "f22", "f35"};
    for (const char* n : kNames) if (model == util::modelKey(n)) return true;
    return false;
}
Kind kindOf(uint64_t model) {
    static std::map<uint64_t, Kind> seen;
    if (const auto it = seen.find(model); it != seen.end()) return it->second;
    Kind is = Kind::Road;
    if (fighter(model)) is = Kind::Plane;
    else if (const models::Model* m = models::find(models::VEHICLES, model)) {
        const std::string& c = m->category;
        if (c == "Planes") is = Kind::Plane;
        else if (c == "Helicopters") is = Kind::Heli;
        else if (c == "Boats") is = Kind::Boat;
        else if (c == "Motorcycles & Bicycles" || c == "Trailers & Trains") is = Kind::None;
        for (const char* a : {"buzzard", "cargobob", "crake", "maverick", "polmav", "valkyrie"})  // listed under police or military
            if (m->name == a) is = Kind::Heli;
    }
    if (is == Kind::Road && game::modelIsBoat(model)) is = Kind::Boat;
    engine::Vec3 mn, mx;
    const bool box = hitbox::bounds(model, &mn, &mx);
    const float l = box ? mx.y - mn.y : 0, w = box ? mx.x - mn.x : 0;
    if (is == Kind::Road || is == Kind::Boat) {  // big enough to stand on
        if (!box || l < (is == Kind::Boat ? 3.8f : 2.6f) || w < 1.2f) is = Kind::None;
    } else if (box && l < 4) is = Kind::None;  // the camera drones are listed with the planes
    return seen[model] = is;
}
bool lying(Kind k) { return k == Kind::Road || k == Kind::Boat; }  // on top of it, not at its side
double g_further = 0;  // m: at 2,000 mph what is 110 m off is behind you before a finger is down
bool g_again = false;  // the same press again: the log has it already
// What the ring is on. It stays there until something else is clearly more in the middle, and the next press takes just that.
struct Soft { Entity e; bool person = false; double at = -9, score[2] = {1e9, 1e9}, next = 0; Entity best[2]; int turn = 0; } g_soft;
bool g_ring = true;
double softer(const Entity& e, double score) { return g_soft.e.a && e == g_soft.e ? score * .72 - 3 : score; }
// What you look at comes first, then what is near. Aircraft are far away and fast, so for them it needn't be exact.
Entity pick(const Ped& me, Vector3 from, Vector3 aim, double* score = nullptr) {
    struct Seen_ { Entity e; double score; Kind kind; };
    std::vector<Seen_> list;
    const Vector3 at = game::coords(me);
    const V a = unit(toSim(aim));
    // The list of what is near leaves the airliners out: every vehicle there is, where ViceHook can say so.
    const std::vector<Entity> found = game::everyone(false, g_again ? 8 : 3);
    for (const Vehicle& v : found) {
        if (!v.valid()) continue;
        const V c = toSim(game::coords(v)), d = sub(c, toSim(from));
        const double l = std::max(length(d), .1), far_ = length(sub(c, toSim(at)));
        if (far_ > 280 + g_further) continue;
        const double off = std::acos(clampd(rflight::dot(d, a) / l, -1, 1)) / kD;
#ifdef KEROSENE_LAB
        if (!g_labHit)
#endif
        if (off > (far_ < 45 ? 100 : 40)) continue;  // (the widest of them, before anything else is asked)
        const Kind kind = kindOf(game::modelOf(v));
        if (kind == Kind::None || !fun::fairTarget(v) || ENTITY::IS_ENTITY_DEAD(v)) continue;
        const bool low = lying(kind);
        if (low && (far_ > (kind == Kind::Boat ? 160 : 110) + g_further || axesOf(v).y.y < .4)) continue;  // (not one on its roof)
#ifdef KEROSENE_LAB
        if (!g_labHit)
#endif
        if (off > (low ? 16 + 8 * clampd(g_further / 300, 0, 1) + 34 * clampd((22 - far_) / 14, 0, 1) : far_ < 45 ? 100 : 40)) continue;
        list.push_back({v, softer(v, far_ * .3 * 110 / (110 + g_further) + off * (low ? 5 : 3)), kind});
    }
    std::sort(list.begin(), list.end(), [](const Seen_& x, const Seen_& y) { return x.score < y.score; });
    for (size_t i = 0; i < list.size() && i < 8; ++i) {
        if (score) *score = list[i].score;
        if (!lying(list[i].kind)) return list[i].e;
        Vector3 hit, m;  // nothing solid in between
        // To its middle, or over a kerb or a parapet to its roof: a hit just short of it can be the floor under it, or a wall.
        for (const float up : {.8f, 1.7f}) {
            const Vector3 to = game::offset(list[i].e, 0, 0, up);
            if (!game::rayHit(from, to, 1, list[i].e, nullptr, &hit, &m) && !game::rayHit(toGame(toSim(at) + V{0, .4, 0}), to, 1, me, nullptr, &hit, &m)) return list[i].e;
        }
    }
    return {};
}
V headOf(const Entity& plane) {  // the pilot's head, or where it would be
    const Axes ax = axesOf(plane);
    static const int kSeat = int(util::joaat("seat_dside_f"));
    const int b = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(plane, kSeat);
    V seat, out;
    const bool has = b >= 0;
    if (has) seat = ax.in(sub(toSim(ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(plane, b)), ax.o)), out = seat + V{0, .6, -.06};
    const Ped pilot = VEHICLE::GET_PED_IN_VEHICLE_SEAT(plane, -1);
    if (pilot.valid() && game::exists(pilot)) {
        const Vector3 at = game::bone(pilot, hero::boneTag("SKEL_Head"));
        const V h = ax.in(sub(toSim(at), ax.o));
        if (game::dist(at, game::coords(pilot)) < 2.5f && (!has || length(sub(h, seat)) < 1.6)) return h;
    }
    if (has) return out;
    engine::Vec3 mn, mx;
    if (hitbox::bounds(game::modelOf(plane), &mn, &mx)) return {.3, mn.z + (mx.z - mn.z) * .5, mx.y - (mx.y - mn.y) * .22};
    return {.3, .6, 1};
}

// ---- carrying it ----
Q heading(double yawRad, double tilt, double bank) { return rflight::mul(axis({0, 1, 0}, yawRad / kD), rflight::mul(axis({0, 0, 1}, -bank), axis({1, 0, 0}, tilt))); }
void turnTo(Vector3* r, const Q& q) {  // the game's order: pitch inside roll inside turn (rotation order 2)
    const Vector3 right = toGame(rot(q, {-1, 0, 0})), ahead = toGame(rot(q, {0, 0, 1})), up = toGame(rot(q, {0, 1, 0}));
    const double pitch = std::asin(clampd(ahead.z, -1, 1));
    double bank = 0, turn = 0;
    if (std::fabs(ahead.z) < .9999998f) bank = std::atan2(-right.z, up.z), turn = std::atan2(-ahead.x, ahead.y);
    else turn = std::atan2(right.y, right.x);
    *r = v3(turnOf(pitch), turnOf(bank), turnOf(turn));
}
bool waterAt(const V& at, double* y) {
    if (at.y > 300 || !game::nativeOk(0x5D9D3FC0230C96F5ull)) return false;
    alignas(16) float w[4] = {};
    const Vector3 q = toGame(at);
    if (!WATER::GET_WATER_HEIGHT_NO_WAVES(v3(q.x, q.y, std::max(q.z, 0.f) + 3), reinterpret_cast<Any>(w)) || !std::isfinite(w[0]) || w[0] < -20.f || w[0] > 300.f) return false;
    return *y = w[0], true;
}
// The ground under its four sides: how high it is in the middle, and how it slopes (as pitch and roll, degrees).
bool groundUnder(const Carried& p, double* y, double* pitch, double* bank) {
    const V f{std::sin(p.yaw * kD), 0, std::cos(p.yaw * kD)}, l{f.z, 0, -f.x};
    const double a = p.len * .32, b = std::max(.5, (p.high.x - p.low.x) * .35);
    double h[4];
    bool ok[4];
    for (int i = 0; i < 4; ++i) {
        const V at = p.pos + (i < 2 ? f * (i ? -a : a) : l * (i == 3 ? -b : b));
        Vector3 q, n;
        ok[i] = game::rayHit(toGame(at + V{0, 1, 0}), toGame(at + V{0, -7, 0}), 1, p.e, nullptr, &q, &n);
        h[i] = q.z;
    }
    if (!(ok[0] && ok[1]) && !(ok[2] && ok[3])) return false;
    const double mid = ok[0] && ok[1] ? (h[0] + h[1]) / 2 : (h[2] + h[3]) / 2;
    *y = mid;
    *pitch = ok[0] && ok[1] ? clampd(std::atan2(h[0] - h[1], 2 * a) / kD, -35, 35) : 0;
    *bank = ok[2] && ok[3] ? clampd(std::atan2(h[3] - h[2], 2 * b) / kD, -30, 30) : 0;
    return true;
}
void sit(Carried& p) {  // how it stands on the ground or lies in the water as it is taken: it stays like that
    double y, a, b;
    p.course = p.v > 1 ? std::atan2(p.vel.x, p.vel.z) : p.yaw * kD, p.v = std::hypot(p.vel.x, p.vel.z), p.vy = 0;
    if (p.kind == Kind::Boat) {
        if (waterAt(p.pos, &y) && std::fabs(p.pos.y - y) < 4) { p.ride = p.pos.y - y, p.leanP = p.pitch, p.leanR = p.roll; return; }
        p.kind = Kind::Road;  // on a trailer, on the beach
    }
    p.ride = -p.low.y;
    if (groundUnder(p, &y, &a, &b) && p.pos.y - y < p.ride + .6) p.ride = p.pos.y - y, p.leanP = p.pitch - a, p.leanR = p.roll - b;
    else p.vy = p.vel.y;  // it's in the air
}
void dropWreck(const Entity& e);
void read(Carried& p, const Entity& e) {  // where it is and how it moves, from the game (p.e, or its double)
    const Axes a = axesOf(e);
    p.pos = a.o, p.vel = p.vel0 = toSim(vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE));
    if (!(length(p.vel) < 400)) p.vel = p.vel0 = {};
    p.v = length(p.vel);
    p.yaw = p.yaw0 = std::atan2(a.z.x, a.z.z) / kD, p.pitch0 = std::asin(clampd(a.z.y, -1, 1)) / kD;
    const V up = rot(conj(rflight::mul(axis({0, 1, 0}, p.yaw), axis({1, 0, 0}, -p.pitch0))), a.y);
    p.roll0 = std::atan2(up.x, up.y) / kD;  // rolled by -roll about the nose
    p.pitch = p.pitch0, p.roll = p.roll0, p.q = rflight::cols(a.x, a.y, a.z);
}
void take(Carried& p, const Entity& e, double side) {
    p = Carried{};
    dropWreck(e);
    p.e = e, p.side = side, p.kind = kindOf(game::modelOf(e)), p.way = g_way;
    read(p, e);
    engine::Vec3 mn, mx;
    if (hitbox::bounds(game::modelOf(e), &mn, &mx)) p.low = {-mx.x, mn.z, mn.y}, p.high = {-mn.x, mx.z, mx.y}, p.len = mx.y - mn.y;
    p.air = p.v > 20 && !VEHICLE::IS_VEHICLE_ON_ALL_WHEELS(e);
    if (p.kind == Kind::Heli || (p.kind == Kind::Plane && !p.air && !VEHICLE::IS_VEHICLE_ON_ALL_WHEELS(e))) {  // a helicopter can hang still in the air, and a plane can be slow
        Vector3 h, n;
        double w;
        const V belly = p.pos + V{0, p.low.y - 1.2, 0};
        p.air = !game::rayHit(toGame(p.pos), toGame(belly), 1, e, nullptr, &h, &n) && !(waterAt(p.pos, &w) && belly.y < w);
        if (!p.air) p.v = 0, p.vel = p.vel0 = {};
    }
    // What drives goes on driving until you land on it: nobody notices a hand's breadth on the way in.
    if (lying(p.kind)) p.air = false, p.loose = true;
    p.owned = ENTITY::IS_ENTITY_A_MISSION_ENTITY(e);
    if (!p.owned) ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    p.mine = true;
}
void place(const Carried& p) {
    if (p.wreck || p.loose || (p.falling && !p.doubled) || !game::exists(p.e)) return;
    Vector3 r;
    turnTo(&r, p.q);
    ENTITY::FREEZE_ENTITY_POSITION(p.e, TRUE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p.e, toGame(p.pos), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(p.e, r, 2, FALSE);
}
void setFree(const Entity& e, const V& speed, const V& turning) {  // the game's physics has it, with this speed
    ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
    ENTITY::SET_ENTITY_DYNAMIC(e, TRUE), PHYSICS::ACTIVATE_PHYSICS(e);
    ENTITY::SET_ENTITY_VELOCITY(e, toGame(speed)), ENTITY::SET_ENTITY_ANGULAR_VELOCITY(e, toGame(turning));
}
void noteDouble() { SetEnvironmentVariableA(kLeft, g_double.model ? util::fmt("%llx:%llx", (unsigned long long)g_double.e.a, (unsigned long long)g_double.e.b).c_str() : nullptr); }
void dropDouble() {
    ++g_doubleTurn;
    if (g_double.model && game::exists(g_double.e)) game::deleteEntity(g_double.e);
    const bool was = g_double.model != 0;
    g_double = Double{};
    if (was) noteDouble();
}
void makeDouble(uint64_t model, const V& at) {
    dropDouble();
    const int turn = g_doubleTurn;
    const Vector3 there = toGame(at + V{0, 150, 0});  // out of sight until it is unseen
    jobs::post("Falling plane", [model, there, turn] {
        if (turn != g_doubleTurn) return;
        Vehicle v;
        if (!game::createHelperVehicle(model, there, 0, &v) || !game::exists(v)) return util::log("plane ride: no double of it: it will be followed by eye");
        ENTITY::SET_ENTITY_VISIBLE(v, FALSE);
        ENTITY::SET_ENTITY_COLLISION(v, FALSE, FALSE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(v, TRUE);
        if (turn != g_doubleTurn) return (void)game::deleteEntity(v);
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(v, TRUE, TRUE);
        g_double.e = v, g_double.model = model, g_double.out = false;
        noteDouble();
    });
}
void apart(const Ped& me, const Carried& p) {  // the double goes through you and through the plane
    if (!p.doubled) return;
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(g_double.e, me, FALSE), ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(g_double.e, p.e, FALSE);
}
// The end of the frame it blew up in: from here on the game moves it, or its double.
void begin(const Ped& me, Carried& p) {
    p.letGo = false, p.looks = 0, p.was = p.vel;
    p.doubled = g_double.model == game::modelOf(p.e) && game::exists(g_double.e);
    if (!p.doubled) return setFree(p.e, p.vel, p.turning), util::log("plane ride: it has no double, so it is followed by eye");
    const Entity d = g_double.e;
    Vector3 r;
    turnTo(&r, p.q);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(d, toGame(p.pos), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(d, r, 2, FALSE);
    // The plane you see is only shown now: what it runs into, the double feels.
    ENTITY::SET_ENTITY_COLLISION(p.e, FALSE, TRUE, FALSE), ENTITY::SET_ENTITY_COLLISION(d, TRUE, TRUE, FALSE);
    apart(me, p);
    VEHICLE::SET_VEHICLE_ENGINE_ON(d, FALSE, TRUE, TRUE);
    VEHICLE::EXPLODE_VEHICLE(d, FALSE, TRUE, Entity{});  // unheard and unseen: it has to be a wreck too, or it would glide
    ENTITY::SET_ENTITY_VISIBLE(d, FALSE);
    setFree(d, p.vel, p.turning);
    g_double.out = true;
}
void handOver(Carried& p) {  // you're off it: the plane itself goes on from where its double is, as fast, turning as fast
    if (!p.doubled) return;
    p.doubled = false;
    if (game::exists(p.e)) {
        place(p);
        Vector3 r;
        turnTo(&r, p.q);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p.e, toGame(p.pos), FALSE, FALSE, FALSE, 0.f), ENTITY::SET_ENTITY_ROTATION(p.e, r, 2, FALSE);
        ENTITY::SET_ENTITY_COLLISION(p.e, TRUE, TRUE, FALSE);
        setFree(p.e, p.vel, p.turning);
    }
    p.looks = 0, p.was = p.vel;
    dropDouble();
}
// What is thrown dents and breaks as the game has it, but its tank and engine don't go up by themselves at these speeds.
void tough(const Entity& e, bool on) {
    VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_DAMAGE(e, on), VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_FIRES(e, on), VEHICLE::SET_DISABLE_VEHICLE_ENGINE_FIRES(e, on);
}
void letFly(Carried& p) {  // the game has it back
    if (!p.mine || !game::exists(p.e)) return;
    if (p.thrown) tough(p.e, false);
    p.mine = false;
    if (!p.falling) ENTITY::FREEZE_ENTITY_POSITION(p.e, FALSE), ENTITY::SET_ENTITY_VELOCITY(p.e, toGame(p.vel));
    if (p.owned) return;  // yours, or a mission's: it stays theirs
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p.e, FALSE, TRUE);
    Entity e = p.e;
    ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&e));
}
bool g_wet = false;  // what worldHit met last was water
Entity g_rides, g_other;  // the plane you are on or watch falling, and its double: no world ray stops at them
#ifdef KEROSENE_LAB
double g_ownSaid = 0;
bool g_nameIt = false;
#endif
bool worldHit(const Entity& but, const V& from, const V& to, V* at, V* n) {
    Vector3 h, m;
    // Not loose things (16): the blast throws the plane's own pieces ahead of it.
    // Nor the plane itself, its double or any other vehicle: a big plane's inside can answer such a ray too.
    // An airliner has parts that are things of their own and fall along with it: what moves or hangs on something isn't ground.
    bool hit = false;
    V a = from;
    for (int i = 0; i < 6; ++i) {
        Entity e;
        if (!game::rayHit(toGame(a), toGame(to), 1, but, &e, &h, &m)) break;
        const V on = toSim(h);
        const bool own = e.a && (e == g_rides || e == g_other || (game::exists(e) && (ENTITY::IS_ENTITY_A_VEHICLE(e) ||
                                 (ENTITY::GET_ENTITY_TYPE(e) == 3 && (ENTITY::IS_ENTITY_ATTACHED(e) || ENTITY::GET_ENTITY_SPEED(e) > 3)))));
#ifdef KEROSENE_LAB
        if (own && g_now > g_ownSaid) g_ownSaid = g_now + 1, util::log("lab: a world ray met %s, %.1f m from its start: passed", e == g_rides ? "the plane you see" : e == g_other ? "the double" : "a vehicle", length(sub(on, from)));
#endif
#ifdef KEROSENE_LAB
        if (!own && g_nameIt) util::log("lab: that ray met %llX:%llX, exists %d, type %d, model %llX, at %.1f of %.1f m, facing %.2f %.2f %.2f", (unsigned long long)e.a, (unsigned long long)e.b, int(game::exists(e)),
                                        game::exists(e) ? ENTITY::GET_ENTITY_TYPE(e) : -1, (unsigned long long)(game::exists(e) ? game::modelOf(e) : 0), length(sub(on, from)), length(sub(to, from)), m.x, m.y, m.z);
#endif
        if (!own) { hit = true, *at = on, *n = toSim(m); break; }
        const V left = sub(to, on);
        const double l = length(left);
        if (l < .06) break;
        a = on + left * (.05 / l);
    }
    g_wet = false;
    double w;  // Rays go through water.
    if (from.y > to.y && waterAt(to, &w) && to.y < w && from.y > w - 6 && (!hit || at->y < w)) *at = from + sub(to, from) * clampd((from.y - w) / (from.y - to.y), 0, 1), *n = {0, 1, 0}, g_wet = true;
    return hit || g_wet;
}

// Falling or thrown, and taken again before it was down: only the new hold on it counts.
void dropWreck(const Entity& e) {
    for (size_t i = 0; i < g_wrecks.size();) {
        if (!(g_wrecks[i].e == e)) { ++i; continue; }
        for (Fire& f : g_wrecks[i].fires) if (f.h > 0) pfx::release(f.h);
        if (g_wrecks[i].thrown && game::exists(e)) tough(e, false);
        g_wrecks.erase(g_wrecks.begin() + i);
    }
}

// ---- what is seen and heard of it: the game's own particles, glass and blasts ----
namespace fx {
const uint32_t kGlass = util::joaat("weap_bul_entry_glass_sg"), kShards = util::joaat("ent_dst_glass_gen"), kMetal = util::joaat("weap_bul_entry_metal_sg"), kTorn = util::joaat("ent_brk_metal");  // bursts
const uint32_t kScrape = util::joaat("ent_amb_scrape_sparks_loop"), kSmoke = util::joaat("veh_engine_smoke_heli"), kFire = util::joaat("ent_amb_fire_bonfire");  // these go on
const uint32_t kSplash = util::joaat("water_splash_plane_in");
}  // namespace fx
void start(Carried& p, uint32_t what, const V& at, float size, double secs = 0) {
    p.fires.push_back({pfx::start(what, toGame(p.axes().out(at)), size), at, secs > 0 ? p.t + secs : 0});
}
void burst(Carried& p, uint32_t what, const V& at, float size) { p.fires.push_back({0, at, p.t, what, size}); }
// Its engines, and the spot that was hit: that is where it burns.
void light(Carried& p, const V& spot) {
    std::vector<V> at{spot};
    const Axes ax = axesOf(p.e);
    for (const char* n : {"engine", "engine_l", "engine_r"}) {
        const int b = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p.e, int(util::joaat(n)));
        if (b < 0) continue;
        const V q = ax.in(sub(toSim(ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p.e, b)), ax.o));
        if (length(q) < p.len) at.push_back(q);
    }
    if (at.size() > 3) at.resize(3);
    const float big = float(clampd(p.len / 14, .7, 2.2));
    for (size_t i = 0; i < at.size(); ++i) {
        start(p, fx::kFire, at[i], big * 1.2f), start(p, fx::kSmoke, at[i], big * 2.4f);
    }
}
void burnOn(Carried& p) {
    const Axes ax = p.axes();
    p.fires.erase(std::remove_if(p.fires.begin(), p.fires.end(), [&](const Fire& f) { return f.what && p.t > f.until; }), p.fires.end());
    for (Fire& f : p.fires) {
        if (f.what) { pfx::once(f.what, toGame(ax.out(f.at)), f.size); continue; }
        if (f.h <= 0) continue;
        if (f.until > 0 && p.t > f.until) pfx::release(f.h), f.h = 0;
        else GRAPHICS::SET_PARTICLE_FX_LOOPED_OFFSETS(f.h, toGame(ax.out(f.at)), Vector3{});
    }
}
void putOut(Carried& p) {
    for (Fire& f : p.fires) if (f.h > 0) pfx::release(f.h);
    p.fires.clear();
}
void breakWindow(const Entity& plane, bool left, bool front) {  // the pilot's side window, or the windshield, on those that have one
    const int i = front ? 6 : left ? 0 : 1;
    if (game::exists(plane) && VEHICLE::IS_VEHICLE_WINDOW_INTACT(plane, i)) VEHICLE::REMOVE_VEHICLE_WINDOW(plane, i);
}
void rumble(double k, int ms) {
    if (game::nativeOk(0xECA72F2AB74C7793ull)) PAD::SET_CONTROL_SHAKE(0, ms, int(clampd(k, 0, 1) * 255));
}
void blowUp(Carried& p, const V& spot) {
    if (p.dead >= 0) return;
    p.dead = p.t;
    const V at = p.axes().out(spot);
    if (lying(p.kind)) {  // it jumps, and what speed it has left throws it round
        const double heavy = clampd(p.len / 4.6, .8, 2.4);
        p.vy = std::max(p.vy, 0.) + (p.kind == Kind::Boat ? 2.4 : 3.6) / heavy, p.tipV += (p.way < 0 ? 95 : -80) / heavy, p.spin = (roll(2) ? 1 : -1) * (12 + roll(26)) / heavy;
    }
    if (p.air && !lying(p.kind)) {  // the game's own fall: it gets its speed and its turning, and nothing after that
        p.falling = p.letGo = true, p.looks = 0, p.was = p.vel;
        VEHICLE::SET_VEHICLE_ENGINE_ON(p.e, FALSE, TRUE, TRUE);
    }
    VEHICLE::EXPLODE_VEHICLE(p.e, TRUE, FALSE, Entity{});
    FIRE::ADD_EXPLOSION(toGame(at), 7, 1.f, TRUE, FALSE, 0.f);
    V ground, up;
    const bool below = worldHit(p.e, p.pos, p.pos + V{0, -3000, 0}, &ground, &up);
    light(p, spot);
    for (const uint32_t what : {fx::kTorn, fx::kGlass, fx::kMetal}) burst(p, what, spot, 4.f);
    flightsound::playAt(flightsound::Blast, toGame(at), 1.f);
    util::log("plane ride: it blows up, %.0f m/s, turning %.0f degrees/s, %.0f m long, %.0f m up%s", p.v, length(p.turning) / kD, p.len, below ? p.pos.y - ground.y : -1., p.air ? "" : p.kind == Kind::Boat ? ", on the water" : ", on the ground");
}
void crash(Carried& p, const V& at, const V& n) {
    if (p.falling) util::log("plane ride: it fell for %.1f s and hits at %.0f m/s; the hull was %.2f m off your hands at most (%s)", p.t - p.dead, length(p.was), p.gap, p.touched.c_str());
    handOver(p);
    if (p.whole && game::exists(p.e)) p.whole = false, VEHICLE::EXPLODE_VEHICLE(p.e, TRUE, FALSE, Entity{});
    p.wreck = true, p.wreckAt = g_now;
    const bool ground = n.y > .6;
    FIRE::ADD_EXPLOSION(toGame(at), 7, 1.f, TRUE, FALSE, .6f);
    FIRE::ADD_EXPLOSION(toGame(at + V{0, 1.5, 0}), 2, 1.f, FALSE, FALSE, 0.f);
    if (g_wet) for (const float side : {0.f, 3.f, -3.f}) pfx::once(fx::kSplash, toGame(at + V{side, 0, side * .5}), 3.f);
    else if (ground) flightfx::hit(toGame(at), toGame(n), 1.f, true, g_now);
    flightsound::playAt(flightsound::Blast, toGame(at), 1.f, .88f), flightsound::playAt(flightsound::Wall, toGame(at), 1.f, .7f);
    putOut(p);
    // The wreck slides on with what is left of its speed, along what it hit.
    if (!p.falling) p.vel = (sub(p.vel, n * std::min(0., rflight::dot(p.vel, n)))) * .3;  // (one that fell goes on as the game has it)
    letFly(p);
    util::log("plane ride: it hits the %s", g_wet ? "water" : ground ? "ground" : "side of something");
}
Entity g_apart;  // you and what falls don't push each other
double g_apartUntil = 0;
// One frame of the game's own fall: where it is now, whether it has hit something, and where it will be when this frame is drawn.
// dt: since the last look. False: it has hit (`at`, `n`).
bool fall(Carried& p, double dt, V* at, V* n) {
    const Q qWas = p.q0;
    const Entity body = p.doubled ? g_double.e : p.e;
    const V expected = p.was + V{0, -9.8 * dt, 0}, before = p.was, acc = p.acc;
    const double t = p.t;
    p.t += dt;
    read(p, body);
    g_apart = p.e, g_apartUntil = g_now + 2;
    g_rides = p.e, g_other = p.doubled ? g_double.e : Entity{};
    if (p.looks < 3 && length(p.vel) < length(p.was) * .5) {  // let go of this very frame: the speed it had hasn't reached it yet
        ENTITY::SET_ENTITY_VELOCITY(body, toGame(p.was));
        p.vel = p.was, p.v = length(p.vel);
    }
    if (p.looks > 0 && dt > 1e-4) {  // how it turns, from the last two looks
        Q d = rflight::mul(p.q, conj(qWas));
        if (d.w < 0) d = {-d.x, -d.y, -d.z, -d.w};
        const double s = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), a = 2 * std::atan2(s, d.w);
        const V w = s > 1e-9 ? V{d.x, d.y, d.z} * (a / s / dt) : V{};
        p.turning = p.turning + sub(w, p.turning) * .6;
        V pull = sub(p.vel, before) * (1 / dt);
        if (const double l = length(pull); l > 45) pull = pull * (45 / l);
        p.acc = acc + sub(pull, acc) * (1 - std::exp(-12 * dt));
    }
    p.q0 = p.q;
    // --- has it hit? Its hull does, not the box round it: nose, tail, belly, back and half the wings, from where each of
    // them was at the last look to where it is now. The game keeps it out of the ground, so a little further than that.
    const Axes a = p.axes();
    g_wet = false;
    bool met = false;
    if (t - p.dead > .12) {
        static const char* const kPart[] = {"nose", "tail", "belly", "front belly", "rear belly", "back", "left wing", "right wing"};
        const V m = (p.high + p.low) * .5;
        const V hull[] = {{m.x, m.y, p.high.z * .96}, {m.x, m.y, p.low.z * .96}, {m.x, p.low.y * .8, m.z}, {m.x, p.low.y * .7, p.high.z * .6}, {m.x, p.low.y * .7, p.low.z * .6},
                          {m.x, m.y + (p.high.y - m.y) * .5, m.z}, {p.high.x * .5, m.y, m.z}, {p.low.x * .5, m.y, m.z}};
        // A drop in speed says nothing: the blast alone takes some, and its own torn-off parts bump into it.
        const bool bumped = ENTITY::HAS_ENTITY_COLLIDED_WITH_ANYTHING(body);
        const double more = bumped ? 1 : .3;
        double w;
        for (int k = 0; k < 8 && !met; ++k) {
            const V& q = hull[k];
            const V now = a.out(q), from = p.has0 ? p.at0.out(q) : now;
            const V way = length(sub(now, from)) > .05 ? unit(sub(now, from)) : V{0, -1, 0};
            if (waterAt(now, &w) && now.y < w && now.y > w - 30) { *at = {now.x, w, now.z}, *n = {0, 1, 0}, met = g_wet = true; }
            else if ((p.has0 && worldHit(body, from, now + way * more, at, n)) || (bumped && worldHit(body, now + V{0, .5, 0}, now + V{0, -more, 0}, at, n))) met = true;
#ifdef KEROSENE_LAB
            if (met) { V x, y; const bool wet = g_wet; g_nameIt = true, worldHit(body, from, now + way * more, &x, &y), worldHit(body, now + V{0, .5, 0}, now + V{0, -more, 0}, &x, &y), g_nameIt = false, g_wet = wet; }
#endif
            if (met) p.touched = util::fmt("%s, %s, facing up %.2f, speed %.0f to %.0f m/s", kPart[k], bumped ? "touching" : "no touch felt", n->y, length(before), length(p.vel));
        }
        p.still = length(p.vel) < 1.5 && length(p.turning) < .5 ? p.still + dt : 0;
    }
    p.at0 = a, p.has0 = true;
    ++p.looks;
    if (met) return false;
    p.was = p.vel;
    if (p.doubled) return true;  // the plane, you and the camera go exactly there now
    // --- a free vehicle moves on by its speed times this frame's time before it is drawn
    const double ahead = clampd(MISC::GET_FRAME_TIME(), 0, .06);
    p.pos = p.pos + p.vel * ahead;
    if (const double l = length(p.turning); l > 1e-3) p.q = rflight::mul(axis(p.turning * (1 / l), l * ahead / kD), p.q);
    return true;
}
// The same for what stands on the ground or lies in the water: it follows the road up and down, and falls where there is none.
bool roll(Carried& p, double dt) {
    p.t += dt;
    if (p.loose) return p.pos = p.pos + p.vel * dt, true;
    const V was = p.vel;
    const double y0 = p.pos.y, yaw = p.yaw;
    const bool boat = p.kind == Kind::Boat, dead = p.dead >= 0;
    p.kick *= std::exp(-6 * dt);
    const V way{std::sin(p.course), 0, std::cos(p.course)};
    double brake = 0;
    if (p.v > .01) {
        // what is in the way
        const double half = p.len * .48, seeing = boat && !dead ? half + p.v * 2.6 + 3 : half + p.v * dt * 1.5 + .2;
        Vector3 h, n;
        const V from = p.pos + V{0, boat ? 1. : .25, 0};
        const bool met = game::rayHit(toGame(from), toGame(from + way * seeing), 1 | 2, p.e, nullptr, &h, &n) && std::fabs(n.z) < .6f;
        const double room = met ? length(sub(toSim(h), from)) - half : 99;
        double w;
        if (room < p.v * dt * 1.5 + .2 || (boat && !waterAt(p.pos + way * half, &w))) {
            if (p.v > 5) {
                p.kick = 1, p.tipV -= std::min(p.v, 25.) * 5;
                flightsound::playAt(flightsound::Crash, toGame(p.pos + way * half), 1.f, .9f), flightsound::playAt(flightsound::Wall, toGame(p.pos + way * half), .5f, 1.1f);
                util::log("plane ride: it runs into something at %.0f m/s", p.v);
            }
            p.v = 0;
        } else if (dead) brake = boat ? 5 : 8;
        else if (!boat) brake = p.t > .2 ? 8 : 0;  // someone has just landed on it
        else if (met) brake = p.v * p.v / (2 * std::max(1., room - 1.5));
        p.v = std::max(0., p.v - brake * dt);
    }
    if (dead) p.yaw += p.spin * clampd(p.v / 9, p.vy != 0 ? .5 : 0, 1.6) * dt;
    p.pos = p.pos + way * (p.v * dt);
    // --- up and down
    double y = 0, a = 0, b = 0, to = p.pos.y;
    bool under;
    if (boat) {
        under = waterAt(p.pos, &y);
        const double calm = std::exp(-p.t * .7), s = std::min(1., p.t / 2);
        if (dead && p.t - p.dead > 5) p.sunk += .5 * dt;
        a = p.leanP * calm + s * (1.3 * std::sin(p.t * 1.7) + p.v * .06) + std::min(p.sunk * 7, 24.), b = p.leanR * calm + s * 2.2 * std::sin(p.t * 1.25 + .6);
        to = y + p.ride + s * .07 * std::sin(p.t * 1.5 + 2) - p.sunk;
    } else {
        under = groundUnder(p, &y, &a, &b), to = y + p.ride, a += p.leanP, b += p.leanR;
    }
    if (!under) to = p.pos.y - 50;
    if (p.vy > .05 || p.pos.y > to + (boat ? .6 : .14)) {
        p.vy -= 12.5 * dt, p.pos.y += p.vy * dt;
        if (p.pos.y <= to) {
            p.pos.y = to;
            if (p.vy < -2.4) p.tipV += p.vy * 7, p.kick = std::max(p.kick, .7), flightsound::playAt(flightsound::Crash, toGame(p.pos), .6f);
            p.vy = p.vy < -2.4 ? p.vy * -.2 : 0;
        }
    } else {
        p.vy = 0, p.pos.y += (to - p.pos.y) * (1 - std::exp(-(boat ? 6 : 22) * dt));
        const double k = 1 - std::exp(-(boat ? 5 : 14) * dt);
        p.pitch += (a - p.pitch) * k, p.roll += (b - p.roll) * k;
    }
    // it nods on its springs: under the brakes, under you, under your fists
    const double w = 6.2832 * (boat ? 1.1 : 1.8), dive = dead || boat ? 0 : brake * -.28;
    p.tipV += (w * w * (dive - p.tip) - 2 * .27 * w * p.tipV) * dt, p.tip = clampd(p.tip + p.tipV * dt, -16, 16);
    p.turned += (p.yaw - yaw) * kD;
    p.vel = way * p.v, p.vel.y = dt > 0 ? (p.pos.y - y0) / dt : 0;
    if (dt > 0) p.acc = p.acc + sub(sub(p.vel, was) * (1 / dt), p.acc) * (1 - std::exp(-12 * dt));
    const double shake = p.kick * .9 * std::sin(p.t * 24);
    p.q = rflight::mul(axis({0, 1, 0}, p.yaw), rflight::mul(axis({1, 0, 0}, -(p.pitch + p.tip)), axis({0, 0, 1}, -(p.roll + shake))));
    return true;
}
// Where a plane or a helicopter goes next, as its pilot would: first on with what it was doing, then one leg after another.
void navigate(Carried& p, double dt) {
    Carried::Route& r = p.route;
    const bool heli = p.kind == Kind::Heli, big = p.len > 24, quick = !heli && !big && p.v > 85;
    if (!r.on) {
        r.on = true, r.bank = clampd(p.roll0, -45, 45), r.climb = r.up = clampd(p.vel0.y, -12, 18), r.cruise = heli ? std::max(p.v, 20.) : std::max(p.v, big ? 70. : 48.);
        r.side = std::fabs(r.bank) > 4 ? sgn(r.bank) : ::planeride::roll(2) ? 1 : -1, r.next = p.t + 2.2 + ::planeride::roll(20) * .1;
        if (std::fabs(r.bank) < 6) r.bank = 0;
    }
    if (p.t > r.next) {
        const double u = ::planeride::roll(1000) * .001, w = ::planeride::roll(1000) * .001;
        const bool straight = std::fabs(r.bank) > 6 && ::planeride::roll(4) == 0;
        if (::planeride::roll(3)) r.side = -r.side;
        r.bank = straight ? 0 : r.side * (big ? 12 + 12 * u : heli ? 12 + 14 * u : quick ? 30 + 32 * u : 18 + 24 * u);
        r.climb = (w - .42) * (big ? 9 : heli ? 8 : quick ? 26 : 13);
        r.next = p.t + (straight ? 1.6 : big ? 6 : heli ? 4 : quick ? 2.6 : 3.6) + 3.4 * w;
    }
    const double slow = big ? .55 : heli ? 1.1 : quick ? 1.7 : 1;  // how readily it rolls
    const double want = (r.bank - p.roll) * 1.5 * slow - p.rollV * 1.1;
    p.rollV = clampd(p.rollV + want * 2.4 * dt, big ? -14 : -70 * slow, big ? 14 : 70 * slow), p.roll += p.rollV * dt;
    r.up += (r.climb - r.up) * (1 - std::exp(-.5 * slow * dt)), p.v += clampd(r.cruise - r.up * .5 - p.v, -4, heli ? 5. : 3.) * dt;
    const double lean = clampd(p.roll, -70, 70) * kD, pull = std::tan(lean);
    p.yaw += clampd(9.81 * pull / std::max(p.v, 12.), -.8, .8) / kD * dt;  // as fast as it leans: nothing slides
    const double climbing = std::atan2(r.up + p.climb, std::max(p.v, 14.)) / kD, nose = heli ? -4 - .12 * p.v + climbing * .25 : climbing + 1.2 + 3 * (1 / std::cos(lean) - 1);
    p.pitch += (nose - p.pitch) * (1 - std::exp(-1.6 * dt));
}
// One step of the way, as in the app. False: it is a wreck now, or gone.
bool drift(Carried& p, double dt) {
    if (p.wreck) return false;
    if (lying(p.kind)) return roll(p, dt);
    if (p.falling) {  // the rest of the frame it blew up in; from the next one on fall() looks where it is
        if (p.letGo) p.t += dt, p.pos = p.pos + p.vel * dt;
        return true;
    }
    const Q q0 = p.q;
    const bool heli = p.kind == Kind::Heli;
    p.t += dt;
    const V was = p.vel;
    const double t = p.t, yaw = p.yaw, in = rfight::ease(t / 1.6), out = 1 - in;
    p.kick *= std::exp(-6 * dt);
    if (p.dead < 0 && p.air) {
        navigate(p, dt);
        p.shake = p.kick * 3.2 * p.side * std::sin(t * 24) + in * (.7 * std::sin(t * 2.3) + .35 * std::sin(t * 5.1));  // its engines, the air, and he on it
    } else if (p.dead < 0) {
        const double s = p.air ? in : 0;
        p.roll = s * (7 * std::sin(t * .62) + 1.6 * std::sin(t * 2.3)) + p.roll0 * (p.air ? out : 1) + p.kick * 3.2 * p.side * std::sin(t * 24) * (p.air ? 1 : .15);
        p.pitch = s * (1.4 * std::sin(t * .9 + 1) + .5 * std::sin(t * 3.1)) + p.pitch0 * (p.air ? out : 1);
        if (p.air) p.yaw += p.roll * .1 * dt;
    } else if (p.air && heli) {  // its tail rotor is gone: it goes round and round and comes down
        const double fall = std::min(1., (t - p.dead) / 1.8);
        p.roll += (p.side * -13 * fall + 7 * fall * std::sin(t * 2.3) - p.roll) * dt * 1.6, p.pitch += (-11 * fall - p.pitch) * dt * 1.2;
        p.v = std::max(p.v - 6 * dt, std::min(p.v, 9.)), p.yaw += p.side * 72 * fall * dt, p.vy = std::max(p.vy - 7.5 * fall * dt, -24.);
    } else if (p.air) {
        const double fall = std::min(1., (t - p.dead) / 3.2);
        p.rollV += (p.side * -34 * fall - p.rollV) * dt * 1.4, p.roll += p.rollV * dt, p.pitch += (-34 - p.pitch) * dt * .42;
        p.v = std::max(p.v - 9 * dt, std::min(p.v, 38.)), p.yaw += p.side * 4 * fall * dt;
    } else p.v = std::max(0., p.v - 14 * dt);
    p.turned += (p.yaw - yaw) * kD;
    const double y = p.yaw * kD, x = (p.dead >= 0 ? p.pitch : p.pitch * .2) * kD;
    V to = V{std::sin(y) * std::cos(x), p.air ? std::sin(x) : 0, std::cos(y) * std::cos(x)} * p.v;
    if (heli && p.air && p.dead >= 0) to = V{std::sin(p.course) * p.v, p.vy, std::cos(p.course) * p.v};
    if (p.dead < 0 && p.air) to = {std::sin(y) * p.v, p.route.up, std::cos(y) * p.v};
    if (p.dead < 0) to = to * in + p.vel0 * out, to.y += p.climb, p.course = std::atan2(to.x, to.z), p.vy = to.y;
    p.vel = to, p.pos = p.pos + p.vel * dt;
    if (dt > 0) p.acc = p.acc + sub(sub(p.vel, was) * (1 / dt), p.acc) * (1 - std::exp(-12 * dt));
    if (p.dead >= 0) p.shake = 0;
    p.q = rflight::mul(axis({0, 1, 0}, p.yaw), rflight::mul(axis({1, 0, 0}, -p.pitch), axis({0, 0, 1}, -(p.roll + p.shake))));
    if (dt > 1e-4) {  // how it turns, for the moment the game gets it back
        Q d = rflight::mul(p.q, conj(q0));
        if (d.w < 0) d = {-d.x, -d.y, -d.z, -d.w};
        p.turning = p.turning + sub(V{d.x, d.y, d.z} * (2 / dt), p.turning) * (1 - std::exp(-10 * dt));
        if (const double l = length(p.turning); l > 1.5) p.turning = p.turning * (1.5 / l);
    }
    return true;
}
// What is ahead of it: it climbs over the city, and a burning one ends there. False: it has crashed.
bool lookOut(Carried& p, double dt, bool spare = false) {  // spare: he is on his way to it: it isn't to blow up before he is there
    if (p.wreck || !p.air) return !p.wreck;
    V at, n;
    const Axes ax = p.axes();
    const double half = p.high.z > 1 ? p.high.z : p.len * .5;
    const V nose = p.pos + ax.z * (half * .7), step = p.vel * std::max(dt, 1. / 60), under = V{0, std::min(-.8, p.low.y * .7), 0};
    const V along = unit(p.vel);
    if (worldHit(p.e, p.pos, nose + step + along * (half * .3), &at, &n) || worldHit(p.e, p.pos, p.pos + step + under, &at, &n)) {
        if (!spare) {
            crash(p, at, n);
            return false;
        }
        p.climb = std::max(p.climb, 14.);
        return true;
    }
    if (p.dead >= 0) return true;
    double up = 0;
    const bool heli = p.kind == Kind::Heli;
    if (p.route.on && length(p.vel) > 8 && worldHit(p.e, p.pos, p.pos + p.vel * 4., &at, &n) && n.y < .7) {  // a tower, a hill: round it, on the side with more room
        double room[2];
        for (int i = 0; i < 2; ++i) { V q, m; const V to = rot(axis({0, 1, 0}, i ? -40 : 40), p.vel) * 4.5; room[i] = worldHit(p.e, p.pos, p.pos + to, &q, &m) ? length(sub(q, p.pos)) : 1e4; }
        p.route.side = room[0] >= room[1] ? 1 : -1, p.route.bank = p.route.side * (p.len > 24 ? 28 : 46), p.route.next = std::max(p.route.next, p.t + 1.2);
    }
    if (worldHit(p.e, p.pos, p.pos + p.vel * 4.5 + V{0, heli ? -7. : -25., 0}, &at, &n)) up = heli ? 13 : 24;
    else if (worldHit(p.e, p.pos, p.pos + V{0, heli ? -14. : -70., 0}, &at, &n)) up = heli ? 5 : 9;
    p.climb += (up - p.climb) * (1 - std::exp(-1.1 * dt));
    return true;
}

// ---- you ----
int slot() { return lying(g_plane.kind) ? g_way > 0 ? 3 : 4 : int(g_side); }  // which of a model's holds
void drop() {  // the search isn't wanted any more
    if (g_search) g_search->dropped = true, g_search.reset();
}
void leave() {  // you're off it: a burning one goes down by itself, a whole one flies on
    if (g_plane.mine) {
        handOver(g_plane);
        if (g_plane.letGo) begin(game::me(), g_plane), handOver(g_plane);
        if (g_plane.dead >= 0 && !g_plane.wreck) g_wrecks.push_back(g_plane);
        else putOut(g_plane), letFly(g_plane);
    }
    dropDouble();
    g_plane = Carried{};
}
Axes holdAxes(const Carried& p) {  // the hold's frame in the world (its x is his left hand on the plane's left, mirrored on the right)
    if (g_free && g_keep) return g_frame;
    const Axes a = p.axes();
    Axes h;
    h.o = a.out(g_hold.o), h.x = a.dir(g_hold.x), h.y = a.dir(g_hold.y), h.z = a.dir(g_hold.z);
    return h;
}
Q holdTurn(const Axes& h) { return rflight::cols(h.x * g_side, h.y, h.z); }
V outOf(const Axes& h, const V& p) { return (g_free ? g_o : h.o) + h.dir(p); }
void off() {  // you're off it, from here and with its speed
    if (g_free) return;
    const Axes h = holdAxes(g_plane);
    g_o = h.o, g_freeV = g_plane.vel, g_frame = h, g_keep = g_plane.falling, g_free = true;
    handOver(g_plane);
}
void clear(const V& n) {  // as it crashes: your hips out of the ground, or the wall, at least 1.3 m from it
    for (const V& way : {n, V{0, 1, 0}}) {
        const V hips = outOf(g_frame, g_he.hips);
        V at, m;
        if (worldHit(g_plane.e, hips + way * 8, hips + way * -1.3, &at, &m) && rflight::dot(m, way) > .3) g_o = g_o + way * std::max(0., 1.3 - rflight::dot(sub(hips, at), way));
    }
}
void armed(const rflight::Sim& sim, double* x) {  // the arms come forward for the plane before he is there
    for (int i = 0; i < kJoints; ++i) x[i] = sim.fl.x[i];
    if (!g_locked || g_stage != Stage::In) return;
    const double w = rfight::ease(1 - (g_left - .08) / .5);
    if (w <= 0) return;
    using namespace rflight;
    double to[kJoints];
    if (g_side < 0) mirrorJoints(kReach, to);
    else for (int i = 0; i < kJoints; ++i) to[i] = kReach[i];
    for (int s : {j_Lraise, j_Rraise})
        for (int i = s; i <= s + (j_Lfist - j_Lraise); ++i) x[i] += (to[i] - x[i]) * w;
}
void grab(const V& r, const V& v, const Q& turn, const double* x, const double* speeds) {
    double a[kJoints], b[kJoints];
    if (g_side < 0) mirrorJoints(x, a), mirrorJoints(speeds, b);
    else for (int i = 0; i < kJoints; ++i) a[i] = x[i], b[i] = speeds[i];
    g_he.grab(g_rig, g_hold, r, v, g_side < 0 ? mirror(turn) : turn, a, b);
}
void provisional() {  // until the holds are found: beside the pilot, a body's length out
    g_hold = Holds{};
    g_hold.side = g_side, g_hold.top = fighter(g_model) || lying(g_plane.kind);
    if (lying(g_plane.kind)) {
        const double T = 44 * kD, w = g_way;
        g_hold.o = g_way > 0 ? V{0, g_plane.high.y, g_eye.z - .6} : V{0, g_plane.high.y * .6, g_eye.z + 1.2}, g_hold.x = {w, 0, 0}, g_hold.y = {0, std::sin(T), std::cos(T) * w}, g_hold.z = {0, -std::cos(T), std::sin(T) * w}, g_hold.rest = {0, .06, -.75};
    } else if (g_hold.top) {
        const double T = 44 * kD;
        g_hold.o = g_eye + V{0, -.3, -1.7}, g_hold.x = {1, 0, 0}, g_hold.y = {0, std::sin(T), std::cos(T)}, g_hold.z = {0, -std::cos(T), std::sin(T)}, g_hold.rest = {0, .12, -.75};
    } else g_hold.o = {g_side * std::max(g_plane.len > 25 ? 2.2 : .7, std::fabs(g_eye.x) + .42), g_eye.y - .42, g_eye.z - .27}, g_hold.x = {0, 0, 1}, g_hold.y = {0, 1, 0}, g_hold.z = {-g_side, 0, 0}, g_hold.rest = {-.02, -.08, -.7};
}
double usualBack() { return g_hold.big ? 5.6 : 4.8; }
// The last look before you catch on: from outside to where the hold is. The hull there has to be where the hold says.
bool outside(const Entity& plane, const Ped& me) {
    const Axes h = holdAxes(g_plane);
    double most = 0;
    int met = 0;
    for (const V& at : {V{0, 0, 0}, V{.2, -.1, 0}, V{-.2, -.1, 0}, V{0, -.35, 0}}) {
        V p, n;
        if (!lineHit(plane, me, h.out(at + V{0, 0, -2.2}), h.out(at + V{0, 0, .8}), &p, &n)) continue;
        ++met, most = std::max(most, -h.in(sub(p, h.o)).z);  // how far the skin is outside of the hold
    }
    if (met && most < .4) return true;
    util::log("plane ride: the hold is wrong (%d of 4 rays met the hull, up to %.2f m outside of it), looking again", met, most);
    return false;
}
void look(const Ped& me) {  // for the holds
    if (g_found && !g_checked && length(sub(g_pos, holdAxes(g_plane).o)) < 14) {
        g_checked = outside(g_plane.e, me);
        if (!g_checked) {
            g_known.erase({g_model, slot()});
            g_found = false, g_retry = g_t;
            if (++g_wrong > 3) { g_none = true; return; }  // rather none than one inside of it
            provisional();
        }
    }
    if (g_found || (!g_search && g_t < g_retry)) return;
    if (!g_search) {
        if (const auto it = g_known.find({g_model, slot()}); it != g_known.end() && std::fabs(it->second.k - g_k) < .005) {
            g_found = it->second.ok;
            if (g_found) {
                g_hold = it->second.holds;
                if (g_locked) {  // it took a while: he needs a moment to get there
                    V to, speed;
                    arrive(g_k, g_hold, &to, &speed);
                    const Axes h = holdAxes(g_plane);
                    g_left = std::max(g_left, clampd(length(sub(h.in(sub(g_pos, h.o)), to)) / 60 + .3, .3, 1));
                }
                return;
            }
            if (lying(g_plane.kind)) g_way = -g_way, g_plane.way = g_way;  // nothing there: the other side
            else g_side = -g_side, g_plane.side = g_side;
            if (const auto other = g_known.find({g_model, slot()}); other != g_known.end() && !other->second.ok) { g_none = true; return; }
            provisional();
            return look(me);
        }
        g_search = std::make_shared<Search>();
        g_search->eye = g_eye, g_search->side = g_side, g_search->k = g_k, g_search->top = g_hold.top, g_search->way = lying(g_plane.kind) ? g_way : 1, g_search->nose = g_plane.high.z, g_search->cab = g_plane.kind == Kind::Road;
        g_search->eye.x = std::fabs(g_eye.x) * g_side;
        std::thread(think, g_search).detach();
    }
    if (!serve(*g_search, g_plane.e, me, 2.2)) return;
    Known n{g_k, g_search->ok, g_search->holds};
    const double way_ = length(sub(g_pos, g_plane.axes().out(g_eye)));
    // From far away the game has only a rough shape for it, or half of one: a hold found on that can lie inside the hull, and it
    // would be kept for every plane of its kind. And nobody lies on top of a fighter with the pilot's head well above him.
    const bool rough = g_search->met * 6 < g_search->rays, sunk = n.ok && n.holds.top && !lying(g_plane.kind) && n.holds.o.y < g_eye.y - .7;
    if (n.ok && ((rough && way_ > 25) || sunk) && g_t < 6) {
        util::log("plane ride: a hold seen from %.0f m isn't good enough (%d of %d rays met it, height %.2f), looking again closer by", way_, g_search->met, g_search->rays, n.holds.o.y);
        g_search.reset(), g_retry = g_t + .15;
        return;
    }
    if (sunk) n.ok = false;
    if (const double far_ = length(sub(g_pos, g_plane.axes().out(g_eye))); !n.ok && (far_ > 30 || !g_search->met || (far_ > 12 && g_search->met * 8 < g_search->rays)) && g_t < 6) {  // too far away the game has no shape for it yet (a car's can come as late as 20 m)
        util::log("plane ride: no hold seen from %.0f m (%d of %d rays met it), looking again closer by", far_, g_search->met, g_search->rays);
        g_search.reset(), g_retry = g_t + .15;
        return;
    } else if (!n.ok && !g_search->met) {  // never seen at all: that says nothing about the next one of its kind
        g_search.reset(), g_none = true;
        return;
    }
    const Holds& h = n.holds;
    util::log("plane ride: holds on model %llx, %s side%s: %d after %d rays (%d met it), roof %.2f; at %.2f %.2f %.2f, hips %.2f %.2f %.2f, feet%s%s", static_cast<unsigned long long>(g_model), lying(g_plane.kind) ? g_way > 0 ? "roof" : "hood" : g_side > 0 ? "left" : "right",
              h.top ? ", on top" : h.big ? ", a big one" : "", int(n.ok), g_search->rays, g_search->met, h.roof, h.o.x, h.o.y, h.o.z, h.rest.x, h.rest.y, h.rest.z, h.foot[0].floor ? " on the wing" : " on the hull", h.foot[1].floor ? " and on the wing" : "");
    g_known[{g_model, slot()}] = n;
    g_search.reset();
    look(me);
}
void blast(double wait = 0) {
    if (wait > 0) { g_fuse = wait; return; }
    if (g_plane.dead >= 0) return;
    g_shake = std::max(g_shake, 1.1), rumble(1, 500);
    blowUp(g_plane, g_hold.o + g_hold.x * g_hold.eye.p.x + g_hold.y * g_hold.eye.p.y + g_hold.z * (g_hold.eye.p.z + .3));
    g_he.explode();
    g_last = g_plane.kind == Kind::Road ? "blew up a car" : g_plane.kind == Kind::Boat ? "blew up a boat" : g_plane.kind == Kind::Heli ? "blew up a helicopter" : "blew up a plane";
}
void landed(const Axes& h) {  // a blow has met the plane
    const RideMove& m = *g_he.blow();
    ++g_hits, g_plane.kick = .5 * m.kick;
    if (lying(g_plane.kind)) g_plane.tipV += (g_way < 0 ? -34 : -14) * m.kick;  // it goes down on its springs
    const Hit& w = g_hold.hit[m.spot];
    const V there = outOf(h, w.p + w.n * .06), at = g_plane.axes().in(sub(there, g_plane.pos));
    flightsound::playAt(flightsound::Car, toGame(there), .9f, .95f + float(roll(100)) * .001f);
    flightsound::playAt(flightsound::Glass, toGame(there), .6f, .95f + float(roll(100)) * .001f);
    burst(g_plane, fx::kGlass, at, 3.f), burst(g_plane, fx::kShards, at, 2.f), burst(g_plane, fx::kMetal, at, 2.f);
    start(g_plane, fx::kScrape, at, 2.f, .14);
    breakWindow(g_plane.e, g_side > 0, lying(g_plane.kind));
    g_shake = std::max(g_shake, .3 * m.kick), rumble(.5 * m.kick, 130);
    if (m.on == 3 || g_hits >= g_blows) blast(.42);
}
// A press: never the same blow twice running; the one that finishes it is both fists.
void press() {
    if (g_plane.dead < 0 && g_asked >= g_blows) return;
    if (g_he.waiting()) return;
    const bool low = g_hold.roof < 1.6;  // under a wing: nothing from over his head
    int m = low ? (g_lastMove == r_cross ? r_swing : g_lastMove == r_swing || roll(2) ? r_cross : r_swing) : g_plane.dead < 0 && g_asked + 1 >= g_blows ? r_double : roll(3);
    if (!low && m != r_double && m == g_lastMove) m = (m + 1 + roll(2)) % 3;
    if (!g_he.strike(m)) return;
    g_lastMove = m, ++g_asked;
}
#include "airmoves.inc"
}  // namespace

bool& on() { return g_on; }
bool& ringOn() { return g_ring; }
bool& people() { return g_people; }
bool personAhead() { return g_people && g_soft.person && g_soft.e.a && g_now - g_soft.at < .3; }
bool& moves() { return g_moves; }
bool active() { return g_stage != Stage::Off || airBusy(); }
bool airborne() { return airBusy(); }
void reach(double speed, bool again) { g_further = clampd((speed - 60) * 1.1, 0, 900), g_again = again; }
void seek(const Ped& me, Vector3 from, Vector3 aim, bool shown) { seekAir(me, from, aim, shown); }
bool ending() { return airEnding(); }
bool holdsForThrow(Entity* what) { return airHolds(what); }
bool start(Button b, const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips) { return startAir(b, me, from, aim, sim, hips); }
void look(Vector3 from, Vector3 dir, rflight::V drive) { g_lookFrom = toSim(from), g_lookTo = unit(toSim(dir)), g_drive = drive; }
bool holding() { return g_stage == Stage::On && g_he.phase == rride::Phase::Hold; }
void heat(bool held) { g_heatKey = held; }
bool beams(Vector3* at, Vector3* out) {
    if (!holding() || g_he.burn < .6) return false;
    const Axes h = holdAxes(g_plane);
    *at = toGame(outOf(h, g_spot)), *out = toGame(h.z * -1);
    return true;
}

bool lock(const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips) {
    if (!g_on || g_stage != Stage::Off || airBusy() || sim.ground) return false;
    const Entity e = pick(me, from, aim);
    if (!e.valid()) return false;
    if (!flightpose::rig(me, &g_rig)) g_rig = kStandIn;
    g_k = g_rig.h / .95, g_model = game::modelOf(e);
    g_pos = sim.pos + V{0, hips, 0}, g_vel = sim.vel, g_fast = sim.acc;
    g_eye = headOf(e);
    const Axes ax = axesOf(e);
    const Kind kind = kindOf(g_model);
    const V from_ = ax.in(sub(g_pos, ax.o));
    g_side = fighter(g_model) || lying(kind) || from_.x >= 0 ? 1 : -1;
    g_way = lying(kind) && from_.z > g_eye.z ? -1 : 1;  // from the front: on the hood
    take(g_plane, e, g_side);
    g_stage = Stage::In, g_t = 0, g_found = g_none = g_checked = false, g_wrong = 0, g_locked = false, g_free = g_keep = false, g_after = 0, g_burnt = 0, g_fuse = 0, g_burning = false;
    g_hits = g_asked = 0, g_lastMove = -1, g_held = -1, g_was = true, g_caught = -1, g_shake = 0, g_retry = 0;
    static const int kFew[] = {1, 2, 2, 3, 3}, kMore[] = {1, 2, 3, 3, 4, 5};
    g_blows = features::strengthLevel() >= 2 ? kFew[roll(5)] : kMore[roll(6)];
#ifdef KEROSENE_LAB
    if (g_labBlows > 0) g_blows = g_labBlows;
#endif
    if (g_plane.air && !lying(kind)) makeDouble(g_model, g_plane.pos);
    provisional();
    look(me);
    flightsound::play(flightsound::Whoosh, 1.f, .95f), rumble(.4, 120);
    V to, speed;
    arrive(g_k, g_hold, &to, &speed);
    const Axes h = holdAxes(g_plane);
    g_left = clampd(length(sub(h.in(sub(g_pos, h.o)), to)) / 42 + .35, .7, 3.2), g_locked = true;
    util::log("plane ride: locked on to %s, %.0f m away, %.0f m/s, the %s, %d blows; the pilot's head at %.2f %.2f %.2f", models::find(models::VEHICLES, g_model) ? models::find(models::VEHICLES, g_model)->name.c_str() : "something not in the list",
              length(sub(g_pos, g_plane.pos)), g_plane.v, lying(g_plane.kind) ? g_way > 0 ? "roof" : "hood" : g_side > 0 ? "left side" : "right side", g_blows, g_eye.x, g_eye.y, g_eye.z);
    return true;
}

bool tick(const Ped& me, double now, float dt_, const Buttons& in, rflight::Sim& sim, double hips, Show* show, View* view) {
    if (airBusy()) return tickAir(me, now, dt_, in, sim, hips, show, view);
    g_now = now;
    g_plane.turned = 0;
    bool alive = game::exists(g_plane.e);
    superhuman::guardFor(1.5);
    if (!alive && g_stage == Stage::In) { drop(), g_stage = Stage::Off, g_plane = Carried{}; return false; }
    const auto thrownOff = [&] {  // the plane has ended under him
        if (g_stage != Stage::On || g_free) return;
        off();
        if (holding()) g_he.leap();
        else if (g_he.phase == rride::Phase::Catch) g_vel = g_plane.vel, g_stage = Stage::Off;
    };
    if (!alive) g_plane.mine = false, thrownOff();
#ifdef KEROSENE_LAB
    if (holding() && alive && !g_free) {
        static const int kHand[2] = {hero::boneTag("SKEL_L_Hand"), hero::boneTag("SKEL_R_Hand")}, kFoot[2] = {hero::boneTag("SKEL_L_Foot"), hero::boneTag("SKEL_R_Foot")};
        const Axes h = holdAxes(g_plane);
        for (int s = 0; s < 2; ++s) {
            const int b = g_side < 0 ? 1 - s : s;
            const double a = length(sub(h.in(sub(toSim(game::bone(me, kHand[b])), h.o)), g_he.palmAt(s))), f = length(sub(h.in(sub(toSim(game::bone(me, kFoot[b])), h.o)), g_he.ank[s]));
            if (g_seen.was[s] && g_he.grips(s)) g_seen.hand = std::max(g_seen.hand, a), g_seen.sum += a, ++g_seen.n;
            if (g_seen.was[s] && g_he.burn < .01) g_seen.foot = std::max(g_seen.foot, f);
            g_seen.was[s] = g_he.grips(s);
        }
    }
#endif
    if (alive && g_plane.falling && g_plane.mine && !g_plane.wreck) {
        V at, n;
        const Axes seen = holdAxes(g_plane);  // where the last frame showed your hold
        const Carried drawn = g_plane;
        apart(me, g_plane);
        if (g_plane.doubled && !game::exists(g_double.e)) handOver(g_plane);  // something took it away: on without it
        const bool going = fall(g_plane, dt_, &at, &n);
        if (!g_free && drawn.looks > 0) {  // against where the hull really was
            Carried real = g_plane;
            const Axes is = axesOf(g_plane.e);
            real.q = rflight::cols(is.x, is.y, is.z), real.pos = is.o;
            g_plane.gap = std::max(g_plane.gap, length(sub(holdAxes(real).o, seen.o)));
        }
        if (!going) {  // it has hit: now you kick off it, up and away from what it hit
            const V v = g_plane.was, along = sub(v, n * rflight::dot(v, n));
            const bool wet = g_wet, was = g_stage == Stage::On && !g_free, held = holding();
            g_plane.vel = sub(v, n * std::min(0., rflight::dot(v, n))) * .6 + n * 4;
            thrownOff();
            if (was) {
                g_freeV = along * (std::min(length(along) * .3, 12.) / std::max(length(along), .01)) + n * 11 + V{0, 7, 0};
                clear(n);
                util::log("plane ride: you let go as it hits (%s), your hips %.1f m from what it hit, off at %.0f m/s", held ? "held on until then" : "already letting go",
                          rflight::dot(sub(outOf(g_frame, g_he.hips), at), n), length(g_freeV));
#ifdef KEROSENE_LAB
                g_labAfter = 12;
#endif
            }
            g_wet = wet;
            crash(g_plane, at, n);
        }
    }
    if (g_double.model && !g_double.out && now - g_double.moved > .5 && game::exists(g_double.e))  // it waits high above, never far off
        g_double.moved = now, ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_double.e, toGame(g_plane.pos + V{0, 150, 0}), FALSE, FALSE, FALSE, 0.f);
    if (g_stage == Stage::In) look(me);
    if (g_none && g_stage == Stage::In) {
        util::log("plane ride: nothing to hold on to on this one");
        leave(), g_stage = Stage::Off;
        return false;
    }
    // --- buttons: a press is a blow, holding it burns
    const bool hit = in.hit, edge = hit && !g_was;
    g_was = hit;
    if (g_stage == Stage::On) {
        if (edge && holding()) g_held = now, press();
        if (!hit) g_held = -1;
        const bool burn = hero::laserPower() >= 0 && (g_heatKey || (hit && g_held >= 0 && now - g_held > .28));
        if (burn != g_burning) g_burning = burn, g_he.lasers(burn);
        if (in.jump && holding()) g_he.leap();
    } else if (g_stage == Stage::In && in.jump) {  // thought better of it
        drop(), leave(), g_stage = Stage::Off;
        return false;
    }
    if (g_plane.loose && alive) {
        const double yaw = g_plane.yaw;
        read(g_plane, g_plane.e), g_plane.turned = std::remainder(g_plane.yaw - yaw, 360.) * kD;
        if (g_stage != Stage::In) g_plane.loose = false, g_plane.t = 0, g_plane.turned = 0, sit(g_plane);  // you've landed on it
    }
    int events = 0;
    for (double left = dt_; left > 1e-6;) {
        const double dt = std::min(left, 1. / 60);
        left -= dt, g_t += dt;
        if (alive) drift(g_plane, dt);  // (the wreck of one that has ended stays with the game)
        const Axes h = holdAxes(g_plane);
        if (g_stage == Stage::In) {
            // --- up to the plane
            g_pos = g_pos + g_vel * dt;
            if (!g_plane.air) g_pos.y = std::max(g_pos.y, sim.floor + .7);
            V to, speed;
            arrive(g_k, g_hold, &to, &speed);
            const V r = h.in(sub(g_pos, h.o)), v = h.in(sub(g_vel, g_plane.vel));
            g_left = std::max(g_left - dt, g_found ? 0. : .3);
            if (g_left <= .5 / 60) {
                double x[kJoints];
                armed(sim, x);
                grab(r, v, rflight::mul(conj(holdTurn(h)), heading(sim.yaw, sim.fl.tilt, sim.fl.bank)), x, sim.fl.v);
                g_stage = Stage::On;
            } else {
                const V slower = braked(v, length(r), dt);
                g_vel = g_vel + h.dir(sub(slower, v));
                g_fast = h.dir(steer(r, slower, to, speed, g_left));
                if (const double c = length(g_fast); c > 420) g_fast = g_fast * (420 / c);
                g_vel = g_vel + g_fast * dt;
                const double was = sim.yaw;
                sim.yaw += std::remainder(std::atan2(g_vel.x, g_vel.z) - sim.yaw, 2 * kPi) * (1 - std::exp(-7 * dt));
                sim.turn += ((sim.yaw - was) / dt / kD - sim.turn) * (1 - std::exp(-9 * dt));
                sim.vel = g_vel, sim.acc = g_fast, sim.ground = sim.light = false, sim.nearing = 0;
                sim.fl.step(dt, sim.sense(2));
                continue;
            }
        }
        if (g_stage == Stage::On) {
            // --- on it
            const double s = std::sin(g_t * 2.6);
            g_spot = g_hold.eye.p + V{.16 * s + .1, .05 * std::cos(g_t * 3.4), 0};
            Air a;
            if (!g_free) a.acc = h.in(g_plane.acc), a.wind = g_plane.v * (g_way < 0 ? .3 : 1);  // on a hood it comes from behind him
            a.aims = true, a.aim = sub(g_spot, g_he.hips + V{0, .68 * g_k, .05});
            g_he.step(dt, a);
            events |= g_he.events;
            if (g_he.events & ev_hit) landed(h);
            if (g_he.burn > .6) {
                g_burnt += dt;
                const int power = hero::laserPower();
                if (power > 0 && g_burnt > 110. / power) blast();
            }
            if (g_fuse > 0 && (g_fuse -= dt) <= 0) blast();
            if (g_he.events & ev_off) off();
            if (g_free) g_freeV = g_freeV * std::exp(-1.15 * dt), g_o = g_o + g_freeV * dt;
            if (g_he.phase == rride::Phase::Leap && g_he.t > kLeap - .42) {  // over into flying again
                if (g_after <= 0) {
                    g_after = 1e-6;
                    const rflight::Tune tune = sim.fl.tune;
                    sim.fl = rflight::Flyer(), sim.fl.tune = tune;
                    sim.yaw = std::atan2(h.z.x, h.z.z), sim.turn = 0;
                    g_vel = g_freeV + h.dir(g_he.hv), g_pos = outOf(h, g_he.hips), g_fast = {};
                    double x[kJoints];
                    if (g_side < 0) mirrorJoints(g_he.x, x);
                    else for (int i = 0; i < kJoints; ++i) x[i] = g_he.x[i];
                    for (int i = 0; i < kJoints; ++i) sim.fl.x[i] = x[i];
                }
                g_after += dt;
                g_fast = g_vel * -1.5 + g_drive * 34., g_vel = g_vel + g_fast * dt, g_pos = g_pos + g_vel * dt;
                sim.vel = g_vel, sim.acc = g_fast;
                sim.fl.step(dt, sim.sense(0));
                if (g_after > .32) g_stage = Stage::Off;
            }
        }
    }
    if (g_plane.mine) {
        if (g_plane.letGo) {
            begin(me, g_plane);
            if (g_free) handOver(g_plane);
        }
        if (g_plane.falling) {
            place(g_plane), burnOn(g_plane);
            if (g_plane.still > .4 && holding()) g_he.leap();  // it came to lie without a crash
        } else if (!lookOut(g_plane, dt_)) {  // it ends here, and you're off it at the last moment
            thrownOff();
        } else {
            place(g_plane), burnOn(g_plane);
            if (g_plane.sunk > .9 && holding()) g_he.leap();
        }
    }
    if (g_free && g_keep) {  // never into the ground, or under the water
        const V hips = g_after > 0 ? g_pos : outOf(g_frame, g_he.hips);
        V at, n;
        if (worldHit(g_plane.e, hips + V{0, 1.3, 0}, hips + V{0, -1.1, 0}, &at, &n) && n.y > .3) {
            const double up = at.y + 1.1 - hips.y;
            if (up > 0) g_o.y += up, g_pos.y += up, g_freeV.y = std::max(g_freeV.y, 1.), g_vel.y = std::max(g_vel.y, 1.);
        }
    }
    if (events & ev_caught) {
        g_caught = now, g_plane.kick = 1, g_shake = std::max(g_shake, .35), rumble(.6, 160);
        if (lying(g_plane.kind)) g_plane.tipV += g_way < 0 ? -60 : -26;
        flightsound::play(flightsound::Car, .6f, .9f);
        util::log("plane ride: on it after %.2f s, hands and feet %.3f m off their places at most", g_t, g_he.gap);
    }
    if (events & ev_step) flightsound::play(flightsound::Step, .35f);
    if (events & ev_off) flightsound::play(flightsound::Whoosh, .8f, 1.1f);

    if (g_stage == Stage::In && alive) {  // what you are locked on to
        const V box = sub(g_plane.high, g_plane.low);
        laser::ring(toGame(g_plane.axes().out((g_plane.high + g_plane.low) * .5)), float(clampd(length({box.x, box.y, box.z * .5}) * .5, 1, 9)), 0.f);
    }

    // --- how that looks from here
    const Axes h = holdAxes(g_plane);
    const Axes& f = h;
    if (g_stage == Stage::In || g_stage == Stage::Off) {
        double x[kJoints];
        armed(sim, x);
        rflight::solve(x, show->body);
        show->turn = heading(sim.yaw, sim.fl.tilt, sim.fl.bank), show->hips = g_pos + V{0, sim.fl.bob, 0};
    } else {
        const Q F = holdTurn(f), whole = rflight::mul(F, g_side < 0 ? mirror(g_he.root) : g_he.root);
        show->body = g_side < 0 ? mirror(g_he.body) : g_he.body;
        Fighter::turnBody(show->body, rflight::mul(conj(whole), F));  // as seen from the whole body
        show->turn = whole, show->hips = outOf(f, g_he.hips);
        if (g_after > 0) {
            const double k = rfight::ease(g_after / .3);
            rflight::Body b;
            rflight::solve(sim.fl.x, b);
            const Q to = heading(sim.yaw, sim.fl.tilt, sim.fl.bank);
            show->turn = rfight::nlerp(whole, to, k);
            Fighter::turnBody(show->body, rflight::mul(conj(show->turn), whole)), Fighter::turnBody(b, rflight::mul(conj(show->turn), to));
            blend(show->body, b, k);
            show->hips = show->hips + sub(g_pos, show->hips) * k;
        }
        if (g_after <= 0) sim.vel = g_free ? g_freeV : g_plane.vel, sim.yaw = std::atan2(f.z.x, f.z.z), g_pos = show->hips;
    }
    sim.pos = g_pos + V{0, -hips, 0};
#ifdef KEROSENE_LAB
    if (g_labAfter > 0) {
        V at, n;
        const V hipsAt = show->hips;
        const bool under = worldHit(g_plane.e, hipsAt + V{0, 1, 0}, hipsAt + V{0, -200, 0}, &at, &n);
        util::log("lab: after the hit %d: hips %.1f %.1f %.1f, %.2f m over the ground, %.1f m/s, health %d, drawn %.2f m away", 12 - g_labAfter--, -hipsAt.x, hipsAt.z, hipsAt.y, under ? hipsAt.y - at.y : -1,
                  length(g_after > 0 ? g_vel : g_freeV), ENTITY::GET_ENTITY_HEALTH(me), length(sub(toSim(game::bone(me, hero::boneTag("SKEL_Pelvis"))), hipsAt)));
    }
#endif
    view->tumbling = g_stage == Stage::On && !g_free && g_plane.falling;
    view->middle = toGame(g_plane.axes().out((g_plane.high + g_plane.low) * .5));
    view->plane = g_plane.e, view->yawAlong = g_plane.turned, view->shake = g_shake, g_shake = 0;
    view->back = g_stage == Stage::In ? 4.8 : g_free ? 4.6 : g_plane.dead >= 0 ? 7.5 + (g_hold.big ? 2.5 : 0) : usualBack() + (g_plane.air && !lying(g_plane.kind) ? 2.6 : 0);  // whole and in the air: so its way is seen too
    if (g_stage == Stage::Off) {
        drop(), leave();
        sim.vel = g_vel, sim.acc = g_fast, sim.ground = false, sim.lift = 0, sim.boostWas = 0;
        util::log("plane ride: flying again");
        return true;  // this frame is still ours; active() says it is over
    }
    return true;
}

// The game only moves things within 138 m of its focus, which is you: whatever goes farther than that hangs still in the air.
// So what was thrown or knocked down gets the focus while it is still on its way out there, and you have it back when it lies.
// Only for some seconds and only while you fly there: on foot the ground under you would be gone, and so would what you fly
// against if you went on far. What then still flies out there is moved by Riptide (coast).
Entity g_watched;
Vector3 g_watchedFrom;
double g_watchedTill = -10;
constexpr double kReach = 130, kEyed = 8, kEyedFar = 700, kLanding = 9, kLandingFar = 2500;
// How high the ground is under it. Far from the focus there is none in the game yet: rays go through, and the game's own
// GET_ENTITY_HEIGHT_ABOVE_GROUND says about 0 up in the sky, so planes were left up there and fell through the floor (Dev-gu,
// 2026-12-24). False: not known; then nothing may come down lower than roughTop.
bool groundBelow(const Carried& p, double* y) {
    V at, n;
    if (!worldHit(p.e, p.pos + V{0, 3 + p.len * .3, 0}, p.pos + V{0, -700, 0}, &at, &n)) return false;
    return *y = at.y, true;
}
double roughTop(const V& at) {  // the highest there is round that spot, known everywhere
    const Vector3 q = toGame(at);
    const double h = PATHFIND::GET_APPROX_HEIGHT_FOR_POINT(q.x, q.y);
    return h > -300 && h < 3000 ? h : 0;
}
void watch(const Ped& me, double dt) {
    Carried* best = nullptr;
    bool coming = false;
    const Vector3 at = game::coords(me);
    const V here = toSim(at);
    const bool strayed = g_watched.a && length(sub(here, toSim(g_watchedFrom))) > (ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) > 200 ? 600 : 60);
    const bool mine = rfly::active() && !ENTITY::IS_ENTITY_DEAD(me) && !CAM::IS_SCREEN_FADED_OUT() && !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS();
    if (strayed) for (Carried& p : g_wrecks) if (p.e == g_watched) p.strayed = true;
    if (mine && !strayed) for (Carried& p : g_wrecks) {
        if (!p.falling || p.wreck || p.strayed || !game::exists(p.e)) continue;
        // On its way down it gets it again, however long it flew: the ground has to be there before it is.
        const bool lands = p.landing < kLanding && !(p.met && p.slow > .4) && (p.coming ? p.vel.y < 25 : p.vel.y < -4 && p.pos.y < roughTop(p.pos) + std::max(120., -p.vel.y * 2.5));
        if (!lands && (p.ours || p.eyed > kEyed)) continue;
        const bool it = p.e == g_watched;
        const double far_ = length(sub(p.pos, here));
        if (far_ < (it ? 95 : 110) || far_ > (lands ? kLandingFar : kEyedFar) || (p.met && p.slow > .4)) continue;
        best = &p, coming = lands;
        if (it) break;  // one after the other
    }
    if (best && coming) best->coming = true;
    if (best) (coming ? best->landing : best->eyed) += dt;
    const Entity want = best ? best->e : Entity{};
    if (g_watched.a) g_watchedTill = g_now + 1.5;
    if (want == g_watched) return;
    if (!g_watched.a) g_watchedFrom = at;
    if (best) STREAMING::SET_FOCUS_ENTITY(want);
    else STREAMING::CLEAR_FOCUS();
#ifdef KEROSENE_LAB
    util::log("lab: focus: %s", best ? "on what is falling" : strayed ? "back on you, you went on" : "back on you");
#endif
    g_watched = want;
}
bool away(double now) { return now < g_watchedTill; }
// Out of the game's reach and still in the air: its speed, its weight and its turning go on, until it is near you again and the
// game takes over, or until it is down, where it lies. true: it was moved here this frame.
bool coast(Carried& p, double dt, const V& here) {
    if (!p.falling || p.doubled || p.wreck) return false;
    const bool seen = p.e == g_watched;
    double floor = 0;
    if (!p.ours) {
        const V v = velocityOf(p.e), at = toSim(game::coords(p.e));
        const double far_ = length(sub(at, here));
        const bool near_ = seen || far_ < kReach;
        // Low, and no ground there yet: the game would let it drop right through.
        const bool blind = near_ && far_ > 60 && !p.met && at.y < roughTop(at) + 40 && !groundBelow(p, &floor);
        if (near_ && !blind) {
            if (length(v) > 1) p.pace = v;
            return false;
        }
        if (blind && length(v) > 1) p.pace = v;
        read(p, p.e);
        const bool known = groundBelow(p, &floor);
        if (length(p.pace) < 3 || (known ? p.pos.y - floor < p.len * .3 + 1.5 : p.met)) return false;
        p.ours = true;
        util::log("plane ride: %s, %.0f m: it goes on by Riptide, %.0f m/s, %s", blind ? "no ground there yet" : "too far off for the game", far_, length(p.pace), known ? util::fmt("%.0f m up", p.pos.y - floor).c_str() : "ground not known");
    } else if (seen || length(sub(p.pos, here)) < kReach - 12) {
        if (p.pos.y > roughTop(p.pos) + 60 || groundBelow(p, &floor)) {
            p.ours = false, p.was = p.vel = p.pace, p.v = length(p.pace), p.looks = 0, p.hasHull = false;
            setFree(p.e, p.pace, p.turning);
            util::log("plane ride: near again, %.0f m/s: the game has it", p.v);
            return false;
        }
    }
    p.pace.y = std::max(p.pace.y - 9.8 * dt, -115.);
    if (p.slam > 0) p.pace.y = std::min(p.pace.y, -p.slam * .5);
    const bool known = groundBelow(p, &floor);
    const double low = p.len * .12 + .8, least = known ? floor + low : roughTop(p.pos) + low + 4;
    p.vel = p.was = p.pace, p.v = length(p.pace), p.t += dt;
    if (!known && p.pos.y + p.pace.y * dt < least) {  // it waits right there until the ground is loaded, a second or so
        p.waits += dt, p.pace.y += 9.8 * dt;
        p.lies = p.waits > 6;  // nobody near: the game brings it down as soon as somebody is
    } else {
        p.pos = p.pos + p.pace * dt;
        if (const double w = std::min(length(p.turning), 3.); w > .01) p.q = rflight::mul(axis(unit(p.turning), w * dt / kD), p.q);
        if (known && p.pos.y < least) p.pos.y = least, p.lies = true;
    }
    Vector3 r;
    turnTo(&r, p.q);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p.e, toGame(p.pos), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(p.e, r, 2, FALSE);
    if (p.lies && !known) {  // so far off that no ground is loaded: whoever flew it doesn't fly off again
        VEHICLE::EXPLODE_VEHICLE(p.e, FALSE, FALSE, Entity{});
        p.pace = p.vel = p.was = {};
    }
    if (p.lies) util::log("plane ride: it is down out there, %.0f m from you%s", length(sub(p.pos, here)), known ? "" : ", where the ground isn't loaded");
    return true;
}
// Very fast or very long things can still get through the ground between two of the game's own steps: from where its nose,
// middle and tail were to where they are now, nothing goes under. What got too deep is lifted out, and the blow turns it.
void keepOut(Carried& p, double dt) {
    const Axes a = axesOf(p.e);
    const Axes was = p.hull0;
    const bool had = p.hasHull;
    p.hull0 = a, p.hasHull = true;
    if (!had || length(sub(a.o, was.o)) > 12) return;  // the first look, or it was put somewhere else
    const V m = (p.high + p.low) * .5, spots[] = {{m.x, m.y, p.high.z * .92}, m, {m.x, m.y, p.low.z * .92}};
    const double most = .6 + .02 * p.len;
    double deep = 0;
    V r, up;
    for (const V& q : spots) {
        const V now = a.out(q);
        V at, n;
        if (!worldHit(p.e, was.out(q) + V{0, most + 1, 0}, now, &at, &n) || g_wet || n.y < .5) continue;
        const double d = rflight::dot(sub(at, now), n);
        if (d > most && d > deep) deep = d, r = sub(now, a.o), up = n;
    }
    g_wet = false;
    if (deep <= 0) return;
    V v = velocityOf(p.e);
    if (length(v) < length(p.was) * .5) v = p.was;
    const double down = -std::min(0., rflight::dot(v, up)), lever = length(sub(r, up * rflight::dot(r, up))), round = std::max(1., p.len * p.len / 12);
    const double push = 1.15 * down / (1 + lever * lever / round);
    v = v + up * push;
    v = sub(v, sub(v, up * rflight::dot(v, up)) * .12);  // it scrapes along
    const V x{r.y * up.z - r.z * up.y, r.z * up.x - r.x * up.z, r.x * up.y - r.y * up.x};
    V w = p.turning + x * (push / round);
    if (const double l = length(w); l > 3) w = w * (3 / l);
    const V to = a.o + up * (deep + .05);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p.e, toGame(to), FALSE, FALSE, FALSE, 0.f);
    setFree(p.e, v, w);
    p.pos = to, p.vel = p.was = v, p.v = length(v), p.turning = w, p.slam = 0, p.hull0.o = to, p.has0 = false;
    util::log("plane ride: %.1f m under the ground at %.0f m/s: lifted out", deep, down);
    (void)dt;
}
void wrecks(const Ped& me, double now, float dt) {
    g_now = now;
    flung(me, dt);
    if (now < g_apartUntil && game::exists(g_apart)) ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(me, g_apart, FALSE);
    const V here = toSim(game::coords(me));
    for (size_t i = 0; i < g_wrecks.size();) {
        Carried& p = g_wrecks[i];
        p.left += dt;
        bool done = !game::exists(p.e);
        if (!done && coast(p, dt, here)) done = p.lies, burnOn(p);
        else if (p.falling && !done) {  // only looked at: it falls by itself, and burns
            V at, n;
            const V had = p.was;
            bool there = false;
            const bool bumped = ENTITY::HAS_ENTITY_COLLIDED_WITH_ANYTHING(p.e);
            if (p.whole && !p.met && p.left > .05 && p.left < (p.slam > 0 ? 25 : 7)) {
                V v = velocityOf(p.e);
                there = homing(p.e, p.foe, &v, clampd(p.len * .3, 1, 9), dt, length(p.sent)), p.was = v;
                const double down = p.left < 2 ? p.slam : p.slam * .5;
                if (p.slam > 0) {  // wings, rotors and whoever sits at the stick would catch it again
                    const double on = std::hypot(v.x, v.z), most = std::hypot(p.sent.x, p.sent.z) + 8;  // nor glide off with it
                    if (!bumped && (v.y > -down || on > most)) {
                        v.y = std::min(v.y, std::max(-down, v.y - 260 * dt));
                        if (on > most) v.x *= most / on, v.z *= most / on;
                        ENTITY::SET_ENTITY_VELOCITY(p.e, toGame(v)), p.was = v;
                    }
                } else if (!there && !p.foe.a && !bumped && p.left < 1.2 && length(p.sent) > 40) {  // the game's air would stop it like a wall
                    const V as = p.sent + V{0, -9.8 * p.left, 0};
                    if (length(v) < length(as) * .97) v = v + sub(as, v) * (1 - std::exp(-12 * dt)), ENTITY::SET_ENTITY_VELOCITY(p.e, toGame(v)), p.was = v;
                }
            }
            if (!p.doubled && game::exists(p.e)) keepOut(p, dt);
            if (p.thrown) strikeOthers(p, had, dt), done = tumble(p, dt, there, [&] { return !fall(p, dt, &at, &n) || (bumped && p.left > .2 && length(had) > 12 && length(p.vel) < length(had) * .7); }, &at, &n);
            else if (!fall(p, dt, &at, &n)) crash(p, at, n);
            else burnOn(p);
        } else for (double left = std::min(dt, .06f); left > 1e-6 && !done; left -= 1. / 60) drift(p, std::min(left, 1. / 60));
        if (!done && !p.falling && lookOut(p, dt)) place(p), burnOn(p);
        done |= p.wreck || p.left > 40 || (!p.air && p.left > 12);
        if (!done) { ++i; continue; }
        putOut(p), letFly(p);
        g_wrecks.erase(g_wrecks.begin() + i);
    }
    watch(me, dt);
}

void reset() {
    resetAir();
    drop();
    leave();
    for (size_t i = 0; i < g_wrecks.size();) {  // what still falls does so when you have landed too
        if (g_wrecks[i].falling && !g_wrecks[i].wreck && !g_wrecks[i].doubled) { ++i; continue; }
        putOut(g_wrecks[i]), letFly(g_wrecks[i]);
        g_wrecks.erase(g_wrecks.begin() + i);
    }
    if (g_watched.a) STREAMING::CLEAR_FOCUS(), g_watched = Entity{}, g_watchedTill = g_now + 1.5;
    g_stage = Stage::Off;
}
void forget() {  // Riptide goes, or everything is turned off: the game has all of it back
    reset();
    for (Carried& p : g_wrecks) putOut(p), letFly(p);
    g_wrecks.clear();
}
void recoverAfterReload() {
    char was[64] = {};
    const DWORD n = GetEnvironmentVariableA(kLeft, was, sizeof was);
    SetEnvironmentVariableA(kLeft, nullptr);
    unsigned long long a = 0, b = 0;
    if (!n || n >= sizeof was || sscanf(was, "%llx:%llx", &a, &b) != 2) return;
    Entity e;
    e.a = a, e.b = b;
    if (game::exists(e)) game::deleteEntity(e);
}

void labState() {
    util::log("lab: plane ride: stage %d phase %d t %.2f blows %d asked %d hits %d burnt %.2f dead %.2f at %.1f %.1f %.1f, %.0f m/s, gap %.3f miss %.3f, last '%s', %d models known, %d wrecks", int(g_stage), int(g_he.phase), g_t,
              g_blows, g_asked, g_hits, g_burnt, g_plane.dead, -g_plane.pos.x, g_plane.pos.z, g_plane.pos.y, g_plane.v, g_he.gap, g_he.miss, g_last.c_str(), int(g_known.size()), int(g_wrecks.size()));
    util::log("lab: air moves: move %d doing %d t %.2f left %.2f, swing phase %d turning %.1f rad/s, hands %.3f m short, act t %.2f, they %d limp %d, end known %d (%d ends), at %.1f %.1f %.1f", int(g_air.move), int(g_air.at), g_air.t, g_air.left,
              int((g_air.move == Move::Feet ? g_air.nab.sw : g_air.tow.sw).phase), (g_air.move == Move::Feet ? g_air.nab.sw : g_air.tow.sw).om, g_air.tow.sw.gap, g_air.move == Move::Ram || g_air.move == Move::Hammer ? g_air.act.t : g_air.nab.act.t,
              int(g_air.man), int(g_air.limp), int(g_air.known), int(g_tails.size()), -g_pos.x, g_pos.z, g_pos.y);
}
#ifdef KEROSENE_LAB
Buttons labButtons() { return {g_labHit, g_labJump > 0 && g_labJump-- > 0, g_labX > 0 && g_labX-- > 0, g_labY > 0 && g_labY-- > 0, g_labHold > 0 && g_labHold-- > 0}; }
int labStart() { return std::exchange(g_labPress, 0); }
// hero ride hit on|off, jump, blows N (0: chance), forget (the holds), where (the plane's own hold numbers)
void labAct(const std::string& what, const std::string& value) {
    if (what == "hit") g_labHit = value == "on";
    else if (what == "jump") g_labJump = 1;
    else if (what == "x") g_labX = 1;  // X, Y, A, B: one press, for the moves from the air
    else if (what == "y") g_labY = 1;
    else if (what == "lift") g_labY = 1, g_labHold = 40;  // Y held down
    else if (what == "a" || what == "b") g_labPress = what == "a" ? 3 : 4;
    else if (what == "smash") g_labPress = 5;  // B held down
    else if (what == "tails") g_tails.clear();
    else if (what == "who") labWho(game::me());
    else if (what == "under") labUnder(game::me(), value.empty() ? 9.f : float(atof(value.c_str())));
    else if (what == "seen") {
        util::log("lab: plane ride: as drawn: hands %.1f cm off at most, %.1f on average; feet %.1f cm at most", g_seen.hand * 100, g_seen.n ? g_seen.sum / g_seen.n * 100 : 0., g_seen.foot * 100);
        g_seen = Seen();
    } else if (what == "blows") g_labBlows = std::atoi(value.c_str());
    else if (what == "forget") g_known.clear();
    labState();
}
#endif
}  // namespace planeride
