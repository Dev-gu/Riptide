// Riptide Motion: the Hulk on the ground, the same as in the Riptide Motion desktop app. Heavy hits, the super jump, what he
// does with people and cars in his hands, and the two finishers.
//
// This is hulk.js in C++: the fighting engine (rfight.h) with a heavier body in it, whose arms go round his legs and belly
// instead of through them, and whoever is in his hands as a limp body (rtoss.h). No game and no Windows in here, so
// tests/rhulk_test.cpp can play the app's moves through it and compare the numbers. Change the app first, then this, then run
// that test. The moves are generated (rhulk_moves.inc).
#pragma once

#include "rtoss.h"

namespace rhulk {
using namespace rflight;
using rfight::Arc; using rfight::Fighter; using rfight::FootGo; using rfight::Frame; using rfight::Go; using rfight::HipAt; using rfight::Key;
using rfight::MoveInfo; using rfight::PathAt; using rfight::Rig; using rfight::ease; using rfight::mixv; using rfight::sub;
using rtoss::Rag;
#include "rhulk_moves.inc"

inline V unit(const V& v) { const double l = length(v); return v * (1 / (l > 0 ? l : 1)); }

// How near two bones come to each other.
inline double apart(const V& p, const V& q, const V& a, const V& c) {
    const V d1 = sub(q, p), d2 = sub(c, a), r = sub(p, a);
    const double A = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r), g = dot(d1, r), h = dot(d1, d2), n = A * e - h * h;
    double u = n > 1e-9 ? clampd((h * f - g * e) / n, 0, 1) : 0, t = (h * u + f) / e;
    if (t < 0) t = 0, u = clampd(-g / A, 0, 1);
    else if (t > 1) t = 1, u = clampd((h - g) / A, 0, 1);
    return length(sub(p + d1 * u, a + d2 * t));
}

class Brute : public Fighter {
public:
    Brute() : Fighter(kBrute) { reset(rfight::kStandIn); }

    void step(double dt) override {
        from_ = hips, went_ = 0, whole_ = dt, rate_ = flown && dt > 0 ? (flownT - t) / dt : 1;
        Fighter::step(dt);
        clear(dt);
    }
    double aim(int s, V* p) const override {  // two hands on one spot: side by side, not inside each other
        const double w = Fighter::aim(s, p);
        const MoveInfo* m = move();
        if (w <= 0 || holds[s].on || !m) return w;
        const double q = s ? -1 : 1;
        if (m->palms) *p = world({q * .012 * k, 1.12 * k, 1.1 * k}, at, yaw);
        else if (m->apart > 0) p->x += std::cos(yaw) * q * m->apart * k, p->z -= std::sin(yaw) * q * m->apart * k;
        return w;
    }
    V palm(int s) const { return hand(s); }
    V spot(const V& p) const { return world(p, at, yaw); }  // from the move's own space
    V place(const V& p) const { return local(p, at, yaw); }
    V ahead() const { return {std::sin(yaw), 0, std::cos(yaw)}; }

