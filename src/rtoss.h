// Riptide Motion (1.23.0): what he does to vehicles and people from the air, the same as in the Riptide Motion desktop app:
// taking hold of something by its end, swinging it round and throwing it; down for somebody and up again with them; straight
// through a vehicle, and down on it with both fists.
//
// This is toss.js, acts.js, rag.js and what nabs.js, tosses.js and blows.js do between them, in C++. The load is what
// everything is built on: where its end is, which way it points, how fast it goes round. The hands are on it to the
// millimetre, the arms pull the shoulders after them, and the body hangs between that and its own springs. No game and no
// Windows in here, so tests/rtoss_test.cpp can play the app's moves through it and compare the numbers. Change the app first,
// then this, then run that test. The poses and moves are generated (rtoss_moves.inc).
#pragma once

#include <array>
#include <initializer_list>

#include "rride.h"

namespace rtoss {
using namespace rride;
using rflight::Body;

struct ActEvent { double t; int what; };
struct ActFoot { bool on = false; double from = 0, to = 0, x = 0, z = 0, yaw = 0, heel = 0; };
struct ActMove {
    const char* name;
    double start, len, free, stop, turnIn, reach;  // reach: how far in front of him the one it is done to stands (m, for 0.95 m hips)
    const Key* keys;
    int nKeys;
    const double (*hips)[4];
    int nHips;
    const double (*tilt)[3];
    int nTilt;
    const double (*turn)[2];
    int nTurn;
    const ActEvent* events;
    int nEvents;
    const double* shock;
    ActFoot feet[2];
    bool clasp;
    double claspFrom, claspTo;                     // both fists in one, from when to when
};
#include "rtoss_moves.inc"
// what happened in a step
enum Event { e_caught = 1, e_held = 2, e_swing = 4, e_thrown = 8, e_land = 16, e_grab = 32, e_off = 64, e_hit = 128, e_drop = 256, e_done = 512, e_toss = 1024 };

inline double soft3(double u) { u = clampd(u, 0, 1); return u * u * (3 - 2 * u); }
inline Q turnY(double rad) { return axis({0, 1, 0}, rad / kD); }
inline Q heading(double yaw, double tilt, double bank) { return mul(turnY(yaw), mul(axis({0, 0, 1}, -bank), axis({1, 0, 0}, tilt))); }
inline double waves(double t, double a, double b, double c) { return std::sin(t * a) * .5 + std::sin(t * b + 1.7) * .3 + std::sin(t * c + 4.1) * .2; }
struct Spring { double x = 0, v = 0; void to(double want, double hz, double z, double dt) { const double w = hz * 6.2832; v += (w * w * (want - x) - 2 * z * w * v) * dt, x += v * dt; } };
template <class F> void eachBone(Body& b, F&& f) {
    f(b.pelvis), f(b.neck), f(b.head);
    for (Q& q : b.spine) f(q);
    for (rflight::Side& s : b.side) {
        for (Q* q : {&s.clavicle, &s.upperArm, &s.forearm, &s.straight, &s.hand, &s.thigh, &s.calf, &s.foot, &s.toe}) f(*q);
        for (int i = 0; i < 3; ++i) f(s.fingers[i]), f(s.thumb[i]);
    }
}

// What a hand holds: where its wrist is, how the hand is turned, and the fingers.
struct Grip {
    V p;
    Q q;
    double curl[3] = {}, thumb[3] = {}, under = 4, w = 1;
    bool firm = false, tight = false, poles = false;
    V pole;
    int way = 0;
};
inline Grip flatHand(const V& p, const V& n, const V& dir, double m, double fist, double k) {
    const V d = unit(off(dir, n));
    Grip g;
    g.p = p + d * (-.75 * fist) + n * (.03 * k), g.q = cols(d * m, n, cross(d * m, n));
    return g;
}
inline void fingersOf(Grip& g, double a, double b, double c, double d, double e, double f, double under = 4) { g.curl[0] = a, g.curl[1] = b, g.curl[2] = c, g.thumb[0] = d, g.thumb[1] = e, g.thumb[2] = f, g.under = under; }
// How a fist closes round an ankle: a, the way the leg goes on from the hand; y, the way the forearm comes in.
inline Grip ankleGrip(const V& at, const V& a, const V& y, const V& out, double m, double k, int way) {
    const V n = unit(off(out, y)), side = cross(n, y);
    const int sg = way ? way : dot(side, a) > 0 ? 1 : -1;
    const V d = unit(y * .93 + side * (sg * -.36));
    Grip g;
    g.p = at + d * (-.085 * k) + n * (.078 * k), g.q = cols(d * m, n, cross(d * m, n));
    fingersOf(g, 36, 82, 118, 16, 34, 52, 40), g.firm = g.tight = true, g.way = sg;
    return g;
}

// ---- a body in the air ----
class Air_ {
public:
    Rig rig = kStandIn;
    double k = 1, x[kJoints], v[kJoints] = {}, time = 0, soft = .5, gap = 0, w[2] = {};
    Q root;
    V hips;
    Body bones;
    struct Bow_ { bool has = false; V v; } bow[2], fore[2];
    struct Turned { bool has = false; double a = 0; } turned[2];
    struct Lag { bool was = false; Q q; V r, v; } lags[4];

