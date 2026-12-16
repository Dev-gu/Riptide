// Riptide - what Auto Drive knows about the road and the traffic round the car.
//
// Traffic: GET_PED_NEARBY_VEHICLES gives the few nearest vehicles of one ped, often only to 60 m. Every driver has such
// a list, so without _GET_ENTITIES_NEAR_POINT (which has them all) the search goes on through the drivers further ahead.
// Roads: GET_CLOSEST_ROAD (argument layout found in game, 2026-12-16: point, min length, min lanes, two node positions, two
// lane counts, median width, main roads only) costs microseconds and works wherever the road network is loaded.
#include "drivesense.h"

namespace dsense {
namespace {
constexpr size_t kMaxCars = 140;
constexpr float kKeep = 320.f;       // cars further than this are forgotten
constexpr double kRescan = 0.08;
constexpr double kForget = 1.5;      // not in any list for this long
constexpr uint64_t kSpeedVector = 0x95BE623A0D24F67Eull;
constexpr uint64_t kClosestRoad = 0x5A8F016DECD0AD44ull;

Self g_self;
std::vector<Car> g_cars;
std::vector<Walker> g_walkers;
double g_nextScan = 0;
int g_set = 0, g_inSet = 0;
int g_contacts = 0;
float g_reach = 0;
double g_cost = 0, g_worst = 0;
int g_frames = 0;
double g_t0 = 0, g_last = 0, g_dist = 0, g_stopped = 0;
float g_top = 0;
std::string g_trace;
double g_nextTrace = 0;

void size(const Entity& e, float* l, float* w) {
    engine::Vec3 mn, mx;
    if (!hitbox::bounds(game::modelOf(e), &mn, &mx)) return;
    *l = std::max(0.6f, std::max(std::fabs(mn.y), std::fabs(mx.y)));
    *w = std::max(0.3f, std::max(std::fabs(mn.x), std::fabs(mx.x)));
}

bool add(const Vehicle& e, double now) {
    for (Car& c : g_cars)
        if (c.e == e) { c.seen = now; return false; }
    if (g_cars.size() >= kMaxCars || e == g_self.e) return false;
    Car c;
    c.e = e;
    c.seen = c.since = now;
    c.pos = game::coords(e);
    c.vel = vh::invoke<Vector3>(kSpeedVector, e, FALSE);
    c.fwd = unit(flat(ENTITY::GET_ENTITY_FORWARD_VECTOR(e)));
    size(e, &c.halfL, &c.halfW);
    g_cars.push_back(c);
    return true;
}

// Every vehicle round a point 110 m ahead (_GET_ENTITIES_NEAR_POINT, tried in game 2026-12-16: 142 vehicles within 250 m
// where a ped's own list had 15, in 0.1 ms). The set is kept and refilled. False: it can't be read.
bool wholeRoad(double now) {
    if (!g_set || !ITEMSET::IS_ITEMSET_VALID(g_set)) g_set = ITEMSET::CREATE_ITEMSET(TRUE);
    if (!ITEMSET::IS_ITEMSET_VALID(g_set)) return false;
    ITEMSET::_CLEAR_ITEMSET(g_set);
    const V2 mid = flat(g_self.pos) + g_self.fwd * 110.f;
    ENTITY::_GET_ENTITIES_NEAR_POINT(game::vec(mid.x, mid.y, g_self.pos.z), 190.f, g_set, 2);
    const int n = std::min(ITEMSET::GET_ITEMSET_SIZE(g_set), 256);
    g_inSet = n;
    for (int i = 0; i < n; ++i) {
        const Vehicle v = MISC::_GET_VEHICLE_FROM_INDEXED_ITEM(ITEMSET::GET_INDEXED_ITEM_IN_ITEMSET(i, g_set));
        if (!v.valid() || !ENTITY::DOES_ENTITY_EXIST(v)) continue;
        const V2 d = flat(game::coords(v)) - flat(g_self.pos);
        const float s = dot(d, g_self.fwd), y = std::fabs(cross(g_self.fwd, d));
        if (len(d) < 45.f || (s > 0 && y < 25.f + s * 0.4f)) add(v, now);
    }
    return n > 0;
}

void rescan(double now) {
    g_walkers.clear();
    for (const Ped& p : game::nearbyPeds(70.f, 24))
        if (!PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !PED::IS_PED_DEAD_OR_DYING(p, TRUE)) g_walkers.push_back({p, game::coords(p), Vector3{}});
    for (const Vehicle& v : game::nearbyVehicles(kKeep, 64)) add(v, now);
    if (wholeRoad(now)) return;
    // Without that: through the drivers ahead: the furthest one every time, to push on, and the others in turn, to miss nothing between.
    static size_t turn = 0;
    std::vector<uint64_t> asked;
    const auto ask = [&](const Vehicle& e) {
        asked.push_back(e.b);
        const Ped driver = VEHICLE::GET_PED_IN_VEHICLE_SEAT(e, -1);
        if (game::exists(driver))
            for (const Vehicle& v : game::vehiclesNear(driver, 64)) add(v, now);
    };
    const auto ahead = [&](const Car& c) {
        if (c.pos.x == 0 && c.pos.y == 0) return -1.f;  // not measured yet
        const V2 d = flat(c.pos) - flat(g_self.pos);
        const float s = dot(d, g_self.fwd);
        return s > 10.f && s < 300.f && std::fabs(cross(g_self.fwd, d)) < 30.f + s * 0.4f ? s : -1.f;
    };
    for (int hop = 0; hop < 8; ++hop) {
        const Car* best = nullptr;
        float far_ = 0;
        for (const Car& c : g_cars)
            if (ahead(c) > far_ && std::find(asked.begin(), asked.end(), c.e.b) == asked.end()) { far_ = ahead(c); best = &c; }
        if (!best) break;
        const Vehicle e = best->e;
        ask(e);
    }
    for (int k = 0; k < 8 && !g_cars.empty(); ++k) {
        const Car& c = g_cars[++turn % g_cars.size()];
        const Vehicle e = c.e;
        if (ahead(c) > 0 && std::find(asked.begin(), asked.end(), e.b) == asked.end()) ask(e);
    }
}
}  // namespace

const Self& self() { return g_self; }
const std::vector<Car>& cars() { return g_cars; }
const std::vector<Walker>& walkers() { return g_walkers; }
bool spotted(const Vehicle& e, double now) { return add(e, now); }
int contacts() { return g_contacts; }
float reach() { return g_reach; }

void begin(const Vehicle& mine) {
    g_cars.clear();
    g_self = Self();
    g_self.e = mine;
    size(mine, &g_self.halfL, &g_self.halfW);
    g_nextScan = 0;
    g_contacts = 0;
    g_cost = g_worst = 0;
    g_frames = 0;
    g_t0 = g_last = util::now();
    g_dist = g_stopped = 0;
    g_top = 0;
}

void end() {
    g_cars.clear();
    g_walkers.clear();
    if (g_set) ITEMSET::DESTROY_ITEMSET(g_set);
    g_set = 0;
}

void update(double now) {
    const double t0 = util::now();
    const Vehicle me = g_self.e;
    g_self.pos = game::coords(me);
    g_self.vel = vh::invoke<Vector3>(kSpeedVector, me, FALSE);
    g_self.fwd = unit(flat(ENTITY::GET_ENTITY_FORWARD_VECTOR(me)));
    g_self.speed = dot(flat(g_self.vel), g_self.fwd);
    const double dt = std::min(0.25, now - g_last);
    g_last = now;
    g_dist += std::fabs(g_self.speed) * dt;
    if (std::fabs(g_self.speed) < 1.f) g_stopped += dt;
    g_top = std::max(g_top, g_self.speed);
    if (now >= g_nextScan) {
        g_nextScan = now + kRescan;
        rescan(now);
    }
    for (Walker& w : g_walkers)
        if (ENTITY::DOES_ENTITY_EXIST(w.e)) {
            w.pos = game::coords(w.e);
            w.vel = vh::invoke<Vector3>(kSpeedVector, w.e, FALSE);
        }
    g_reach = 0;
    for (size_t i = 0; i < g_cars.size();) {
        Car& c = g_cars[i];
        bool gone = now - c.seen > kForget || !ENTITY::DOES_ENTITY_EXIST(c.e);
        if (!gone) {
            c.pos = game::coords(c.e);
            gone = game::dist(c.pos, g_self.pos) > kKeep;
        }
        if (gone) {
            g_cars[i] = g_cars.back();
            g_cars.pop_back();
            continue;
        }
        c.vel = vh::invoke<Vector3>(kSpeedVector, c.e, FALSE);
        c.fwd = unit(flat(ENTITY::GET_ENTITY_FORWARD_VECTOR(c.e)));
        const V2 d = flat(c.pos) - flat(g_self.pos);
        g_reach = std::max(g_reach, dot(d, g_self.fwd));
        if (len(d) < g_self.halfL + c.halfL + 3.f) {
            const bool t = ENTITY::IS_ENTITY_TOUCHING_ENTITY(me, c.e) != FALSE;
            if (t && !c.touching && now - c.touchedAt > 1.5) {
                ++g_contacts;
                const V2 rv = flat(g_self.vel) - flat(c.vel);
                util::log("drive: CONTACT %d at %.0f %.0f: you %.0f km/h, it %.0f km/h, closing %.1f m/s, it was %.1f m ahead %.1f m left", g_contacts, g_self.pos.x,
                          g_self.pos.y, g_self.speed * 3.6f, len(flat(c.vel)) * 3.6f, len(rv), dot(d, g_self.fwd), cross(g_self.fwd, d));
            }
            if (t) c.touchedAt = now;
            c.touching = t;
        }
        ++i;
    }
    const double ms = (util::now() - t0) * 1000;
    g_cost += ms;
    g_worst = std::max(g_worst, ms);
    ++g_frames;
}

bool closestRoad(Vector3 at, Edge* out) {
    alignas(16) float a[8] = {}, b[8] = {}, w[4] = {};
    alignas(16) int f[4] = {}, k[4] = {};
    if (!vh::invoke<BOOL>(kClosestRoad, at, 1.0f, 1, reinterpret_cast<Any>(a), reinterpret_cast<Any>(b), reinterpret_cast<Any>(f), reinterpret_cast<Any>(k),
                          reinterpret_cast<Any>(w), FALSE))
        return false;
    out->a = game::vec(a[0], a[1], a[2]);
    out->b = game::vec(b[0], b[1], b[2]);
    out->ahead = f[0];
    out->against = k[0];
    return std::isfinite(a[0]) && std::isfinite(b[0]);
}

std::string summary() {
    const double t = std::max(0.1, g_last - g_t0);
    return util::fmt("%d contacts in %.0f m and %.0f s (average %.0f km/h, top %.0f, stood %.0f s), %d cars tracked of %d, reach %.0f m, %.2f ms a frame (worst %.1f)",
                     g_contacts, g_dist, t, g_dist / t * 3.6, g_top * 3.6f, g_stopped, int(g_cars.size()), g_inSet, g_reach,
                     g_frames ? g_cost / g_frames : 0.0, g_worst);
}
}  // namespace dsense