    // The super jump as the game really flies it: where the hips are, and how far through the jump that is (s).
    bool flown = false;
    V flownAt;
    double flownT = 0;
    // Everything planned from here on goes along by d (he came down somewhere else than the plan says).
    void shift(const V& d) {
        at = at + d;
        for (int f = 0; f < 2; ++f) for (int i = 0; i < nPlan[f]; ++i) if (plan[f][i].begun) plan[f][i].to = plan[f][i].to + d;
    }
    // The ground everything is measured from is d lower now.
    void lower_ground(double d) { hips.y += d; for (auto& f : feet) f.p.y += d; }
    V landsAt() const { return hipsAt(move()->arc.t1); }  // where the plan has him come down

protected:
    std::unique_ptr<Fighter> clone() const override { return std::make_unique<Brute>(*this); }
    double pace(double dt) override { return flown ? dt * rate_ : dt; }
    void carried(double dt, V* p) override {
        if (!flown || whole_ <= 0) return;
        went_ += dt;
        *p = mixv(from_, flownAt, clampd(went_ / whole_, 0, 1));
    }
    // Too far to do on one foot: the one behind comes along too, right after the one that leads.
    void steps() override {
        const MoveInfo& m = *move();
        const auto first = [&](int f, const FootGo& go) {
            if (nPlan[f] >= rfight::kMost) return;
            for (int i = nPlan[f]++; i > 0; --i) plan[f][i] = plan[f][i - 1];
            plan[f][0] = Plan{}, plan[f][0].go = go, plan[f][0].a = go.from, plan[f][0].b = go.to;
        };
        for (int f = 0; f < 2; ++f) {  // turning right round: the feet are pulled along at once
            const double off = std::fabs(rfight::wrap(feet[f].yaw - yaw)) / kD;
            if (off > 60 && nPlan[f] && plan[f][0].a > .1) first(f, {f, Go::Turn, 0, std::min(.16, plan[f][0].a), 0, 0, f ? -10. : 10., 0, 34, nullptr, 0});
        }
        int i = 0;
        while (i < nPath && pt[i] != m.hit) ++i;
        if (m.own || m.away > 0 || i == nPath || std::fabs(pz[i] - pz[0]) < .8 * k) return;
        for (int f = 0; f < 2; ++f) {
            const Plan* lead = nullptr;
            for (int j = 0; j < nPlan[f] && !lead; ++j) if (plan[f][j].go.kind != Go::Turn) lead = &plan[f][j];
            if (lead && (lead->go.kind == Go::Kick || lead->a < m.hit - .1)) continue;
            const double a = m.hit - .3, b = m.hit - .02;
            for (int j = nPlan[f] - 1; j >= 0; --j)
                if (Plan& s = plan[f][j]; s.go.kind == Go::Turn && s.a < b) s.a = b, s.b = std::max(b + .12, s.b);
            first(f, {f, Go::Step, a, b, f ? -.2 : .2, pz[i] / k - .5, f ? -20. : 20., .12, 0, nullptr, 0});
        }
    }
    // An ankle folds only so far: down low the heel comes up instead.
    Leg leg(int f) const override {
        const auto& o = feet[f];
        double heel = o.heel;
        Leg r = legWith(f, heel);
        if (o.free > .5 || o.kick) return r;
        for (int i = 0; i < 7; ++i) {
            const double past = r.knee - r.hip + x[j_pelvisPitch] - r.heel - 44;
            if (past < .5 || heel > 62) break;
            r = legWith(f, heel = std::min(63., r.heel + past * .6));
        }
        return r;
    }

private:
    V from_;
    double went_ = 0, whole_ = 0, rate_ = 1;
    double wide_[2][2] = {};