    Air_() { std::memcpy(x, rflight::kPose[rflight::p_hover], sizeof x); }
    void of(const Rig& r) { rig = r, k = r.h / .95; }
    void kick(std::initializer_list<std::pair<int, double>> all) { for (const auto& [j, by] : all) v[j] += by; }
    void joints(double dt, const double* P, double want, const double* give) {
        time += dt, soft += (want - soft) * (1 - std::exp(-(want > soft ? 30 : 9) * dt));
        for (int i = 0; i < kJoints; ++i) {
            const double o = kFightSpring[i][0] * 6.2832 * soft;
            v[i] += (o * o * (P[i] + give[i] - x[i]) - 2 * kFightSpring[i][1] * o * v[i]) * dt, x[i] += v[i] * dt;
        }
    }
    Body pose() const {
        Body b;
        rflight::solve(x, b);
        eachBone(b, [&](Q& q) { q = mul(root, q); });
        return b;
    }
    V shoulder(int s, const Body& b) const {
        const double m = s ? -1 : 1;
        const auto M = [m](const V& p) { return V{p.x * m, p.y, p.z}; };
        return rot(b.pelvis, rig.spine0) + rot(b.spine[0], rig.spine1) + rot(b.spine[1], rig.spine2) + rot(b.spine[2], M(rig.clav)) + rot(b.side[s].clavicle, M(rig.upper));
    }
    V hip(int s, const Body& b) const { return rot(b.pelvis, {rig.hip.x * (s ? -1 : 1), rig.hip.y, rig.hip.z}); }
    V wrist(int s, const Body& b) const { const double m = s ? -1 : 1; return hips + shoulder(s, b) + rot(b.side[s].upperArm, {m * rig.arm, 0, 0}) + rot(b.side[s].forearm, {m * rig.fore, 0, 0}); }
    // A hand turns on what it lies on, palm where it was, as far as its wrist needs it to.
    Grip along(int s, const Grip& g) const {
        if (!fore[s].has || g.tight) return g;
        const double m = s ? -1 : 1;
        const V y = fore[s].v, n = rot(g.q, {0, 1, 0}), at = rot(g.q, {m, 0, 0}), f = off(y, n);
        if (length(f) < .15) return g;
        const V u = unit(f);
        const double a = std::atan2(dot(cross(at, u), n), dot(at, u)) / kD, d = sgn(a) * clampd(std::fabs(a) - 22, 0, 60) * clampd((length(f) - .15) / .3, 0, 1);
        if (d == 0) return g;
        const Q r = axis(n, d);
        const double c = .75 * rig.fist;
        const V palm = g.p + at * c;
        Grip o = g;
        o.p = sub(palm, rot(r, at) * c), o.q = mul(r, g.q);
        return o;
    }
    // The way round a forearm is turned stays the way it was, also past half a turn.
    double twist(int s, double a, double dt) {
        Turned& t = turned[s];
        if (t.has) {
            a = t.a + wrap(a - t.a);
            if (std::fabs(a) > 5) a = wrap(a);
            const double most = 40 * dt;
            if (dt > 0) a = t.a + clampd(a - t.a, -most, most);
        }
        t.has = true;
        return t.a = a;
    }
    void letGo(int s) { bow[s].has = fore[s].has = turned[s].has = false; }
    // An arm onto what its hand holds, w: how firmly.
    void arm(int s, Body& all, const Grip& g, double how, double dt) {
        if (!(how > 0)) return letGo(s);
        const double m = s ? -1 : 1;
        const V sh = hips + shoulder(s, all), pole = rot(all.spine[2], g.poles ? V{g.pole.x * m, g.pole.y, g.pole.z} : V{m * .55, -1, -.25});
        const V to = bow[s].has ? bow[s].v + sub(pole, bow[s].v) * (1 - std::exp(-dt / .05)) : pole;
        const Two o = two(sh, g.p, rig.arm, rig.fore, to);
        bow[s].has = true, bow[s].v = o.p;
        const Q rest = conj(rflight::frameOf({m, 0, 0}, {0, 0, -1}));
        const V c = cross(o.x, o.y);
        const bool bent = length(c) > 1e-3;
        const V pa = bent ? unit(cross(c, o.x)) : o.p * -1, pb = bent ? unit(cross(c, o.y)) : pa;
        const Q ua = mul(rflight::frameOf(o.x, pa * -1), rest), f0 = mul(rflight::frameOf(o.y, pb * -1), rest), tw = mul(conj(f0), g.q);
        const double a = twist(s, wrap(2 * std::atan2(tw.x, tw.w)), dt);
        const Q fa = mul(f0, axis({1, 0, 0}, a * .6 / kD));
        rflight::Side& b = all.side[s];
        const Q was1 = b.forearm, was2 = b.hand;
        b.upperArm = nlerp(b.upperArm, ua, how), b.forearm = nlerp(was1, fa, how), b.straight = nlerp(b.straight, f0, how);
        b.hand = mul(b.forearm, nlerp(mul(conj(was1), was2), mul(conj(fa), g.q), how));
        const Q turn = mul(b.hand, conj(was2));
        for (int i = 0; i < 3; ++i) {
            b.fingers[i] = nlerp(mul(turn, b.fingers[i]), mul(b.hand, axis({0, 0, -1}, m * g.curl[i])), how);
            b.thumb[i] = nlerp(mul(turn, b.thumb[i]), mul(b.hand, mul(axis({1, 0, 0}, m * g.under), axis({0, 1, 0}, m * g.thumb[i]))), how);
        }
        fore[s].v = fore[s].has ? unit(fore[s].v + sub(o.y, fore[s].v) * (1 - std::exp(-dt / .05))) : o.y, fore[s].has = true;
        if (how > .999) gap = std::max(gap, o.shortBy);
    }
    // A leg onto the ground. p: the ankle, yaw in radians.
    void leg(int s, Body& all, const V& p, double yaw, double heel, double how, const V* pole = nullptr) {
        if (!(how > 0)) return;
        const double m = s ? -1 : 1;
        const V hp = hips + hip(s, all), toe = rot(turnY(yaw), {m * .12, 0, 1});
        const Two o = two(hp, p, rig.thigh, rig.calf, pole ? *pole : toe + rot(all.pelvis, {m * .1, .1, .6}));
        Q thigh, calf;
        legBones(o, &thigh, &calf);
        const Q foot = mul(turnY(yaw), axis({1, 0, 0}, heel));
        rflight::Side& b = all.side[s];
        const Q rel = mul(conj(b.calf), b.foot), tor = mul(conj(b.calf), b.toe);
        b.thigh = nlerp(b.thigh, thigh, how), b.calf = nlerp(b.calf, calf, how);
        b.foot = mul(b.calf, nlerp(rel, ankled(mul(conj(calf), foot)), how)), b.toe = mul(b.calf, nlerp(tor, mul(conj(calf), heel < 0 ? foot : turnY(yaw)), how));
    }
    // Hands and forearms that hold nothing come after what swings them (rfight.h has the same).
    void trail(double dt) {
        if (!(dt > 0)) return;
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        const double h = dt / n;
        for (int s = 0; s < 2; ++s) {
            rflight::Side& b = bones.side[s];
            const double m = s ? -1 : 1, open = 1 - w[s];
            for (int part = 0; part < 2; ++part) {
                Lag& l = lags[s + part * 2];
                const Q q = part ? b.forearm : b.upperArm;
                const double late = part ? .026 : .014, o = (part ? 6 : 7) * 6.2832, z = part ? .42 : .5, most = part ? .38 : .16;
                V to;
                if (l.was) {
                    Q d = mul(q, conj(l.q));
                    if (d.w < 0) d = {-d.x, -d.y, -d.z, -d.w};
                    const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                    if (len > 1e-9) to = V{d.x, d.y, d.z} * (-1 / len * 2 * std::atan2(len, d.w) / dt * late);
                }
                l.was = true, l.q = q;
                if (const double c = length(to); c > most) to = to * (most / c);
                for (int i = 0; i < n; ++i) l.v = l.v + (sub(to, l.r) * (o * o) + l.v * (-2 * z * o)) * h, l.r = l.r + l.v * h;
                const V along = rot(part ? b.hand : b.forearm, {m, 0, 0}), r = off(l.r, along);
                const double a = length(r) * open;
                if (a < 1e-6) continue;
                const Q t = axis(r * (open / a), a / kD);
                if (!part) b.forearm = mul(t, b.forearm), b.straight = mul(t, b.straight);
                b.hand = mul(t, b.hand);
                for (int i = 0; i < 3; ++i) b.fingers[i] = mul(t, b.fingers[i]), b.thumb[i] = mul(t, b.thumb[i]);
            }
        }
    }
};

// ---- where to hold a vehicle's end ----
// The ray and the grips are in the vehicle's own axes (x left, y up, z the nose); lo, hi: its box.
struct Tail { Grip hand[2]; V o; double long_ = 5, near_ = 0, room = 1, apart = .3; bool under = false; };
inline bool tailOf(const Ray& ray, const V& lo, const V& hi, const Rig& rig, Tail* to) {
    const double k = rig.h / .95, L = hi.z - lo.z, X = std::max(hi.x, -lo.x) + .4;
    struct Cut { Hit l, r; double w = 0, c = 0; bool ok = false; };
    const auto at = [&](double y, double z) {
        Cut c;
        c.ok = ray({X, y, z}, {0, y, z}, &c.l) && ray({-X, y, z}, {0, y, z}, &c.r);
        if (c.ok) c.w = c.l.p.x - c.r.p.x, c.c = (c.l.p.x + c.r.p.x) / 2;
        return c;
    };
    double best = 1e30;
    Cut b;
    for (double z = lo.z + .07; z < lo.z + std::min(.3 * L, 3.4); z += .11) for (double y = lo.y + .06; y < hi.y; y += .09) {
        const Cut s = at(y, z);
        if (!s.ok || s.w < .11 || s.w > .92 * k || s.l.n.x < .5 || s.r.n.x > -.5) continue;
        // What it costs at the least: no more rays for a place that can't be the best one (the same end is found, much sooner).
        double least = std::fabs(s.w - .4) * 1.4 + std::max(0., .24 - s.w) * 3 + (z - lo.z) * .4 + (1 - s.l.n.x) + (1 + s.r.n.x) + std::fabs(s.c) * 3;
        if (least >= best) continue;
        const Cut on = at(y, z + .1);
        if (!on.ok || (least += std::fabs(on.w - s.w)) >= best) continue;
        const Cut up = at(y + .07, z), low = at(y - .07, z);
        if (!up.ok && !low.ok) continue;
        if (least + (up.ok ? std::fabs(up.w - s.w) : .5) + (low.ok ? std::fabs(low.w - s.w) : .5) >= best) continue;
        int shut = 0;  // nothing where his body will be, behind and below
        Hit h;
        for (const double x : {0., .2, -.2}) for (const double d : {.35, .62}) if (ray({x, y + .45, z - d * k}, {x, y - 1.25 * k, z - d * k}, &h)) ++shut;
        const double cost = std::fabs(s.w - .4) * 1.4 + std::max(0., .24 - s.w) * 3 + (z - lo.z) * .4 + (up.ok ? std::fabs(up.w - s.w) : .5) + (low.ok ? std::fabs(low.w - s.w) : .5) + std::fabs(on.w - s.w) + (1 - s.l.n.x) + (1 + s.r.n.x) + shut * .9 + std::fabs(s.c) * 3;
        if (cost < best) best = cost, b = s;
    }
    // What else is there: how far something above or below sticks out towards him, and how much room his legs have.
    const auto got = [&](const Grip& l, const Grip& r, bool under) {
        const V o = (l.p + r.p) * .5;
        double near_ = 0, room = .75;
        Hit h;
        for (const double x : {0., .12, -.12}) {
            for (const double y : {.3, .5, .7, -.3, -.6, -.9}) if (ray({x, o.y + y * k, lo.z - 1.5}, {x, o.y + y * k, o.z + .3}, &h)) near_ = std::max(near_, o.z - h.p.z);
            for (const double y : {-.42, -.6, -.85, -1.1, -1.35}) if (ray({x * 1.4, o.y + y * k, lo.z - 1.5}, {x * 1.4, o.y + y * k, o.z + 1}, &h)) room = std::min(room, std::max(0., h.p.z - o.z));
        }
        to->hand[0] = l, to->hand[1] = r, to->o = o, to->near_ = near_, to->room = room / .75, to->apart = length(sub(l.p, r.p)), to->under = under, to->long_ = L;
        return true;
    };
    if (best < 2.2) {
        Grip l = flatHand(b.l.p, b.l.n, {0, -.18, 1}, 1, rig.fist, k), r = flatHand(b.r.p, b.r.n, {0, -.18, 1}, -1, rig.fist, k);
        for (Grip* g : {&l, &r}) { if (b.w < .3) fingersOf(*g, 24, 52, 40, 14, 10, 4); else fingersOf(*g, 12, 20, 16, 14, 10, 4); }
        return got(l, r, false);
    }
    // the lower edge of the back
    const auto edge = [&](double x, V* p) {
        for (double y = lo.y + .02; y < lo.y + .75 * (hi.y - lo.y); y += .03) {
            Hit h;
            if (!ray({x, y, lo.z - .5}, {x, y, lo.z + .22 * L}, &h) || h.p.z >= lo.z + .16 * L) continue;
            double e = h.p.z;
            for (double d = .03; d < .3; d += .03) { Hit u; if (ray({x, y + d, lo.z - .5}, {x, y + d, lo.z + .22 * L}, &u) && u.p.z < e - .012) e = u.p.z; }
            return *p = {x, y, e}, true;
        }
        return false;
    };
    for (const double x : {.27, .2, .34, .13}) {
        V l, r;
        if (!edge(x * k, &l) || !edge(-x * k, &r) || std::fabs(l.y - r.y) > .12) continue;
        Grip g[2];
        for (int s = 0; s < 2; ++s) { const V& p = s ? r : l; const double m = s ? -1 : 1; g[s] = flatHand({p.x, p.y, p.z + .05}, {0, -1, 0}, {m * -.12, 0, 1}, m, rig.fist, k), fingersOf(g[s], 28, 62, 44, 30, 8, 0, -20); }
        return got(g[0], g[1], true);
    }
    return false;
}

// ---- the swing: up to it, hands on, stopped in the air, wound up, round and round, and thrown ----
constexpr double kHandsOn = .36;  // s from the outstretched hands to holding it
struct Load { double length = 5, drop = .12, sag = 13, near_ = 0, room = 1, apart = .3, lean = 0; bool feet = false; };
struct From { const double* x; const double* v; Q root; V hips, speed; };
class Swing : public Air_ {
public:
    enum class Phase { Catch, Dig, Hold, Wind, Round, Gone };
    Phase phase = Phase::Catch;
    Load o;
    double t = 0, th = 0, om = 0, big = 0, top = 5, face = 0;  // th: which way it points (rad); face: which way it will be thrown
    int events = 0;
    V slip, spun;
    Spring lean, lead, ext, bank, sag, yaw, roll, low;
    Q P;
    bool want = false;
    double flat = 0;  // 0 to 1: it stands on the ground, so he comes in flying flat behind it, his legs clear of the road (not in the app)

