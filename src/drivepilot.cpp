// Riptide - Auto Drive's own driver: plans a path in its lane, round traffic, and follows it.
//
// The game's driver AI goes where it's told but doesn't look far ahead: at speed it drives into the back of slower cars.
// This one plans for itself, 20 times a second:
//  1. the route (roadnet) becomes a smooth line with the lanes on either side of it and the speed each bend allows;
//  2. every car, person and solid thing seen round the car (dsense, rays along the lanes) is placed along that line;
//  3. it tries every lane, and the gaps between lanes, each with easy, firm and full braking, rolls each one forward five
//     seconds against where everything will be, and takes the best that touches nothing;
//  4. between plans it steers and brakes along the chosen one every frame.
// Steering turns the car itself and keeps it going where it points, as tyres with plenty of grip would.
// Along the line: s in metres ahead, d in metres to the right.
#include "drivepilot.h"

#include <random>

namespace dpilot {
namespace {
using dsense::V2;
using roadnet::Leg;

constexpr float kLane = 4.1f;            // measured from traffic, 2026-12-16
constexpr float kStep = 2.f;             // metres between points of the line
constexpr int kBack = 30, kPoints = 210; // points behind the car, and all of them
constexpr float kFullBrake = 15.f;
constexpr uint64_t kSpeedVector = 0x95BE623A0D24F67Eull;
constexpr uint64_t kTurnSpeed = 0x9749C5EA51F1FB46ull;  // GET_ENTITY_ROTATION_VELOCITY
constexpr double kPlanEvery = 0.05;
constexpr float kRoll = 3.2f;            // m/s: below this a change of lane takes longer, as the car only moves sideways by rolling
constexpr float kTightest = 4.3f;        // metres, the smallest circle it turns in

struct Pt { Vector3 p{}; V2 t{0, 1}; float lo = -2, hi = 2, loX = -2; float v = 60; int lanes = 1; bool twoWay = false; Leg leg = -1; };
struct Thing {                           // anything to stay clear of
    float s = 0, d = 0, vs = 0, vd = 0, el = 1, ew = 1;  // half length and half width as seen along the line
    bool onRoad = false, soft = false;
    char kind = 'c';                     // c car, w walker, o solid
};
struct Solid { Vector3 p{}; double until = 0; };
struct Move { float d0 = 0, vd0 = 0, to = 0, T = 1; double at = 0; };  // the change of lane under way
struct Plan { float d = 0, acc = 0, hit = -1, clear = 9, cost = 1e9f; int brake = 0; Move move; Thing why; };  // why: what it brakes for or hits

Vehicle g_v;
Manner g_m;
float g_want = 25.f;
Vector3 g_goal{};
bool g_wander = false;
roadnet::Search g_search;
std::vector<Leg> g_route;                // the one you're on first
std::vector<Leg> g_past;                 // the last ones driven, so the line behind the car (and its smoothing) stays put
bool g_toGoal = false;                   // the route ends at the goal
double g_nextSearch = 0, g_nextPlan = 0, g_nextLine = 0, g_offSince = -1, g_blockedSince = -1, g_pushSince = -1, g_jamSince = 0, g_planAt = 0;
std::vector<Pt> g_line;
float g_s = 0, g_d = 0;                  // where you are on it
int g_at = 0;
std::vector<Solid> g_solids;
size_t g_ray = 0;
Plan g_plan;
float g_target = 0;                      // the d it's going to
float g_acc = 0;
float g_speed = 0;                       // the speed it's holding the car to
enum class Act { Drive, Back } g_act = Act::Drive;
double g_actUntil = 0;
int g_tries = 0;
bool g_off = false;                      // not on its line: slowly back to it
int g_found = 0, g_shield = 0;
float g_furthest = 0;
int g_hard = 0, g_passes = 0, g_noway = 0;
std::mt19937 g_rng{std::random_device{}()};

V2 rightOf(V2 t) { return {t.y, -t.x}; }

// ---- 1. the line --------------------------------------------------------------------------------------------
void extend() {  // the route always runs a good way ahead
    float ahead = 0;
    for (const Leg l : g_route) ahead += roadnet::length(l);
    while (!g_toGoal && !g_route.empty() && ahead < 420.f && g_route.size() < 200) {
        const Leg n = roadnet::straightOn(g_route.back());
        if (n < 0) break;
        g_route.push_back(n);
        ahead += roadnet::length(n);
    }
}

void lanesOf(Leg l, Pt* p) {
    const int n = std::max(1, roadnet::lanes(l));
    p->lanes = n;
    p->twoWay = roadnet::oncoming(l) > 0;
    p->lo = p->twoWay ? 0.25f : -n * kLane * 0.5f;
    p->hi = p->twoWay ? 0.25f + n * kLane : n * kLane * 0.5f;
    p->loX = p->twoWay ? -roadnet::oncoming(l) * kLane : p->lo;
    p->leg = l;
}

void buildLine() {
    g_line.clear();
    if (g_route.empty()) return;
    const V2 me = dsense::flat(dsense::self().pos);
    // Points every 2 m along the raw route, from a little behind the car.
    std::vector<Pt> raw;
    const V2 a0 = dsense::flat(roadnet::nodeAt(roadnet::from(g_route[0])));
    float off = dsense::dot(me - a0, roadnet::dir(g_route[0])) - kBack * kStep;
    std::vector<Leg> path = g_past;
    for (const Leg l : g_past) off += roadnet::length(l);
    path.insert(path.end(), g_route.begin(), g_route.end());
    size_t li = 0;
    while (int(raw.size()) < kPoints + 16 && li < path.size()) {
        const Leg l = path[li];
        const Vector3 a = roadnet::nodeAt(roadnet::from(l)), b = roadnet::nodeAt(roadnet::to(l));
        const float L = roadnet::length(l);
        if (off > L) { off -= L; ++li; continue; }
        const float k = off / L;  // below 0 behind the first piece
        Pt p;
        p.p = game::vec(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k);
        lanesOf(l, &p);
        raw.push_back(p);
        off += kStep;
    }
    const int n = int(raw.size());
    if (n < 4) return;
    // Round the corners off: over 6 m either side at a street corner, over 16 m on an open road.
    std::vector<float> win(n, 8.f);
    for (int i = 1; i + 1 < n; ++i) {
        const V2 x = dsense::unit(dsense::flat(raw[i].p) - dsense::flat(raw[i - 1].p)), y = dsense::unit(dsense::flat(raw[i + 1].p) - dsense::flat(raw[i].p));
        const bool sharp = std::fabs(dsense::cross(x, y)) > 0.42f || dsense::dot(x, y) < 0;
        // Going the same way well before and well after: a step sideways at a fork, not a corner.
        const V2 b4 = dsense::unit(dsense::flat(raw[std::max(0, i - 7)].p) - dsense::flat(raw[std::max(0, i - 17)].p)),
                 af = dsense::unit(dsense::flat(raw[std::min(n - 1, i + 17)].p) - dsense::flat(raw[std::min(n - 1, i + 7)].p));
        if (i >= 10 && i + 10 < n && (sharp || std::fabs(dsense::cross(x, y)) > 0.12f) && dsense::dot(b4, af) > 0.85f) {
            for (int j = std::max(0, i - 24); j <= std::min(n - 1, i + 24); ++j) win[j] = std::max(win[j], 20.f - std::max(0, std::abs(j - i) - 12) * 0.8f);
            continue;
        }
        if (sharp)
            for (int j = std::max(0, i - 9); j <= std::min(n - 1, i + 9); ++j) if (win[j] < 9.f) win[j] = 3.f;
    }
    // Where the road gains or loses lanes, or forks, its line steps sideways without any real bend: spread that out further.
    for (int i = 1; i < n; ++i) {
        if (raw[i].leg == raw[i - 1].leg || win[i] < 5.f) continue;
        if (std::fabs(raw[i].lo - raw[i - 1].lo) < 0.5f && std::fabs(raw[i].hi - raw[i - 1].hi) < 0.5f &&
            std::fabs(dsense::cross(roadnet::dir(raw[i].leg), roadnet::dir(raw[i - 1].leg))) < 0.1f) continue;
        for (int j = std::max(0, i - 14); j <= std::min(n - 1, i + 14); ++j)
            if (win[j] > 5.f) win[j] = std::max(win[j], 15.f - std::abs(j - i) * 0.5f);
    }
    g_line = raw;
    std::vector<Vector3> src(n), dst(n);
    for (int i = 0; i < n; ++i) src[i] = raw[i].p;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < n; ++i) {
            const int w = std::min({int(win[i]), i, n - 1 - i});
            Vector3 m{};
            for (int j = i - w; j <= i + w; ++j) { m.x += src[j].x; m.y += src[j].y; m.z += src[j].z; }
            const float q = 1.f / float(2 * w + 1);
            dst[i] = game::vec(m.x * q, m.y * q, m.z * q);
        }
        src = dst;
    }
    for (int i = 0; i < n; ++i) {  // lane edges move over gradually where the number of lanes changes
        float a = 0, b = 0, c = 0;
        const int w = std::min({win[i] > 9.f ? 14 : 6, i, n - 1 - i});
        for (int j = i - w; j <= i + w; ++j) { a += raw[j].lo; b += raw[j].hi; c += raw[j].loX; }
        const float q = 1.f / float(2 * w + 1);
        g_line[i].p = src[i];
        g_line[i].lo = a * q;
        g_line[i].hi = b * q;
        g_line[i].loX = c * q;
        const int x = std::max(0, i - 1), y = std::min(n - 1, i + 1);
        g_line[i].t = dsense::unit(dsense::flat(src[y]) - dsense::flat(src[x]));
    }
    // What each bend allows, then room to brake for it.
    for (int i = 0; i < n; ++i) {
        const int w = win[i] < 5.f ? 3 : 8, a = std::max(0, i - w), b = std::min(n - 1, i + w);
        const float bend = std::fabs(std::atan2(dsense::cross(g_line[a].t, g_line[b].t), dsense::dot(g_line[a].t, g_line[b].t))) / std::max(1.f, (b - a) * kStep);
        g_line[i].v = std::clamp(std::sqrt((win[i] < 5.f ? g_m.bend * 0.42f : g_m.bend) / std::max(bend, 1e-4f)), 4.f, 110.f);
    }
    for (int i = 1; i < n; ++i)
        if (g_line[i].leg != g_line[i - 1].leg && roadnet::crossing(roadnet::from(g_line[i].leg)))
            for (int j = std::max(0, i - 4); j <= std::min(n - 1, i + 4); ++j) g_line[j].v = std::min(g_line[j].v, g_m.crossing / 3.6f);
    if (n < kPoints)  // the route ends on this line: stop there
        for (int i = std::max(0, n - 3); i < n; ++i) g_line[i].v = g_toGoal ? 0.f : 5.f;
    for (int i = n - 2; i >= 0; --i) g_line[i].v = std::min(g_line[i].v, std::sqrt(g_line[i + 1].v * g_line[i + 1].v + 2 * g_m.brake * kStep));
    g_at = std::min(kBack, n - 1);
}