    struct Joints { V hip, knee, ankle, belly, chest, shoulder, elbow, hand, tip; };
    Joints joints(int s) const {  // his shoulders sit wider than the bones say
        const double m = s ? -1 : 1;
        const auto M = [m](const V& v) { return V{v.x * m, v.y, v.z}; };
        const rflight::Side& b = body.side[s];
        Joints j;
        j.hip = hips + rot(body.pelvis, M(rig.hip)), j.knee = j.hip + rot(b.thigh, {0, -rig.thigh, 0}), j.ankle = j.knee + rot(b.calf, {0, -rig.calf, 0});
        j.belly = hips + rot(body.pelvis, rig.spine0);
        const V s2 = j.belly + rot(body.spine[0], rig.spine1) + rot(body.spine[1], rig.spine2);
        j.shoulder = s2 + rot(body.spine[2], M(rig.clav)) + rot(b.clavicle, M(rig.upper * 1.22)), j.elbow = j.shoulder + rot(b.upperArm, {m * rig.arm, 0, 0});
        j.hand = j.elbow + rot(b.forearm, {m * rig.fore, 0, 0}), j.chest = s2 + rot(body.spine[2], {0, .08, 0}), j.tip = j.hand + rot(b.hand, {m * rig.fist * 1.3, 0, 0});
        return j;
    }
    double gap(const Joints& A, const Joints (&legs)[2]) const {
        double g = 9;
        const double K = rig.h / .95 / 1.3;
        const struct { const V &p, &q; double r; } parts[] = {{A.elbow, A.hand, .085}, {A.hand, A.tip, .1}};
        for (const auto& c : parts) {
            for (const Joints& L : legs) g = std::min({g, apart(c.p, c.q, L.hip, L.knee) - (c.r + .135) * K, apart(c.p, c.q, L.knee, L.ankle) - (c.r + .1) * K});
            g = std::min(g, apart(c.p, c.q, A.belly, A.chest) - (c.r + .25) * K);
        }
        return g;
    }
    // He is too thick for his arms to hang where a man's do: whatever an arm would go into (either leg, the belly), it goes
    // round. One arm swings wide of it; one that is across him, or two together, go out in front. Not while the fist is on
    // its spot.
    void clear(double dt) {
        if (!(dt > 0)) return;
        const Joints legs[2] = {joints(0), joints(1)};
        const MoveInfo* m = move();
        const V on = ahead(), side{on.z, 0, -on.x};
        for (int s = 0; s < 2; ++s) {
            double(&o)[2] = wide_[s];
            const Joints& A = legs[s];
            const double q = s ? -1 : 1, air = .035 * rig.h / .95;
            const bool two = m && (m->ground || m->apart > 0 || (m->both > 0 && t > m->both));
            const V mid = sub((A.hand + A.elbow) * .5, hips);
            const double out = two ? 0 : ease((q * dot(mid, side) / (rig.h / .95) + .02) / .24);
            const V ax = unit(on * (q * out) + side * -(1 - out));
            V spot_;
            const double free = 1 - std::max(0., aim(s, &spot_));
            const auto with = [&](double d) {
                const Q r = axis(ax, d);
                Joints j = A;
                for (V* p : {&j.elbow, &j.hand, &j.tip}) *p = A.shoulder + rot(r, sub(*p, A.shoulder));
                return gap(j, legs);
            };
            double need = 0;
            if (gap(A, legs) < air) {
                double hi = 0, most = -9, best = 0;
                while (hi < 96) {
                    hi += 3;
                    const double g = with(hi);
                    if (g > most) most = g, best = hi;
                    if (g >= air) break;
                }
                if (most < air) hi = best;
                double lo = std::max(0., hi - 3);
                for (int i = 0; i < 5; ++i) { const double c = (lo + hi) / 2; (with(c) < air ? lo : hi) = c; }
                need = hi;
            }
            const double w = need > o[0] ? two ? 85 : 58 : 14;
            const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
            for (int i = 0; i < n; ++i) o[1] += (w * w * (need - o[0]) - 2 * w * o[1]) * dt / n, o[0] += o[1] * dt / n;
            const double by = o[0] * free;
            if (std::fabs(by) < .05) continue;
            const Q r = axis(ax, by);
            rflight::Side& b = body.side[s];
            for (Q* e : {&b.upperArm, &b.forearm, &b.straight, &b.hand}) *e = mul(r, *e);
            for (int i = 0; i < 3; ++i) b.fingers[i] = mul(r, b.fingers[i]), b.thumb[i] = mul(r, b.thumb[i]);
        }
    }
};

// The super jump over the ground as it is: he is thrown off it as the plan says, comes down where that takes him, and the
// body is on time for it, however much higher or lower that is. Each frame, before the body's own step: tell it the ground
// where he will come down (see()), then fly().
class Jump {
public:
    bool on = false, slam = false;
    V p, v;        // the hips
    double g = kLeapG, up = 0, left = 0;  // up: how long he has been; left: how long still