    void take(const Load& load, const From& f) {
        o = load;
        const double kk = k;
        big = clampd((o.length - 3) / 14, 0, 1.6);
        loose = std::min(.4 + .6 * o.room, clampd(1.25 - o.apart / kk, .25, 1)) * (1 - .45 * std::min(1., clampd((o.length - 12) / 20, 0, 1)));
        least = clampd((o.near_ + .17 * kk) / (rig.arm + rig.fore), .5, .95), top = 6.2832 * 1.25 * std::sqrt(4.5 / std::max(2.4, o.length));
        std::copy_n(f.x, kJoints, x), std::copy_n(f.v, kJoints, v);
        root0 = root = f.root, fromP = f.hips, fromV = f.speed, th = om = 0, P = {}, phase = Phase::Catch, t = time = 0, soft = .5, face = 0, high = 0;
        lean = {4}, lead = {}, ext = {std::max(.72, least)}, bank = sag = yaw = roll = {}, low = {o.drop}, events = 0, aimed = want = false, heave = 0, slip = spun = {}, hasOff = hasSlack = hasHips0 = false, w[0] = w[1] = 0;
        for (int s = 0; s < 2; ++s) letGo(s);
        for (Lag& l : lags) l = {};
    }
    // From a move that already has it in its hands.
    void adopt(const Load& load, const Air_& a, const V& at, const V& speed, double yawNow = 0) {
        take(load, {a.x, a.v, a.root, at, speed});
        phase = Phase::Hold, th = yawNow, w[0] = w[1] = 1, time = a.time, soft = a.soft, lean.x = o.lean, ext.x = .9, sag.x = o.sag, hips0 = at, hasHips0 = true, hips = at;
        for (int s = 0; s < 2; ++s) bow[s] = a.bow[s], fore[s] = a.fore[s], turned[s] = a.turned[s];
        for (int i = 0; i < 4; ++i) lags[i] = a.lags[i];
    }
    bool spin() { if (phase != Phase::Hold) return false; phase = Phase::Wind, t = 0, th0 = th; return true; }
    // Let go of it in that direction (yaw and how far up, radians), at the next right moment.
    void toss(double yawTo, double up) { if (phase == Phase::Hold) spin(); aimYaw = yawTo, aimUp = clampd(up, -.7, .7), aimed = want = true; }
    // How it lies: from its own axes to the frame everything here is in.
    Q load() const { return phase == Phase::Gone ? last : mul(P, mul(turnY(th + yaw.x * kD), mul(axis({1, 0, 0}, sag.x), axis({0, 0, 1}, roll.x)))); }
    V dir() const { return rot(P, {std::sin(th), 0, std::cos(th)}); }
    void step(double dt, const V& acc = {}) {
        events = 0;
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        for (int i = 0; i < n; ++i) part(dt / n, acc);
    }
    // G: where the middle of both wrists is; grips: both hands, all in this frame. Puts the body behind them.
    const Body& build(const V& G, const Grip grips[2], double dt) {
        const Q up = mul(P, heading(th + lead.x * kD, lean.x, bank.x)), F = mul(P, turnY(th));
        const double L = rig.arm + rig.fore, k0 = phase == Phase::Catch ? ease(t / kHandsOn * 1.04) : 1;
        const V Z = rot(F, {0, 0, 1}), Y = rot(F, {0, 1, 0});
        gap = 0, root = k0 < 1 ? nlerp(root0, up, k0) : up;
        Body b = pose();
        if (phase == Phase::Gone) {  // carried on by what is left of the swing
            slip = slip * std::exp(-2.6 * dt), hips = hips + slip * dt;
            unfold(b);
        } else {
            const V sh = (shoulder(0, b) + shoulder(1, b)) * .5;
            V spread[2];
            for (int s = 0; s < 2; ++s) spread[s] = sub(sub(grips[s].p, G), sub(shoulder(s, b), sh));
            const double down = low.x * k;
            double z = L * ext.x;  // the shoulders so far behind the hands that the arms are as long as they should be
            for (int i = 0; i < 6; ++i) {
                double f = 0, g = 0;
                for (const V& d : spread) { const V r = d + (Z * z + Y * -down); const double l = length(r); f += l / 2, g += dot(r, Z) / l / 2; }
                z += clampd((L * clampd(ext.x, .4, .992) - f) / std::max(.3, g), -.1, .1);
            }
            for (int i = 0; i < 5; ++i) {  // neither of them longer than it is
                double by = 0;
                for (const V& d : spread) { const V r = d + (Z * z + Y * -down); const double l = length(r); by = std::max(by, (l - .985 * L) / std::max(.3, dot(r, Z) / l)); }
                if (by < 1e-4) break;
                z -= by;
            }
            const V to = sub(G + (Z * -z + Y * down), sh), was = hips;
            if (phase == Phase::Catch) {
                const double u = clampd(t / kHandsOn, 0, 1), h = kHandsOn, u2 = u * u, u3 = u2 * u;
                hips = (fromP + G) * (2 * u3 - 3 * u2 + 1) + fromV * ((u3 - 2 * u2 + u) * h) + to * (3 * u2 - 2 * u3) + Z * (1.7 * k * (u3 - u2) * h);
            } else {
                if (hasHips0) slack = sub(hips0, to), hasSlack = true, hasHips0 = false;
                if (hasSlack) { slack = slack * std::exp(-7 * dt); if (length(slack) < 1e-4) hasSlack = false; }
                hips = hasSlack ? to + slack : to;
            }
            if (dt > 0) slip = slip * .7 + sub(hips, was) * (.3 / dt);
            for (int s = 0; s < 2; ++s) arm(s, b, along(s, grips[s]), ease(w[s]), dt);
            held = b, hasOff = false;
        }
        bones = b;
        trail(dt);
        return bones;
    }

private:
    double loose = 1, least = .5, th0 = 0, high = 0, aimYaw = 0, aimUp = 0, heave = 0, after = 1, endAt = 0, om0 = 0;
    bool aimed = false, hasOff = false, hasSlack = false, hasHips0 = false;
    Q root0, last, offs[2][4];
    V fromP, fromV, hips0, slack;
    Body held;