// Where a point is along the line, looked for near `hint` (-1: everywhere).
bool place(const Vector3& p, int hint, float* s, float* d, int* at) {
    const int n = int(g_line.size());
    if (n < 4) return false;
    const int a = hint < 0 ? 0 : std::max(0, hint - 15), b = hint < 0 ? n - 1 : std::min(n - 1, hint + 25);
    int best = -1;
    float bd = 1e12f;
    const V2 q = dsense::flat(p);
    for (int i = a; i <= b; ++i) {
        const float z = p.z - g_line[i].p.z;
        if (z < -1.4f || z > 3.2f) continue;  // on a road above or below this one
        const V2 w = q - dsense::flat(g_line[i].p);
        const float k = dsense::dot(w, w);
        if (k < bd) { bd = k; best = i; }
    }
    if (best < 0) return false;
    const V2 w = q - dsense::flat(g_line[best].p);
    const float past = dsense::dot(w, g_line[best].t);
    // Nearest only because everything closer is at another height (a car park under the motorway): not on this road.
    if (best > 0 && best < n - 1 && std::fabs(past) > 3.f * kStep) return false;
    *s = best * kStep + past;
    *d = dsense::dot(w, rightOf(g_line[best].t));
    if (at) *at = best;
    return true;
}
const Pt& ptAt(float s) { return g_line[std::clamp(int(s / kStep + 0.5f), 0, int(g_line.size()) - 1)]; }
Vector3 spot(float s, float d) {
    const float f = std::clamp(s / kStep, 0.f, float(g_line.size()) - 1.001f);
    const int i = std::min(int(f), int(g_line.size()) - 2);
    const float k = f - i;
    const Pt &a = g_line[i], &b = g_line[i + 1];
    const V2 r = rightOf(dsense::unit(a.t * (1 - k) + b.t * k));
    return game::vec(a.p.x + (b.p.x - a.p.x) * k + r.x * d, a.p.y + (b.p.y - a.p.y) * k + r.y * d, a.p.z + (b.p.z - a.p.z) * k);
}

