// Riptide Motion (1.21.0): hanging on to a plane, the same as in the Riptide Motion desktop app.
//
// This is body.js and ride.js of the app, line for line in C++. Everything happens in the frame of the spot he hangs on,
// which goes wherever the plane goes: the hull is ahead of him (+z), +y is up along it, +x is his left hand and the nose of
// the plane. On the plane's other side it is all mirrored. What holds him are places on the hull, found by rays (holds()), so
// any shape of plane will do; no joint goes further than a body lets it. No game and no Windows in here, so
// tests/rride_test.cpp can ride the app's planes through it and compare the numbers. Change the app first, then this, then
// run that test. The moves themselves are generated (rride_moves.inc).
#pragma once

#include <functional>
#include <vector>

#include "rfight.h"

namespace rride {
using namespace rfight;

struct RideMove {
    const char* name;
    double lead, hit, free, len, kick, up;  // lead: how long before the blow the fist is guided to its spot
    int on, spot;                           // on: 1 left hand, 2 right hand
    double off[4][2];                       // which hand or foot lets go, and when (left hand, right hand, left foot, right foot)
    const Key* keys;
    int nKeys;
    const double (*hips)[6];                // when, how far from where he hangs (3), how far the body is turned (2)
    int nHips;
};
#include "rride_moves.inc"

inline double sq(double v) { return v * v; }
inline V unit(const V& v) { const double l = length(v); return v * (1 / (l > 0 ? l : 1)); }
inline V off(const V& v, const V& n) { return sub(v, n * dot(v, n)); }  // the part of v that lies along the surface
inline double sgn(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

// ---- what a body can do (body.js) ----
struct Limit { double a, b, c, d; };  // comfortable from, to; at the very most from, to (degrees)
constexpr Limit kFlex{2, 104, -18, 122}, kOut{2, 38, -12, 56}, kTwist{-16, 26, -36, 46}, kAnkle{-16, 36, -28, 50}, kTilt{0, 10, 0, 24}, kLift{0, 38, 0, 68};
inline double past(double v, const Limit& l) {
    const double s = v < l.a ? l.a - v : v > l.b ? v - l.b : 0, h = v < l.c ? l.c - v : v > l.d ? v - l.d : 0;
    return sq(s / 14) + sq(h / 3);
}
// Two bones from a to b, the joint between them on the side of `bow`.
struct Two { V x, y, u, p, mid; double bend = 0, shortBy = 0, l = 0; };
inline Two two(const V& a, const V& b, double A, double B, const V& bow) {
    Two o;
    const V d = sub(b, a);
    o.l = length(d);
    const double l = clampd(o.l, std::fabs(A - B) + .03, (A + B) * .997);
    o.u = d * (1 / (o.l > 0 ? o.l : 1)), o.p = unit(off(bow, o.u));
    const double c = clampd((A * A + l * l - B * B) / (2 * A * l), -1, 1), s = std::sqrt(1 - c * c);
    o.x = o.u * c + o.p * s, o.y = unit(sub(o.u * l, o.x * A)), o.mid = a + o.x * A;
    o.bend = std::acos(clampd(dot(o.x, o.y), -1, 1)) / kD, o.shortBy = std::max(0., o.l - (A + B) * .997);
    return o;
}
inline void legBones(const Two& o, Q* thigh, Q* calf) {
    static const Q rest = conj(rflight::frameOf({0, -1, 0}, {0, 0, 1}));
    const V k = unit(off(o.p, o.x));
    const double c = dot(o.x, o.y), h = std::sqrt(std::max(0., 1 - c * c));
    if (thigh) *thigh = mul(rflight::frameOf(o.x, k), rest);
    *calf = mul(rflight::frameOf(o.y, k * c + o.x * h), rest);
}

// The hull around the spot as a sheet: how far a point is off it.
struct Sheet {
    static constexpr int X = 13, Y = 17;
    double x0 = 0, y0 = 0, dx = 1, dy = 1, z[X * Y];
    Sheet() { for (double& v : z) v = 9; }
    template <class Cast> void make(Cast&& cast, double k) {  // cast(x, y, &z): where the skin is there
        x0 = -1.05 * k, y0 = -1.25 * k, dx = 2.1 * k / (X - 1), dy = 2.45 * k / (Y - 1);
        for (int j = 0; j < Y; ++j)
            for (int i = 0; i < X; ++i)
                if (!cast(x0 + i * dx, y0 + j * dy, &z[j * X + i])) z[j * X + i] = 9;
    }
    double at(double x, double y) const {
        const double u = clampd((x - x0) / dx, 0, X - 1.001), v = clampd((y - y0) / dy, 0, Y - 1.001);
        const int i = int(std::floor(u)), j = int(std::floor(v));
        const double a = u - i, b = v - j, *q = z + j * X + i;
        return (q[0] * (1 - a) + q[1] * a) * (1 - b) + (q[X] * (1 - a) + q[X + 1] * a) * b;
    }
    double operator()(const V& p) const {
        const double s = at(p.x, p.y), h = .04;
        if (s > 2) return 1;
        const double gx = clampd((at(p.x + h, p.y) - s) / h, -2, 2), gy = clampd((at(p.x, p.y + h) - s) / h, -2, 2);
        return (s - p.z) / std::sqrt(1 + gx * gx + gy * gy);
    }
};

// How uncomfortable a leg is. m: 1 left, -1 right. much: how much the foot counts.
inline double legCost(const Q& pel, const Two& o, const Q& foot, double m, double much, const Sheet& clear, double lift) {
    const auto in = [&](const V& v) { const V r = rot(conj(pel), v); return V{r.x * m, r.y, r.z}; };
    const V th = in(o.x), kp = in(unit(off(o.p, o.x)));
    const double hp = std::atan2(th.z, -th.y);
    const V k0{0, std::sin(hp), std::cos(hp)};
    double flex = hp / kD;
    const double out = std::asin(clampd(th.x, -1, 1)) / kD, twist = -std::atan2(dot(cross(k0, kp), th), dot(k0, kp)) / kD;
    if (flex < -150) flex += 360;
    double c = past(flex, kFlex) + past(out, kOut) + past(twist, kTwist) + sq((out - 16) / 60) + sq((twist - 6) / 60);
    if (much > 0) {
        Q calf;
        legBones(o, nullptr, &calf);
        const Q f = mul(conj(calf), foot);
        const V z = rot(f, {0, 0, 1}), x = rot(f, {1, 0, 0});
        const double ankle = std::atan2(-z.y, z.z) / kD, tilt = std::acos(clampd(x.x, -1, 1)) / kD;
        c += much * (past(ankle, kAnkle) + past(tilt, kTilt) + sq(ankle / 80) + sq(lift / 90) + past(lift, kLift));
    }
    if (const double g = .075 - clear(o.mid); g > 0) c += sq(g / .02);
    return c;
}
// A foot on the hull: ball on p, toes along t, heel lifted by `lift`: where that puts the ankle.
struct Planted { V p; Q q, toe; };
inline Planted plant(const Rig& r, const V& p, const V& n, const V& t, double lift) {
    const V x = unit(cross(n, t)), z0 = cross(x, n);
    const double a = lift * kD;
    const V z = z0 * std::cos(a) + n * -std::sin(a);
    Planted w;
    w.q = rflight::cols(x, cross(z, x), z), w.toe = rflight::cols(x, n, z0);
    w.p = sub(p + n * (r.ankle + r.ball.y), rot(w.q, r.ball));
    return w;
}
inline V turned(const V& v, const V& ax, double a) {
    const double c = std::cos(a), s = std::sin(a), d = dot(ax, v) * (1 - c);
    return v * c + cross(ax, v) * s + ax * d;
}
// The best way to stand on a spot: which way the toes point, how high the heel is and where the knee goes.
struct Stance { double cost = 1e30, lift = 0, yaw = 0, spin = 0; V t, bow; };
inline Stance stance(const Rig& r, const V& hip, const Q& pel, const V& p, const V& n, const V& base, double m, const Sheet& clear, bool rough) {
    const V b0 = unit(off(base, n));
    Stance best;
    const auto attempt = [&](double yaw, double lift, double spin) {
        const V t = turned(b0, n, yaw * kD);
        const Planted w = plant(r, p, n, t, lift);
        const V u = unit(sub(w.p, hip)), p0 = unit(off(rot(pel, {0, .3, 1}), u));
        const Two o = two(hip, w.p, r.thigh, r.calf, turned(p0, u, spin * kD));
        const double c = legCost(pel, o, w.q, m, 1, clear, lift) + sq(yaw / 50) + sq(std::max(0., o.l / (r.thigh + r.calf) - .93)) * 900 + sq(std::max(0., o.bend - 118)) / 200;
        if (c < best.cost) best.cost = c, best.t = t, best.lift = lift, best.bow = o.p, best.yaw = yaw, best.spin = spin;
    };
    const double e = rough ? 2 : 1;
    for (double y = -60; y <= 60; y += 15 * e)
        for (double l = 0; l <= 66; l += 11 * e)
            for (double s = -60; s <= 60; s += 15 * e) attempt(y, l, s);
    static const double kFine[3] = {7, 3, 1};
    for (int i = 0; i < (rough ? 1 : 3); ++i) {
        const double d = rough ? 9 : kFine[i], yaw = best.yaw, lift = best.lift, spin = best.spin;
        for (int a = -1; a <= 1; ++a)
            for (int b = -1; b <= 1; ++b)
                for (int c = -1; c <= 1; ++c) attempt(yaw + a * d, clampd(lift + b * d, 0, 68), spin + c * d);
    }
    return best;
}
// The same leg a moment later: knee and heel give a little, never more than a step at a time, so nothing flips.
struct LegNow { V bow; double lift = 0; };
template <class At> Two follow(const Rig& r, const V& hip, const Q& pel, LegNow& st, double m, double much, const Sheet& clear, At&& at, double dt, Planted* on) {
    const V u0 = unit(sub(at(st.lift).p, hip)), bow0 = unit(off(st.bow, u0));
    struct { double c = 1e30, s = 0, l = 0; Two o; Planted w; } best;
    const auto attempt = [&](double s, double l) {
        const Planted w = at(l);
        const Two o = two(hip, w.p, r.thigh, r.calf, turned(bow0, u0, s * kD));
        const double c = legCost(pel, o, w.q, m, much, clear, l) + sq(o.shortBy / .008) + sq(s / 40) + sq((l - st.lift) / 60);
        if (c < best.c) best = {c, s, l, o, w};
    };
    attempt(0, st.lift);
    for (const double d : {6., 2., .6, .2}) {
        const double s = best.s, l = best.l;
        for (int a = -1; a <= 1; ++a)
            for (int b = much > 0 ? -1 : 0; b <= (much > 0 ? 1 : 0); ++b)
                if (a || b) attempt(clampd(s + a * d, -14, 14), clampd(l + b * d, 0, 68));
    }
    if (dt > 0) {
        const double g = 1 - std::exp(-dt / .03), l = st.lift + (best.l - st.lift) * g;
        best.w = at(l), best.o = two(hip, best.w.p, r.thigh, r.calf, turned(bow0, u0, best.s * kD * g)), best.l = l;
    }
    st.bow = best.o.p, st.lift = best.l, *on = best.w;
    return best.o;
}
// A foot turned no further on its ankle than it goes.
inline Q ankled(const Q& rel) {
    const V z = rot(rel, {0, 0, 1});
    const double p = std::atan2(-z.y, z.z) / kD;
    const Q flat = axis({1, 0, 0}, clampd(p, kAnkle.c, kAnkle.d)), side = mul(conj(axis({1, 0, 0}, p)), rel), w = side.w < 0 ? Q{-side.x, -side.y, -side.z, -side.w} : side;
    if (2 * std::acos(clampd(w.w, -1, 1)) / kD <= kTilt.d) return mul(flat, w);
    return mul(flat, axis(unit({w.x, w.y, w.z}), kTilt.d));
}
// An elbow: down and out, and never through the hull.
struct Bow { bool has = false; V bow; };
inline Two elbow(double A, double B, const V& sh, const V& to, const V& pole, Bow& st, const Sheet& clear, double dt) {
    const V u = unit(sub(to, sh)), want = unit(off(pole, u)), was = unit(off(st.has ? st.bow : pole, u));
    struct { double c = 1e30, s = 0; Two o; } best;
    const auto attempt = [&](double s) {
        const V bow = turned(was, u, s * kD);
        const Two o = two(sh, to, A, B, bow);
        const double a = std::acos(clampd(dot(bow, want), -1, 1)) / kD, g = .06 - clear(o.mid), c = sq(a / 40) + (g > 0 ? sq(g / .015) : 0) + sq(s / 60);
        if (c < best.c) best = {c, s, o};
    };
    const double wide = st.has ? 24 : 180;
    for (double s = -wide; s <= wide; s += wide / 6) attempt(s);
    for (const double d : {wide / 12, 1., .3}) { const double s = best.s; attempt(s - d), attempt(s + d); }
    if (dt > 0 && st.has) best.o = two(sh, to, A, B, turned(was, u, best.s * kD * (1 - std::exp(-dt / .025))));
    st.has = true, st.bow = best.o.p;
    return best.o;
}

// ---- where to hold on (ride.js) ----
struct Hit { V p, n; double room = 9; bool none = false; };  // room: how much air there is in front of it, when something else is in the way (the game's rays); none: there is no skin there, just a place
// Where the line from -> to first meets the plane, in the plane's own axes (x left, y up, z the nose).
using Ray = std::function<bool(const V& from, const V& to, Hit* hit)>;
struct Step : Hit { bool floor = false; V base, t; double like = 0, lift = 0; };
struct Holds {
    double side = 1;            // 1 the plane's left, -1 its right
    bool big = false, top = false;
    double roof = 9;            // how much room there is above the spot, under a wing (for 0.95 m hips)
    V o, x, y, z, rest;         // the spot, its axes, and where his hips hang (for 0.95 m hips)
    Sheet clear;
    Hit hand[2], hit[kSpots], eye;
    Step foot[2];
    V out(const V& p) const { return o + x * p.x + y * p.y + z * p.z; }
    V in(const V& v) const { return {dot(v, x), dot(v, y), dot(v, z)}; }
};
struct Rest { V p; double like; };

// The hips and the two feet that suit a body best, out of the places there are.
inline void footed(Holds& h, const std::vector<Rest>& rests, const Q& pel, const std::vector<Step> spots[2], double k) {
    Rig r = kStandIn;
    r.ankle *= k, r.thigh *= k, r.calf *= k, r.hip = r.hip * k, r.ball = r.ball * k;
    const auto hip = [&](const V& p, double m) { return p * k + rot(pel, {r.hip.x * m, r.hip.y, r.hip.z}); };
    const double most = (r.thigh + r.calf) * .96;
    double sum = 1e9;
    bool any = false;
    Step feet[2];
    for (const Rest& rest : rests) {
        double s = rest.like;
        Step mine[2];
        for (int f = 0; f < 2 && s < sum; ++f) {
            const V at = hip(rest.p, f ? -1 : 1);
            double c = 1e30;
            for (const Step& q : spots[f]) {
                if (length(sub(q.p, at)) > most || q.like >= c) continue;
                if (const double w = stance(r, at, pel, q.p, q.n, q.base, f ? -1 : 1, h.clear, true).cost + q.like; w < c) c = w, mine[f] = q;
            }
            s += c;
        }
        if (s < sum) sum = s, any = true, h.rest = rest.p, feet[0] = mine[0], feet[1] = mine[1];
    }
    if (!any) {
        h.rest = rests[0].p;
        for (int f = 0; f < 2; ++f) feet[f] = Step{}, feet[f].p = V{f ? -.2 : .2, f ? -.5 : -.35, 0} * k, feet[f].n = {0, 0, -1}, feet[f].base = {f ? -.3 : .3, 1, 0};
    }
    for (int f = 0; f < 2; ++f) {
        const Stance s = stance(r, hip(h.rest, f ? -1 : 1), pel, feet[f].p, feet[f].n, feet[f].base, f ? -1 : 1, h.clear, false);
        h.foot[f] = feet[f], h.foot[f].t = s.t, h.foot[f].lift = s.lift;
    }
}
// A place for a palm: high enough for the forearm to come in at a slant, near enough for the arm to stay a little bent.
template <class Wall> Hit palm(Wall&& wall, double px, double py, const V& rest, double k) {
    const V a = V{rest.x + sgn(px) * .17, rest.y + .5, rest.z + .19} * k;
    double best = 1e30;
    Hit at;
    for (const double sx : {1., .85, 1.15, .7})
        for (double y = py + .2; y > py - .45; y -= .05) {
            const Hit h = wall(px * sx, y);
            const V d = sub(h.p, a);
            const double l = length(d), n = dot(d, h.n) / l;
            const double c = std::max(0., l - .52 * k) * 30 + std::max(0., .4 * k - l) * 12 + std::max(0., -n - .72) * 9 + std::fabs(y - py) * .8 + std::fabs(sx - 1) * .6 + std::max(0., d.y < 0 ? -d.y * 2 : 0);
            if (c < best) best = c, at = h;
        }
    return at;
}
// On top of it at o, leaning on it at that angle. down: on hands and feet. False when there is nothing for his hands or fists.
template <class High> bool over(const Ray& ray, High&& high, const V& o, double tilt, double k, bool down, Holds* to) {
    Holds& h = *to;
    h = Holds{};
    const double T = tilt * kD, c = std::cos(T), s = std::sin(T), hy = down ? -.03 : .12, hz = down ? -.54 : -.75;
    h.side = 1, h.big = false, h.top = true, h.o = o, h.x = {1, 0, 0}, h.y = {0, s, c}, h.z = {0, -c, s};
    const auto spot = [&](Hit* q) { q->p = h.in(sub(q->p, h.o)), q->n = unit(h.in(q->n)); };
    const V flat = h.in({0, 1, 0});
    const auto wall = [&](double px, double py) {
        const double g = sgn(px), kTry[7][2] = {{0, 0}, {0, .1}, {0, -.1}, {-.08 * g, 0}, {-.16 * g, .05}, {0, -.2}, {-.2 * g, -.1}};
        for (const auto& e : kTry) {
            Hit q;
            if (!ray(h.out({(px + e[0]) * k, (py + e[1]) * k, -.7 * k}), h.out({(px + e[0]) * k, (py + e[1]) * k, .75 * k}), &q)) continue;
            spot(&q);
            if (q.n.z < -.12) return q;
        }
        return Hit{{px * k, py * k, .1}, flat, 9, true};
    };
    h.clear.make([&](double px, double py, double* z) {
        Hit q;
        if (!ray(h.out({px, py, -1.3 * k}), h.out({px, py, 1.5 * k}), &q)) return false;
        spot(&q), *z = q.p.z;
        return true;
    }, k);
    std::vector<Step> spots[2];
    static const double kBack[2][2][4] = {{{-.4, -.3, -.2, -.1}, {-1, -.9, -.8, -.7}}, {{-.24, -.14, -.04, .06}, {-.86, -.76, -.66, -.56}}}, kLike[2][2] = {{-.25, -.85}, {-.09, -.71}};
    for (int f = 0; f < 2; ++f) {
        const double m = f ? -1 : 1;
        for (const double px : {.12, .2, .28})
            for (const double dz : kBack[down][f]) {
                Step q;
                if (!high(px * m * k, h.o.z + dz * k, &q)) continue;
                spot(&q);
                if (dot(q.n, h.in({0, 1, 0})) <= .75) continue;
                q.floor = true, q.base = h.in({0, 0, 1}) + V{m * .2, 0, 0}, q.like = std::fabs(px - .2) * 2 + std::fabs(dz - kLike[down][f]) * 2;
                spots[f].push_back(q);
            }
    }
    std::vector<Rest> rests;
    for (const double dz : {0., .06, -.05})
        for (const double dy : {0., -.06, .06}) rests.push_back({{0, hy + dy, hz + dz}, std::fabs(hz + dz - (hz + .01)) * 4 + std::fabs(hy + dy - (hy - .01)) * 4});
    footed(h, rests, axis({1, 0, 0}, 6), spots, k);
    h.hand[0] = palm(wall, .25, .7, h.rest, k), h.hand[1] = palm(wall, -.28, .62, h.rest, k);
    h.hit[sp_cross] = wall(-.08, .54), h.hit[sp_hammer] = wall(-.03, .54), h.hit[sp_swing] = wall(.01, .5), h.hit[sp_both] = wall(.02, .47), h.eye = wall(.04, .72);
    const auto near_ = [&](const Hit& q, double m) { return !q.none && length(sub(q.p, V{h.rest.x + m * .17, h.rest.y + .5, h.rest.z + .19} * k)) < .62 * k; };
    return !h.hit[sp_cross].none && !h.hit[sp_both].none && (down ? near_(h.hand[0], 1) && near_(h.hand[1], -1) : !h.hand[0].none && !h.hand[1].none);
}
// A fighter: on top of it, crouched behind the canopy and leaning into the wind over it, one foot ahead and one knee down.
// Where the canopy is long and low there is nothing to lean over: then further back, down on hands and feet.
inline bool onTop(const Ray& ray, const V& eye, double k, Holds* to) {
    const auto high = [&](double x, double z, Hit* q) { return ray({x, eye.y + 2.5, z}, {x, eye.y - 2.5, z}, q); };
    double z0 = eye.z - .8;
    for (; z0 > eye.z - 3.2; z0 -= .1) {  // where the canopy has come down to the back
        Hit a, b;
        const bool ha = high(0, z0, &a), hb = high(0, z0 - .5, &b);
        if (ha && hb && a.p.y - b.p.y < .07) break;
    }
    Hit at, low, fore;
    bool any = high(0, z0 + .22, &at);
    bool held = any && over(ray, high, at.p, 44, k, false, to) && to->hit[sp_cross].p.z < .38 * k;  // (on a flat roof nothing rises in front of him: down on hands and feet as well)
    if (held) return true;
    // Further back until his palms have something that isn't too steep to lie on (a low windshield, seen over a hood).
    for (const double d : {1.5, 2., 2.5}) {
        const bool hl = high(0, eye.z - d, &low), hf = high(0, eye.z - d + .6, &fore);
        if (!hl) continue;
        for (const double T : {16., 22., 10.}) {
            Holds l;
            const bool ok = over(ray, high, low.p, T + (hf ? clampd(std::atan2(fore.p.y - low.p.y, .6) / kD, -8, 30) : 0), k, true, &l);
            if (ok && std::min(l.hand[0].n.y, l.hand[1].n.y) > -.1) return *to = l, true;
            if (!any || (ok && !held)) *to = l, any = true, held = ok;
        }
    }
    return any;
}
// eye: the pilot's head. side: 1 the plane's left, -1 its right. k: how big he is. False when there is nothing to hold on to.
inline bool holds(const Ray& ray, const V& eye, double side, double k, bool top, Holds* to) {
    if (top) return onTop(ray, eye, k, to);
    Holds& h = *to;
    const auto skin = [&](double y, double z, Hit* q) { return ray({side * 9, y, z}, {0, y, z}, q); };  // from outside, straight in at that height
    // Small planes and jets: behind the cockpit, with the little side window before the big one right in front of him. Big
    // ones (an airliner): further forward, on the nose next to the windshield.
    Hit wide;
    const bool big = skin(eye.y - .4, eye.z - 1.2, &wide) && std::fabs(wide.p.x) > 1.3;
    const double z0 = eye.z + (big ? .55 : -.27), y0 = eye.y - .42 * k;
    double best = 1e30, roof = 9;
    V o, sum;
    for (const double dz : {0., -.2, .2, -.45, .45, -.75, .75, -1.1, -1.5})
        for (const double dy : {0., -.15, .12, -.3, -.5, -.65, -.8}) {
            const double y = y0 + dy, z = z0 + dz;
            Hit q[5];  // up, here, low, ahead, behind
            const bool ok[5] = {skin(y + .34 * k, z, &q[0]), skin(y, z, &q[1]), skin(y - .34 * k, z, &q[2]), skin(y, z + .3 * k, &q[3]), skin(y, z - .3 * k, &q[4])};
            const int n = ok[0] + ok[1] + ok[2] + ok[3] + ok[4];
            if (!ok[1] || n < 3 || std::fabs(q[1].n.y) > .8) continue;
            // a wing or an engine in the way sticks out, a gap goes in: smooth skin close to the window wins
            double rough = (5 - n) * .4 + std::max(0., .5 - side * q[1].n.x) + std::max(0., 1.4 - q[1].room);
            for (const int i : {0, 1, 3, 4}) if (ok[i]) rough += std::max(0., std::fabs(q[i].p.x - q[1].p.x) - .15);
            const double plain = rough * 2 + std::fabs(dz) + std::fabs(dy) * .8;
            if (plain >= best) continue;
            // room for his head under a wing, and nothing like a strut where his back would be
            const double a = std::fabs(q[1].p.x);
            double above = 9;
            int bars = 0;
            Hit w;
            for (const double d : {.3, .6})
                if (ray({side * (a + d * k), y, z}, {side * (a + d * k), y + 1.3 * k, z}, &w)) above = std::min(above, (w.p.y - y) / k);
            for (const double up : {-.1, .25, .6}) bars += ray({side * (a + .12), y + up * k, z}, {side * (a + 1.05 * k), y + up * k, z}, &w);
            const double cost = plain + std::max(0., 1.02 - above) * 9 + bars * .7;
            if (cost >= best) continue;
            best = cost, roof = above, o = q[1].p, sum = {};
            for (const int i : {0, 1, 3, 4}) if (ok[i]) sum = sum + q[i].n;
        }
    if (best > 1e29) return false;
    V n = unit(sum);
    if (n.x * side < .2) n = {side, 0, 0};
    n = unit({n.x, clampd(n.y, -.35, .4), clampd(n.z, -.75, .75)});  // he may lean with the hull, not lie on it
    h.side = side, h.big = big, h.top = false, h.roof = roof, h.o = o, h.z = n * -1, h.x = unit(sub({0, 0, 1}, h.z * h.z.z)), h.y = cross(h.z, h.x) * side;
    const auto cast = [&](const V& a, const V& b, Hit* q) {
        if (!ray(h.out(a * k), h.out(b * k), q)) return false;
        q->p = h.in(sub(q->p, h.o)), q->n = unit(h.in(q->n));
        return true;
    };
    const auto wall = [&](double px, double py) {  // the skin ahead of there, or as near to it as there is any
        static const double kTry[9][2] = {{0, 0}, {0, -.08}, {0, -.16}, {-.08, 0}, {.08, 0}, {0, -.24}, {0, .08}, {0, -.32}, {0, .18}};
        for (const auto& e : kTry) {
            Hit q;
            if (cast({px + e[0], py + e[1], -.6}, {px + e[0], py + e[1], .42}, &q) && q.n.z < -.12) return q;
        }
        return Hit{{px * k, py * k, 0}, {0, 0, -1}};
    };
    h.clear.make([&](double px, double py, double* z) {
        Hit q;
        if (!cast({px / k, py / k, -1.1}, {px / k, py / k, 1.3}, &q)) return false;
        *z = q.p.z;
        return true;
    }, k);
    const auto down = [&](double px, double pz, Step* q) {  // a wing under him, but not its edge
        if (!cast({px, -.12, pz}, {px, -1.05, pz}, q) || q->n.y < .6) return false;
        static const double kNear[3][2] = {{.13, 0}, {-.13, 0}, {0, -.12}};
        for (const auto& e : kNear) {
            Hit r;
            if (!cast({px + e[0], -.12, pz + e[1]}, {px + e[0], -1.05, pz + e[1]}, &r) || std::fabs(r.p.y - q->p.y) > .1) return false;
        }
        return q->floor = true;
    };
    // his feet against the hull, his hips well off it, so his legs have room; on the wing when there is one under him
    std::vector<Step> spots[2];
    for (int f = 0; f < 2; ++f) {
        const double m = f ? -1 : 1;
        for (const double px : {.1, .2, .3}) {
            for (const double py : {-.32, -.44, -.56}) {
                Step q;
                if (!cast({px * m, py, -.6}, {px * m, py, .42}, &q) || q.n.z >= -.12) continue;
                q.base = {m * .3, 1, 0}, q.like = std::fabs(px - .22) * 7 + std::fabs(py - (f ? -.5 : -.34)) * 3;
                spots[f].push_back(q);
            }
            for (const double pz : {-.2, -.34, -.5}) {
                Step q;
                if (!down(px * m, pz, &q)) continue;
                q.base = {m * .3, 0, 1}, q.like = std::fabs(px - .2) * 2 + std::fabs(pz - (f ? -.5 : -.2)) * 2;
                spots[f].push_back(q);
            }
        }
    }
    std::vector<Rest> rests;
    for (const double pz : {-.7, -.62, -.78})
        for (const double py : {-.1, 0., .1, .2})
            if (py < 0 || py + .9 < roof) rests.push_back({{-.02, py, pz}, std::fabs(pz + .7) * 4 + std::fabs(py + .08) * 3});
    footed(h, rests, mul(axis({0, 0, 1}, -8), axis({1, 0, 0}, 4)), spots, k);
    h.hand[0] = palm(wall, .33, .68, h.rest, k), h.hand[1] = palm(wall, -.33, .54, h.rest, k);
    h.hit[sp_cross] = wall(-.1, .43), h.hit[sp_hammer] = wall(-.04, .5), h.hit[sp_swing] = wall(-.07, .4), h.hit[sp_both] = wall(.02, .46), h.eye = wall(.05, .42);
    return true;
}

constexpr double kCatch = .46, kLeap = 1.15;  // s from the outstretched hands to holding on; s of jumping off, until he flies again
constexpr V kIn{.9, .5, 3.4}, kInTop{0, 1.3, 2.9};  // how fast the hips come in
// What the plane does to him: how hard it is being pushed about (m/s2), the wind (m/s), where to look while he burns, all in the hold's frame.
struct Air { V acc; double wind = 0; bool aims = false; V aim; };
enum class Phase { Catch, Hold, Leap };
enum Event { ev_caught = 1, ev_step = 2, ev_hit = 4, ev_off = 8 };

class Rider : public Fighter {
public:
    Phase phase = Phase::Catch;
    const Holds* at_ = nullptr;
    Q root;                                  // the whole body's turn
    int ride = -1, events = 0;               // the blow that plays (-1: none); what happened in this step
    double burn = 0, loose = 0, blast = -9, gap = 0;  // gap: how far a hand or foot is from what it holds
    V hipAt[2], ank[2];

    const RideMove* blow() const { return ride < 0 ? nullptr : &kRide[ride]; }
    bool waiting() const { return next >= 0; }  // the blow after this one is already asked for
    double held(int s) const override { V p; double w; return strikes(s, &p, &w) ? w : std::max(0., grip[s]); }

    // from: hips, speed, whole-body turn, joints and their speeds, all in the hold's frame, as he flies in.
    void grab(const Rig& r, const Holds& h, const V& from, const V& speed, const Q& turn, const double* joints, const double* speeds) {
        rig = r, k = r.h / .95, at_ = &h;
        for (int i = 0; i < kJoints; ++i) x[i] = joints[i], v[i] = speeds ? speeds[i] : 0;
        root0 = root = turn, hips = fromP = from, hv = fromV = speed, rest = h.rest * k, in = h.top ? kInTop : kIn;
        phase = Phase::Catch, t = time = stop = 0, ride = next = -1, landed = false, soft = .5, burn = 0, burning = false, loose = looseV = 0, blast = -9, events = 0, id = -1;
        off_ = offV = push = pushV = {}, turn_[0] = turn_[1] = turnV[0] = turnV[1] = 0, looseTo = false, dtNow = 0, hasSlack = false;
        for (int i = 0; i < 4; ++i) grip[i] = 0, lags[i] = Lag{};
        for (int s = 0; s < 2; ++s) hasLeg[s] = hasFore[s] = false, bows[s] = Bow{}, swiv[s] = 0, ank[s] = hipAt[s] = {}, ft[s] = Loose{};
        hasPel = false;
        build();
    }
    // A blow. True if it starts (or is next).
    bool strike(int name) {
        if (phase != Phase::Hold || burning || loose > .25) return false;
        if (ride >= 0 && t < kRide[ride].free) return next = name, true;
        const RideMove& m = kRide[ride = name];
        t = 0, landed = false, next = -1;
        nk = m.nKeys + 1, kt[0] = 0;
        for (int i = 0; i < m.nKeys; ++i) kt[i + 1] = m.keys[i].t;
        for (int j = 0; j < kJoints; ++j) {
            ks[j][0] = x[j];
            for (int i = 0; i < m.nKeys; ++i) ks[j][i + 1] = m.keys[i].x[j];
        }
        nh = m.nHips + 1, ht[0] = 0;
        const double now[5] = {off_.x, off_.y, off_.z, turn_[0], turn_[1]}, much[5] = {k, k * (at_->top ? .35 : 1), k * (at_->top ? .5 : 1), 1, 1};
        for (int i = 0; i < m.nHips; ++i) ht[i + 1] = m.hips[i][0];
        for (int j = 0; j < 5; ++j) {
            hs[j][0] = now[j];
            for (int i = 0; i < m.nHips; ++i) hs[j][i + 1] = m.hips[i][j + 1] * much[j];
        }
        return true;
    }
    // A tap turned into a hold: whatever was winding up is dropped.
    void lasers(bool on) { burning = on && phase == Phase::Hold; if (burning && ride >= 0 && !landed) ride = -1; }
    // The plane goes up: he is thrown off his feet and hangs on by his hands.
    void explode() {
        using namespace rflight;
        if (phase != Phase::Hold) return;
        blast = 0, looseTo = true, burning = false;
        pushV = pushV + (at_->top ? V{.4, -.9, -2.4} : V{-1.1, .9, -2.6});
        v[j_bend] -= 260, v[j_headPitch] += 420, v[j_side] += 150, v[j_Lshrug] += 260, v[j_Rshrug] += 260;
        letGo(1, at_->top ? V{-.5, -2, -2.6} : V{-2.6, .9, -2.2});
    }
    void leap() {
        if (phase != Phase::Hold) return;
        phase = Phase::Leap, t = 0, landed = false, ride = -1, burning = false, root1 = root, p1 = hips, v1 = hv;
    }
    void step(double dt, const Air& e) {
        events = 0, dtNow = dt;
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        for (int i = 0; i < n; ++i) part(dt / n, e);
        build();
        trail(dt);
    }
    bool grips(int s) const { return phase == Phase::Hold && grip[s] >= 1; }  // that hand is on the hull
    V palmAt(int s) const { return wrist(s).p; }                                // and that is where its wrist is
    V head() const {  // his eyes, near enough
        return hips + rot(body.pelvis, rig.spine0) + rot(body.spine[0], rig.spine1) + rot(body.spine[1], rig.spine2) + rot(body.spine[2], {0, .2 * k, .02 * k}) + rot(body.head, {0, .13 * k, .05 * k});
    }

private:
    enum class How { Joints, Off, Back, On };
    struct Loose { How how = How::Joints; double t = 0, q = 0, len = 0; V p, v, from, v0; bool has = false; Q fq, tq; };
    bool burning = false, looseTo = false, hasLeg[2] = {}, hasFore[2] = {}, hasSlack = false, hasPel = false;
    int next = -1, nk = 0, nh = 0;
    double kt[kMost], ks[kJoints][kMost], ht[kMost], hs[5][kMost], grip[4] = {}, looseV = 0, turn_[2] = {}, turnV[2] = {}, swiv[2] = {}, dtNow = 0;
    V fromP, fromV, rest, in, off_, offV, push, pushV, slack, fore[2], p1, v1;
    Q root0, root1, pel;
    Loose ft[2];
    Bow bows[2];
    struct Leg_ { V own; double lift = 0; } legs[2];

    // ---- the feet ----
    // Each is on its place on the hull, or loose: then it is a weight at the end of a leg, dragged back by the wind and
    // thrown about by whatever throws the hips, until it steps back on: off the hull a little, over, and down on the ball.
    void letGo(int f, const V& kick) {
        Loose& o = ft[f];
        if (o.how == How::Off) return;
        o.how = How::Off, o.t = 0, o.p = ank[f], o.v = hv + kick;
    }
    void stepOn(int f, double len) {
        Loose& o = ft[f];
        if (o.how == How::On || o.how == How::Back) return;
        if (o.how == How::Joints) o.p = ank[f];
        o.how = How::Back, o.t = 0, o.len = len, o.from = o.p, o.v0 = o.v;
    }
    V swung(int f, const V& u) const {  // a leg swings no further than a hip lets it
        if (!hasPel) return u;
        const double m = f ? -1 : 1;
        const V r = rot(conj(pel), u);
        const double out = clampd(std::asin(clampd(r.x * m, -1, 1)), -4 * kD, 30 * kD);
        double hp = std::atan2(r.z, -r.y) / kD;
        if (hp < -110) hp += 360;
        hp = clampd(hp, -12, 78) * kD;
        return rot(pel, {std::sin(out) * m, -std::cos(out) * std::cos(hp), std::cos(out) * std::sin(hp)});
    }
    static double wave(double t, double a, double b, double c) { return rflight::wave(t, a, b, c); }
    void footing(double dt, double wind) {
        using namespace rflight;
        for (int f = 0; f < 2; ++f) {
            Loose& o = ft[f];
            const double m = f ? -1 : 1, L = rig.thigh + rig.calf;
            o.t += dt;
            if (o.how == How::Joints) { o.v = sub(ank[f], o.p) * (1 / std::max(dt, 1. / 60)), o.p = ank[f], o.q = 0; continue; }
            if (o.how == How::Off) {
                const double T = time + (f ? 3.7 : 0), own = blast < 0 || blast > 3 ? 1 : 0, w = 6.2832 * ((f ? 1.5 : 1.75) + own * .9), g = 26 * wind;
                const V hip = hipAt[f], drift = at_->top ? unit({m * .14, -1, -.05 - .42 * wind}) : unit({-.95 * (.35 + .65 * wind) + m * .1, f ? -.78 : -.52, -.14 + m * .05});
                const V to = hip + swung(f, drift) * (L * (f ? .9 : .8));
                const V a{w * w * (to.x - o.p.x) + g * wave(T, 5.1, 9.3, 14.9), w * w * (to.y - o.p.y) + g * 1.2 * wave(T + 1.3, 4.3, 8.7, 13.1), w * w * (to.z - o.p.z) + g * .7 * wave(T + 2.9, 6.1, 10.3, 16.7)};
                o.v = o.v + (a + sub(o.v, hv * .6) * (-2 * (.3 + .2 * own) * w)) * dt, o.p = o.p + o.v * dt;
                const V d = sub(o.p, hip);
                const double l = length(d), c = clampd(l, .56 * L, .975 * L);
                if (c != l) {
                    const V u = d * (1 / l);
                    const double n = dot(sub(o.v, hv), u);
                    o.p = hip + u * c;
                    if ((l > c) == (n > 0)) o.v = o.v + u * -n;
                }
                const V u1 = sub(o.p, hip);
                const double l1 = length(u1);
                o.p = hip + swung(f, u1 * (1 / l1)) * l1;
                const Step& w0 = at_->foot[f];
                if (const double deep = dot(sub(o.p, w0.p), w0.n) - .13 * k; deep < 0) {
                    const double vn = dot(o.v, w0.n);
                    o.p = o.p + w0.n * -deep;
                    if (vn < 0) o.v = o.v + w0.n * (-1.25 * vn);
                }
                o.q += (0 - o.q) * (1 - std::exp(-14 * dt));
            } else if (o.how == How::Back) {
                const double u = clampd(o.t / o.len, 0, 1), u2 = u * u, u3 = u2 * u, s = std::sin(3.14159265358979323846 * u), up = .085 * k * s * s;
                const V to = sole(f).p, was = o.p, n = at_->foot[f].n, v0{clampd(o.v0.x, -2.5, 2.5), clampd(o.v0.y, -2.5, 2.5), clampd(o.v0.z, -2.5, 2.5)};
                o.p = o.from * (2 * u3 - 3 * u2 + 1) + v0 * ((u3 - 2 * u2 + u) * o.len) + to * (3 * u2 - 2 * u3) + n * (-.95 * k * (u3 - u2) * o.len) + n * up;
                if (!at_->top) o.p.y += up * .5;
                if (dt > 0) o.v = sub(o.p, was) * (1 / dt);
                o.q = ease((u - .35) / .65);
                if (u >= 1) o.how = How::On, o.t = 0, o.q = 1, pushV = pushV + n * (.26 * k), v[j_bend] += 40, v[j_headPitch] += 50, events |= ev_step;
            } else o.q = 1, o.v = {}, o.p = sole(f).p;
        }
    }
    double beside(int s) const { return blow()->on == 3 ? (s ? -.065 : .065) * k : 0; }
    V spotOf(int s) const { return at_->hit[blow()->spot].p + V{beside(s), 0, 0}; }
    // The spot a fist is for right now, and how firmly it is held there. False: it isn't.
    bool strikes(int s, V* p, double* w) const {
        const RideMove* m = blow();
        if (!m || !(m->on & (1 << s))) return false;
        const double d = clampd((t - m->hit) / .09, 0, 1), back = std::max(0., 1 - (t - m->hit + m->lead) / m->lead);
        *w = ease((t - m->hit + m->lead) / m->lead) * (1 - ease((t - m->hit - .08) / .2));
        if (*w <= 0) return false;
        const Hit& h = at_->hit[m->spot];
        *p = h.p + h.n * ((.012 - .055 * d * (2 - d)) * k) + V{beside(s), m->up * back * .5 * k, -.22 * back * k};  // through the skin: it dents
        return true;
    }
    void part(double dt0, const Air& e) {
        using namespace rflight;
        double dt = dt0;
        time += dt0;
        if (stop > 0) stop -= dt0, dt *= .1;
        const double T = time, wind = clampd(e.wind / 90, 0, 1.3);
        const V acc_ = e.acc;
        t += dt;
        if (blast >= 0) blast += dt;
        if (phase == Phase::Hold && next >= 0 && (ride < 0 || t >= kRide[ride].free)) strike(next);
        const RideMove* m = blow();
        const double t = this->t;
        const bool top = at_->top;
        // --- how much his legs are off the hull and out in the wind
        if (looseTo) {
            if (blast > .1 && blast < .3) letGo(0, top ? V{.6, -1.6, -2.2} : V{-1.9, .5, -1.7});
            if (blast > .82) stepOn(0, .34);
            if (blast > 1.02) stepOn(1, .36), looseTo = false;
        }
        const double want = looseTo ? (blast > .62 ? .35 : 1) : 0;
        looseV += ((want - loose) * 62 - looseV * 11) * dt, loose = clampd(loose + looseV * dt, -.05, 1.15);
        burn += ((burning ? 1 : 0) - burn) * (1 - std::exp(-(burning ? 13 : 8) * dt));
        // --- pushed about: by the plane's turns, by gusts, by blows; hands and feet hold him, like a spring
        const double gust = wind * (wave(T, 3.1, 7.3, 12.7) * .5 + .5), drag = -.035 * wind - .03 * gust, sway = .008 * wave(T, 2.3, 5.1, 9.7) * (.4 + wind);
        const V pull{clampd(-acc_.x * .006, -.09, .09) + (top ? sway * 2 : drag), clampd(-acc_.y * .006, -.1, .08) + (top ? drag : sway), clampd(-acc_.z * .006, -.12, .07) - .018 * gust};
        const auto spring = [&](double& p, double& s, double to, double hz, double z) { const double w = 6.2832 * hz; s += (w * w * (to * k - p) - 2 * z * w * s) * dt, p += s * dt; };
        spring(push.x, pushV.x, pull.x, 2.5, .46), spring(push.y, pushV.y, pull.y, 2.5, .46), spring(push.z, pushV.z, pull.z, 3.1, .5);
        const V was = hips;
        if (phase == Phase::Catch) {  // in along a curve that ends at the hull
            const double u = clampd(t / kCatch, 0, 1), h = kCatch, u2 = u * u, u3 = u2 * u;
            hips = fromP * (2 * u3 - 3 * u2 + 1) + fromV * ((u3 - 2 * u2 + u) * h) + rest * (-2 * u3 + 3 * u2) + in * ((u3 - u2) * h);
            root = nlerp(root0, Q{}, ease(u * 1.05));
            const double to[4] = {ease((t - kCatch + .1) / .1), ease((t - kCatch + .06) / .1), ease((t - kCatch + .3) / .16), ease((t - kCatch + .22) / .16)};
            if (t > kCatch - .3) stepOn(0, .3);
            if (t > kCatch - .22) stepOn(1, .34);
            for (int i = 0; i < 4; ++i) grip[i] = to[i];
            if (u >= 1) {
                phase = Phase::Hold, this->t = 0, events |= ev_caught, pushV = in, push = {};
                v[j_bend] += 190, v[j_headPitch] += 240;
                for (const int s : {0, j_Rraise - j_Lraise}) v[j_Lelbow + s] += 220, v[j_Lshrug + s] -= 180, v[j_Lknee + s] += 260;
            }
        } else if (phase == Phase::Leap) {  // crouches into the hull, kicks off it and goes over backwards
            const V coil = top ? V{0, -.03, .07} : V{0, -.07, .09};
            const double c = .2, a = clampd(t / c, 0, 1), f = std::max(0., t - c), g = ease(a);
            if (f <= 0) hips = p1 + v1 * (t * (1 - a) * (1 - a)) + coil * (g * k);
            else { const double s = (1 - std::exp(-2.1 * f)) / 2.1; hips = p1 + coil * k + V{-1.2 * s, 7.2 * s, -9.5 * s}; }
            root = mul(axis({1, 0, 0}, -360 * ease(f / .8) - 16 * g * (1 - ease(f / .4))), nlerp(root1, Q{}, g));
            const double hands = 1 - ease((t - .13) / .07), feet = 1 - ease((t - c + .02) / .16);
            for (int i = 0; i < 4; ++i) grip[i] = std::min(grip[i], i > 1 ? feet : hands);
            if (f > 0 && !landed) landed = true, events |= ev_off;
        } else {
            double* a[5] = {&off_.x, &off_.y, &off_.z, &turn_[0], &turn_[1]};
            for (int i = 0; i < 5; ++i) *a[i] = m ? curve(ht, hs[i], nh, t) : *a[i] - *a[i] * (1 - std::exp(-7 * dt));
            // hanging by the hands alone he streams out behind them; burning, he leans away from the hull to see
            const double l = loose, b = burn;
            hips = rest + push + off_ + (top ? V{0, -.2 * l + .02 * b, -.16 * l - .05 * b} : V{-.3 * l + .02 * b, .13 * l + .03 * b, -.09 * l - .07 * b}) * k;
            root = top ? mul(axis({0, 1, 0}, turn_[1] * .5), mul(axis({1, 0, 0}, 30 * l + push.y * -30), axis({0, 0, 1}, -(turn_[0] * .5 + push.x * -40 + 5 * l * wave(T, 3.9, 7.7, 12.1)))))
                       : mul(axis({0, 1, 0}, turn_[1] + 10 * l), axis({0, 0, 1}, -(turn_[0] + 44 * l + 5 + 4 * wind + push.x * -34)));
            bool on[4] = {true, true, true, true};
            if (m)
                for (int i = 0; i < 4; ++i) {
                    const double from = m->off[i][0], to = m->off[i][1];
                    if (to < 0) continue;
                    if (i < 2) { if (t >= from && t < to) on[i] = false; }
                    else if (t >= from && t < to - .3) letGo(i - 2, {-.9, .2, -.7});
                    else if (t >= to - .3 && !looseTo) stepOn(i - 2, .3);
                }
            for (int i = 0; i < 4; ++i) grip[i] = clampd(grip[i] + (on[i] ? 13. : -34.) * .55 * dt, 0, 1);
        }
        if (dt > 0) {
            const V now = sub(hips, was) * (1 / dt);
            const double l = 1 - std::exp(-dt / .03);
            const auto felt = [&](double& a, double v1, double v2) { a += (clampd((v2 - v1) / dt, -140, 140) - a) * l; };
            felt(acc.x, hv.x, now.x), felt(acc.y, hv.y, now.y), felt(acc.z, hv.z, now.z);
            hv = now;
        }
        footing(dt, wind);
        // --- chest, head, arms and legs: springs after the pose
        soft += ((phase == Phase::Catch ? .72 : phase == Phase::Leap ? .85 : m && t < m->free ? 1 : .5) - soft) * (1 - std::exp(-(m && t < .1 ? 40 : 10) * dt));
        const double* P = kHang;
        if (phase == Phase::Catch) P = t < kCatch - .1 ? kReach : kHang;
        if (phase == Phase::Leap) P = t < .2 ? kCoil : t < .62 ? kTuck : t < .84 ? kOpen : kPose[p_hover];
        const V a = sub(acc_, acc);
        const double l = loose, br = std::sin(T * 2.2);
        double give[kJoints] = {};
        give[j_bend] = clampd(-a.z * .1, -8, 9) + clampd(-a.y * .1, -5, 6) + 1.6 * gust;
        give[j_side] = clampd(-a.x * .16, -10, 10) - 5 * wind * (top ? 0 : 1) + 2.6 * wind * wave(T, 4.3, 9.1, 15.7);
        give[j_headPitch] = clampd(-a.y * .22, -9, 10) + 2 * wind * wave(T, 5.7, 11.3, 19.1);
        give[j_headRoll] = clampd(-a.x * .2, -9, 9) - 5 * wind * (top ? 0 : 1) + 3 * wind * wave(T, 6.1, 10.9, 17.3);
        give[j_twist] = 2 * wind * wave(T, 3.7, 8.3, 13.9);
        give[j_Lshrug] = give[j_Rshrug] = br * 1.4 + clampd(-a.y * .14, -6, 6);
        double hy = 0, hp = 0;
        if (burn > .02 && e.aims) {
            const V d = rot(conj(root), e.aim);
            hy = clampd(std::atan2(d.x, std::max(.05, d.z)) / kD, -72, 72), hp = clampd(-std::asin(clampd(d.y / length(d), -1, 1)) / kD, -48, 44);
        }
        for (int i = 0; i < kJoints; ++i) {
            const double z = kFightSpring[i][1], w = kFightSpring[i][0] * 6.2832 * soft;
            double to = m ? curve(kt, ks[i], nk, t + 2 * z / w - kFightSpring[i][2]) : P[i];
            if (l > .01 && phase == Phase::Hold && kTrails[i]) to = mixd(to, kTrail[i], std::min(1., l * 1.3));
            if (burn > .02) {
                if (i == j_headYaw) to = mixd(to, hy - x[j_twist], burn);
                else if (i == j_headPitch) to = mixd(to, hp - x[j_bend] * .9, burn);
                else if (i == j_twist) to = mixd(to, hy * .22, burn);
                else if (i == j_bend) to = mixd(to, 2, burn);
            }
            if (top && phase == Phase::Hold) to += kTop[i];
            if (phase != Phase::Catch) to += give[i];
            v[i] += (w * w * (to - x[i]) - 2 * z * w * v[i]) * dt, x[i] += v[i] * dt;
        }
        if (m && !landed && t >= m->hit) {
            landed = true;
            const double q = m->kick;
            stop = .042 * std::min(q, 1.7), events |= ev_hit, pushV = pushV + V{-.25, .35, -1.35} * q;
            v[j_bend] += -70 * q, v[j_headPitch] += 120 * q, v[j_Lshrug] += 90 * q, v[j_Lelbow] += 80 * q;
            for (int s = 0; s < 2; ++s)
                if (m->on & (1 << s)) {
                    const int R = s ? j_Rraise - j_Lraise : 0;
                    v[j_Lelbow + R] += 300 * q, v[j_Lshrug + R] += 180 * q, v[j_Lreach + R] += -130 * q, v[j_Lwrist + R] += 40 * q;
                }
        }
        if (m && t > m->len) ride = -1;
    }
    // ---- the whole body: joints first, then hands and feet onto what they hold ----
    V shoulder(int s) const {
        const double m = s ? -1 : 1;
        const auto M = [m](const V& p) { return V{p.x * m, p.y, p.z}; };
        return hips + rot(body.pelvis, rig.spine0) + rot(body.spine[0], rig.spine1) + rot(body.spine[1], rig.spine2) + rot(body.spine[2], M(rig.clav)) + rot(body.side[s].clavicle, M(rig.upper));
    }
    V hip(int f) const { return hips + rot(body.pelvis, {rig.hip.x * (f ? -1 : 1), rig.hip.y, rig.hip.z}); }
    Planted wrist(int s) const {  // the palm flat on the hull, the fingers the way the forearm comes in
        const Hit& h = at_->hand[s];
        const double m = s ? -1 : 1;
        const V l = hasFore[s] ? off(fore[s], h.n) : V{};
        const double a = clampd((length(l) - .15) / .3, 0, 1);
        const V up = unit(unit(off({m * .3, 1, 0}, h.n)) * ((1 - a) + .15) + l * (2.4 * a));
        return {h.p + up * (-.75 * rig.fist) + h.n * (.03 * k), rflight::cols(up * m, h.n, cross(up * m, h.n)), {}};
    }
    Planted sole(int f, double lift) const { const Step& h = at_->foot[f]; return plant(rig, h.p, h.n, h.t, lift); }
    Planted sole(int f) const { return sole(f, hasLeg[f] ? legs[f].lift : at_->foot[f].lift); }
    void build() {
        using namespace rflight;
        const Holds& A = *at_;
        solve(x, body);
        turnBody(body, root);
        pel = body.pelvis, hasPel = true;
        const V h0 = hips;
        double away[2][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}};
        for (int i = 0; i < 20 && phase != Phase::Leap; ++i) {  // no arm or leg gets longer than it is: the body comes along, as firmly as that hand or foot holds
            double most = .0005;
            V by;
            const auto keep = [&](int s, int n, const V& from, const V& to, double L, double g, double sign) {
                const V d = sub(to, from);
                const double l = length(d), over = std::max(0., (l - L) * sign);
                double& f = away[s][n];
                if (f < 0) f = over;
                if (const double o = over - f * (1 - g); g > 0 && o > most) most = o, by = d * (sign * o / l);
            };
            for (int s = 0; s < 2; ++s) {
                keep(s, 0, shoulder(s), wrist(s).p, (rig.arm + rig.fore) * .985, grip[s], 1);
                if (const RideMove* m = blow(); m && m->on & (1 << s)) {
                    const double w = ease((t - m->hit + .2) / .18) * (1 - ease((t - m->hit - .06) / .2)), T = rig.arm + rig.fore + rig.fist;
                    const V p = spotOf(s), sh = shoulder(s);
                    keep(s, 1, sh, p, T * .97, w, 1);
                    if (i < 7) keep(s, 2, sh, p, T * .7, w, -1);
                }
                if (ft[s].how == How::On) keep(s, 3, hip(s), sole(s).p, (rig.thigh + rig.calf) * .97, ease(grip[2 + s]) * ease(ft[s].t / .12), 1);
            }
            if (most <= .0005) break;
            hips = hips + by;
        }
        {  // what pulled him in lets go of him slowly
            const V d = sub(hips, h0), s0 = hasSlack ? slack : d;
            slack = dot(d, d) >= dot(s0, s0) || phase != Phase::Hold ? d : d + sub(s0, d) * std::exp(-9 * dtNow);
            hasSlack = true;
            if (phase == Phase::Hold) hips = h0 + slack;
        }
        miss = gap = 0, over = {};
        for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1, g = ease(grip[s]), h = ease(grip[2 + s]);
            Side& b = body.side[s];
            if (!(g > 0)) bows[s] = Bow{};
            if (!(h > 0)) hasLeg[s] = false;
            if (g > 0) {
                const Planted w = wrist(s);
                const V sh = shoulder(s), pole = rot(body.spine[2], {m * .62, -1, -.12});
                const Two e = elbow(rig.arm, rig.fore, sh, w.p, pole, bows[s], A.clear, dtNow);
                const Q rest = conj(frameOf({m, 0, 0}, {0, 0, -1}));
                const V c = cross(e.x, e.y);
                const bool bent = length(c) > 1e-3;
                const V pa = bent ? unit(cross(c, e.x)) : unit(off(pole, e.x)) * -1, pb = bent ? unit(cross(c, e.y)) : pa;  // away from the way the elbow closes
                const Q ua = mul(frameOf(e.x, pa * -1), rest), fa0 = mul(frameOf(e.y, pb * -1), rest), tw = mul(conj(fa0), w.q);
                const Q fa = mul(fa0, axis({1, 0, 0}, wrap(2 * std::atan2(tw.x, tw.w)) * .55 / kD));  // the forearm turns with the hand
                const Q was = b.forearm, hand0 = b.hand;
                b.upperArm = nlerp(b.upperArm, ua, g), b.forearm = nlerp(was, fa, g), b.straight = nlerp(b.straight, fa0, g);
                b.hand = mul(b.forearm, nlerp(mul(conj(was), hand0), mul(conj(fa), w.q), g));
                const Q f = mul(b.hand, conj(hand0));
                fore[s] = hasFore[s] ? unit(fore[s] + sub(e.y, fore[s]) * (1 - std::exp(-dtNow / .06))) : e.y, hasFore[s] = true;
                static const double kFlat[3] = {5, 8, 6}, kThumb[3] = {6, 2, -4};  // fingers that lie on the hull
                for (int i = 0; i < 3; ++i) {
                    b.fingers[i] = nlerp(mul(f, b.fingers[i]), mul(b.hand, axis({0, 0, -1}, m * kFlat[i])), g);
                    b.thumb[i] = nlerp(mul(f, b.thumb[i]), mul(b.hand, mul(axis({1, 0, 0}, m * 4), axis({0, 1, 0}, m * kThumb[i]))), g);
                }
                if (g > .999) gap = std::max(gap, e.shortBy);
            }
            const V hp = hipAt[s] = hip(s);
            if (h > 0) {
                Loose& o = ft[s];
                const bool on = o.how == How::On;
                const double much = on ? 1 : o.how == How::Back ? o.q * o.q : 0;
                if (!hasLeg[s]) legs[s] = {rot(conj(body.pelvis), rot(b.thigh, {0, 0, 1})), A.foot[s].lift}, hasLeg[s] = true;
                LegNow st{rot(body.pelvis, legs[s].own), legs[s].lift};
                Planted w;
                const Two leg = rride::follow(rig, hp, body.pelvis, st, m, much, A.clear, [&](double l) { Planted q = sole(s, l); if (!on) q.p = o.p; return q; }, dtNow, &w);
                legs[s] = {rot(conj(body.pelvis), st.bow), st.lift};
                Q thigh, calf;
                legBones(leg, &thigh, &calf);
                const Q own = conj(calf), foot = mul(conj(b.calf), b.foot), toe = mul(conj(b.calf), b.toe);
                const double hang = 26 + 8 * wave(time + m, 7.1, 11.9, 17.3), k1 = on ? 1 : o.q, late = on ? clampd(o.t / .12, 0, 1) : 0, near_ = std::max(late, 1 - std::exp(-(on ? 42 : 22) * dtNow));
                o.fq = nlerp(o.has ? o.fq : foot, ankled(nlerp(axis({1, 0, 0}, hang), mul(own, w.q), k1)), near_);
                o.tq = nlerp(o.has ? o.tq : foot, nlerp(axis({1, 0, 0}, hang * 1.25), mul(own, w.toe), k1), near_), o.has = true;
                b.thigh = nlerp(b.thigh, thigh, h), b.calf = nlerp(b.calf, calf, h), b.foot = mul(b.calf, nlerp(foot, o.fq, h)), b.toe = mul(b.calf, nlerp(toe, o.tq, h));
                if (h > .999 && on) gap = std::max(gap, leg.shortBy);
            }
            ank[s] = hp + rot(b.thigh, {0, -rig.thigh, 0}) + rot(b.calf, {0, -rig.calf, 0});
            V p;
            double w = 0;
            const bool hits = strikes(s, &p, &w);
            if (hits) reach(s, p, w, blow()->on == 3);
            if (g < 1) {  // an arm in the air: its fist stays out of the hull, and so does its elbow, by turning about the line from shoulder to fist
                const V f0 = hand(s);
                if (const double deep = (.05 * k - A.clear(f0)) * (1 - g) * (hits ? 1 - w : 1); deep > 0) reach(s, f0 + A.hand[s].n * deep, .97, false);
                const V sh = shoulder(s), ax = unit(sub(hand(s), sh)), el = rot(b.upperArm, {m * rig.arm, 0, 0});
                double best = 1e30, to = 0;
                for (int i = -10; i <= 10; ++i) {
                    const double d = i * 9, c = .05 * k - A.clear(sh + rot(axis(ax, d), el)), v = (c > 0 ? sq(c / .02) : 0) + sq(d / 50);
                    if (v < best) best = v, to = d;
                }
                swiv[s] += (to * (1 - g) - swiv[s]) * (1 - std::exp(-dtNow / .03));
                if (std::fabs(swiv[s]) > .05) turnArm(s, axis(ax, swiv[s]), true);
            } else swiv[s] = 0;
        }
    }
};