    double left(double at) const { const double l = wrap(at - th); return l < 0 ? l + 6.2832 : l; }
    void release() {
        last = load(), spun = rot(P, {0, 1, 0}) * om, phase = Phase::Gone, t = 0, om0 = om;
        double d = wrap(aimYaw - th);
        while (d < .9) d += 6.2832;
        after = d, endAt = th + d, events |= e_thrown, want = false;
        using namespace rflight;
        kick({{j_Lraise, 160}, {j_Rraise, 200}, {j_Lelbow, -120}, {j_Relbow, -120}, {j_twist, 90}, {j_bend, -60}, {j_Rhip, -160}});
    }
    // The arms open out of the way they held it: what each joint is off its pose by wears off.
    void unfold(Body& b) {
        const double e = 1 - ease(t / .3), quick = 1 - ease(t / .13);
        const auto rel = [](const Body& a, int s, Q* r) {
            const rflight::Side& p = a.side[s];
            r[0] = mul(conj(a.spine[2]), p.upperArm), r[1] = mul(conj(p.upperArm), p.forearm), r[2] = mul(conj(p.forearm), p.hand), r[3] = mul(conj(p.upperArm), p.straight);
        };
        Q bare[2][4];
        for (int s = 0; s < 2; ++s) rel(b, s, bare[s]);
        if (!hasOff) for (int s = 0; s < 2; ++s) {
            Q was[4];
            rel(held, s, was);
            for (int i = 0; i < 4; ++i) { const Q d = mul(conj(bare[s][i]), was[i]); offs[s][i] = d.w < 0 ? Q{-d.x, -d.y, -d.z, -d.w} : d; }
        }
        hasOff = true;
        if (e <= 0) return;
        for (int s = 0; s < 2; ++s) {
            rflight::Side& p = b.side[s];
            const Q hand = conj(p.hand);
            const auto bent = [&](int i, double much) {
                const Q d = offs[s][i];
                const double l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                return mul(bare[s][i], l < 1e-6 ? Q{} : axis({d.x / l, d.y / l, d.z / l}, 2 * std::atan2(l, d.w) / kD * much));
            };
            p.upperArm = mul(b.spine[2], bent(0, e)), p.forearm = mul(p.upperArm, bent(1, e)), p.straight = mul(p.upperArm, bent(3, e)), p.hand = mul(p.forearm, bent(2, quick));
            const Q turn = mul(p.hand, hand);
            for (int i = 0; i < 3; ++i) p.fingers[i] = mul(turn, p.fingers[i]), p.thumb[i] = mul(turn, p.thumb[i]);
        }
    }
    static void mixed(const double* a, const double* b, double u, double* to) { u = clampd(u, 0, 1); for (int i = 0; i < kJoints; ++i) to[i] = mixd(a[i], b[i], u); }
    void part(double dt, const V& acc) {
        using namespace rflight;
        t += dt;
        const double T = time, B = 1 / (1 + .55 * big), q = clampd(std::fabs(om) / top, 0, 1.4), heavy = big, tNow = t;
        double pose[kJoints], give[kJoints] = {}, want_ = .5, leanTo = -7, leadTo = 0, extTo = .86, bankTo = 0, sagTo = o.sag, rollTo = 0, lowTo = o.drop;
        std::copy_n(kCarry, kJoints, pose);
        const auto P_ = [&](const double* p) { std::copy_n(p, kJoints, pose); };
        const double br = std::sin(T * 1.9);
        give[j_bend] = -br * 1.2, give[j_Lshrug] = give[j_Rshrug] = br * 1.3, give[j_Lhip] = 3 * waves(T, 1.1, 2.3, 3.7), give[j_Rhip] = 3 * waves(T + 5, 1.3, 2.1, 3.9);
        give[j_Lknee] = 4 * waves(T + 2, 1.2, 2.6, 4.1), give[j_Rknee] = 5 * waves(T + 7, 1, 2.4, 3.5), give[j_headYaw] = 5 * waves(T, .5, .9, 1.7);
        if (phase == Phase::Catch) mixed(kReaching, kHanging, ease(tNow / kHandsOn * 1.3) * (1 - .7 * flat), pose), want_ = .8, leanTo = 4 + 62 * flat, extTo = .7, sagTo = 0;
        else if (phase == Phase::Dig) {  // it still wants to go: he is dragged after it, then it is dragged to a stop
            const double u = clampd(tNow / 1.5, 0, 1), f = 1 - u;
            mixed(kDig, kReaching, .7 * flat, pose), want_ = .62, leanTo = mixd(-30, -16, u) + 92 * flat, extTo = mixd(.985, .9, ease(u)), sagTo = o.sag * ease(u);
            give[j_bend] += 5 * f * std::sin(T * 31), give[j_Lknee] += 7 * f * std::sin(T * 27), give[j_Rknee] += 6 * f * std::sin(T * 29 + 1), give[j_headRoll] = 3 * f * std::sin(T * 25);
            if (tNow > 1.5) phase = Phase::Hold, t = 0, events |= e_held;
        } else if (phase == Phase::Hold) leanTo += clampd(-acc.z * .5, -14, 14), bankTo = clampd(acc.x * .5, -14, 14), rollTo = 4 * waves(T, .9, 1.7, 2.9), lowTo += .02 * waves(T, .8, 1.5, 2.6);
        else if (phase == Phase::Wind) {  // away from where it will go, down into the hips
            const double wd = .4 + .12 * heavy, A = 40 * kD * B, u = clampd(tNow / wd, 0, 1);
            om = -A * 3.14159265358979323846 / 2 / wd * std::sin(3.14159265358979323846 * u);
            P_(kWound), want_ = .8, leanTo = -12, leadTo = -16, extTo = .84, lowTo += .1, bankTo = 5, rollTo = 9 * u, sagTo = o.sag * 1.15;
            if (u >= 1) phase = Phase::Round, t = 0, events |= e_swing, kick({{j_twist, 60}, {j_headYaw, -120}});
        } else if (phase == Phase::Round) {
            const double go = top * (1 + .3 * heave), a = top / (.62 + .35 * heavy);
            om += clampd(go - om, -a, a * (.35 + .65 * ease(tNow / .3))) * dt * (go - om < 1 ? 5 : 1), want_ = .72;
            // round after round: it pulls hardest at the low side; there he sits deeper into it
            const double c = std::sin(th - high), kk = std::min(1., q), h = heave * loose;
            mixed(kRound, kHeave, ease(h), pose);
            leanTo = -13 - 25 * kk + 8 * h + 3 * c * kk, leadTo = mixd(26, 15, kk) * (.4 + .6 * loose) + 9 * h, extTo = mixd(.93, .985, kk), bankTo = -5 * kk, lowTo = mixd(lowTo, .05, kk), rollTo = 16 * kk * (o.feet ? 0 : 1), sagTo = o.sag / (1 + 9 * kk * kk);
            give[j_bend] += 4 * c * kk, give[j_Lknee] += 7 * c * kk, give[j_Rknee] += 9 * std::sin(th - 1) * kk, give[j_Rhip] += 5 * c * kk, give[j_headPitch] = 3 * c * kk, give[j_side] = 3 * std::cos(th) * kk;
            if (want) {
                const double l = left(aimYaw - 3.14159265358979323846 / 2);
                if (((th - th0) / 6.2832 > .95 && q > .8) || heave > 0) {
                    if (heave == 0 && l < 1.35 * 3.14159265358979323846 && l > .75 * 3.14159265358979323846) heave = 1e-3;
                    if (heave > 0) { heave = std::min(1., heave + dt * top / 2.6); if (l < om * dt * 1.01 + 1e-4 || l > 1.8 * 3.14159265358979323846) release(); }
                }
            }
        }
        if (phase == Phase::Gone) {  // he goes round after it, and stops facing where it went
            const double u = t;
            th = endAt - after * std::exp(-om0 * u / after), P_(u < .3 ? kLetGo : u < .85 ? kBrace : kPose[p_hover]), want_ = u < .3 ? .85 : u < .85 ? .5 : .36, leanTo = u < .3 ? -12 : u < .9 ? 7 : 2, leadTo = 0, bankTo = 14 * std::exp(-u * 5), w[0] = w[1] = 0;
            P = nlerp(P, {}, 1 - std::exp(-4 * dt));
        } else {
            th += om * (1 + .1 * std::min(1., q) * std::sin(th - high + 1.2)) * dt;
            // the plane it goes round in: tilted, so that it is rising where it is let go
            const double d = (aimed ? aimYaw : face) - 3.14159265358979323846 / 2, up = phase == Phase::Round || phase == Phase::Wind ? (aimed ? aimUp : 0) + 11 * kD : 0;
            high = d, P = nlerp(P, axis({std::sin(d), 0, std::cos(d)}, up / kD), 1 - std::exp(-(phase == Phase::Round ? 2.6 : 1.5) * dt));
            const double s = phase == Phase::Dig ? 1.15 : .75;
            sag.to(sagTo, s * (.6 + .4 * B) * (1 + q), .42, dt), yaw.to(phase == Phase::Hold || phase == Phase::Dig ? 3.4 * waves(T, 1.1, 2.3, 3.9) : 0, 1.1 * (.6 + .4 * B), .4, dt), roll.to(rollTo, .9, .55, dt);
        }
        if (phase != Phase::Gone && phase != Phase::Catch) {
            const double r = o.room;
            leanTo *= .55 + .45 * r;
            if (r < 1) for (const auto& [h, n] : {std::pair{j_Lhip, j_Lknee}, std::pair{j_Rhip, j_Rknee}}) if (pose[h] > 0) pose[h] *= .35 + .65 * r, pose[n] *= .7 + .3 * r;
        }
        extTo = std::max(extTo, least);  // no room for his legs under it: he stays straighter
        low.to(lowTo, 1.6, .85, dt);
        const double f = phase == Phase::Gone ? 1.6 : 2.1;
        lean.to(leanTo, f, .78, dt), lead.to(leadTo, f, .8, dt), bank.to(bankTo, 1.5, .8, dt), ext.to(extTo, phase == Phase::Dig ? 2.4 : 2, phase == Phase::Dig ? .5 : .8, dt);
        if (phase == Phase::Catch) w[0] = w[1] = ease((tNow - kHandsOn + .13) / .12);
        joints(dt, pose, want_, give);
        if (phase == Phase::Catch && tNow >= kHandsOn) {
            phase = Phase::Dig, t = 0, w[0] = w[1] = 1, events |= e_caught;
            ext.v = -2.2 * clampd((ext.x - least) / .15, 0, 1), sag.v = -34 * B, yaw.v = 26 * B, roll.v = -30 * B;
            kick({{j_bend, 260}, {j_headPitch, 260}, {j_Lshrug, -160}, {j_Rshrug, -160}, {j_Lhip, 420}, {j_Rhip, 300}, {j_Lknee, 160}, {j_Rknee, 200}});
        }
    }
};
inline void armedFor(const double* x, double w, const double* P, bool arms, double* to) {  // the arms (or all of him) come forward for it before he is there
    using namespace rflight;
    for (int i = 0; i < kJoints; ++i) to[i] = !arms || (i >= j_Lraise && i <= j_Lfist) || (i >= j_Rraise && i <= j_Rfist) ? mixd(x[i], P[i], w) : x[i];
}

// ---- a move: moments in time ----
class Act : public Air_ {
public:
    const ActMove* m = nullptr;
    double t = 0, stop = 0, yaw = 0;
    int events = 0;
    bool done = false;
    V hv, acc;