// ---- 2. what's round the car ---------------------------------------------------------------------------------
// Rays along the lanes: solid things, and vehicles further off than the game's own lists reach.
void look(double now) {
    const float reach = std::clamp(dsense::self().speed * 4.5f, 50.f, 260.f);
    for (int k = 0; k < 12; ++k, ++g_ray) {
        const int seg = int(g_ray / 5 % 7), lane = int(g_ray % 5);
        const float s0 = g_s + dsense::self().halfL + 0.5f + seg * (reach / 7), s1 = s0 + reach / 7 + 2.f;
        if (s1 > (g_line.size() - 2) * kStep) continue;
        const Pt& p = ptAt(s0);
        const float d = lane == 4 ? g_target + 0.6f : p.lo + kLane * (lane + 0.5f);
        if (d > p.hi) continue;
        Vector3 a = spot(s0, d), b = spot(s1, d);
        // Low enough for a sports car, and high enough for a trailer it would see straight under.
        const float up = g_ray / 35 % 2 ? 1.5f : 0.7f;
        a.z += up;
        b.z += up;
        Entity e;
        Vector3 at{}, nrm{};
        if (!game::rayHit(a, b, 1 | 2 | 16, g_v, &e, &at, &nrm)) continue;
        if (e.valid() && ENTITY::IS_ENTITY_A_VEHICLE(e)) { if (dsense::spotted(e, now)) { ++g_found; g_furthest = std::max(g_furthest, game::dist(at, dsense::self().pos)); } continue; }
        if (std::fabs(nrm.z) > 0.6f) continue;  // the road itself, going up
        if (e.valid() && ENTITY::IS_ENTITY_A_PED(e)) continue;
        // Loads, trailers and parts ride on vehicles as objects of their own: not walls.
        if (e.valid() && ENTITY::GET_ENTITY_SPEED(e) > 0.7f) continue;
        bool known = false;
        for (const dsense::Car& c : dsense::cars())
            if (game::dist(c.pos, at) < c.halfL + 1.5f) known = true;
        for (Solid& o : g_solids)
            if (game::dist(o.p, at) < 1.5f) { o.until = now + 1.2; known = true; }
        if (!known && g_solids.size() < 24) {
            g_solids.push_back({at, now + 1.2});
        }
    }
    for (size_t i = 0; i < g_solids.size();)
        if (now > g_solids[i].until) { g_solids[i] = g_solids.back(); g_solids.pop_back(); } else ++i;
}

std::vector<Thing> gather() {
    std::vector<Thing> out;
    const float end = (g_line.size() - 1) * kStep;
    for (const dsense::Car& c : dsense::cars()) {
        Thing o;
        int at = 0;
        if (!place(c.pos, -1, &o.s, &o.d, &at)) continue;
        const Pt& p = g_line[at];
        if (o.s < -20.f || o.s > end || std::fabs(o.d) > 40.f) continue;
        const V2 v = dsense::flat(c.vel);
        o.vs = dsense::dot(v, p.t);
        o.vd = dsense::dot(v, rightOf(p.t));
        const float al = std::fabs(dsense::dot(c.fwd, p.t)), x = std::sqrt(std::max(0.f, 1 - al * al));
        o.el = c.halfL * al + c.halfW * x;
        o.ew = c.halfW * al + c.halfL * x;
        o.onRoad = al > 0.9f && o.d > p.loX - 1.f && o.d < p.hi + 1.f;
        out.push_back(o);
    }
    for (const dsense::Walker& w : dsense::walkers()) {
        Thing o;
        int at = 0;
        if (!place(w.pos, -1, &o.s, &o.d, &at)) continue;
        if (o.s < g_s - 6 || std::fabs(o.d) > 20.f) continue;
        const Pt& p = g_line[at];
        o.vs = dsense::dot(dsense::flat(w.vel), p.t);
        o.vd = dsense::dot(dsense::flat(w.vel), rightOf(p.t));
        o.el = o.ew = 0.4f;
        o.soft = true;
        o.kind = 'w';
        out.push_back(o);
    }
    for (const Solid& w : g_solids) {
        Thing o;
        if (!place(w.p, -1, &o.s, &o.d, nullptr)) continue;
        o.el = 0.4f;
        o.ew = 0.5f;
        o.kind = 'o';
        out.push_back(o);
    }
    return out;
}

// ---- 3. trying a path out ------------------------------------------------------------------------------------
float ease(float u) { return u <= 0 ? 0.f : u >= 1 ? 1.f : u * u * u * (10 + u * (-15 + 6 * u)); }
// From d0 moving sideways at vd0 to d1 in T seconds, without a jerk at either end.
float glide(float t, float d0, float vd0, float d1, float T) {
    const float u = std::min(1.f, t / T), q = 1 - u;
    return d0 + (d1 - d0) * ease(u) + vd0 * t * q * q * q;
}
float sideways(const Thing& o, float t) { return o.d + o.vd * (o.onRoad ? (1 - std::exp(-0.8f * t)) / 0.8f : t); }