    // From the ground, as the plan has him leave it. power: 1 is the app's.
    void begin(Brute& f, double power) {
        const Arc& a = f.move()->arc;
        const double w = std::sqrt(std::max(.05, power));
        *this = Jump{}, on = true, p = f.hips, v = f.ahead() * (a.on * w) + V{0, a.up * w, 0}, g = a.g;
        start(f);
    }
    // Already falling: at `speed`.
    void fall(Brute& f, const V& speed) { *this = Jump{}, on = true, p = f.hips, v = speed, start(f); }
    void down(double fast) { slam = true, v = {0, -fast, 0}; }
    void stopped() { v.x = v.z = 0; }  // against a wall
    void ground(Brute& f, double lower) { p.y += lower, f.lower_ground(lower); }  // it is that much lower than thought
    double low(const Brute& f) const { return f.move()->arc.y0 * f.k; }           // how high the hips are as the feet touch
    double until(const Brute& f) const {  // s
        const double h = p.y - low(f), d = v.y * v.y + 2 * g * h;
        return d <= 0 ? 0 : std::max(0., (v.y + std::sqrt(d)) / g);
    }
    V at(double q) const { return p + V{v.x * q, v.y * q - g * q * q / 2, v.z * q}; }
    // True: he is down, at the end of this step.
    bool fly(Brute& f, double dt) {
        const double t1 = f.move()->arc.t1, tau = until(f);
        const bool there = tau <= dt;
        const double q = there ? tau : dt;
        const V land = at(tau), plan = f.landsAt();
        f.shift({land.x - plan.x, 0, land.z - plan.z});
        // The last half second is the body's own; what comes before it takes as long as it takes.
        const double from = std::max(f.t, f.move()->arc.t0), still = t1 - from, rate = tau > .5 && still > .5 ? (still - .5) / (tau - .5) : tau > 1e-6 ? still / tau : 0;
        p = at(q), v.y -= g * q, up += dt, left = tau - q;
        if (there) p.y = low(f);
        f.flown = true, f.flownAt = p, f.flownT = there ? t1 + 1e-6 : std::min(t1 - 1e-3, from + rate * dt);
        if (there) on = false;
        return there;
    }

private:
    void start(Brute& f) { f.flown = true, f.flownAt = p, f.flownT = f.t; }
};

// What happened to whoever is in his hands, in a step.
enum Happened { w_grab = 1, w_slam = 2, w_last = 4, w_drop = 8, w_shut = 16, w_throw = 32 };

// Somebody, or a car, in his hands. Each frame: before(), then the body's own step, then after().
class Grip {
public:
    int what = -1;             // h_thrash, h_squeeze, h_hurl; -1: nobody
    bool car = false, has = false, gone = false;  // has: in his hands; gone: out of them again
    Rag man;
    Rag::Points they;          // where they are until he has them, from whoever moves them
    int events = 0;
    // A car: where the middle of its underside is and how it is turned, how far it is from there to the side he takes it by, and how high that is.
    V carAt;
    Q carTurn;
    double half = .84, sill = .28;

    void begin(int move, bool vehicle) { *this = Grip{}, what = move, car = vehicle; }
    void drop(Brute& f) { for (auto& h : f.holds) h = {}; what = -1; }