    void begin(int id, const From& f) {
        m = &kAct[id], stop = 0, events = 0, done = false, acc = {}, yaw = time = 0, w[0] = w[1] = 0;
        std::copy_n(f.x, kJoints, x), std::copy_n(f.v, kJoints, v);
        root0 = root = f.root, hips = f.hips, hv = v0 = f.speed, t = kt[0] = ht[0] = lt[0] = m->start;
        nk = m->nKeys + 1, nh = m->nHips + 1, nl = m->nTilt + 1;
        for (int j = 0; j < kJoints; ++j) { ks[j][0] = x[j]; for (int i = 0; i < m->nKeys; ++i) kt[i + 1] = m->keys[i].t, ks[j][i + 1] = m->keys[i].x[j]; }
        const double at[3] = {hips.x, hips.y, hips.z};
        for (int c = 0; c < 3; ++c) { hs[c][0] = at[c]; for (int i = 0; i < m->nHips; ++i) ht[i + 1] = m->hips[i][0], hs[c][i + 1] = m->hips[i][c + 1] * k; }
        for (int c = 0; c < 2; ++c) { ls[c][0] = 0; for (int i = 0; i < m->nTilt; ++i) lt[i + 1] = m->tilt[i][0], ls[c][i + 1] = m->tilt[i][c + 1]; }
        for (int s = 0; s < 2; ++s) letGo(s);
        for (Lag& l : lags) l = {};
    }
    void step(double dt) {
        events = 0;
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        for (int i = 0; i < n; ++i) part(dt / n);
    }
    double tilt(int c) const { return curve(lt, ls[c], nl, t); }
    // How the whole body lies right now, turned about if the move turns.
    void lie() {
        yaw = 0;
        if (m->turn) { double ts[8], vs[8]; for (int i = 0; i < m->nTurn; ++i) ts[i] = m->turn[i][0], vs[i] = m->turn[i][1]; yaw = curve(ts, vs, m->nTurn, t) * kD; }
        const Q up = heading(yaw, tilt(0), tilt(1));
        const double u = ease((t - m->start) / m->turnIn);
        root = u < 1 ? nlerp(root0, up, u) : up;
    }
    // hands: both, or null; one with w 0 isn't held. ground: how high the ground is under each foot, from the move's own.
    struct Foot { int s = 1; double w = 0, yaw = 0, heel = 0; V p, pole; };  // a foot against somebody
    const Body& build(const Grip* hands, double dt, const double* ground = nullptr, const Foot* foot = nullptr) {
        lie();
        Body b = pose();
        gap = 0;
        struct { double w = 0, yaw = 0, heel = 0; V p; } far_[2];
        for (int s = 0; s < 2; ++s) {
            const ActFoot& f = m->feet[s];
            if (!f.on) continue;
            far_[s].w = ease((t - f.from + .1) / .1) * (1 - ease((t - f.to) / .12));
            if (!(far_[s].w > 0)) { far_[s].w = 0; continue; }
            far_[s].yaw = f.yaw * kD, far_[s].heel = f.heel * ease((t - f.to + .14) / .14);
            const V r = rot(mul(axis({0, 1, 0}, far_[s].yaw / kD), axis({1, 0, 0}, far_[s].heel)), rig.ball);
            far_[s].p = {f.x * k - r.x, rig.ankle + rig.ball.y - r.y + (ground ? ground[s] : 0), f.z * k - r.z};
        }
        for (int i = 0; i < 3; ++i) {
            double drop = 0;
            for (int s = 0; s < 2; ++s) if (far_[s].w >= .98) drop = std::max(drop, length(sub(far_[s].p, hips + hip(s, b))) - (rig.thigh + rig.calf) * .985);
            if (drop < .001) break;
            hips.y -= std::min(drop * 1.1, .08);
        }
        for (int s = 0; s < 2; ++s) if (far_[s].w > 0) leg(s, b, far_[s].p, far_[s].yaw, far_[s].heel, far_[s].w);
        if (foot && foot->w > 0) leg(foot->s, b, foot->p, foot->yaw, foot->heel, foot->w, &foot->pole);
        for (int s = 0; s < 2; ++s) {
            w[s] = hands ? hands[s].w : 0;
            if (w[s] > 0) arm(s, b, hands[s].firm ? hands[s] : along(s, hands[s]), w[s], dt);
            else letGo(s);
        }
        bones = b;
        trail(dt);
        return bones;
    }
    // Both fists in one: they stay together all the way over and down (blows.js). spot: what they hit, on: how much they are there.
    void together(double how, const V& spot, double on, Grip out[2]) {
        out[0].w = out[1].w = 0;
        if (!(how > 0)) return;
        lie();
        const Body b = pose();
        const V sx = rot(b.spine[2], {1, 0, 0}), ahead = unit(rot(b.side[0].forearm, {1, 0, 0}) + rot(b.side[1].forearm, {-1, 0, 0})), d = unit(off(ahead, sx));
        V mid = (wrist(0, b) + wrist(1, b)) * .5;
        const V c = hips + (shoulder(0, b) + shoulder(1, b)) * .5;
        mid = sub(mid, sx * dot(sub(mid, c), sx));
        if (on > 0) mid = mid + sub(spot + d * (-.7 * rig.fist) + V{0, .045 * k, 0}, mid) * on;
        for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1;
            const V own = rot(b.side[s].forearm, {m, 0, 0}), e = unit(d + sub(own, d) * .4), n = unit(sub(sx * m, e * (dot(sx, e) * m)));
            Grip& g = out[s];
            g = {}, g.p = mid + n * ((s ? .052 : .02) * k), g.q = cols(e * m, n, cross(e * m, n)), g.firm = true, g.w = how;
            if (s) fingersOf(g, 58, 122, 168, 18, 40, 62, 40); else fingersOf(g, 76, 162, 224, 18, 40, 62, 40);
        }
    }
    // The hammer's hands: on the spot (in the move's frame) at the moment it hits.
    void fists(Grip out[2]) {
        const double how = m->clasp ? soft3((t - m->claspFrom) / .2) * (1 - soft3((t - m->claspTo) / .16)) : 0;
        together(how, {0, -.03 * k, .04 * k}, soft3((t + .032) / .03) * (1 - soft3((t - .002) / .02)), out);
    }

private:
    static constexpr int kMax = 16;
    int nk = 0, nh = 0, nl = 0;
    double kt[kMax], ks[kJoints][kMax], ht[kMax], hs[3][kMax], lt[kMax], ls[2][kMax];
    Q root0;
    V v0;
    void part(double dt0) {
        using namespace rflight;
        double dt = dt0;
        if (stop > 0) stop -= dt0, dt *= .1;
        const double was = t;
        t += dt, time += dt, soft = t < m->free ? 1 : std::max(.45, soft - dt * 1.4);
        const V h = hips;
        hips = {curve(ht, hs[0], nh, t, v0.x), curve(ht, hs[1], nh, t, v0.y), curve(ht, hs[2], nh, t, v0.z)};
        if (dt > 0) {
            const V now = sub(hips, h) * (1 / dt);
            const double l = 1 - std::exp(-dt / .03);
            const auto to = [&](double a, double n, double o) { return a + (clampd((n - o) / dt, -160, 160) - a) * l; };
            acc = {to(acc.x, now.x, hv.x), to(acc.y, now.y, hv.y), to(acc.z, now.z, hv.z)}, hv = now;
        }
        const double up = acc.y, on = acc.z, br = std::sin(time * 1.9);
        double give[kJoints] = {};
        give[j_bend] = clampd(up * .09, -7, 9) + clampd(on * -.08, -6, 7) - br, give[j_headPitch] = clampd(up * .13, -6, 10), give[j_Lshrug] = give[j_Rshrug] = clampd(up * -.1, -8, 6) + br;
        give[j_Lelbow] = clampd(std::fabs(up) * .05, 0, 6), give[j_Relbow] = clampd(std::fabs(up) * .06, 0, 7);
        for (int i = 0; i < kJoints; ++i) {
            const double z = kFightSpring[i][1], o = kFightSpring[i][0] * 6.2832 * soft, to = curve(kt, ks[i], nk, t + 2 * z / o - kFightSpring[i][2]) + give[i];
            v[i] += (o * o * (to - x[i]) - 2 * z * o * v[i]) * dt, x[i] += v[i] * dt;
        }
        for (int i = 0; i < m->nEvents; ++i) if (was < m->events[i].t && t >= m->events[i].t) {
            events |= m->events[i].what;
            if (m->events[i].what == e_hit) { stop = m->stop; if (m->shock) for (int j = 0; j < kJoints; ++j) v[j] += m->shock[j]; }
            if (m->events[i].what == e_land) kick({{j_bend, 120}, {j_headPitch, 180}, {j_Lshrug, -120}, {j_Rshrug, -120}});
        }
        if (t >= m->len) done = true;
    }
};

// ---- a limp body ----
// Points held together by what a body is held together with, pulled by whatever holds one of them: it hangs, trails, is
// whirled round and falls.
class Rag {
public:
    enum Pt { Lhip, Rhip, mid, Lsh, Rsh, head, Lkn, Rkn, Lan, Ran, Lel, Rel, Lwr, Rwr, kPts };
    using Points = std::array<V, kPts>;
    Rig rig;
    Points p, v;
    struct Pin { bool on = false; V at; } pins[kPts];
    struct { bool on = false; V at, v, om; double k = 0; } flow;  // what it is carried along by: it settles into that instead of whirling on for ever
    double floor = 0;
    Body bones;
    V hips;

    Rag() = default;
    Rag(const Rig& r, const Body& b, const V& at, const V& speed) : rig(r) {
        const auto add = [](const V& a, const Q& q, const V& o) { return a + rot(q, o); };
        V c = add(add(at, b.pelvis, r.spine0), b.spine[0], r.spine1);
        p[mid] = add(at, b.pelvis, {r.spine0.x, r.spine0.y + r.spine1.y * .5, r.spine0.z});
        c = add(c, b.spine[1], r.spine2), p[head] = add(add(c, b.spine[2], {0, .2, .02}), b.head, {0, .12, .03});
        for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1;
            const auto M = [m](const V& o) { return V{o.x * m, o.y, o.z}; };
            const rflight::Side& q = b.side[s];
            p[Lsh + s] = add(add(c, b.spine[2], M(r.clav)), q.clavicle, M(r.upper)), p[Lel + s] = add(p[Lsh + s], q.upperArm, {m * r.arm, 0, 0}), p[Lwr + s] = add(p[Lel + s], q.forearm, {m * r.fore, 0, 0});
            p[Lhip + s] = add(at, b.pelvis, M(r.hip)), p[Lkn + s] = add(p[Lhip + s], q.thigh, {0, -r.thigh, 0}), p[Lan + s] = add(p[Lkn + s], q.calf, {0, -r.calf, 0});
        }
        v.fill(speed);
        tieAll();
        toBones();
    }
    Rag(const Rig& r, const Points& at, const V& speed) : rig(r), p(at) {
        v.fill(speed);
        tieAll();
        toBones();
    }
    static Points shape(const Rig& r, const double* joints) {
        Body b;
        rflight::solve(joints, b);
        return Rag(r, b, {}, {}).p;
    }
    void unpin() { for (Pin& q : pins) q.on = false; }
    void pin(int i, const V& at) { pins[i] = {true, at}; }
    // Still alive: it tries to keep a shape round the pinned point i.
    void alive(const Points& shape, int i, const Q& q, const V& at, const V& speed, double hard) {
        will.on = true, will.speed = speed, will.hard = hard;
        for (int j = 0; j < kPts; ++j) will.to[j] = at + rot(q, sub(shape[j], shape[i]));
    }
    void limp() { will.on = false; }
    void step(double dt) {
        constexpr double W[kPts] = {.55, .55, .5, .7, .7, 1, 1, 1, 1.6, 1.6, 1.8, 1.8, 2.4, 2.4}, kWill[kPts] = {26, 26, 32, 34, 34, 30, 12, 12, 9, 9, 13, 13, 10, 10};
        const int n = std::max(1, int(std::ceil(dt * 480 - 1e-6)));
        const double h = dt / n, k = std::exp(-.12 * h), calm = flow.on ? 1 - std::exp(-flow.k * h) : 0, kd = 1 - std::exp(-5 * h);
        const V g{0, -9.8, 0};
        const Points start = p;
        for (int s = 1; s <= n; ++s) {
            const Points was = p;
            for (int i = 0; i < kPts; ++i) {
                if (pins[i].on) { p[i] = start[i] + sub(pins[i].at, start[i]) * (double(s) / n); continue; }
                V u = (v[i] + g * h) * k;
                if (will.on) {
                    const double w = kWill[i] * will.hard;
                    u = u + (sub(will.to[i] + will.speed * (dt * (double(s) / n - 1)), p[i]) * (w * w) + sub(u, will.speed) * (-1.5 * w) + g * -(i < 6 ? .9 : .4)) * h;
                }
                if (flow.on) u = u + sub(flow.v + cross(flow.om, sub(was[i], flow.at)), u) * calm;
                v[i] = u, p[i] = p[i] + u * h;
            }
            for (int r = 0; r < 3; ++r) {
                for (int a = 0; a < nLinks; ++a) {
                    const Link& q = links[a];
                    const V d = sub(p[q.j], p[q.i]);
                    double l = length(d);
                    if (l == 0) l = 1e-6;
                    const double o = l < q.lo ? l - q.lo : l > q.hi ? l - q.hi : 0, wi = pins[q.i].on ? 0 : W[q.i], wj = pins[q.j].on ? 0 : W[q.j], w = wi + wj;
                    if (o == 0 || w == 0) continue;
                    const double e = o / l * q.k / w;
                    p[q.i] = p[q.i] + d * (e * wi), p[q.j] = sub(p[q.j], d * (e * wj));
                }
                const Axes_ x = axes();
                const V f = rot(x.pel, {0, 0, 1}), cf = rot(x.chest, {0, 0, 1});
                const struct { int a, b, c; V d; double sg; } bends[] = {{Lhip, Lkn, Lan, f, 1}, {Rhip, Rkn, Ran, f, 1}, {Lsh, Lel, Lwr, cf, -1}, {Rsh, Rel, Rwr, cf, -1}};  // knees and elbows only one way
                for (const auto& q : bends) {
                    const double o = dot(sub(p[q.b], (p[q.a] + p[q.c]) * .5), q.d) * q.sg, ln = length(sub(p[q.c], p[q.a]));
                    if (o >= .006) continue;
                    const double e = (.006 - o) * .6 * clampd(ln * 2, 0, 1);
                    p[q.b] = p[q.b] + q.d * (e * q.sg);
                    if (!pins[q.c].on) p[q.c] = p[q.c] + q.d * (-e * q.sg * .5);
                }
                for (int s2 = 0; s2 < 2; ++s2) { const double o = dot(sub(p[Lkn + s2], p[Lhip + s2]), f); if (o < -.3 * rig.thigh) p[Lkn + s2] = p[Lkn + s2] + f * ((-.3 * rig.thigh - o) * .5); }  // a thigh not far behind the hip
                for (int i = 0; i < kPts; ++i) if (!pins[i].on && p[i].y < floor + thick(i)) p[i].y = floor + thick(i);
            }
            for (int i = 0; i < kPts; ++i) {
                v[i] = sub(p[i], was[i]) * (1 / h);
                if (const double l = length(v[i]); l > 160) v[i] = v[i] * (160 / l);
                if (p[i].y <= floor + thick(i) + 1e-4) { const double e = std::exp(-9 * h); v[i].x *= e, v[i].z *= e; }
            }
            for (int a = 0; a < nLinks; ++a) if (const Link& q = links[a]; q.lo == q.hi) {  // muscles that still give a little
                const V d = sub(v[q.j], v[q.i]) * (kd * .5);  // one axis after the other is the same as all at once
                if (!pins[q.i].on) v[q.i] = v[q.i] + d * .5;
                if (!pins[q.j].on) v[q.j] = sub(v[q.j], d * .5);
            }
        }
        toBones();
    }

