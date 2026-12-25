// Riptide Motion (1.21.0): the fighting moves, the same as in the Riptide Motion desktop app.
//
// This is fight.js of the app, line for line in C++: feet that are places in the world and never slide, legs worked out from
// where the hips and feet are, everything above the hips a chain of springs, and the fist or foot that hits brought exactly
// onto its spot. No game and no Windows in here, so tests/rfight_test.cpp can fight the app's fights through it and compare
// the numbers. Change the app first, then this, then run that test. The moves themselves are generated (rfight_moves.inc).
//
// Space, as in the app: Y up (0 = the ground), yaw 0 looks along +Z and turns towards +X, the body's left is +X. A move is
// written in its target's frame: z = 0 is the surface that gets hit, -z is towards you.
#pragma once

#include "rflight.h"

#include <memory>

namespace rfight {
using rflight::axis;
using rflight::clampd;
using rflight::conj;
using rflight::cross;
using rflight::dot;
using rflight::kD;
using rflight::kJoints;
using rflight::length;
using rflight::mixd;
using rflight::mul;
using rflight::Q;
using rflight::rot;
using rflight::V;

// Where every joint sits from its parent in a T-pose (the left side; metres).
struct Rig { double h, ankle; V ball, hip; double thigh, calf; V spine0, spine1, spine2, clav, upper; double arm, fore, fist; };
struct Key { double t, x[kJoints]; };
struct HipAt { double t, x, y, z; bool here; };        // here: z is wherever the hips are
struct PathAt { double t, x, y, z, toes; bool here; };  // a kick's foot
enum class Go { Turn, Step, Ahead, Air, Kick };
struct FootGo { int side; Go kind; double from, to, x, z, yaw, lift, heel; const PathAt* path; int n; double glide = 0; };  // glide: a long way through the air, for the ground only that long (s) before it
struct Arc { double t0 = 0, t1 = 0, y0 = 0, z0 = 0, up = 0, on = 0, g = 0; };  // the hips thrown: from t0 to t1, at `up` and `on` m/s
struct MoveInfo {
    const char* name;
    double hit, soft, free, len;  // when it lands, lets go of its tension, may be followed by the next, and stands again
    int on;                       // who hits: 1 left hand, 2 right hand, 4 left foot, 8 right foot
    double at, push, across, up;
    V from;
    double kick, away, stretch;   // stretch: how straight the arm is as it lands (1: all the way; 0: as the pose has it)
    bool ground, palms, own;
    const Key* keys;
    int nKeys;
    const HipAt* hips;
    int nHips;
    const FootGo* feet;
    int nFeet;
    // what only another body's moves need (rhulk.h)
    double let = 0, into = 0;     // how soon the fist lets go of its spot, and comes in to it (0: as everybody)
    double apart = 0, both = 0;   // two hands side by side; from when on both arms work together
    bool roomy = false;           // it may also end up further off, for arms that shouldn't fold
    Arc arc;
};
#include "rfight_moves.inc"

inline double ease(double u) { u = clampd(u, 0, 1); return u * u * u * (u * (6 * u - 15) + 10); }
inline double wrap(double a) { return std::atan2(std::sin(a), std::cos(a)); }
inline V sub(const V& a, const V& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V mixv(const V& a, const V& b, double t) { return {mixd(a.x, b.x, t), mixd(a.y, b.y, t), mixd(a.z, b.z, t)}; }
inline Q nlerp(const Q& a, const Q& b, double t) {
    const double s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -1 : 1;
    const Q q{mixd(a.x, b.x * s, t), mixd(a.y, b.y * s, t), mixd(a.z, b.z * s, t), mixd(a.w, b.w * s, t)};
    const double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}
// Through its moments, starting at speed v0, stopping at the last. Never past what was asked where it turns round.
inline double curve(const double* ts, const double* vs, int n, double t, double v0 = 0) {
    if (t <= ts[0]) return vs[0];
    if (t >= ts[n - 1]) return vs[n - 1];
    int i = 0;
    while (t > ts[i + 1]) ++i;
    const auto slope = [&](int k) {
        if (k == 0) return v0;
        if (k == n - 1) return 0.;
        const double ha = ts[k] - ts[k - 1], hb = ts[k + 1] - ts[k], a = (vs[k] - vs[k - 1]) / ha, b = (vs[k + 1] - vs[k]) / hb;
        if (a * b <= 0) return 0.;
        const double w1 = 2 * hb + ha, w2 = hb + 2 * ha;
        return (w1 + w2) / (w1 / a + w2 / b);
    };
    const double h = ts[i + 1] - ts[i], u = (t - ts[i]) / h, u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * vs[i] + (u3 - 2 * u2 + u) * h * slope(i) + (-2 * u3 + 3 * u2) * vs[i + 1] + (u3 - u2) * h * slope(i + 1);
}

struct Foot { V p; double yaw = 0, heel = 0; bool on = true, kick = false; double g = 0, free = 0; };  // p: the ball's spot; g: how high the ground is there
constexpr int kMost = 18;
// What a different body changes: its moves, how it stands, how quick its joints are, how long a blow hangs.
struct Frame {
    const MoveInfo* moves = kMove;
    const double* stand = rflight::kPose[rflight::p_stand];
    const double (*spring)[3] = kFightSpring;
    double wide = .115, tall = 1, heft = .045, into = .075;
};

class Fighter {
public:
    Rig rig = kStandIn;
    double x[kJoints], v[kJoints] = {}, solved[kJoints];
    double yaw = 0, t = 0, time = 0, stop = 0, soft = 1, k = 1, high = 0;
    V hips, hv, at;
    V nearer;                               // how much nearer than `at` this body has to be to reach the spot
    double lower = 0;                       // and how much lower (or higher, off the ground)
    Foot feet[2];
    int id = -1, last = m_crossR;           // the move that plays (-1: none), and the newest one
    bool landed = false, air = false, done = true;
    double miss = 0;                        // how far off its spot the fist is while it's held there (m)
    rflight::Body body;                     // the bones, turned as they are in the world

    Fighter() { reset(kStandIn); }
    explicit Fighter(const Frame& like) : kind(like) { reset(kStandIn); }
    Fighter(const Fighter&) = default;
    Fighter& operator=(const Fighter&) = default;
    virtual ~Fighter() = default;
    Frame kind;
    void reset(const Rig& r, V hipsAt = {}, double yawAt = 0) {
        rig = r;
        for (int i = 0; i < kJoints; ++i) x[i] = kind.stand[i], v[i] = 0;
        yaw = yawAt, hips = {hipsAt.x, r.h * kind.tall, hipsAt.z}, hv = {}, acc = {}, at = {}, t = time = stop = 0, soft = 1, id = -1, landed = air = false, done = true;
        const double s = r.h / .95;
        for (int f = 0; f < 2; ++f) {
            const double m = f == 0 ? 1 : -1;
            feet[f] = Foot{world({m * kind.wide * s, 0, .05 * s}, hips, yaw), yaw + m * 8 * kD};
            nPlan[f] = 0;
        }
        for (Lag& l : lags) l = Lag{};
        settle();
    }
    const MoveInfo* move() const { return id < 0 ? nullptr : &kind.moves[id]; }
    static V world(const V& p, const V& o, double yaw) { const double c = std::cos(yaw), s = std::sin(yaw); return {o.x + p.x * c + p.z * s, p.y, o.z - p.x * s + p.z * c}; }
    static V local(const V& p, const V& o, double yaw) { const double c = std::cos(yaw), s = std::sin(yaw), x = p.x - o.x, z = p.z - o.z; return {x * c - z * s, p.y, x * s + z * c}; }

    // target: the spot on the ground right under the surface that is hit (null: nobody, swing at the air ahead). highAt: how
    // high the spot itself is (0: where the move has it).
    void begin(int name, const V* target, double yawTo, double highAt = 0) {
        const MoveInfo& m = kind.moves[name];
        k = rig.h / .95;
        const V from{hips.x, 0, hips.z};
        double to = yawTo;
        if (target && !m.own) { const double dx = target->x - from.x, dz = target->z - from.z; if (std::hypot(dx, dz) > .2) to = std::atan2(dx, dz); }
        x[rflight::j_pelvisYaw] += wrap(yaw - to) / kD, yaw = to;  // the body keeps where it points now and is pulled round by its springs
        const double ahead = m.own ? 0 : (m.away > 0 ? m.away : 1.12) * k;
        air = !target && !m.own, high = highAt > 0 ? highAt : m.at * k;
        at = target && !m.own ? V{target->x, 0, target->z} : V{from.x + std::sin(yaw) * ahead, 0, from.z + std::cos(yaw) * ahead};
        id = last = name, t = 0, landed = done = false, stop = 0;
        nearer = {}, lower = 0;
        lay();
        nKeys = m.nKeys + 1, kt[0] = 0;
        for (int i = 0; i < m.nKeys; ++i) kt[i + 1] = m.keys[i].t;
        for (int j = 0; j < kJoints; ++j) {
            ks[j][0] = x[j];
            for (int i = 0; i < m.nKeys; ++i) ks[j][i + 1] = m.keys[i].x[j];
        }
        nPlan[0] = nPlan[1] = 0;
        for (int i = 0; i < m.nFeet; ++i) {
            const int f = m.feet[i].side;
            Plan& s = plan[f][nPlan[f]++];
            s = Plan{};
            s.go = m.feet[i], s.a = m.feet[i].from, s.b = m.feet[i].to;
        }
        steps();
        fit();
    }
    // The spot that is hit, on the ground right under it.
    V spot() const { return sub(at, nearer); }
    // Whoever it is for has moved (before the blow), or something is in the way: the whole move goes along.
    void follow(const V& target, double highAt = 0) {
        const MoveInfo* m = move();
        if (!m || m->own || air || t >= m->hit) return;
        shift(target.x - spot().x, target.z - spot().z);
        if (highAt > 0) high = highAt;
    }
    void shift(double dx, double dz) {
        at = {at.x + dx, 0, at.z + dz};
        for (int f = 0; f < 2; ++f)
            for (int i = 0; i < nPlan[f]; ++i)
                if (Plan& s = plan[f][i]; s.goes && !s.over) s.to.x += dx, s.to.z += dz;
    }
    // Where the hips will be `dt` from now, if nothing changes.
    V ahead(double dt) const { return id < 0 ? hips : hipsAt(t + (stop > 0 ? dt * .1 : dt)); }
    virtual void step(double dt) {
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        for (int i = 0; i < n; ++i) part(dt / n);
        settle();
        trail(dt);
    }
    // Where a fist's knuckles are.
    V hand(int s) const {
        const double m = s == 0 ? 1 : -1;
        const auto M = [m](const V& p) { return V{p.x * m, p.y, p.z}; };
        const rflight::Side& b = body.side[s];
        V p = hips + rot(body.pelvis, rig.spine0) + rot(body.spine[0], rig.spine1) + rot(body.spine[1], rig.spine2);
        p = p + rot(body.spine[2], M(rig.clav)) + rot(b.clavicle, M(rig.upper));
        return p + rot(b.upperArm, {m * rig.arm, 0, 0}) + rot(b.forearm, {m * rig.fore, 0, 0}) + rot(b.hand, {m * rig.fist, 0, 0});
    }
    // The spot a hand is for right now, and how firmly it is held there (0..1; 0: it isn't).
    virtual double aim(int s, V* p) const {
        if (holds[s].on) return *p = holds[s].p, holds[s].w;
        const MoveInfo* m = move();
        if (!m || !(m->on & (1 << s))) return 0;
        const double q = s == 0 ? 1 : -1;
        if (m->palms) {
            const double w = ease((t - m->hit + .09) / .09) * (1 - ease((t - m->hit - .06) / .16));
            *p = world({q * .012, 1.32 * k, (t < m->hit ? .84 : .86) * k}, at, yaw);
            return w;
        }
        if (m->ground) {
            const double w = ease((t - m->hit + .07) / .07) * (1 - ease((t - m->hit - .3) / .22));
            *p = world({q * .085, .055 * k, 1.27 * k}, at, yaw);
            return w;
        }
        const double in = m->away > 0 ? .06 : m->into > 0 ? m->into : kind.into, d = clampd((t - m->hit) / .1, 0, 1), go = d * (2 - d);
        const double w = ease((t - m->hit + in) / in) * (1 - ease((t - m->hit - (m->let > 0 ? 0 : .045)) / (m->let > 0 ? m->let : .13)));
        if (w <= 0) return 0;
        const double back = std::max(0., 1 - (t - m->hit + in) / in);  // comes in along its own line, and drives on through
        *p = sub(world({(m->from.x * back + m->across * go * .16) * k, high + m->up * (t < m->hit ? -back * .6 : go) * k, (m->push * go) * k}, at, yaw), nearer);
        return w;
    }

    // How firmly a hand is on its spot or holds something: what comes after the arm leaves it alone as much.
    virtual double held(int s) const { V none; return std::max(0., aim(s, &none)); }

    struct Hold { bool on = false; V p; double w = 0; } holds[2];  // what somebody else wants this hand on

protected:  // the rider of a plane (rride.h) has the same arms
    struct Plan { FootGo go{}; double a = 0, b = 0; bool over = false, begun = false, goes = false, rel = false; V from, to; double yaw = 0, heel = 0, turn = 0, away = 0, r[4] = {}; };
    struct Leg { double hip = 0, out = 0, knee = 0, kneeOut = 0, shortBy = 0, heel = 0; Q foot; };
    virtual void steps() {}  // the feet's plan, before it is played
    virtual std::unique_ptr<Fighter> clone() const { return std::make_unique<Fighter>(*this); }
    virtual double pace(double dt) { return dt; }  // how far the move's own time goes in dt
    virtual void carried(double, V*) {}            // something else has the hips
    Plan plan[2][kMost];
    int nPlan[2] = {}, nPath = 0, nKeys = 0;
    double pt[kMost + 1], px[kMost + 1], py[kMost + 1], pz[kMost + 1], kt[kMost + 1], ks[kJoints][kMost + 1];
    V v0, over;                             // over: how far past this body's reach the spot is
    V line, acc;                            // from the shoulder to the spot; how hard the hips are stopped, thrown or dropped
    double full = 0;                        // the arm at its longest
    struct Lag { bool was = false; Q q; V r, v; } lags[4];  // forearms and hands coming after what swings them

    V hipsAt(double when) const { return world({curve(pt, px, nPath, when, v0.x), curve(pt, py, nPath, when, v0.y), curve(pt, pz, nPath, when, v0.z)}, at, yaw); }
    void part(double dt0) {
        double dt = dt0;
        time += dt0;
        if (stop > 0) stop -= dt0, dt *= .1;  // the blow lands: for a blink everything hangs on it
        const MoveInfo* m = move();
        t += pace(dt);
        soft += ((m && t < m->soft ? 1 : .42) - soft) * (1 - std::exp(-(m && t < .1 ? 40 : 9) * dt));
        const V was = hips;
        if (m) {
            hips = hipsAt(t);
            if (const Arc& a = m->arc; a.t1 > a.t0 && t > a.t0 && t < a.t1) {
                const double q = t - a.t0;
                hips = world({local(hips, at, yaw).x, a.y0 * k + a.up * q - a.g * q * q / 2, a.z0 * k + a.on * q}, at, yaw);
            }
            carried(dt, &hips);
        }
        if (dt > 0) {  // chest, shoulders and head feel it a moment later
            const V now = sub(hips, was) * (1 / dt);
            const double l = 1 - std::exp(-dt / .03);
            const auto ease1 = [&](double& a, double v1, double v2) { a += (clampd((v2 - v1) / dt, -120, 120) - a) * l; };
            ease1(acc.x, hv.x, now.x), ease1(acc.y, hv.y, now.y), ease1(acc.z, hv.z, now.z);
            hv = now;
        }
        const double up = acc.y, on = acc.x * std::sin(yaw) + acc.z * std::cos(yaw);
        // chest, head and arms: springs after the moves' moments
        using namespace rflight;
        const double br = std::sin(time * 1.9);
        for (int i = 0; i < kJoints; ++i) {
            const double z = kind.spring[i][1], w = kind.spring[i][0] * 6.2832 * soft;
            double to = m ? curve(kt, ks[i], nKeys, t + 2 * z / w - kind.spring[i][2]) : kind.stand[i];
            if (i == j_headYaw) to += clampd(-(x[j_pelvisYaw] + x[j_twist]) * .92, -78, 78);  // eyes on whoever it is for
            else if (i == j_headPitch) to += clampd(-(x[j_pelvisPitch] + x[j_bend]) * (m && m->ground ? .5 : .82), -62, 40) + br * .7;
            else if (i == j_headRoll) to += clampd(x[j_side] * -.6, -14, 14);
            else if (i == j_bend) to -= br * 1.1;
            else if (i == j_Lshrug || i == j_Rshrug) to += br * 1.2;
            if (i == j_bend) to += clampd(up * .16, -5, 8) + clampd(on * -.1, -6, 8);
            else if (i == j_headPitch) to += clampd(up * .2, -5, 9) + clampd(on * -.08, -5, 6);
            else if (i == j_Lshrug || i == j_Rshrug) to += clampd(up * -.16, -7, 5);
            v[i] += (w * w * (to - x[i]) - 2 * z * w * v[i]) * dt, x[i] += v[i] * dt;
        }
        for (int f = 0; f < 2; ++f) foot(f, dt, m);
        if (m && !landed && t >= m->hit) landed = true, blow(*m);
        if (m && t > m->len) id = -1, done = true;
    }
    // The way the hips go, from where they are.
    void lay() {
        const MoveInfo& m = kind.moves[id];
        const V h = local(hips, at, yaw);
        v0 = local(hv, {}, yaw);
        nPath = m.nHips + 1, pt[0] = 0, px[0] = h.x, py[0] = h.y, pz[0] = h.z;
        for (int i = 0; i < m.nHips; ++i) {
            const HipAt& q = m.hips[i];
            pt[i + 1] = q.t, px[i + 1] = q.x * k, py[i + 1] = q.y * rig.h;
            // loading: a little back and down first when it's close, already on the way when it's far
            pz[i + 1] = q.here ? h.z + (m.hips[1].z * k - h.z) * .24 : q.z * k;
        }
        for (int i = 1; i < nPath; ++i)
            if (lower != 0 && (pt[i] == m.hit || pt[i - 1] == m.hit)) py[i] = std::max(rig.h * .42, py[i] + lower);
    }
    // Every body has its own arms: the move is played through once unseen, to see how far short of the spot this one stays
    // while the blow is on it. Then all of it, steps too, goes that much nearer (off the ground, and for a low spot, also up or down).
    void fit() {
        const MoveInfo& m = kind.moves[id];
        if (!(m.on & 3) || m.palms || m.ground) return;
        for (int n = 0; n < 5; ++n) {
            const std::unique_ptr<Fighter> it = clone();
            Fighter& c = *it;
            double most = 0;
            V o;
            const auto look = [&] {
                c.settle();
                if (const double l = length(c.over); l > (m.roomy ? std::max(most, 1e-6) : most)) most = l, o = c.over;
            };
            const int parts = int(std::ceil(m.hit * 240));
            for (int j = 0; j < parts; ++j) c.part(m.hit / parts);
            look();
            if (m.stretch > 0 && c.full > 0) {  // nearly straight as it lands: nearer, or further off
                const double l = length(c.line);
                most = l - m.stretch * c.full, o = c.line * (1 / l) * most;
            }
            for (int j = 0; j < 3; ++j) {
                for (int q = 0; q < 4; ++q) c.stop = 0, c.part(.015 / 4);
                look();
            }
            if (std::fabs(most) < .004) break;
            nearer = nearer + V{o.x, 0, o.z}, at = at + V{o.x, 0, o.z};
            if (m.away > 0 || o.y < 0) lower += o.y;
            lay();
        }
    }
    // The shock running back up the arm (or leg) and into the chest.
    void blow(const MoveInfo& m) {
        using namespace rflight;
        if (air) return;
        const double a = m.kick;
        stop = kind.heft * std::min(a, 1.6);
        const auto kick = [&](int j, double d) { v[j] += d * a; };
        constexpr int R = j_Rraise - j_Lraise;
        if (m.ground) { kick(j_bend, 160), kick(j_headPitch, 260); for (int s : {0, R}) kick(j_Lelbow + s, 420), kick(j_Lshrug + s, 200); return; }
        if (m.palms) { kick(j_bend, -120); for (int s : {0, R}) kick(j_Lswing + s, 260), kick(j_Lwrist + s, -300), kick(j_Lshrug + s, 120); return; }
        if (m.on & 12) { kick(j_bend, 170), kick(j_headPitch, 120), kick(j_Lraise, 120), kick(j_Rraise, -90); return; }
        const int s = (m.on & 3) == 1 ? 0 : R;
        kick(j_Lelbow + R - s, 170), kick(j_Lshrug + R - s, 90), kick(j_Lspread + R - s, 60);
        kick(j_Lelbow + s, 380), kick(j_Lshrug + s, 220), kick(j_Lreach + s, -160), kick(j_twist, s ? -110 : 110), kick(j_bend, 90), kick(j_headPitch, 110), kick(j_Lwrist + s, 40);
    }
    void foot(int f, double dt, const MoveInfo* m) {
        constexpr double kPi = 3.14159265358979323846;
        Foot& o = feet[f];
        o.on = true, o.free = 0;
        const int n = m ? nPlan[f] : 0;
        // Pulled along faster than the plan: the foot leaves the ground when the hips are too far ahead of it, not later.
        if (m && std::hypot(hips.x - o.p.x, hips.z - o.p.z) > .62 * k) {
            Plan *next = nullptr, *s = nullptr;
            for (int i = 0; i < n; ++i) {
                Plan& q = plan[f][i];
                if (q.over) continue;
                if (!next) next = &q;
                if (!s && q.go.kind == Go::Step && !q.begun) s = &q;
            }
            if (s && s->a > t && s->a < t + .2) { if (next != s) next->over = true; s->a = t; }
        }
        if (m && std::hypot(hips.x - o.p.x, hips.z - o.p.z) > .74 * k) {  // off it goes, whatever it still had to do
            int i = 0;
            while (i < n && (plan[f][i].over || plan[f][i].go.kind != Go::Air || plan[f][i].begun)) ++i;
            if (i < n && plan[f][i].a > t && plan[f][i].a < t + .2) {
                for (int j = 0; j < i; ++j) plan[f][j].over = true;
                plan[f][i].a = t;
            }
        }
        for (int i = 0; i < n; ++i) {
            Plan& s = plan[f][i];
            const FootGo& go = s.go;
            if (t < s.a || s.over) continue;
            const bool ground = go.kind == Go::Turn || go.kind == Go::Step || go.kind == Go::Ahead;
            if (!s.begun) {
                s.begun = true, s.from = o.p, s.yaw = o.yaw, s.heel = o.heel, s.turn = wrap(yaw + go.yaw * kD - o.yaw);
                if (go.kind == Go::Step || go.kind == Go::Ahead || go.kind == Go::Air) {
                    s.to = world({go.x * k, 0, go.kind == Go::Ahead ? local(hips, at, yaw).z + go.z * k : go.z * k}, at, yaw), s.goes = true;
                    s.away = std::hypot(s.to.x - o.p.x, s.to.z - o.p.z);
                    if (ground && s.away < .1 && std::fabs(s.turn) < .35) s.goes = false;  // near enough: it stays where it is
                }
            }
            const double u = clampd((t - s.a) / (s.b - s.a), 0, 1), e = ease(u);
            o.yaw = s.yaw + s.turn * (go.kind == Go::Kick ? ease(u * 2.2) : e);
            if (go.kind == Go::Kick) {  // the foot goes where it is told
                const V l = local(s.from, at, yaw);
                double ts[kMost], c[4][kMost];
                for (int j = 0; j < go.n; ++j) {
                    const PathAt& q = go.path[j];
                    ts[j] = q.t, c[0][j] = q.here ? l.x : q.x * k, c[1][j] = q.here ? 0 : q.y * k, c[2][j] = q.here ? l.z : q.z * k, c[3][j] = q.here ? 0 : q.toes;
                }
                V q{curve(ts, c[0], go.n, t), curve(ts, c[1], go.n, t), curve(ts, c[2], go.n, t)};
                q.z += behind() * ease((t - s.a) / (ts[1] - ts[0]));
                q.y += (high - m->at * k) * ease((t - ts[1]) / (m->hit - ts[1])) * (1 - ease((t - m->hit - .06) / .12));
                q.y += s.from.y * (1 - ease(u * 5));
                o.p = world(q, at, yaw), o.heel = -curve(ts, c[3], go.n, t) + s.heel * (1 - ease(u * 5));
                o.on = u >= 1, o.kick = !o.on;
                if (o.on) o.p.y = 0, o.heel = 0;
            } else if (go.glide > 0) {  // a long way through the air: the leg is the pose's until just before the ground
                const double near_ = ease((t - s.b + go.glide) / go.glide), dx = s.to.x - hips.x, dz = s.to.z - hips.z, l = std::hypot(dx, dz), c = near_ * std::min(1., .42 * k / (l > 0 ? l : 1));
                o.free = ease((t - s.a) / .07) * (1 - near_);
                o.p = u < 1 ? V{hips.x + dx * c, std::max(0., hips.y - rig.h * .98), hips.z + dz * c} : s.to;
                o.heel = mixd(s.heel, -8, near_) * (u < 1 ? 1 : 0), o.on = u >= 1;
            } else if (go.kind == Go::Air) {  // off the ground: the leg hangs from the hips, and reaches for where it lands
                o.free = ease(u / .16) * (1 - ease((u - .55) / .45));
                o.p = mixv(s.from, s.to, ease(u * 1.25));
                const double hang = hips.y - rig.h * .8;
                o.p.y = std::max(0., hang) * (u < 1 ? std::min(1., ease(u * 6)) * (1 - ease((u - .72) / .28)) : 0) + s.from.y * (1 - ease(u * 6));
                o.heel = mixd(s.heel, 24, ease(u * 4)) * (1 - ease((u - .75) / .25)), o.on = u >= 1;
            } else if (s.goes) {  // a step: heel up, over, down heel first, carried along by the hips
                if (!s.rel) {
                    const V h = hipsAt(s.b);
                    const double dx = s.to.x - h.x, dz = s.to.z - h.z, c = std::min(1., .58 * k / std::hypot(dx, dz));
                    s.r[0] = s.from.x - hips.x, s.r[1] = s.from.z - hips.z, s.r[2] = dx * c, s.r[3] = dz * c, s.rel = true;
                }
                const double away = std::min(1., s.away / .5), g = clampd(u * 1.06, 0, 1), eg = ease(g), down = ease((u - .55) / .45);
                o.p = {mixd(hips.x + mixd(s.r[0], s.r[2], eg), s.to.x, down), go.lift * k * (.35 + .65 * away) * std::pow(std::sin(kPi * std::min(1., g)), 1.2) * (1.25 - .5 * g),
                       mixd(hips.z + mixd(s.r[1], s.r[3], eg), s.to.z, down)};
                o.p.y += s.from.y * (1 - ease(u * 3));  // the last move was left with this foot still up
                o.heel = u < 1 ? mixd(s.heel, 0, ease(u * 1.6)) + 38 * away * std::sin(kPi * clampd(u * 1.7, 0, 1)) - 17 * away * std::sin(kPi * clampd((u - .55) / .45, 0, 1)) : 0;
                o.on = u >= 1;
            } else o.heel = mixd(s.heel, go.heel, e);
            bool wait = false;
            if ((s.goes && go.kind != Go::Air) || go.kind == Go::Kick) {  // it can't run ahead of the body: until the hips are near enough it stays in the air
                const double dx = o.p.x - hips.x, dz = o.p.z - hips.z, l = std::hypot(dx, dz), most = (go.kind == Go::Kick ? .86 : .6) * k, past = l - most;
                if (past > 0) o.p = {hips.x + dx / l * most, std::max(o.p.y, std::min(.16 * k, past * .5)), hips.z + dz / l * most}, o.on = false, wait = u >= 1;
            }
            if (u >= 1 && !wait) s.over = true;
        }
        if (o.on && o.p.y > 0) o.p.y = o.p.y < .002 ? 0 : o.p.y * std::exp(-22 * dt);  // and it comes down
        if (!m) o.heel += (0 - o.heel) * (1 - std::exp(-10 * dt));
    }
    // How much further back the hips still are than in the same move done from close by.
    double behind() const {
        if (t >= kind.moves[id].hit) return 0;
        double z[kMost + 1];
        for (int i = 0; i < nPath; ++i) z[i] = pz[i];
        z[0] = -1.12 * k, z[1] = z[0] + (z[2] - z[0]) * .24;
        return std::min(0., curve(pt, pz, nPath, t, v0.z) - curve(pt, z, nPath, t));
    }

    // ---- from hips, feet and joints to the whole body ----
    V ankle(const Foot& o, double heel, Q* q) const {  // the ball is what stands; the heel lifts and the foot turns about it
        *q = mul(axis({0, 1, 0}, o.yaw / kD), axis({1, 0, 0}, heel));
        const V r = rot(*q, rig.ball);
        return {o.p.x - r.x, o.p.y + o.g + (rig.ankle + rig.ball.y) - r.y, o.p.z - r.z};
    }
    virtual Leg leg(int f) const { return legWith(f, feet[f].heel); }
    Leg legWith(int f, double heel) const {
        using namespace rflight;
        const Foot& o = feet[f];
        const double m = f == 0 ? 1 : -1;
        const Q pel = mul(axis({0, 1, 0}, yaw / kD), mul(axis({0, 1, 0}, x[j_pelvisYaw]), mul(axis({0, 0, -1}, x[j_pelvisRoll]), axis({1, 0, 0}, x[j_pelvisPitch]))));
        const V hip = hips + rot(pel, {rig.hip.x * m, rig.hip.y, rig.hip.z});
        const double most = (rig.thigh + rig.calf) * .992;
        Leg r;
        V d = sub(ankle(o, heel, &r.foot), hip);
        double l = length(d);
        for (int i = 0; i < 14 && l > most && o.on && heel < 72; ++i) heel += 5, d = sub(ankle(o, heel, &r.foot), hip), l = length(d);  // out of reach: the heel comes up
        r.shortBy = std::max(0., l - most), r.heel = heel;
        V u = rot(conj(pel), d * (1 / l)), toe = rot(conj(pel), rot(axis({0, 1, 0}, o.yaw / kD), {0, 0, 1}));
        l = clampd(l, .2, most), u.x *= m, toe.x *= m;
        // the knee points ahead of the leg, wherever that swings, turned out as far as the foot is
        const double hu = std::atan2(u.z, -u.y), out = clampd(std::atan2(toe.x, std::max(.2, toe.z)) / kD * .75 + 4, -45, 60);
        V p = rot(axis(u, -out), {0, std::sin(hu), std::cos(hu)});
        p = p + u * -dot(p, u);
        const double pl = length(p);
        p = p * (1 / (pl > 0 ? pl : 1));
        const double T = rig.thigh, C = rig.calf, A = std::acos(clampd((T * T + l * l - C * C) / (2 * T * l), -1, 1)), K = 3.14159265358979323846 - std::acos(clampd((T * T + C * C - l * l) / (2 * T * C), -1, 1));
        const V th = u * std::cos(A) + p * std::sin(A), kp = p * std::cos(A) + u * -std::sin(A);
        const double hp = std::atan2(th.z, -th.y);
        const V k0{0, std::sin(hp), std::cos(hp)};
        r.hip = hp / kD, r.out = std::asin(clampd(th.x, -1, 1)) / kD, r.knee = K / kD, r.kneeOut = -std::atan2(dot(cross(k0, kp), th), dot(k0, kp)) / kD;
        return r;
    }
    void turnArm(int s, const Q& q, bool upper) {
        rflight::Side& b = body.side[s];
        if (upper) b.upperArm = mul(q, b.upperArm);
        b.forearm = mul(q, b.forearm), b.straight = mul(q, b.straight), b.hand = mul(q, b.hand);
        for (int i = 0; i < 3; ++i) b.fingers[i] = mul(q, b.fingers[i]), b.thumb[i] = mul(q, b.thumb[i]);
    }
    // The fist that hits is brought exactly onto its spot: the elbow opens or closes, then the whole arm turns at the shoulder.
    void reach(int s, const V& spot, double w, bool both) {
        const double m = s == 0 ? 1 : -1;
        const rflight::Side& b = body.side[s];
        const V fist = hand(s), fh = rot(b.forearm, {m * rig.fore, 0, 0}) + rot(b.hand, {m * rig.fist, 0, 0}), up = rot(b.upperArm, {m * rig.arm, 0, 0}), sh = sub(sub(fist, fh), up);
        const V to = sub(mixv(fist, spot, w), sh);
        const double A = rig.arm, B = length(fh), past = std::max(0., length(to) - (A + B) * .994), want = clampd(length(to), std::fabs(A - B) + .02, (A + B) * .996);
        const double ang = std::acos(clampd(dot(up, fh) / (A * B), -1, 1)), need = std::acos(clampd((want * want - A * A - B * B) / (2 * A * B), -1, 1));
        V ax = cross(up, fh);
        if (length(ax) < 1e-5) ax = rot(b.upperArm, {0, m, 0});
        turnArm(s, axis(ax * (1 / length(ax)), (need - ang) / kD), false);
        if (w > .98) line = to, full = A + B;
        if (w > .98) over = over + to * (past / length(to) / (both ? 2 : 1));
        const V now = sub(hand(s), sh), c = cross(now, to);
        const double l = length(c);
        if (l > 1e-7) turnArm(s, axis(c * (1 / l), std::atan2(l, dot(now, to)) / kD), true);
        if (w > .98) miss = std::max(miss, length(sub(hand(s), spot)));
    }
    // What hangs loose comes after: a forearm behind the upper arm that swings it, a hand and its fingers behind the forearm,
    // both on springs, so they overshoot and settle. Not the fist that is on its spot.
    void trail(double dt) {
        if (!(dt > 0)) return;
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        const double h = dt / n;
        for (int s = 0; s < 2; ++s) {
            rflight::Side& b = body.side[s];
            const double m = s ? -1 : 1, open = 1 - held(s);
            for (int part = 0; part < 2; ++part) {
                Lag& l = lags[s + part * 2];
                const Q q = part ? b.forearm : b.upperArm;
                const double late = part ? .026 : .014, w = (part ? 6 : 7) * 6.2832, z = part ? .42 : .5, most = part ? .38 : .16;
                V to;
                if (l.was) {
                    Q d = mul(q, conj(l.q));
                    if (d.w < 0) d = {-d.x, -d.y, -d.z, -d.w};
                    const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                    if (len > 1e-9) to = V{d.x, d.y, d.z} * (-1 / len * 2 * std::atan2(len, d.w) / dt * late);
                }
                l.was = true, l.q = q;
                if (const double c = length(to); c > most) to = to * (most / c);
                for (int i = 0; i < n; ++i) {
                    l.v = l.v + (sub(to, l.r) * (w * w) + l.v * (-2 * z * w)) * h;
                    l.r = l.r + l.v * h;
                }
                const V along = rot(part ? b.hand : b.forearm, {m, 0, 0}), r = l.r + along * -dot(l.r, along);  // it bends, it doesn't roll
                const double a = length(r) * open;
                if (a < 1e-6) continue;
                const V ax = r * (open / a);
                const auto turn = [&](Q& it, double k) { it = mul(axis(ax, a * k / kD), it); };
                if (!part) turn(b.forearm, 1), turn(b.straight, 1);
                turn(b.hand, 1);
                for (int i = 0; i < 3; ++i) turn(b.fingers[i], part ? 1 + .3 * (i + 1) : 1), turn(b.thumb[i], 1);
            }
        }
    }
    void settle() {
        using namespace rflight;
        Leg legs[2];
        for (int i = 0; i < 3; ++i) {
            double drop = 0;
            for (int f = 0; f < 2; ++f) {
                legs[f] = leg(f);
                if (feet[f].on) drop = std::max(drop, legs[f].shortBy);
            }
            if (drop < .001) break;
            hips.y -= std::min(drop * 1.15, .1 * rig.h);
        }
        for (int i = 0; i < kJoints; ++i) solved[i] = x[i];
        for (int f = 0; f < 2; ++f) {
            const int o = f ? j_Rhip - j_Lhip : 0;
            const double w = 1 - feet[f].free;
            solved[j_Lhip + o] = mixd(x[j_Lhip + o], legs[f].hip, w), solved[j_Lout + o] = mixd(x[j_Lout + o], legs[f].out, w);
            solved[j_Lknee + o] = mixd(x[j_Lknee + o], legs[f].knee, w), solved[j_LkneeOut + o] = mixd(x[j_LkneeOut + o], legs[f].kneeOut, w);
            solved[j_Lflat + o] = 0;
        }
        rflight::solve(solved, body);
        turnBody(body, axis({0, 1, 0}, yaw / kD));
        for (int f = 0; f < 2; ++f) {
            const Foot& o = feet[f];
            const double w = 1 - o.free;
            if (w <= 0) continue;
            rflight::Side& b = body.side[f];
            b.foot = nlerp(b.foot, legs[f].foot, w);
            b.toe = nlerp(b.toe, o.on ? axis({0, 1, 0}, o.yaw / kD) : mul(legs[f].foot, axis({1, 0, 0}, o.kick ? -8 : -std::max(0., o.heel) * .5)), w);
        }
        miss = 0, over = {};
        for (int s = 0; s < 2; ++s) {
            V p;
            if (const double w = aim(s, &p); w > 0) reach(s, p, w, move() && move()->on == 3);
        }
    }

public:
    static void turnBody(rflight::Body& b, const Q& q) {
        for (Q* p : {&b.pelvis, &b.spine[0], &b.spine[1], &b.spine[2], &b.neck, &b.head}) *p = mul(q, *p);
        for (rflight::Side& s : b.side) {
            for (Q* p : {&s.clavicle, &s.upperArm, &s.forearm, &s.straight, &s.hand, &s.thigh, &s.calf, &s.foot, &s.toe}) *p = mul(q, *p);
            for (int i = 0; i < 3; ++i) s.fingers[i] = mul(q, s.fingers[i]), s.thumb[i] = mul(q, s.thumb[i]);
        }
    }
};
}  // namespace rfight