Plan tryOut(const std::vector<Thing>& things, const Move& mv, int brake, double now) {
    Plan out;
    const float to = mv.to, done = float(now - mv.at);  // seconds into the change of lane
    out.d = to;
    out.move = mv;
    out.brake = brake;
    const dsense::Self& me = dsense::self();
    const float v0 = std::max(0.f, me.speed);
    float s = g_s, v = v0, cost = 0, t = 0, mt = done;  // mt: how far into the change of lane
    const float hold = brake == 2 ? -kFullBrake : -5.f;
    for (int k = 0; k < 38; ++k) {
        const float h = k < 20 ? 0.1f : 0.2f;
        const float vmax = std::min({g_want, ptAt(s).v, ptAt(s + 1.f + v * 0.45f).v, g_off ? 7.f : 200.f});
        float a = std::clamp((vmax - v) * 2.5f, -g_m.brake * 1.5f, g_m.push);
        if (brake && t < 2.2f) a = std::min(a, hold);
        const float d = glide(mt, mv.d0, mv.vd0, to, mv.T);
        for (const Thing& o : things) {
            if (o.s < g_s - me.halfL && !o.soft) {
                // Coming up from behind: in your own lane that's for them to brake; moving over, only with room for it.
                const float back = g_s - o.s - me.halfL - o.el, dv = o.vs - v0;
                if (std::fabs(g_d - o.d) < me.halfW + o.ew + 0.2f && back > 0.f) continue;
                if (back > 1.5f && (dv < 0.5f || dv * dv / (2 * back) < 1.5f)) continue;
            }
            const float os = o.s + o.vs * t, gap = os - s - me.halfL - o.el;
            if (gap > 220.f || os < s - 30.f) continue;
            const float side = std::fabs(d - sideways(o, t)) - me.halfW - o.ew;
            const float room = o.soft ? 0.5f : g_m.room;
            if (gap < 0.4f) {
                if (os - s < -(me.halfL + o.el + 0.4f)) continue;  // behind
                if (side < 0.12f) {  // touching
                    if (os > s && v - o.vs > 1.f && t < 0.25f) a = -kFullBrake;
                    cost += (0.5f - side) * 250.f * h;  // already touching: away from it is better than along it
                    const bool fromBehind = o.s < g_s - me.halfL && o.vs > v;
                    if (out.hit < 0) {
                        out.hit = t;
                        out.why = o;
                        cost += (fromBehind ? 1200.f : 4000.f) - 500.f * std::min(t, 6.f) + 12.f * std::fabs(v - o.vs);
                    }
                } else {
                    // The further off, the less sure where it will be.
                    out.clear = std::min(out.clear, side - (o.onRoad ? std::min(0.7f, 0.25f * t) : 0.f));
                }
                continue;
            }
            const float dv = v - o.vs;
            // Past close traffic only so much faster than it goes: it may move over.
            if (o.onRoad && side < 2.f && dv > g_m.past && gap < dv * 1.5f) a = std::min(a, std::max(-(dv - g_m.past) * 1.2f, -g_m.brake));
            const bool nowIn = side < room * 0.6f;
            if (!nowIn && dv < 0.5f) continue;
            // Still in its way by the time you'd be there?
            const float ttc = dv > 0.5f ? gap / dv : 99.f, t2 = t + std::min(ttc, 4.f);
            const bool then = std::fabs(glide(mt + t2 - t, mv.d0, mv.vd0, to, mv.T) - sideways(o, t2)) - me.halfW - o.ew < room * 0.6f + std::clamp(dv * 0.014f, 0.f, 0.6f);  // the faster, the wider
            if (!((then && ttc < 12.f) || (nowIn && ttc > 90.f))) continue;
            // Behind something standing still it keeps room to pull out round it; on a narrow road more.
            const float keep = (o.soft ? 2.f : o.vs > 1.f ? 3.f : ptAt(s).lanes > 1 ? 4.f : 6.f) + g_m.gap * std::max(0.f, o.vs), left = std::max(0.2f, gap - keep);
            const float need = dv > 0 ? dv * dv / (2 * left) : 0.f;
            // Brake when it takes about as much as is comfortable; close behind it, go at its speed.
            if (need > g_m.brake * 0.55f && k == 0 && out.hit < 0 && -need * 1.1f < a) out.why = o;
            if (need > g_m.brake * 0.55f) a = std::min(a, -need * 1.1f);
            else if (gap < keep + 4.f && k == 0 && out.hit < 0) out.why = o;
            if (need <= g_m.brake * 0.55f && gap < keep + 4.f) a = std::min(a, std::clamp((gap - keep) * 0.8f - dv * 1.2f, -g_m.brake, g_m.push));
        }
        a = std::max(a, -kFullBrake);
        if (k == 0) out.acc = a;
        cost += (std::max(0.f, vmax - v) / std::max(8.f, vmax)) * 14.f * h;
        if (a < -3.f) cost += (-a - 3.f) * 0.45f * h;
        v = std::max(0.f, v + a * h);
        s += v * h;
        mt += h * std::min(1.f, v / kRoll);
        t += h;
    }
    if (out.clear < g_m.room + 0.4f) cost += (g_m.room + 0.4f - out.clear) * 7.f;
    out.cost = cost;
    return out;
}

// The side the route leaves by: 1 for right, -1 for left, 0 for straight on; and how far off that is.
float turnSide(float* dist) {
    const float v = std::max(8.f, dsense::self().speed);
    for (size_t i = size_t(g_at); i + 1 < g_line.size(); ++i) {
        const float s = i * kStep - g_s;
        if (s > v * 7.f) break;
        if (g_line[i].leg == g_line[i + 1].leg) continue;
        const Leg a = g_line[i].leg, b = g_line[i + 1].leg;
        const std::vector<int> rs = roadnet::roadsAt(roadnet::to(a));
        if (rs.size() < 3) continue;
        const V2 x = roadnet::dir(a), y = roadnet::dir(b);
        const float t = std::atan2(dsense::cross(x, y), dsense::dot(x, y));
        // Compared with the other ways on from here: a motorway exit hardly turns, but it's on one side.
        for (const int r : rs) {
            if (r == (a >> 1) || r == (b >> 1)) continue;
            for (int k = 0; k < 2; ++k) {
                const Leg o = r * 2 + k;
                if (roadnet::from(o) != roadnet::to(a) || roadnet::lanes(o) <= 0) continue;
                const V2 z = roadnet::dir(o);
                const float u = std::atan2(dsense::cross(x, z), dsense::dot(x, z));
                if (std::fabs(u) > 2.6f || std::fabs(u - t) < 0.03f) continue;
                *dist = s;
                return t < u ? 1.f : -1.f;
            }
        }
    }
    return 0;
}