private:
    struct Link { int i, j; double lo, hi, k; } links[40];
    int nLinks = 0;
    struct { bool on = false; V speed; double hard = 1; Points to; } will;
    V poles[4];
    bool hasPole[4] = {};
    struct Axes_ { Q pel, chest; V hm, sm; };
    static double thick(int i) { constexpr double T[kPts] = {.1, .1, .11, .08, .08, .1, .06, .06, .05, .05, .045, .045, .04, .04}; return T[i]; }
    void tie(int i, int j, double l, double lo = 1, double hi = 1, double k = 1) { links[nLinks++] = {i, j, l * lo, l * hi, k}; }
    void tieAll() {  // what holds what: lengths as in a straight body
        const Rig& R = rig;
        const double w = 2 * (R.clav.x + R.upper.x), hw = 2 * R.hip.x, low = R.spine0.y + R.spine1.y * .5 - R.hip.y, high = R.spine1.y * .5 + R.spine2.y + R.clav.y + R.upper.y, a = std::hypot(hw / 2, low), c1 = std::hypot(w / 2, high);
        const double side = std::hypot((w - hw) / 2, low + high), across = std::hypot((w + hw) / 2, low + high), hs = .32 - R.clav.y, nh = std::hypot(w / 2, hs), hm = high + hs;
        tie(Lhip, Rhip, hw), tie(Lhip, mid, a), tie(Rhip, mid, a), tie(Lsh, Rsh, w), tie(Lsh, mid, c1), tie(Rsh, mid, c1);
        tie(Lhip, Lsh, side, .84, 1.03, .5), tie(Rhip, Rsh, side, .84, 1.03, .5), tie(Lhip, Rsh, across, .86, 1.02, .5), tie(Rhip, Lsh, across, .86, 1.02, .5);
        tie(head, Lsh, nh, .84, 1.12, .6), tie(head, Rsh, nh, .84, 1.12, .6), tie(head, mid, hm, .86, 1.01, .8);
        for (int s = 0; s < 2; ++s) {
            tie(Lhip + s, Lkn + s, R.thigh), tie(Lkn + s, Lan + s, R.calf), tie(Lsh + s, Lel + s, R.arm), tie(Lel + s, Lwr + s, R.fore), tie(Lhip + s, Lan + s, R.thigh + R.calf, .42, .998), tie(Lsh + s, Lwr + s, R.arm + R.fore, .4, .998);
            tie(Lkn + s, mid, R.thigh + low, .5, 1.02, .4), tie(Lwr + s, mid, .3, .6, 9, .3), tie(Lel + s, mid, .3, .75, 9, .3);
        }
        tie(Lkn, Rkn, .16, 1, 9, .5), tie(Lan, Ran, .14, 1, 9, .5);
    }
    Axes_ axes() const {
        const auto square = [](const V& x, const V& y) { const V z = unit(cross(x, y)); return cols(x, cross(z, x), z); };
        const V hm = (p[Lhip] + p[Rhip]) * .5, sm = (p[Lsh] + p[Rsh]) * .5;
        return {square(unit(sub(p[Lhip], p[Rhip])), sub(p[mid], hm)), square(unit(sub(p[Lsh], p[Rsh])), sub(sm, p[mid])), hm, sm};
    }
    V keep(int n, const V& now, double w, const V& from) {
        const double t = clampd((w - .03) / .12, 0, 1);
        poles[n] = unit(unit(hasPole[n] ? poles[n] : from) * (1 - t) + now * t), hasPole[n] = true;
        return poles[n];
    }
    void toBones() {
        const Axes_ x = axes();
        Body& b = bones;
        b.pelvis = x.pel, b.spine[0] = nlerp(x.pel, x.chest, .3), b.spine[1] = nlerp(x.pel, x.chest, .66), b.spine[2] = x.chest;
        hips = sub(x.hm, rot(x.pel, {0, rig.hip.y, rig.hip.z}));
        const V up = rot(x.chest, {0, 1, 0}), to = unit(sub(p[head], x.sm + up * .06)), ax = cross(up, to);
        const double l = length(ax), a = std::atan2(l, dot(up, to)) / kD;
        const auto sw = [&](double q) { return l < 1e-5 ? x.chest : mul(axis(ax * (1 / l), std::min(70., a) * q), x.chest); };
        b.neck = sw(.45), b.head = sw(1);
        for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1;
            rflight::Side& o = b.side[s];
            const V ua = unit(sub(p[Lel + s], p[Lsh + s])), fa = unit(sub(p[Lwr + s], p[Lel + s])), c = cross(ua, fa);
            const Q rest = conj(rflight::frameOf({m, 0, 0}, {0, 0, -1}));
            const double bw = length(c);
            const V pa = keep(s * 2, bw > 1e-4 ? unit(cross(c, ua)) : V{}, bw, rot(x.chest, {0, 0, 1})), a1 = unit(off(pa, ua)), a2 = unit(off(a1 * dot(ua, fa) + ua * -bw, fa));
            o.clavicle = x.chest, o.upperArm = mul(rflight::frameOf(ua, a1 * -1), rest), o.forearm = o.straight = mul(rflight::frameOf(fa, a2 * -1), rest), o.hand = mul(o.forearm, axis({0, 0, -1}, m * 16));
            constexpr double F[3] = {16, 34, 46}, T[3] = {8, 14, 20};
            for (int i = 0; i < 3; ++i) o.fingers[i] = mul(o.hand, axis({0, 0, -1}, m * F[i])), o.thumb[i] = mul(o.hand, axis({0, 1, 0}, m * T[i]));
            const V t = unit(sub(p[Lkn + s], p[Lhip + s])), q = unit(sub(p[Lan + s], p[Lkn + s])), cc = cross(t, q), fw = rot(x.pel, {0, 0, 1});
            const double kw = length(cc);
            const V pp = keep(s * 2 + 1, kw > 1e-4 ? unit(cross(t, cc)) : V{}, kw, fw), pole = dot(pp, fw) < -.2 ? pp * -1 : pp;
            Two two_;
            two_.x = t, two_.y = q, two_.p = unit(off(pole, t));
            legBones(two_, &o.thigh, &o.calf);
            const double cl = std::sqrt(o.calf.x * o.calf.x + o.calf.y * o.calf.y + o.calf.z * o.calf.z + o.calf.w * o.calf.w);
            o.calf = {o.calf.x / cl, o.calf.y / cl, o.calf.z / cl, o.calf.w / cl};
            o.foot = mul(o.calf, axis({1, 0, 0}, 34)), o.toe = mul(o.calf, axis({1, 0, 0}, 40));
        }
    }
};

// ---- a vehicle by its tail ----
// He is carried in his own frame (the flight's: y up); where the vehicle is comes out of where his hands are.
class Tow {
public:
    Swing sw;
    Tail tail;
    bool has = false, go = false;        // has: he carries it; go: let go of it as soon as it can be
    V C, Cv, pos, vel, spun;             // C: the middle it goes round; pos, vel, q: the vehicle
    Q q;
    double rho = .5;
    int events = 0;