    void before(Brute& f, double dt, const Rig* theirs) {
        events = 0;
        if (what < 0) return;
        for (auto& h : f.holds) h = {};
        const double t = f.t;
        const MoveInfo* m = f.move();
        if (!m || f.id != what) return drop(f);
        if (what == h_hurl && car) return lift(f);
        const double at = what == h_squeeze ? kHeadAt : kGrabAt;
        if (t >= at && !has && !gone) {
            events |= w_grab, has = true;
            man = Rag(*theirs, they, {});
            for (int j = 0; j < Rag::kPts; ++j) man.v[j] = {std::sin(j * 7.) * 1.2, std::sin(j * 5.), std::cos(j * 3.) * 1.2};
        }
        if (what == h_thrash) {  // by the ankle: his right hand goes to it, and from then on the ankle goes where the hand goes
            if (t < at) from[0] = they[Rag::Lan];
            hold(f, 1, from[0], t < at ? ease((t - at + .16) / .15) : 1 - ease((t - at) / .24));
        } else if (what == h_hurl) {
            if (t < at) from[1] = they[Rag::Lsh], from[0] = they[Rag::Rhip];
            const double w = t < at ? ease((t - at + .16) / .15) : 1 - ease((t - at) / .24);
            hold(f, 1, from[1], w), hold(f, 0, from[0], w);
            if (t >= kOff && !gone) {
                gone = true, events |= w_throw, man.unpin();
                const V d = f.ahead();
                for (int j = 0; j < Rag::kPts; ++j) man.v[j] = {d.x * 30 + std::sin(j * 5.) * 1.5, 9 + std::sin(j * 3.), d.z * 30 + std::cos(j * 7.) * 1.5};
            }
        } else squeeze(f, dt, *theirs);
    }
    // What he holds goes where his hands are now.
    void after(Brute& f, double dt) {
        if (what < 0 || !has || car || !f.move()) return;
        const double t = f.t;
        if (what == h_thrash) {
            if (t < kDrop) man.unpin(), man.pin(Rag::Lan, mixv(from[0], f.palm(1), ease((t - kGrabAt) / .1)));
            else if (!gone) gone = true, events |= w_drop, man.unpin();
            for (int i = 0; i < 3; ++i) {
                if (t < kSlams[i] || slams > i) continue;
                slams = i + 1, events |= i == 2 ? w_slam | w_last : w_slam;
                f.stop = .05, f.v[j_Relbow] += 420, f.v[j_bend] += 120, f.v[j_headPitch] += 200;
            }
            keepOff(f);
        } else if (what == h_hurl && t < kOff) {
            const double u = ease((t - kGrabAt) / .16);
            const V a = mixv(from[1], f.palm(1), u), b = mixv(from[0], f.palm(0), u), mid = (a + b) * .5, x = unit(sub(b, a));
            const double l = std::min(.27, length(sub(b, a)) / 2);
            man.unpin(), man.pin(Rag::Lsh, mid + x * -l), man.pin(Rag::Rhip, mid + x * l);
            keepOff(f);
        }
        man.step(dt * (f.stop > 0 ? .25 : 1));
    }

private:
    V from[2], was, head;
    bool moved = false, began = false;
    int slams = 0;
    Rag::Points shape;
    Q turn0;

