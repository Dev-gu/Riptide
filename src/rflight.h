// Riptide Flight (1.20.0): the flying itself, the same as in the Riptide Flight desktop app.
//
// This is motion.js (the animation: joint angles, a spring on every joint, one turn per bone out) and sim.js (how he
// moves: speeds, turns, take-off, landings) of the app, line for line in C++. No game and no Windows in here, so
// tests/rflight_test.cpp can fly every move of the app through it and compare the numbers. Change the app first, then
// this, then run that test. The poses themselves are generated (rflight_poses.inc).
//
// Space, as in the app: Y up, the body faces +Z at yaw 0, its left hand is +X. Metres, seconds, degrees (yaw: radians).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rflight {
#include "rflight_poses.inc"

constexpr double kD = 3.14159265358979323846 / 180;
inline double clampd(double v, double a, double b) { return std::max(a, std::min(b, v)); }
inline double smooth(double a, double b, double v) { const double t = clampd((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
inline double mixd(double a, double b, double t) { return a + (b - a) * t; }
inline double sign(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

struct V {
    double x = 0, y = 0, z = 0;
    V operator+(const V& b) const { return {x + b.x, y + b.y, z + b.z}; }
    V operator*(double s) const { return {x * s, y * s, z * s}; }
};
inline double dot(const V& a, const V& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(const V& a, const V& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(const V& a) { return std::sqrt(dot(a, a)); }

struct Q { double x = 0, y = 0, z = 0, w = 1; };
inline Q axis(const V& v, double deg) { const double h = deg * kD / 2, s = std::sin(h); return {v.x * s, v.y * s, v.z * s, std::cos(h)}; }
inline Q mul(const Q& a, const Q& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Q conj(const Q& a) { return {-a.x, -a.y, -a.z, a.w}; }
inline V rot(const Q& q, const V& v) { const V u{q.x, q.y, q.z}, t = cross(u, v) * 2; return v + t * q.w + cross(u, t); }
// The turn whose columns are three right-angled unit vectors.
inline Q cols(const V& x, const V& y, const V& z) {
    const double tr = x.x + y.y + z.z;
    if (tr > 0) { const double s = std::sqrt(tr + 1) * 2; return {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4}; }
    if (x.x > y.y && x.x > z.z) { const double s = std::sqrt(1 + x.x - y.y - z.z) * 2; return {s / 4, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s}; }
    if (y.y > z.z) { const double s = std::sqrt(1 + y.y - x.x - z.z) * 2; return {(y.x + x.y) / s, s / 4, (z.y + y.z) / s, (z.x - x.z) / s}; }
    const double s = std::sqrt(1 + z.z - x.x - y.y) * 2;
    return {(z.x + x.z) / s, (z.y + y.z) / s, s / 4, (x.y - y.x) / s};
}

// One world turn per bone, from a T-pose, the body upright (the lean of the whole body is Flyer::tilt and bank).
struct Side { Q clavicle, upperArm, forearm, straight, hand, thigh, calf, foot, toe, fingers[3], thumb[3]; };
struct Body { Q pelvis, spine[3], neck, head; Side side[2]; };  // side: left, right

inline Q frameOf(const V& x, const V& p) { return cols(x, p, cross(x, p)); }

inline void solve(const double* j, Body& out) {
    const V X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1}, NZ{0, 0, -1};
    auto eul = [&](double pitch, double yaw, double side) { return mul(axis(Y, yaw), mul(axis(NZ, side), axis(X, pitch))); };
    out.pelvis = eul(j[j_pelvisPitch], j[j_pelvisYaw], j[j_pelvisRoll]);
    auto part = [&](double f) { return eul(j[j_bend] * f, j[j_twist] * f, j[j_side] * f); };
    out.spine[0] = mul(out.pelvis, part(.28));
    out.spine[1] = mul(out.spine[0], part(.36));
    const Q chest = out.spine[2] = mul(out.spine[1], part(.36));
    out.neck = mul(chest, eul(j[j_headPitch] * .42, j[j_headYaw] * .4, j[j_headRoll] * .4));
    out.head = mul(chest, eul(j[j_headPitch], j[j_headYaw], j[j_headRoll]));
    for (int s = 0; s < 2; ++s) {
        const double m = s == 0 ? 1 : -1;
        const double* a = j + (s == 0 ? j_Lraise : j_Rraise) - j_Lraise;  // a[j_L...]: this side's joint
        Side& o = out.side[s];
        auto mir = [m](const V& v) { return V{v.x * m, v.y, v.z}; };
        // arm
        const double raise = a[j_Lraise], e = raise * kD, w = a[j_Lswing] * kD;
        const V h{std::sin(w), 0, std::cos(w)};
        V up{std::sin(e) * h.x, -std::cos(e), std::sin(e) * h.z};
        const V ax = cross({0, -1, 0}, h);
        V pole = rot(axis(ax, raise), NZ);
        const double top = smooth(70, 145, raise);  // nearing overhead the elbow is steered from the top instead
        if (top > 0) {
            const double t0 = 35 * kD;
            const V a0 = cross({0, -1, 0}, {std::sin(t0), 0, std::cos(t0)}), pt = rot(axis(a0, 180), NZ);
            const V c = cross(Y, up);
            const double l = length(c);
            const V p2 = l > 1e-5 ? rot(axis(c * (1 / l), 180 - raise), pt) : pt;
            pole = pole * (1 - top) + p2 * top;
            pole = pole + up * -dot(pole, up);
            const double pl = length(pole);
            pole = pole * (1 / (pl > 0 ? pl : 1));
        }
        pole = rot(axis(up, a[j_LelbowOut]), pole);
        const double spread = a[j_Lspread];  // the whole arm out from the body sideways
        const Q so = axis(Z, spread);
        up = rot(so, up), pole = rot(so, pole);
        const double b = std::max(a[j_Lelbow], 2.) * kD;
        const V fore = up * std::cos(b) + pole * -std::sin(b), pole2 = pole * std::cos(b) + up * std::sin(b);
        const Q rest = conj(frameOf({m, 0, 0}, NZ));
        const double shrug = a[j_Lshrug] + std::max(0., raise - 55) * .2 + std::max(0., spread) * .15;  // the shoulder blade follows a raised arm
        o.clavicle = mul(chest, mul(axis(Z, m * shrug), axis(Y, -m * a[j_Lreach])));
        o.upperArm = mul(chest, mul(frameOf(mir(up), mir(pole)), rest));
        const V F = mir(fore), P = mir(pole2);
        const double palm = a[j_Lpalm];
        auto tw = [&](double k) { return mul(chest, mul(axis(F, m * palm * k), mul(frameOf(F, P), rest))); };
        o.forearm = tw(.5);
        o.straight = tw(0);  // the forearm without the palm's turn, for a rig whose own roll bones spread that turn
        o.hand = mul(tw(1), axis(NZ, m * a[j_Lwrist]));
        const double c = clampd(a[j_Lfist], 0, 1);
        const double fold[3] = {mixd(10, 78, c), mixd(22, 170, c), mixd(30, 225, c)}, thumb[3] = {mixd(4, 26, c), mixd(8, 52, c), mixd(12, 84, c)};
        for (int k = 0; k < 3; ++k) {
            o.fingers[k] = mul(o.hand, axis(NZ, m * fold[k]));
            o.thumb[k] = mul(o.hand, mul(axis({m, 0, 0}, m * thumb[k] * .5), axis(Y, m * thumb[k])));
        }
        // leg
        const double hip = a[j_Lhip], ou = a[j_Lout] * kD, hh = hip * kD;
        const V thigh{std::sin(ou), -std::cos(ou) * std::cos(hh), std::cos(ou) * std::sin(hh)};
        const V kp = rot(axis(thigh, -a[j_LkneeOut]), {0, std::sin(hh), std::cos(hh)});
        const double k = std::max(a[j_Lknee], 1.), kr = k * kD;
        const V calf = thigh * std::cos(kr) + kp * -std::sin(kr), kp2 = kp * std::cos(kr) + thigh * std::sin(kr);
        const Q lrest = conj(frameOf({0, -1, 0}, Z));
        o.thigh = mul(out.pelvis, mul(frameOf(mir(thigh), mir(kp)), lrest));
        o.calf = mul(out.pelvis, mul(frameOf(mir(calf), mir(kp2)), lrest));
        const double flat = a[j_Lflat], level = -(k - hip + j[j_pelvisPitch]);  // standing: the sole stays level
        const double pt = mixd(a[j_Lpoint], level, flat);
        o.foot = mul(o.calf, axis(X, pt));
        o.toe = mul(o.calf, axis(X, pt * (1 - flat) + level * flat + (1 - flat) * (pt > 0 ? pt * .2 : pt * 1.6)));
    }
}

inline double wave(double t, double a, double b, double c) { return std::sin(t * a) * .5 + std::sin(t * b + 1.7) * .3 + std::sin(t * c + 4.1) * .2; }

// What can be tuned without touching a pose (the app's sliders): 1 = as designed.
struct Tune {
    double snap = 1, loose = 1, hover = 1, wind = 1, lean = 1, arms = 1;
    int boost = 0;  // 0 arms by the sides, 1 right fist, 2 left fist, 3 both fists
};
enum Act { actNone = -1, actTakeoff, actBurst, actSoft, actToes, actHero };

struct Sense { bool ground = true, light = false; double nearing = 0; V vel, acc; double turn = 0; double boost = 0; };  // vel, acc: left, up, forward

class Flyer {
public:
    double x[kJoints], v[kJoints] = {}, want[kJoints] = {}, goal[kJoints];
    double tilt = 0, bank = 0, tv = 0, bv = 0;
    int act = actNone;
    double actT = 0, t = 0, quick = 1, brake = 0, fast = 0, hard = 0, bob = 0;
    Tune tune;

    Flyer() {
        std::memcpy(x, kPose[p_stand], sizeof x);
        std::memcpy(goal, kPose[p_stand], sizeof goal);
    }
    void play(Act a) { act = a, actT = 0; }
    void step(double dt, const Sense& s) {
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        for (int i = 0; i < n; ++i) sub(dt / n, s);
    }

private:
    void sub(double dt, const Sense& s) {
        t += dt;
        const double vx = s.vel.x, vy = s.vel.y, vz = s.vel.z, ax = s.acc.x, ay = s.acc.y, az = s.acc.z;
        double* w = want;
        const double speed = length(s.vel);
        auto ease = [dt](double& k, double to, double r) { return k += (to - k) * (1 - std::exp(-r * dt)); };
        auto add = [w](int pose, double k) {
            if (k > 1e-4 || k < -1e-4) for (int i = 0; i < kJoints; ++i) w[i] += kPose[pose][i] * k;
        };
        // which poses, and how much of each: only from how the body really moves
        ease(fast, s.ground || !(s.boost > 0) ? 0 : smooth(14, 34, speed) * (1 - s.nearing), 7);
        const double climb = std::atan2(vy, std::hypot(vx, vz)) / kD;
        const double dive = fast * smooth(-24, -52, climb), two = tune.boost == 0 ? 0 : smooth(1, 2, s.boost) * (1 - smooth(-24, -52, climb));
        ease(hard, fast * smooth(76, 112, std::fabs(s.turn)), 9);
        const double away = (fast - dive) * hard;
        ease(brake, s.ground ? 0 : (1 - fast * .6) * smooth(9, 34, -(az * sign(vz != 0 ? vz : 1)) * (std::fabs(vz) > 2 ? 1 : 0)), 8);
        const double slow = 1 - fast, f = clampd(vz / 13, -1, 1), u = clampd(vy / 9, -1, 1);
        const double sl = clampd(vx / 11, 0, 1), sr = clampd(-vx / 11, 0, 1), fw = std::max(0., f), bw = std::max(0., -f);
        const double over = 1 - std::max(fw, std::max(sl, sr)) * .6, ri = std::max(0., u) * over, si = std::max(0., -u) * over;
        std::memset(w, 0, sizeof want);
        if (s.ground) add(p_stand, 1);
        else {
            const double used = std::max(1., fw + bw + sl + sr + ri + si), h = std::max(0., 1 - fw - bw - sl - sr - ri - si), k = slow * (1 - brake);
            add(p_hover, k * h); add(p_cruise, k * fw / used); add(p_back, k * bw / used); add(p_sideLeft, k * sl / used);
            add(p_sideRight, k * sr / used); add(p_rise, k * ri / used); add(p_sink, k * si / used);
            add(p_brake, slow * brake);
            static const int kBoost[4] = {p_sides, p_fist, p_fistLeft, p_fists};
            add(p_dive, dive); add(p_fists, (fast - dive - away) * two); add(kBoost[tune.boost & 3], (fast - dive - away) * (1 - two));
            add(s.turn > 0 ? p_hardLeft : p_hardRight, away);
        }
        if (!s.ground && s.nearing > 0) for (int i = 0; i < kJoints; ++i) w[i] = mixd(w[i], kPose[s.light ? p_toesDown : p_reachDown][i], s.nearing);
        // a move that plays once takes over, then hands back
        double q = 1;
        if (act != actNone) {
            actT += dt;
            int n = 0;
            const ActStep* st = steps(act, &n);
            int at = 0;
            while (at < n && !(actT < st[at].until)) ++at;
            if (at < n) {
                if (st[at].pose >= 0) for (int i = 0; i < kJoints; ++i) w[i] = mixd(w[i], kPose[st[at].pose][i], st[at].much);
                q = st[at].quick;
            } else act = actNone;
        }
        quick += (q - quick) * (1 - std::exp(-(q > quick ? 60. : act != actNone ? 25. : 5.) * dt));
        const double soften = 1 - std::exp(-20 * quick * dt);
        // the whole body's lean
        const double still = act != actNone && s.ground ? 0 : 1;
        const double slowTilt = (f * 13 * tune.lean + clampd(az * .75, -26, 16)) * (1 - std::fabs(u) * .3), fastTilt = 90 - climb - 4;
        const double tiltTo = s.ground ? 0 : mixd(slowTilt, fastTilt, fast) * still;
        const double bankTo = s.ground ? 0 : mixd(clampd(vx * 1.25 * tune.lean + ax * .5 + s.turn * .1, -26, 26),
                                                  clampd(s.turn * .75, -62, 62) + sign(s.turn) * 20 * hard, fast);
        auto pull = [&](double& px, double& pv, double to, double hz, double z) {
            const double o = hz * 6.2832 * std::sqrt(quick), a = o * o * (to - px) - 2 * z * o * pv;
            pv += a * dt;
            px += pv * dt;
        };
        pull(tilt, tv, tiltTo, s.ground ? 2 : mixd(.72, .95, fast), .92);
        pull(bank, bv, bankTo, mixd(.8, 1.25, hard), .88);
        // life: nothing on a body is ever still
        auto T = [w](int n, double d) { w[n] += d; };
        const double air = s.ground ? 0 : 1, hov = air * slow, lively = hov * tune.hover, wind = tune.wind * fast * (.6 + std::min(1.2, speed / 90));
        const double br = std::sin(t * 1.65);
        T(j_bend, -br * 1.3); T(j_Lshrug, br * 1.4); T(j_Rshrug, br * 1.4); T(j_headPitch, br * .8 + wave(t, .7, 1.13, 1.9) * 2 * slow);
        T(j_headYaw, wave(t, .43, .81, 1.37) * 5 * slow + clampd(s.turn * .22, -24, 24));
        // arms: each on its own slow drift, the elbow a beat after the shoulder and the hand a beat after the elbow
        T(j_Lspread, lively * (2.6 * std::sin(t * 1.25 - .5) + 2.2 * wave(t, .61, 1.13, 2.1)));
        T(j_Rspread, lively * (2.4 * std::sin(t * 1.17 - 1.4) + 2.4 * wave(t + 9, .53, 1.21, 1.9)));
        T(j_Lraise, lively * 3 * wave(t + 2, .7, 1.3, 2.2));
        T(j_Rraise, lively * 3 * wave(t + 12, .6, 1.4, 2.4));
        T(j_Lswing, lively * 7 * wave(t + 5, .47, .97, 1.7));
        T(j_Rswing, lively * 7 * wave(t + 17, .51, .89, 1.6));
        T(j_Lelbow, lively * (3.5 * std::sin(t * 1.25 - 1.2) + 3 * wave(t + 3, .8, 1.4, 2.1)));
        T(j_Relbow, lively * (3.5 * std::sin(t * 1.17 - 2.1) + 3 * wave(t + 6, .7, 1.5, 2.3)));
        T(j_Lwrist, lively * 6 * std::sin(t * 1.25 - 1.9));
        T(j_Rwrist, lively * 6 * std::sin(t * 1.17 - 2.8));
        T(j_Lpalm, lively * 5 * wave(t + 1, .55, 1.07, 1.8));
        T(j_Rpalm, lively * 5 * wave(t + 8, .59, 1.01, 1.9));
        T(j_Lfist, lively * .06 * wave(t, .4, .9, 1.5));
        T(j_Rfist, lively * .06 * wave(t + 4, .45, .8, 1.4));
        T(j_Lhip, lively * 3 * std::sin(t * 1.25 - 1.1)); T(j_Rhip, lively * 3.4 * std::sin(t * 1.25 - .7));
        T(j_Lknee, lively * 4 * std::sin(t * 1.25 - 1.7)); T(j_Rknee, lively * 6 * std::sin(t * 1.25 - 1.4));
        T(j_Lpoint, lively * 4 * std::sin(t * 1.25 - 2.2)); T(j_Rpoint, lively * 4 * std::sin(t * 1.25 - 2));
        T(j_twist, lively * 2.2 * wave(t, .5, .9, 1.3)); T(j_pelvisRoll, lively * 1.6 * wave(t + 5, .6, 1, 1.5));
        // fast: legs ride the air, small quick shivers in feet and trailing hand
        T(j_Lknee, wind * (3 + 3 * wave(t, 3.1, 5.3, 8.7))); T(j_Rknee, wind * (2 + 5 * wave(t + 2, 2.7, 4.9, 8.1)));
        T(j_Lhip, wind * 2 * wave(t + 4, 2.2, 3.7, 6.1)); T(j_Rhip, wind * 2 * wave(t + 8, 2.4, 3.9, 6.6));
        T(j_Lpoint, wind * 3 * wave(t, 6.3, 9.7, 14)); T(j_Rpoint, wind * 3 * wave(t + 1, 5.9, 9.1, 13));
        T(j_Lelbow, wind * 3 * wave(t + 1, 3.3, 5.9, 9)); T(j_Relbow, wind * 2 * wave(t + 7, 3.1, 5.5, 8.4));
        T(j_Lspread, wind * 2.2 * wave(t + 3, 1.9, 3.4, 6.2)); T(j_Rspread, wind * 1.6 * wave(t + 6, 1.7, 3.7, 5.8));
        T(j_Lwrist, wind * 3 * wave(t + 2, 4.3, 7.1, 11)); T(j_Rwrist, wind * 1.5 * wave(t + 5, 4.7, 7.7, 10)); T(j_pelvisRoll, wind * 1.5 * wave(t, 1.3, 2.3, 3.9));
        // turning: the chest goes in first, the hips and legs swing wide
        const double tu = clampd(s.turn / 70, -1, 1) * air;
        T(j_side, tu * mixd(5, 16, fast)); T(j_twist, tu * mixd(9, 6, fast)); T(j_pelvisYaw, -tu * 5);
        T(j_Lout, std::max(0., -tu) * 7 * fast); T(j_Rout, std::max(0., tu) * 7 * fast);
        T(j_Lspread, tu * mixd(3, 8, fast) * (tu > 0 ? 1 : .4)); T(j_Rspread, -tu * mixd(3, 8, fast) * (tu < 0 ? 1 : .4));
        // speeding up or slowing down drags the limbs
        const double g = clampd(az, -45, 45) * hov * (1 - brake);
        T(j_Lhip, -g * .32); T(j_Rhip, -g * .4); T(j_Lknee, std::fabs(g) * .25); T(j_Rknee, std::fabs(g) * .3); T(j_bend, -g * .12);
        T(j_Lraise, -g * .22); T(j_Rraise, -g * .25); T(j_Lelbow, std::fabs(g) * .2); T(j_Relbow, std::fabs(g) * .24);
        const double gx = clampd(ax, -30, 30) * hov;  // pushed sideways, the arms are left behind
        T(j_Lspread, gx * (gx > 0 ? -.15 : -.35)); T(j_Rspread, gx * (gx > 0 ? .35 : .15));
        const double gy = clampd(ay, -40, 40) * hov;
        T(j_Lknee, gy * -.15); T(j_Rknee, gy * -.25); T(j_Lspread, -gy * .3); T(j_Rspread, -gy * .3);
        T(j_Lelbow, std::fabs(gy) * .2); T(j_Relbow, std::fabs(gy) * .2); T(j_headPitch, -gy * .1);
        w[j_Lspread] *= tune.arms, w[j_Rspread] *= tune.arms;
        // every joint follows on its own spring
        for (int i = 0; i < kJoints; ++i) {
            const double o = kSpring[i][0] * 6.2832 * quick * tune.snap, z = clampd(1 - (1 - kSpring[i][1]) * tune.loose, .35, 1.2);
            goal[i] += (w[i] - goal[i]) * soften;
            v[i] += (o * o * (goal[i] - x[i]) - 2 * z * o * v[i]) * dt;
            x[i] += v[i] * dt;
        }
        bob = lively * (.05 * std::sin(t * 1.25) + .025 * wave(t, .6, 1.1, 1.9));
    }
    static const ActStep* steps(int a, int* n) {
        switch (a) {
            case actTakeoff: *n = int(sizeof kAct_takeoff / sizeof *kAct_takeoff); return kAct_takeoff;
            case actBurst: *n = int(sizeof kAct_burst / sizeof *kAct_burst); return kAct_burst;
            case actSoft: *n = int(sizeof kAct_soft / sizeof *kAct_soft); return kAct_soft;
            case actToes: *n = int(sizeof kAct_toes / sizeof *kAct_toes); return kAct_toes;
            default: *n = int(sizeof kAct_hero / sizeof *kAct_hero); return kAct_hero;
        }
    }
};

constexpr double kHard = 135;  // deg/s in a hard turn
constexpr int kGears = 7;
constexpr double kBoostSpeed[kGears + 1] = {0, 48, 80, 120, 165, 280, 447, 894};  // m/s: the last three are 1000 km/h, 1000 mph and 2000 mph
constexpr double kTop = 900;  // m/s, whatever the menu's Speed says

struct Pilot {  // what the pilot does
    double f = 0, s = 0, u = 0;  // -1..1: forward, left, up
    int boost = 0;               // 0..7
    double turn = 0, pitch = 0;  // deg/s, deg
    bool jump = false, land = false, drop = false, steer = false;
    double face = 0;             // radians: the heading to steer towards (with steer)
};

class Sim {
public:
    V pos, vel, acc;
    double yaw = 0, turn = 0, pitch = 0, lift = 0, nearing = 0;
    bool ground = true;
    double impact = 0;   // set for one step: the fall speed as he hits the ground, or 21 as he pushes off it (landed is false)
    bool landed = false; // set for one step: he touched down
    bool slam = false;   // set for one step: he flew into the ground (a normal landing is light and quiet)
    bool light = false;  // in the air: about to land gently
    int boostWas = 0;
    double floor = 0;    // the height of what is under him
    double speed = 1;    // the menu's Flying Speed (1 = as in the app)
    Flyer fl;

    // In flight already (the app's moves that start in the air): four seconds of settling into it.
    void settle(double boost) { for (int i = 0; i < 240; ++i) fl.step(1. / 60, sense(boost)); }
    Sense sense(double boost) const {
        const V l{std::cos(yaw), 0, -std::sin(yaw)}, f{std::sin(yaw), 0, std::cos(yaw)};
        Sense s;
        s.ground = ground, s.light = light, s.nearing = nearing, s.turn = turn, s.boost = boost;
        s.vel = {vel.x * l.x + vel.z * l.z, vel.y, vel.x * f.x + vel.z * f.z};
        s.acc = {acc.x * l.x + acc.z * l.z, acc.y, acc.x * f.x + acc.z * f.z};
        return s;
    }
    void step(double dt, const Pilot& i) {
        auto ease = [dt](double a, double b, double r) { return a + (b - a) * (1 - std::exp(-r * dt)); };
        impact = 0, landed = slam = false;
        if (i.steer) {
            const double off = std::atan2(std::sin(i.face - yaw), std::cos(i.face - yaw)) / kD, most = i.boost ? 150 : 260;
            turn = ease(turn, clampd(off * 2.6, -most, most), 7);
        } else turn = ease(turn, i.turn, std::fabs(i.turn) > 80 ? 5 : 3.2);
        pitch = ease(pitch, i.pitch, 2.4);
        yaw += turn * kD * dt;
        if (ground) {
            if (i.jump && lift == 0) lift = 1e-6, fl.play(actTakeoff);
            if (lift > 0) {
                lift += dt;
                if (lift > .36) ground = false, vel = {0, 9, 0}, impact = 21;
            }
            if (ground) vel = {}, acc = {};
        } else {
            const V l{std::cos(yaw), 0, -std::sin(yaw)}, f{std::sin(yaw), 0, std::cos(yaw)};
            if (i.boost && !boostWas && length(vel) < 25) fl.play(actBurst);
            boostWas = i.boost;
            const double high = pos.y - floor;
            V want;
            double rate, down = 0;
            if (lift > 0) {
                lift += dt;
                want = {0, 17, 0}, rate = 6;
                if (lift > .8) lift = 0;
            } else if (i.land) want = {0, -std::min(60., .9 + std::max(0., high) * .9), 0}, rate = 2.3, down = 5;  // the lower, the slower: the last metre takes a second
            else if (i.drop) want = {f.x * 6, -38, f.z * 6}, rate = 1.6;
            else if (i.boost) {
                const double c = std::cos(pitch * kD), v = std::min(kTop, kBoostSpeed[i.boost] * speed);
                want = {f.x * c * v, std::sin(pitch * kD) * v, f.z * c * v};
                rate = 1.7 + std::max(0., std::fabs(turn) - 65) / 20;
            } else {
                const double v = i.f * (i.f < 0 ? 9 : 13) * speed, s = i.s * 13 * speed;
                rate = length(vel) > 20 ? 2 : 2.3;
                want = {f.x * v + l.x * s, i.u * 9 * speed, f.z * v + l.z * s};
                if (want.y < 0) {
                    want.y = std::max(want.y, -1.1 - std::max(0., high) * 1.3);
                    if (high < 8) down = 5;
                }
            }
            acc = {ease(acc.x, (want.x - vel.x) * rate, 10), ease(acc.y, (want.y - vel.y) * (down > 0 ? down : rate), 10), ease(acc.z, (want.z - vel.z) * rate, 10)};
            vel = vel + acc * dt;
            pos = pos + vel * dt;
            const double fall = -vel.y;
            light = i.land || (!i.boost && fall < 12);
            if (light) nearing = ease(nearing, fall > .3 ? clampd((4.2 - pos.y + floor) / 3.2, 0, 1) : 0, 8);
            else nearing = fall > .5 && !(i.boost && pitch > -5) ? clampd(1.15 - (pos.y - floor) / std::max(fall * .42, 1.2), 0, 1) : ease(nearing, 0, 6);
            if (pos.y <= floor && fall > 0) {
                pos.y = floor, ground = true, nearing = 0, lift = 0, landed = true, vel = {};
                slam = fall > (i.land ? 30 : i.boost ? 10 : 16), impact = slam ? std::max(fall, 18.) : fall;
                fl.play(slam ? actHero : fall > 5 ? actSoft : actToes);
            }
        }
        fl.step(dt, sense(i.boost));
    }
};
}  // namespace rflight