    V middle() const { return pos + rot(q, tail.o); }
    void begin(const Rig& r, const Tail& t, const From& f) {  // f: his hips and speed from the middle of the grips
        sw.of(r), tail = t, has = go = false, rho = .5 * r.h / .95;
        Load l;
        l.length = t.long_, l.near_ = t.near_, l.room = t.room, l.apart = t.apart, l.drop = t.under ? .26 : .12;
        sw.take(l, f);
    }
    // Until he has it the vehicle is where at, turn say (flying at speed). aim: which way it is to go, how far up; speed_: how fast it leaves his hands.
    // drive: he flies on with it, at this speed.
    void step(double dt, const V& at, const Q& turn, const V& speed, bool aims, double aimYaw, double aimUp, const V& goAt, const V& drive = {}) {
        V acc;
        const bool gone = sw.phase == Swing::Phase::Gone;
        if (sw.phase == Swing::Phase::Catch) pos = at, q = turn, vel = speed;
        else if (has) {
            const bool dig = sw.phase == Swing::Phase::Dig;
            const V was = Cv;
            const double e = std::exp(-(dig ? 2.6 : 3.4) * dt * (dig ? soft3(sw.t / .35) + .25 : 1));
            Cv = Cv * e + drive * (1 - e), C = C + Cv * dt, acc = sub(Cv, was) * (1 / dt);
        }
        if (go && has && !gone) sw.face = aimYaw, sw.toss(aimYaw, aimUp);
        else if (has && !gone && aims) sw.face = aimYaw;
        sw.step(dt, acc);
        events = sw.events;
        if (events & e_caught) {
            const V f = rot(q, {0, 0, 1});  // as it lies in the air
            sw.th = std::atan2(f.x, f.z), sw.sag.x = std::asin(clampd(-f.y, -1, 1)) / kD, sw.roll.x = std::atan2(rot(q, {1, 0, 0}).y, rot(q, {0, 1, 0}).y) / kD;
            C = sub(middle(), sw.dir() * rho), Cv = vel, has = true;
        }
        if (events & e_thrown) vel = goAt, spun = sw.spun * .55;
        if (has && sw.phase != Swing::Phase::Gone) q = sw.load(), vel = Cv, pos = sub(C + sw.dir() * rho, rot(q, tail.o));
        show(dt);
    }
    void show(double dt) {
        Grip g[2];
        if (sw.phase != Swing::Phase::Gone) for (int s = 0; s < 2; ++s) g[s] = tail.hand[s], g[s].p = pos + rot(q, g[s].p), g[s].q = mul(q, g[s].q);
        sw.build(sw.phase == Swing::Phase::Gone ? V{} : middle(), g, dt);
    }
};

// ---- somebody, from the air ----
// Everything is in the move's own frame: the ground he lands on is y = 0, he faces +z, and they stand `reach` in front of him.
class Nab {
public:
    enum class Phase { Act, Swing, End };
    enum class How { Swat, Feet, Tear, Spike };  // Tear: both wrists, a foot against them, and the arms come off. Spike: both fists drive them into the ground
    Phase phase = Phase::Act;
    How how = How::Swat;
    bool feet = false, grabbed = false, limp = false, go = false, headless = false;  // headless: the blow has landed
    Act act;
    Swing sw;
    Rag man;
    V at[2], C, goAt, burst;  // at: their ankles, the left hand's first
    double t = 0, held = 0, rho = .5, floor = 0;
    int events = 0;
    const Body* bones = nullptr;
    V hips;
    double ground[2] = {};
    // Before they are limp the game (or the app) moves them: their right shoulder, their ankles (left, right), their wrists (right, left), and how they stand.
    struct Man { V shoulder, ankle[2], wrist[2], hips; Body bones; const Rag::Points* joints = nullptr; } now;  // joints: where the game has them, instead of the bones

    void begin(const Rig& his, const Rig& theirs, How what, const From& f) {
        act.of(his), sw.of(his), other = theirs, how = what, feet = what == How::Feet, k = his.h / .95, phase = Phase::Act, grabbed = limp = go = headless = hasAnk = hasS0 = hasG0 = hasHead = hasMid = hasC0 = hasFoot = false, t = held = 0, way[0] = way[1] = 0, events = 0;
        shape = Rag::shape(theirs, feet ? kByFeet : kDangle), act.begin(actOf(what), f);
        for (int i = 0; i < act.m->nEvents; ++i) if (act.m->events[i].what == e_hit) hitAt = act.m->events[i].t;
    }
    static int actOf(How h) { return h == How::Feet ? a_feet : h == How::Tear ? a_tear : h == How::Spike ? a_spike : a_swat; }
    double yawOf() const { return phase == Phase::Swing ? sw.th : 0; }
    void step(double dt, bool aims, double aimYaw, double aimUp, const V& goTo) {
        t += dt, events = 0;
        if (phase == Phase::Act) {
            act.step(dt), events = act.events;
            if (events & e_grab) { grabbed = true; if (feet || how == How::Tear) slack({0, 0, .6}); }
            if (events & e_off) off0 = act.hips, slack({0, 6, 0});
            if ((events & e_hit) && how == How::Tear) {
                constexpr double on[Rag::kPts] = {9, 9, 12, 13, 13, 11, 7, 7, 5, 5, 13, 13, 12, 12};
                headless = true, man.unpin();
                for (int i = 0; i < Rag::kPts; ++i) man.v[i] = {man.v[i].x * .3, 1.6, on[i]};
            } else if ((events & e_hit) && how == How::Spike) {
                constexpr double down[Rag::kPts] = {-52, -52, -66, -52, -52, -44, -46, -46, -38, -38, -44, -44, -38, -38};
                headless = true, man.unpin(), man.limp();
                for (int i = 0; i < Rag::kPts; ++i) man.v[i] = {0, down[i], 4};
            } else if (events & e_hit) {
                headless = true, burst = man.p[Rag::head];
                constexpr double by[Rag::kPts] = {3, 5, 5.5, 8, 8, 12, 2, 2, 1, 1, 9, 9, 10, 10};
                for (int i = 0; i < Rag::kPts; ++i) man.v[i].x += by[i], man.v[i].y += by[i] * .12;
            }
            if (act.done) {
                events |= feet ? e_held : e_done;
                if (feet) {
                    Load l;
                    l.length = 2.5, l.drop = .34, l.sag = 62, l.feet = true, l.room = 1, l.apart = .2, l.lean = act.tilt(0);
                    sw.adopt(l, act, act.hips, act.hv), phase = Phase::Swing, X = {1, 0, 0}, rho = .5 * k, C = sub((at[0] + at[1]) * .5, {0, 0, rho}), held = t;
                } else phase = Phase::End;
            }
        } else if (phase == Phase::Swing) {
            if (aims) sw.face = aimYaw;
            if (go && sw.phase != Swing::Phase::Gone) sw.toss(aimYaw, aimUp);
            sw.step(dt), events = sw.events;
            if (events & e_thrown) {
                man.unpin(), man.flow.on = false, goAt = goTo;
                const V c = man.v[Rag::mid];
                for (V& u : man.v) u = goTo + sub(u, c) * .55;
            }
            if (sw.phase != Swing::Phase::Gone) {
                const V Z = sw.dir(), G = C + Z * rho;
                X = unit(cross({0, 1, 0}, Z));
                for (int i = 0; i < 2; ++i) at[i] = G + X * ((i ? -.1 : .1) * k);
                man.unpin(), man.pin(Rag::Ran, at[0]), man.pin(Rag::Lan, at[1]);
                const bool hold = sw.phase == Swing::Phase::Hold;
                man.flow = {true, C, {}, rot(sw.P, {0, 1, 0}) * sw.om, hold ? 1.8 + 10 * std::exp(-(t - held) * 5) : 3.5};
                const V v = hasG0 && dt > 0 ? sub(G, g0) * (1 / dt) : V{};
                g0 = G, hasG0 = true, hang(G, v, hold ? .15 + .45 * std::exp(-(t - held) * 2.5) : 0);
            }
        }
        show(dt);
        if (limp) keepOff(), man.floor = floor, man.step(dt);
    }

private:
    Rig other;
    double k = 1;
    Rag::Points shape;
    V off0, sh0, S0, g0, headAt, ank0[2], X{1, 0, 0};
    bool hasAnk = false, hasS0 = false, hasG0 = false, hasHead = false, hasMid = false, hasC0 = false, hasFoot = false;
    double hitAt = 0;
    V wr0[2], mid0, c0, footHips, dirs[2];
    Act::Foot foot, foot0;
    int way[2] = {};
    Grip grips[2];