void plan(double now) {
    const std::vector<Thing> things = gather();
    const dsense::Self& me = dsense::self();
    const Pt &here = ptAt(g_s), &soon = ptAt(g_s + std::clamp(me.speed * 1.2f, 6.f, 60.f));
    const float lo = std::max(here.lo, soon.lo), hi = std::max(lo + 3.f, std::min(here.hi, soon.hi));
    const float vd0 = dsense::dot(dsense::flat(me.vel), rightOf(here.t));
    float turnAt = 0;
    const float turn = turnSide(&turnAt);
    std::vector<float> tos;
    const int n = std::max(1, int(std::lround((hi - lo) / kLane)));
    const float w = (hi - lo) / n;
    for (int i = 0; i < n; ++i) {
        tos.push_back(lo + w * (i + 0.5f));
        if (g_m.squeeze && i) tos.push_back(lo + w * i);
    }
    const size_t proper = tos.size();
    const bool slow = (g_tries && me.speed < 10.f) || (me.speed < 6.f && g_blockedSince > 0 && now - g_blockedSince > 2.5);
    if (soon.twoWay && here.twoWay && (g_m.oncoming || slow)) tos.push_back(-kLane * 0.5f);
    if (slow) { tos.push_back(lo - 1.2f); tos.push_back(hi + 1.0f); }
    // Staying at the side it's at is always possible: for letting a car by that has the lane.
    const float stay = std::clamp(g_d + vd0 * 0.4f, here.loX + 1.f, here.hi + 4.f);
    const size_t iStay = tos.size();
    tos.push_back(stay);
    Plan best;
    for (size_t i = 0; i < tos.size(); ++i) {
        // Carries on with the change of lane it's making, unless it was pushed off it; a new one starts from here.
        Move mv = g_plan.move;
        const bool same = g_planAt > 0 && std::fabs(tos[i] - mv.to) < 0.7f && std::fabs(glide(float(now - mv.at), mv.d0, mv.vd0, mv.to, mv.T) - g_d) < 0.8f;
        if (same) {
            mv.to = tos[i];
        } else {
            const float by = std::fabs(tos[i] - g_d);
            mv.d0 = g_d;
            mv.vd0 = vd0;
            mv.to = tos[i];
            mv.at = now;
            // A car can only move sideways by rolling forwards.
            mv.T = std::max({0.7f, std::sqrt(5.8f * by / g_m.side), by / std::max(0.5f * kRoll, 0.35f * me.speed)});
        }
        for (int b = 0; b < 3; ++b) {
            Plan p = tryOut(things, mv, b, now);
            p.cost += std::fabs(tos[i] - g_target) * 0.22f + b * 0.3f;
            if (std::fabs(tos[i] - g_target) < 0.6f) p.cost -= now - g_plan.move.at < g_plan.move.T ? 2.5f : 0.35f;  // sticks with what it decided, above all halfway across
            p.cost += std::fabs(std::remainder(tos[i] - (lo + w * 0.5f), w)) / w * 1.2f;
            if (i == iStay) p.cost += 1.f + 2.f * std::max({0.f, lo + 1.f - stay, stay - hi + 1.f});
            else if (i >= proper) p.cost += tos[i] < 0 && here.twoWay ? 5.f : 2.5f;
            if (turn != 0) {
                const float far_ = turn > 0 ? hi - w * 0.5f - tos[i] : tos[i] - (lo + w * 0.5f);
                p.cost += std::max(0.f, far_) * std::clamp(1.8f - turnAt / std::max(8.f, me.speed) * 0.3f, 0.05f, 1.6f);
            }
            if (p.cost < best.cost) best = p;
            if (b == 0 && p.hit < 0 && p.acc > -2.f) break;  // nothing in the way: braking harder can't be better
        }
    }
#ifdef RIPTIDE_TRACE
    static double nextLog = 0;
    if ((best.hit >= 0 || best.acc < -6.f || (me.speed < 1 && g_blockedSince > 0)) && now > nextLog) {
        nextLog = now + 0.5;
        const Thing& o = best.why;
        util::log("pilot: %.0f km/h at d %.1f -> %.1f, %.1f m/s2%s: %s %.0f m ahead at d %.1f (%.1f x %.1f) going %.0f km/h, sideways %.1f; bend %.0f", me.speed * 3.6f, g_d, best.d, best.acc,
                  best.hit >= 0 ? util::fmt(", would touch in %.1f s", best.hit).c_str() : "", o.kind == 'c' ? "car" : o.kind == 'w' ? "person" : "solid", o.s - g_s, o.d, o.el, o.ew, o.vs * 3.6f, o.vd, here.v * 3.6f);
    }
    static double nextTrace = 0;
    if (now > nextTrace) {
        nextTrace = now + 0.25;
        static FILE* f = _wfopen((util::dataDir() + L"trace.csv").c_str(), L"a");
        if (f) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            fprintf(f, "T,%02d:%02d:%02d.%03d,%.2f,%.2f,%.3f,%.3f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,%.2f\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, me.pos.x, me.pos.y, me.fwd.x, me.fwd.y, me.speed, g_d, best.d, best.acc, best.hit, int(g_act == Act::Back) + 2 * int(g_off), here.v);
            for (int i = std::max(0, int(g_s / kStep) - 5); i < int(g_line.size()) && i < int(g_s / kStep) + 45; i += 2) {
                const V2 x = rightOf(g_line[i].t);
                const Vector3& q = g_line[i].p;
                fprintf(f, "L,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f\n", q.x, q.y, q.x + x.x * g_line[i].lo, q.y + x.y * g_line[i].lo, q.x + x.x * g_line[i].hi, q.y + x.y * g_line[i].hi);
            }
            for (const dsense::Car& c : dsense::cars()) fprintf(f, "C,%.1f,%.1f,%.2f,%.2f,%.1f,%.1f,%.1f,%.1f\n", c.pos.x, c.pos.y, c.fwd.x, c.fwd.y, c.halfL, c.halfW, c.vel.x, c.vel.y);
            for (const dsense::Walker& w : dsense::walkers()) fprintf(f, "W,%.1f,%.1f\n", w.pos.x, w.pos.y);
            for (const Solid& w : g_solids) fprintf(f, "S,%.1f,%.1f\n", w.p.x, w.p.y);
            fflush(f);
        }
    }
#endif
    if (best.hit >= 0) ++g_noway;
    if (std::fabs(best.d - g_target) > 1.5f) ++g_passes;
    if (best.acc < -9.f && g_acc >= -9.f) ++g_hard;
    g_target = best.d;
    g_plan = best;
    g_acc = best.acc;
    g_planAt = now;
}

// ---- 4. steering and speed -----------------------------------------------------------------------------------
void move(float want, float yaw, float dt, float grip) {
    // Change only the forward and sideways parts of the speed: bumps, hills and jumps stay the game's.
    const Vector3 at = game::coords(g_v), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(g_v), r1 = game::offset(g_v, 1.f, 0, 0);
    const Vector3 r = game::vec(r1.x - at.x, r1.y - at.y, r1.z - at.z);
    Vector3 v = vh::invoke<Vector3>(kSpeedVector, g_v, FALSE);
    const float df = want - (v.x * f.x + v.y * f.y + v.z * f.z), dr = -(v.x * r.x + v.y * r.y + v.z * r.z) * std::min(1.f, dt * grip);
    v.x += f.x * df + r.x * dr;
    v.y += f.y * df + r.y * dr;
    v.z += f.z * df + r.z * dr;
    ENTITY::SET_ENTITY_VELOCITY(g_v, v);
    Vector3 w = vh::invoke<Vector3>(kTurnSpeed, g_v);
    w.z = yaw;
    ENTITY::SET_ENTITY_ANGULAR_VELOCITY(g_v, w);
}