    static void hold(Brute& f, int s, const V& p, double w) { if (w > 0) f.holds[s].on = true, f.holds[s].p = p, f.holds[s].w = w; }
    void squeeze(Brute& f, double dt, const Rig& theirs) {
        const double t = f.t, k = f.k, w = ease((t - kHeadAt + .18) / .16) * (1 - ease((t - kOpen) / .2));
        const V d = f.ahead(), left{d.z, 0, -d.x};
        if (t < kHeadAt) from[0] = they[Rag::head];
        if (events & w_grab) shape = Rag::shape(theirs, rtoss::kDangle);
        const double sh = t > 1.2 && t < kShut ? (t - 1.2) / (kShut - 1.2) : 0;
        V c = from[0];
        if (has) {
            c = mixv(c, f.spot({0, 1.62 * k, .02 * k}), ease((t - kHeadAt) / .5));
            c = c + V{std::sin(t * 53) * .005, std::sin(t * 61) * .006, std::sin(t * 53 + 2) * .005} * sh;
        }
        const double wide = (t < kShut - .1 ? .118 - .02 * sh : mixd(.098, .03, ease((t - kShut + .1) / .1))) + (1 - ease((t - kHeadAt + .18) / .18)) * .3;
        for (int s = 0; s < 2; ++s) hold(f, s, c + left * ((s ? -1 : 1) * (wide + .012)), w);
        for (auto& h : f.holds) h.on = true;
        if (has && t < kShut) {
            const V v = moved && dt > 0 ? sub(c, was) * (1 / dt) : V{};
            was = c, moved = true;
            man.unpin(), man.pin(Rag::head, c);
            const double kick = 16 * std::sin(t * 13) * (1 - .3 * sh);
            const Q hang = mul(axis({0, 1, 0}, f.yaw / kD + 180), axis({1, 0, 0}, -8 + kick));
            Rag::Points to = shape;
            for (int s = 0; s < 2; ++s) to[Rag::Lwr + s] = shape[Rag::head] + rot(conj(hang), left * (s ? .16 : -.16) + d * -.12 + V{0, -.16, 0});  // their hands go to his
            man.alive(to, Rag::head, hang, c, v, .55);
        }
        if (t >= kShut && !gone) {
            gone = true, events |= w_shut, man.unpin(), man.limp();
            for (int j = 0; j < Rag::kPts; ++j) { const V v = man.v[j]; man.v[j] = {v.x * .4 + d.x * .5, -.6, v.z * .4 + d.z * .8 + std::sin(double(j))}; }
        }
    }
    void lift(Brute& f) {  // a car: under the sill, up, over his head, and away
        const double t = f.t, k = f.k;
        if (!began) began = true, turn0 = carTurn;
        // when; height of the sill, how far in front of him, how far it is tipped, and how far its middle is from his hands
        const double rows[7][5] = {{kLiftAt, sill / k, .02, 0, half}, {.66, .72, .08, -16, half - .04}, {.98, 2.02, -.5, -14, .1}, {1.3, 2.06, -.74, 4, 0}, {1.48, 1.98, -.96, 12, 0}, {kOff, 1.92, .2, -10, 0}, {kOff + .2, 1.2, .62, -20, 0}};
        int i = 0;
        while (i < 5 && t > rows[i + 1][0]) ++i;
        const double u = ease((t - rows[i][0]) / (rows[i + 1][0] - rows[i][0]));
        const auto now = [&](int j) { return mixd(rows[i][j], rows[i + 1][j], u); };
        const double h = now(1), z = now(2), into = now(4), w = ease((t - kLiftAt + .16) / .15) * (1 - ease((t - kOff) / .2));
        for (int s = 0; s < 2; ++s) hold(f, s, f.spot({(s ? -.34 : .34) * k, h * k, z * k}), w);
        if (t >= kLiftAt && t < kOff) {
            if (!has) has = true, events |= w_grab;
            const Q face = axis({0, 1, 0}, f.yaw / kD), q = axis(rot(face, {1, 0, 0}), now(3));
            carTurn = mul(q, turn0);
            carAt = f.spot({0, h * k, z * k}) + rot(mul(q, face), {0, .02 - sill * clampd(into, 0, 1), into});
        }
        if (t >= kOff && !gone) gone = true, events |= w_throw;
    }
    void keepOff(const Brute& f) {  // round him, not through him
        const V a = f.hips, b = a + rot(f.body.spine[1], {0, .62 * f.k, .04}), ab = sub(b, a);
        const double R = .3 * f.k;
        for (int i = 0; i < Rag::kPts; ++i) {
            if (man.pins[i].on) continue;
            const V o = sub(man.p[i], a + ab * clampd(dot(sub(man.p[i], a), ab) / dot(ab, ab), -.5, 1.25));
            if (const double l = length(o); l < R && l > 1e-4) man.p[i] = man.p[i] + o * ((R - l) / l * .5);
        }
    }
};

// The next hit: never the same kind twice. `off`: how far round the nearest one is (degrees, left +), `away`: how far off (m).
inline int choose(int last, double away, double off, double roll) {
    if (away > 3.3) return h_ram;
    if (std::fabs(off) > 100) return off > 0 ? h_sweepL : h_sweepR;
    const auto sort = [](int m) { return m == h_maulL ? int(h_maulR) : m == h_sweepL ? int(h_sweepR) : m; };
    int all[kHands], n = 0;
    for (const int m : kHandMoves) if (sort(m) != sort(last)) all[n++] = m;
    return all[std::min(n - 1, int(roll * n))];
}
}  // namespace rhulk