    void slack(const V& speed) { if (!limp) limp = true, man = now.joints ? Rag(other, *now.joints, speed) : Rag(other, now.bones, now.hips, speed); }
    template <int N> static V via(const double (&r)[N][4], double t) {
        int i = 0;
        while (i < N - 2 && t > r[i + 1][0]) ++i;
        const double u = soft3((t - r[i][0]) / (r[i + 1][0] - r[i][0]));
        return {mixd(r[i][1], r[i + 1][1], u), mixd(r[i][2], r[i + 1][2], u), mixd(r[i][3], r[i + 1][3], u)};
    }
    // Where his palm meets the shoulder, and the shoulder itself, once it goes where he wants it.
    V shoulderAt() {
        static constexpr double R[][4] = {{.44, .13, .36, .56}, {.66, .12, .1, .55}, {.8, .12, .2, .5}, {.95, .12, .3, .46}, {1.25, .1, .42, .53}, {1.42, .1, .46, .52}, {1.6, .16, .44, .54}};
        const V own = act.hips + via(R, act.t) * k;
        if (act.t < .44 || !grabbed) return limp ? own : sh0 = now.shoulder;
        return mixv(sh0 + sub(act.hips, off0), own, soft3((act.t - .44) / .12));
    }
    V legDir(int i) const { return limp ? unit(sub(man.p[i ? Rag::Lkn : Rag::Rkn], man.p[i ? Rag::Lan : Rag::Ran])) : V{0, 1, 0}; }
    // Hanging by the feet he isn't quite limp: he comes to hang straight down, head away from the other's knees.
    void hang(const V& g, const V& v, double hard) {
        if (hard < .02) return man.limp();
        const Q q = mul(axis({1, 0, 0}, -11 + 3 * std::sin(t_() * 3.1)), mul(axis({0, 0, 1}, 180 + 3 * std::sin(t_() * 2.3)), axis({0, 1, 0}, 6 * std::sin(t_() * 1.7))));
        man.alive(shape, Rag::Ran, q, g + rot(q, sub(shape[Rag::Ran], (shape[Rag::Lan] + shape[Rag::Ran]) * .5)), v, hard);
    }
    double t_() const { return clock + t; }
    // Let go of at the top they turn over in the air, on their back, right where his fists come down.
    void floating(double a, double dt) {
        const V spot = V{kSpikeSpot[0], kSpikeSpot[1], kSpikeSpot[2]} * k;
        man.unpin();
        const bool first = !hasMid;
        if (first) hasMid = true, mid0 = man.p[Rag::mid];
        const double u = soft3((a - 1.02) / (hitAt - 1.02));
        const V to = spot + V{0, -.13 * k, 0}, at_ = mixv(mid0, to, u) + V{0, .5 * k * std::sin(3.14159265358979323846 * u), 0}, v = hasC0 && dt > 0 ? sub(at_, c0) * (1 / dt) : V{0, 5, 0};
        c0 = at_, hasC0 = true;
        man.alive(shape, Rag::mid, mul(axis({1, 0, 0}, 84 * u), mul(axis({0, 0, 1}, 82 * u), axis({0, 1, 0}, 180))), at_, v, .5 + .4 * u);
    }
    // Both wrists; a foot against the belly; and apart.
    void pull(double dt, Grip o[2]) {
        const double a = act.t;
        if (!limp) wr0[0] = now.wrist[0], wr0[1] = now.wrist[1];
        static constexpr double R[][4] = {{.2, .24, .12, .46}, {.46, .2, .14, .46}, {.7, .2, .16, .45}, {1.04, .3, .34, .4}, {1.3, .47, .4, .27}, {1.5, .54, .42, .18}, {1.6, .62, .42, 0}, {1.75, .6, .4, -.12}};
        static constexpr double M[][4] = {{.3, 0, .14, .7}, {.62, 0, .02, .64}, {1.04, 0, .06, .62}, {1.3, 0, .03, .66}, {1.48, 0, .03, .72}, {1.56, 0, .03, .82}};
        const V own = via(R, a) * k;
        const double u = soft3((a - .15) / .22);
        for (int i = 0; i < 2; ++i) at[i] = mixv(wr0[i], act.hips + V{i ? -own.x : own.x, own.y, own.z}, u);
        if (limp && a < hitAt) {
            if (!hasMid) hasMid = true, mid0 = man.p[Rag::mid];
            const V at_ = mixv(mid0, act.hips + via(M, a) * k, soft3((a - .36) / .2)), v = hasC0 && dt > 0 ? sub(at_, c0) * (1 / dt) : V{};
            c0 = at_, hasC0 = true;
            man.unpin(), man.pin(Rag::Rwr, at[0]), man.pin(Rag::Lwr, at[1]);
            man.alive(shape, Rag::mid, mul(axis({1, 0, 0}, 5 * std::sin(a * 13) - 6 - 26 * soft3((a - 1) / .35)), axis({0, 1, 0}, 180 + 7 * std::sin(a * 9))), at_, v, .8);
            const double p = soft3((a - 1.04) / .16);
            if (p > 0) foot.s = 1, foot.w = p, foot.yaw = 0, foot.heel = -78, foot.pole = {-.25, 1, .1}, foot.p = man.p[Rag::mid] + V{-.02 * k, -.1 * k, -.2 * k}, foot0 = foot, footHips = act.hips, hasFoot = true;
        } else if (limp) {
            man.unpin(), man.limp();
            const double p = 1 - soft3((a - hitAt) / .16);
            if (p > 0 && hasFoot) foot = foot0, foot.w = p, foot.p = foot0.p + sub(act.hips, footHips);
        }
        const double w = soft3((a - .02) / .1) * (1 - soft3((a - hitAt - .1) / .16));
        if (!(w > 0)) return;
        for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1;
            if (limp && a < hitAt) dirs[s] = unit(sub(man.p[s ? Rag::Lel : Rag::Rel], man.p[s ? Rag::Lwr : Rag::Rwr]));
            else if (!limp) dirs[s] = {0, 1, 0};
            o[s] = ankleGrip(at[s], dirs[s], act.fore[s].has ? act.fore[s].v : unit({0, -.4, .9}), {m, 0, 0}, m, k, grabbed ? way[s] : 0), o[s].w = w, way[s] = o[s].way;
        }
    }
    void hands(double dt, Grip o[2]) {
        const double a = act.t, f = act.rig.fist;
        o[0].w = o[1].w = 0, foot.w = 0;
        if (how == How::Tear) return pull(dt, o);
        if (!feet) {
            const V S = shoulderAt(), n = unit({.12, .72, -.68});
            const bool spike = how == How::Spike;
            const double gone = spike ? 1.02 : 1.56, w = soft3((a + .02) / .09) * (1 - soft3((a - gone + .01) / .07));
            if (limp && grabbed) {
                const V vS = hasS0 && dt > 0 ? sub(S, S0) * (1 / dt) : V{};
                S0 = S, hasS0 = true, man.unpin();
                if (a < gone) {
                    man.pin(Rag::Rsh, S);
                    if (spike || a < 1.5) man.alive(shape, Rag::Rsh, mul(axis({1, 0, 0}, -17 + 7 * std::sin(a * 15)), axis({0, 1, 0}, 176 + 8 * std::sin(a * 7))), S, vS, a < .6 ? .6 + .4 * soft3((a - .44) / .16) : 1);
                    else man.limp();
                } else if (spike && a < hitAt) floating(a, dt);
                else man.limp();
            }
            if (w > 0) o[0] = flatHand(S + n * (.075 * k), n, {-.1, .55, .8}, 1, f, k), fingersOf(o[0], 34, 58, 40, 30, 26, 16, 40), o[0].firm = true, o[0].w = w;
            if (spike) {
                const double c = soft3((a - act.m->claspFrom) / .2) * (1 - soft3((a - act.m->claspTo) / .16));
                if (c > 0) act.together(c, V{kSpikeSpot[0], kSpikeSpot[1] - .03, kSpikeSpot[2] + .04} * k, soft3((a - hitAt + .05) / .048) * (1 - soft3((a - hitAt - .002) / .05)), o);
                return;
            }
            const double wr = soft3((a - 1.41) / .08) * (1 - soft3((a - 1.515) / .06));
            if (wr > 0) {
                if ((a < 1.505 || !hasHead) && limp) headAt = man.p[Rag::head], hasHead = true;
                const V d2 = unit((act.fore[1].has ? act.fore[1].v : V{-.3, .1, .95}) + V{0, .1, .25}), n1{-.94, .1, -.3}, n2 = unit(sub(n1, d2 * (dot(n1, d2) * .85)));
                if (hasHead) o[1] = flatHand(headAt + V{(-.105 + clampd((a - 1.5) * 9, -.55, .9)) * k, .02 * k, -.02 * k}, n2, d2, -1, f, k), fingersOf(o[1], 10, 16, 12, 10, 8, 4), o[1].w = wr, o[1].poles = true, o[1].pole = {.8, -.5, -.3};
            }
            return;
        }
        static constexpr double R[][4] = {{.2, 0, -.3, .5}, {.46, 0, 0, .46}, {.7, 0, .06, .4}, {1.1, 0, .16, .4}, {1.5, 0, .12, .44}};
        const double w = soft3((a - .04) / .1), u = soft3((a - .17) / .16);
        const V own = act.hips + via(R, a) * k;
        if (!hasAnk) hasAnk = true, ank0[0] = now.ankle[0], ank0[1] = now.ankle[1];
        for (int i = 0; i < 2; ++i) at[i] = mixv(ank0[1 - i], own + V{(i ? -.1 : .1) * k, 0, 0}, u);  // he faces them: his left hand has their right foot
        if (limp) {
            const V g = (at[0] + at[1]) * .5, v = hasG0 && dt > 0 ? sub(g, g0) * (1 / dt) : V{};
            g0 = g, hasG0 = true, man.unpin(), man.pin(Rag::Ran, at[0]), man.pin(Rag::Lan, at[1]), man.flow = {true, g, v, {}, 14 * soft3((a - .4) / .25)};
            hang(g, v, .6 * soft3((a - .46) / .2));
        }
        for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1;
            o[s] = ankleGrip(at[s], legDir(s), act.fore[s].has ? act.fore[s].v : unit({0, -.6, .8}), {m, 0, 0}, m, k, grabbed ? way[s] : 0), o[s].w = w, way[s] = o[s].way;
        }
    }
public:
    void show(double dt) {
        if (phase == Phase::Act || phase == Phase::End) {
            if (phase == Phase::End) return;
            Grip o[2];
            hands(dt, o), bones = &act.build(o, dt, ground, &foot), hips = act.hips;
            return;
        }
        const bool gone = sw.phase == Swing::Phase::Gone;
        if (!gone) for (int s = 0; s < 2; ++s) { const double m = s ? -1 : 1; grips[s] = ankleGrip(at[s], legDir(s), sw.fore[s].has ? sw.fore[s].v : sw.dir(), X * m, m, k, way[s]); }
        bones = &sw.build(gone ? V{} : (grips[0].p + grips[1].p) * .5, grips, dt), hips = sw.hips;
    }
private:
    void keepOff() {  // hanging in front of him, not through him
        if (phase == Phase::Swing ? sw.phase == Swing::Phase::Gone : !(phase == Phase::Act && act.t > .5 && act.t < (how == How::Spike ? 1.02 : how == How::Tear ? 0 : 1.52))) return;
        const V Z = phase == Phase::Swing ? sw.dir() : V{0, 0, 1};
        const double least = (feet ? .24 : .2) * k;
        for (int i = 0; i < Rag::kPts; ++i) {
            if (man.pins[i].on) continue;
            const V r = sub(man.p[i], hips);
            const double d = dot(r, Z);
            const V side = sub(r, Z * d);
            if (d < least && std::hypot(side.x, side.z) < .5 && r.y > -1.1) man.p[i] = man.p[i] + Z * ((least - d) * .3);
        }
    }

public:
    double clock = 0;  // added to its own time where the hanging body sways (the app counts from before the flight up to them)
};
}  // namespace rtoss