// The braking (m/s2) it would take to stay out of whatever is straight ahead on a bend of curvature k, met within `within` s.
float needsBrake(float v, float k, float within, float spare) {
    const dsense::Self& me = dsense::self();
    float most = 0;
    for (const dsense::Car& c : dsense::cars()) {
        const V2 w = dsense::flat(c.pos) - dsense::flat(me.pos);
        const float x = dsense::dot(w, me.fwd), al = std::fabs(dsense::dot(c.fwd, me.fwd)), xs = std::sqrt(std::max(0.f, 1 - al * al));
        const float el = c.halfL * al + c.halfW * xs, ew = c.halfW * al + c.halfL * xs, gap = x - me.halfL - el;
        if (x <= 0 || gap > 120.f || std::fabs(c.pos.z - me.pos.z) > 3.f) continue;
        const float dv = v - dsense::dot(dsense::flat(c.vel), me.fwd);
        // Nose to tail at walking pace: not a centimetre further (it backs up when that's no way out).
        if (dv > 0.05f && gap < 0.5f && x > me.halfL && std::fabs(dsense::cross(me.fwd, w)) < me.halfW + ew - 0.05f) return 99.f;
        if (dv < 1.f) continue;
        const float tt = std::max(0.f, gap) / dv, y = dsense::cross(me.fwd, w) + dsense::cross(me.fwd, dsense::flat(c.vel)) * tt - 0.5f * k * (v * tt) * (v * tt);
        if (std::fabs(y) > me.halfW + ew + 0.1f || tt > within) continue;
        most = std::max(most, dv * dv / (2 * std::max(0.3f, gap - spare)));
    }
    return most;
}

void follow(double now, float dt) {
    const dsense::Self& me = dsense::self();
    if (!VEHICLE::IS_VEHICLE_ON_ALL_WHEELS(g_v)) return;  // in the air
    const float v = std::max(0.f, me.speed), ahead = std::clamp(v * 0.5f, 4.f, 28.f);
    const Pt& q = ptAt(g_s + ahead);
    const float d = std::clamp(glide(float(now - g_plan.move.at) + ahead / std::max(v, 4.f), g_plan.move.d0, g_plan.move.vd0, g_plan.d, g_plan.move.T), q.loX + 0.9f, q.hi + 1.2f);
    const V2 w = dsense::flat(spot(g_s + ahead, d)) - dsense::flat(me.pos);
    const float al = std::atan2(dsense::cross(me.fwd, w), dsense::dot(me.fwd, w));
    float yaw = 2.f * v * std::sin(al) / std::max(3.f, dsense::len(w));
    if (std::fabs(al) > 1.5f) yaw = (al > 0 ? 1.f : -1.f) * v / kTightest;
    const float lim = std::min(v / kTightest, g_m.side * 2.2f / std::max(v, 1.f));
    if (v < kRoll) g_plan.move.at += dt * (1 - v / kRoll);
    // Kept separately from the car's real speed: standing still, the brakes it holds itself with eat a small push every frame.
    g_speed = std::clamp(g_speed + g_acc * dt, std::max(0.f, v - 1.5f), v + 1.5f);
    yaw = std::clamp(yaw, -lim, lim);
    // The last word, whatever the plan thinks.
    if (needsBrake(v, yaw / std::max(v, 1.f), 1.2f, 0.6f) > 8.f) {
        g_speed = std::min(g_speed, std::max(0.f, v - kFullBrake * dt));
        ++g_shield;
    }
    move(g_speed, yaw, dt, 12.f);
}

// ---- the route -----------------------------------------------------------------------------------------------
float farFrom(Leg l, const Vector3& p) {
    const V2 a = dsense::flat(roadnet::nodeAt(roadnet::from(l))), w = dsense::flat(p) - a, u = roadnet::dir(l);
    const V2 off = w - u * std::clamp(dsense::dot(w, u), 0.f, roadnet::length(l));
    return dsense::len(off);
}

void seek(double now);
bool relocate() {
    const dsense::Self& me = dsense::self();
    const Leg l = roadnet::legAt(me.pos, me.fwd);
    if (l < 0) return false;
    g_route.assign(1, l);
    g_past.clear();
    g_toGoal = false;
    extend();
    buildLine();
    seek(util::now());
    return g_line.size() >= 4 && place(me.pos, -1, &g_s, &g_d, &g_at);
}

void pickWander() {
    const dsense::Self& me = dsense::self();
    std::uniform_real_distribution<float> turn(-1.2f, 1.2f), away(600.f, 1700.f);
    const float a = std::atan2(me.fwd.y, me.fwd.x) + turn(g_rng), r = away(g_rng);
    dsense::Edge e;
    g_goal = game::vec(me.pos.x + std::cos(a) * r, me.pos.y + std::sin(a) * r, me.pos.z);
    if (dsense::closestRoad(g_goal, &e)) g_goal = e.a;
}

// The route changes under the car: keep the part being driven, join the new one where they meet.
bool adopt(const std::vector<Leg>& r) {
    if (r.empty()) return false;
    for (size_t i = 0; i < g_route.size(); ++i)
        if (g_route[i] == r[0]) {
            g_route.resize(i);
            g_route.insert(g_route.end(), r.begin(), r.end());
            return true;
        }
    return false;  // already past where it begins
}

// Looks for the way from a point far enough ahead that a change there is no swerve.
void seek(double now) {
    float ahead = 0;
    size_t i = 0;
    while (i + 1 < g_route.size() && ahead < 15.f + dsense::self().speed * 6.f) ahead += roadnet::length(g_route[++i]);
    dsense::Edge e;
    Vector3 goal = g_goal;
    if (dsense::closestRoad(goal, &e)) {  // its height, once the roads there are loaded
        const float a = game::dist(game::vec(e.a.x, e.a.y, 0), game::vec(goal.x, goal.y, 0)), b = game::dist(game::vec(e.b.x, e.b.y, 0), game::vec(goal.x, goal.y, 0));
        if (std::min(a, b) < 120.f) goal = a < b ? e.a : e.b;
    }
    g_search.begin(g_route[i], goal, true);
    g_nextSearch = now + 3;
}
float routeLeft() {
    float l = -g_s;
    for (const Leg x : g_route) l += roadnet::length(x);
    return l;
}
}  // namespace