// ---- to and from the plane ----
// Flying in: steers so he arrives at the spot at the speed asked for, however the plane moves. r, v: where he is and how
// fast, seen from the spot. left: seconds to go.
inline V steer(const V& r, const V& v, const V& to, const V& vf, double left) {
    const double T = std::max(left, .08);
    return sub(sub(to, r) * (6 / (T * T)), (v * 4 + vf * 2) * (1 / T));
}
inline void arrive(double k, const Holds& h, V* to, V* speed) {  // where the catch starts
    const V& I = h.top ? kInTop : kIn;
    *to = V{-I.x * kCatch * 1.05, h.top ? h.rest.y - I.y * kCatch * 1.1 : h.rest.y - .33, h.rest.z - I.z * kCatch * 1.02} * k;
    *speed = {I.x * 1.1, I.y * 1.4, I.z * 1.25};
}
// The other side of the plane is this side in a mirror.
inline Q mirror(const Q& q) { return {q.x, -q.y, -q.z, q.w}; }
inline rflight::Body mirror(const rflight::Body& b) {
    rflight::Body o;
    o.pelvis = mirror(b.pelvis), o.neck = mirror(b.neck), o.head = mirror(b.head);
    for (int i = 0; i < 3; ++i) o.spine[i] = mirror(b.spine[i]);
    for (int s = 0; s < 2; ++s) {
        const rflight::Side& f = b.side[1 - s];
        rflight::Side& t = o.side[s];
        t.clavicle = mirror(f.clavicle), t.upperArm = mirror(f.upperArm), t.forearm = mirror(f.forearm), t.straight = mirror(f.straight), t.hand = mirror(f.hand);
        t.thigh = mirror(f.thigh), t.calf = mirror(f.calf), t.foot = mirror(f.foot), t.toe = mirror(f.toe);
        for (int i = 0; i < 3; ++i) t.fingers[i] = mirror(f.fingers[i]), t.thumb[i] = mirror(f.thumb[i]);
    }
    return o;
}
// Two bodies in one: w = 0 the first, 1 the second.
inline void blend(rflight::Body& a, const rflight::Body& b, double w) {
    const auto mix = [w](Q& p, const Q& q) { p = nlerp(p, q, w); };
    mix(a.pelvis, b.pelvis), mix(a.neck, b.neck), mix(a.head, b.head);
    for (int i = 0; i < 3; ++i) mix(a.spine[i], b.spine[i]);
    for (int s = 0; s < 2; ++s) {
        rflight::Side& p = a.side[s];
        const rflight::Side& q = b.side[s];
        mix(p.clavicle, q.clavicle), mix(p.upperArm, q.upperArm), mix(p.forearm, q.forearm), mix(p.straight, q.straight), mix(p.hand, q.hand);
        mix(p.thigh, q.thigh), mix(p.calf, q.calf), mix(p.foot, q.foot), mix(p.toe, q.toe);
        for (int i = 0; i < 3; ++i) mix(p.fingers[i], q.fingers[i]), mix(p.thumb[i], q.thumb[i]);
    }
}
inline void mirrorJoints(const double* x, double* out) {
    using namespace rflight;
    constexpr int R = j_Rraise - j_Lraise;
    for (int i = 0; i < kJoints; ++i) out[i] = i >= j_Rraise ? x[i - R] : i >= j_Lraise ? x[i + R] : i == j_side || i == j_twist || i == j_headRoll || i == j_headYaw || i == j_pelvisRoll || i == j_pelvisYaw ? -x[i] : x[i];
}
}  // namespace rride