void set(const Manner& m, float speed) { g_m = m; g_want = speed; }

void begin(const Vehicle& v, const Manner& m, Vector3 goal, bool wander) {
    g_v = v;
    g_m = m;
    g_goal = goal;
    g_wander = wander;
    g_past.clear();
    g_route.clear();
    g_line.clear();
    g_solids.clear();
    g_toGoal = false;
    g_search = roadnet::Search();
    g_nextPlan = g_nextLine = g_nextSearch = 0;
    g_offSince = g_blockedSince = g_pushSince = -1;
    g_act = Act::Drive;
    g_plan = Plan();
    g_planAt = 0;
    g_found = g_shield = 0;
    g_furthest = 0;
    g_tries = g_hard = g_passes = g_noway = 0;
    g_target = g_acc = g_speed = 0;
}
void end() { g_route.clear(); g_line.clear(); g_v = Vehicle(); }

Step update(double now, float dt) {
    const dsense::Self& me = dsense::self();
    if (g_route.empty()) {
        if (g_wander) pickWander();
        if (!relocate()) return Step::Lost;
        const Pt& p = ptAt(g_s);
        g_target = std::clamp(g_d, p.lo + 1.f, std::max(p.lo + 1.f, p.hi - 1.f));
        g_planAt = 0;
        util::log("pilot: on the road, %d pieces ahead, %.1f m right of its line", int(g_route.size()), g_d);
    }
    // The route, a little at a time.
    if (g_search.running()) {
        if (g_search.step(me.speed < 3.f ? 5.0 : 1.5)) {
            util::log("pilot: route %s, %d pieces (%s)", g_search.reached() ? "found" : "goes part of the way", int(g_search.route().size()), roadnet::summary().c_str());
            const bool ok = adopt(g_search.route());
            g_toGoal = ok && g_search.reached();
            g_nextLine = 0;
            g_nextSearch = now + (g_toGoal ? 1e9 : ok ? 4.0 : 0.0);
        }
    } else if (now > g_nextSearch && !g_toGoal && routeLeft() < 900.f) {  // the goal wasn't within the loaded roads yet
        seek(now);
    }
    // Pieces behind the car drop off the front: the route starts at whichever of the next few pieces it's nearest to.
    // (Being past the end of a piece says little: a short piece across a junction can point any way.)
    bool passed = false;
    size_t near_ = 0;
    float nd = farFrom(g_route[0], me.pos), run = 0;
    for (size_t j = 1; j < g_route.size() && run < 40.f; ++j) {
        const float f = farFrom(g_route[j], me.pos);
        if (f < nd + 0.01f && dsense::dot(roadnet::dir(g_route[j]), me.fwd) > -0.4f) { nd = f; near_ = j; }
        run += roadnet::length(g_route[j]);
    }
    if (near_) {
        g_past.insert(g_past.end(), g_route.begin(), g_route.begin() + near_);
        g_route.erase(g_route.begin(), g_route.begin() + near_);
        float kept = 0;
        size_t k = g_past.size();
        while (k > 0 && kept < 110.f) kept += roadnet::length(g_past[--k]);
        g_past.erase(g_past.begin(), g_past.begin() + k);
        passed = true;
    }
    if (passed || now > g_nextLine) {
        g_nextLine = now + 0.25;
        extend();
        buildLine();
        if (!place(me.pos, g_at, &g_s, &g_d, &g_at) && !place(me.pos, -1, &g_s, &g_d, &g_at)) g_line.clear();
    } else {
        place(me.pos, g_at, &g_s, &g_d, &g_at);
    }
    if (g_line.size() < 4) { g_route.clear(); return Step::Lost; }
    if (g_wander && g_toGoal && (g_line.size() - 1) * kStep - g_s < 250.f) {  // somewhere new before it gets there
        pickWander();
        g_toGoal = false;
        g_search.begin(g_route.back(), g_goal, true);
    }
    // Off the line (knocked away, spun round): find the road again.
    const Pt p = ptAt(g_s);
    const bool off = g_d < p.loX - 5.f || g_d > p.hi + 6.f || dsense::dot(p.t, me.fwd) < -0.2f;
    if (!off) g_offSince = -1;
    else if (g_offSince < 0) g_offSince = now;
    else if (now - g_offSince > (g_d > p.loX - 5.f && g_d < p.hi + 6.f ? 6.0 : 1.2)) {  // facing the other way: time to turn round
        g_offSince = now;
        g_route.clear();
        return Step::Driving;
    }
    look(now);
    g_off = off;
    if (me.speed < 1.2f && g_want > 2.f) { if (g_blockedSince < 0) g_blockedSince = now; }
    else if (me.speed > 4.f) { g_blockedSince = -1; if (me.speed > 9.f) g_tries = 0; }
    if (g_act == Act::Back) {
        bool clear = !game::rayHit(game::offset(g_v, 0, -me.halfL, 0.5f), game::offset(g_v, 0, -me.halfL - 2.5f, 0.6f), 1 | 2 | 16, g_v, nullptr, nullptr, nullptr);
        for (const dsense::Car& c : dsense::cars()) {
            const V2 w = dsense::flat(c.pos) - dsense::flat(me.pos);
            const float b = -dsense::dot(w, me.fwd);
            const float al = std::fabs(dsense::dot(c.fwd, me.fwd)), x = std::sqrt(std::max(0.f, 1 - al * al));
            const float el = c.halfL * al + c.halfW * x, ew = c.halfW * al + c.halfL * x;
            if (b > 0 && b < me.halfL + el + 1.0f + std::max(0.f, dsense::dot(dsense::flat(c.vel), me.fwd)) && std::fabs(dsense::cross(me.fwd, w)) < me.halfW + ew + 0.2f) clear = false;
        }
        if (now > g_actUntil || !clear) {
            g_act = Act::Drive;
            g_blockedSince = now - 1.0;
            g_nextPlan = 0;
        } else {  // backing up turns the nose towards the line
            const float want = std::atan2(dsense::cross(me.fwd, p.t), dsense::dot(me.fwd, p.t));
            g_speed = std::max(std::min(g_speed, me.speed + 1.f) - 5.f * dt, -4.f);
            move(g_speed, std::clamp(want, -0.6f, 0.6f), dt, 12.f);
        }
        return Step::Driving;
    }
    // Pushing against something it doesn't see: no use waiting.
    if (g_acc > 1.f && g_speed > 1.f && std::fabs(me.speed) < 0.5f) { if (g_pushSince < 0) g_pushSince = now; }
    else g_pushSince = -1;
    if ((g_blockedSince > 0 && now - g_blockedSince > (g_tries ? 4.0 : 7.0)) || (g_pushSince > 0 && now - g_pushSince > 1.2)) {
        g_pushSince = -1;
        ++g_tries;
        if (g_tries < 4) util::log("pilot: stuck at %.0f %.0f, backing up (%d)", me.pos.x, me.pos.y, g_tries);
        if (g_tries == 1) g_jamSince = now - 7;
        if (g_tries > 3) {
            if (now - g_jamSince > 45) return Step::Stuck;
            g_tries = 3;  // boxed in by traffic, most likely at a light: that clears
            g_blockedSince = now;
            return Step::Driving;
        }
        if (g_tries == 3) { roadnet::avoid(g_route[std::min<size_t>(1, g_route.size() - 1)], now + 60); g_route.clear(); }
        g_act = Act::Back;
        g_actUntil = now + 2.0 + 0.7 * g_tries;
        g_blockedSince = now;
        return Step::Driving;
    }
    if (now >= g_nextPlan) {
        g_nextPlan = now + kPlanEvery;
        plan(now);
    }
    if (g_toGoal && !g_wander && (g_line.size() - 1) * kStep - g_s < 7.f) return Step::Arrived;
    follow(now, dt);
    return Step::Driving;
}

// The last way out: back on the road, in the middle of a lane with nothing near, facing the way it goes.
bool putBack() {
    const dsense::Self& me = dsense::self();
    Leg l = roadnet::legAt(me.pos, me.fwd);
    if (l < 0) return false;
    float gone = 0;
    for (int i = 0; i < 60 && gone < 400.f; ++i) {
        const Vector3 &a = roadnet::nodeAt(roadnet::from(l)), &b = roadnet::nodeAt(roadnet::to(l));
        const V2 u = roadnet::dir(l), rt = rightOf(u);
        const int n = std::max(1, roadnet::lanes(l));
        const float L = roadnet::length(l), lo = roadnet::oncoming(l) > 0 ? 0.25f : -n * kLane * 0.5f;
        for (float x = 4.f; x < L; x += 12.f)
            for (int k = 0; k < n; ++k) {
                const float d = lo + kLane * (k + 0.5f), f = x / L;
                const Vector3 p = game::vec(a.x + (b.x - a.x) * f + rt.x * d, a.y + (b.y - a.y) * f + rt.y * d, a.z + (b.z - a.z) * f);
                if (game::dist(p, me.pos) < 12.f) continue;  // not back into the same spot
                bool clear = true;
                for (const dsense::Car& c : dsense::cars()) clear &= game::dist(c.pos, p) > 14.f;
                for (const dsense::Walker& w : dsense::walkers()) clear &= game::dist(w.pos, p) > 6.f;
                const Vector3 up = game::vec(p.x - u.x * 3, p.y - u.y * 3, p.z + 1.f), on = game::vec(p.x + u.x * 3, p.y + u.y * 3, p.z + 1.f);
                if (!clear || game::rayHit(up, on, 1 | 2 | 16, g_v, nullptr, nullptr, nullptr)) continue;
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_v, game::vec(p.x, p.y, p.z + 0.9f), FALSE, FALSE, FALSE, 0.f);
                ENTITY::SET_ENTITY_HEADING(g_v, std::atan2(-u.x, u.y));
                ENTITY::SET_ENTITY_VELOCITY(g_v, Vector3{});
                VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(g_v, FALSE, 0, FALSE);
                util::log("pilot: put back on the road at %.0f %.0f, %.0f m from where it was stuck", p.x, p.y, game::dist(p, me.pos));
                g_route.clear();
                g_line.clear();
                g_tries = 0;
                g_speed = 0;
                g_act = Act::Drive;
                g_blockedSince = g_pushSince = g_offSince = -1;
                return true;
            }
        gone += L;
        const Leg nx = roadnet::straightOn(l);
        if (nx < 0) break;
        l = nx;
    }
    return false;
}

bool guard(const Vehicle& v, float dt) {
    g_v = v;
    const dsense::Self& me = dsense::self();
    if (me.speed < 1.5f || !VEHICLE::IS_VEHICLE_ON_ALL_WHEELS(v)) return false;
    const Vector3 w = vh::invoke<Vector3>(kTurnSpeed, v);
    const float need = needsBrake(me.speed, w.z / std::max(me.speed, 3.f), 4.f, 2.f);
    if (need < 4.f) return false;
    move(std::max(0.f, me.speed - std::min(need * 1.2f, kFullBrake) * dt), w.z, dt, 0.f);
    ++g_shield;
    return true;
}

void contact() {
    if (g_line.size() < 4) return;
    for (const dsense::Car& c : dsense::cars()) {
        if (!c.touching) continue;
        float s = 0, d = 0;
        const bool on = place(c.pos, -1, &s, &d, nullptr);
        util::log("pilot:   at %.0f %.0f %.1f (road %.1f), d %.1f -> %.1f, %.1f m/s2, off %d; it's %s: %.1f m ahead at d %.1f, z %.1f, half size %.1f x %.1f, seen for %.1f s; plan hit %.1f", dsense::self().pos.x,
                  dsense::self().pos.y, dsense::self().pos.z, g_line.empty() ? 0.f : ptAt(g_s).p.z, g_d, g_target, g_acc, int(g_off), on ? "on the line" : "not placed", s - g_s, d, c.pos.z, c.halfL, c.halfW,
                  util::now() - c.since, g_plan.hit);
    }
}

std::string state() {
    if (g_line.empty()) return "no line";
    const Pt& p = ptAt(g_s);
    return util::fmt("%d legs%s, %.1f right of line (lanes %.1f to %.1f%s), going to %.1f, %+.1f m/s2, bend allows %.0f km/h, clear %.1f, hit %.1f, %d solids; "
                     "%d lane changes, %d hard brakes, %d no way out, rays found %d up to %.0f m, %d last-moment brakes",
                     int(g_route.size()), g_toGoal ? " to the goal" : "", g_d, p.lo, p.hi, p.twoWay ? " two-way" : "", g_target, g_acc, p.v * 3.6f, g_plan.clear, g_plan.hit,
                     int(g_solids.size()), g_passes, g_hard, g_noway, g_found, g_furthest, g_shield);
}
}  // namespace dpilot
