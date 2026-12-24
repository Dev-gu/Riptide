// Riptide Motion (1.24.0): something big over his head, held up with both hands: lift.js of the desktop app in C++, the same
// numbers. No game in here. Change the app first, then this, then run tests/rtoss_test.cpp. The poses are generated
// (rtoss_moves.inc, kL*).
//
//  - liftOf(): where the hands go, found by rays: under the sill first (a car on the ground), then under its middle.
//  - Lift: a car on the ground is torn up by its side, thrown up, caught overhead in a squat and stood up with; something with
//    room under it is pressed up from there; something in the air is met from below with both palms. After that it is his: he
//    stands or walks under it, or hangs under it and flies, and throws it with both arms.
#pragma once

#include "rtoss.h"

namespace rtoss {
enum LiftEvent { l_land = 1, l_grab = 2, l_heave = 4, l_caught = 8, l_up = 16, l_held = 32, l_hurl = 64, l_thrown = 128 };
constexpr double kPi = 3.14159265358979323846, kDuty = .6;  // kDuty: how much of two steps a foot is on the ground
inline double smooth(double a, double b, double x) { x = clampd((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x); }
constexpr double kMeet = .34;  // s from the outstretched hands to both palms on it

struct LiftAt { Grip top[2], low[2]; V o; double lowY = 0, wide = 0, long_ = 5, under = 0; };  // o: the middle of both hands under it
// A palm up against something: n, the way the surface looks (down), dir, where the fingers point.
inline Grip palmOn(const V& p, const V& n, const V& dir, double m, double fist, double k, std::array<double, 7> f) {
    const V d = unit(off(dir, n));
    Grip g;
    g.p = p + d * (-.62 * fist) + n * (.03 * k), g.q = cols(d * m, n, cross(d * m, n));
    fingersOf(g, f[0], f[1], f[2], f[3], f[4], f[5], f[6]), g.poles = true, g.pole = {.8, -.35, .55};
    return g;
}
// side: 1 or -1, which of its sides (its x) he stands at; 0: held from the middle, along its nose. True: rays found the places.
inline bool liftOf(const Ray& ray, const V& lo, const V& hi, int side, const Rig& rig, LiftAt* to) {
    const double k = rig.h / .95, H = hi.y - lo.y, L = hi.z - lo.z, cx = side ? (lo.x + hi.x) / 2 : 0, cz = 0;
    const auto up = [&](double x, double z, double* y) { Hit h; return ray({x, lo.y - .6, z}, {x, lo.y + .8 * H, z}, &h) && h.n.y < -.3 && (*y = h.p.y, true); };
    double best = 1e30, ax = 0, az = 0, bx = 0, bz = 0, ya = 0, yb = 0;
    for (int i = 0; i <= 10; ++i) {  // the flattest place under its middle, shoulder-wide
        const double o = (i & 1 ? 1 : -1) * ((i + 1) / 2) * std::min(.22, L * .03), w = .35 * k;
        const double x1 = side ? cx : cx + w, z1 = side ? cz + o + w : cz + o, x2 = side ? cx : cx - w, z2 = side ? cz + o - w : cz + o;
        double y1, y2;
        if (!up(x1, z1, &y1) || !up(x2, z2, &y2)) continue;
        const double c = std::fabs(y1 - y2) * 4 + std::fabs(o) * .5 + std::max(0., std::min(y1, y2) - lo.y - .5) * .3;
        if (c < best) best = c, ax = x1, az = z1, bx = x2, bz = z2, ya = y1, yb = y2;
    }
    const bool found = best < 1e29;
    if (!found) ya = yb = lo.y + (side ? .25 : .12) * std::min(H, 1.6), ax = side ? cx : cx + .35 * k, az = side ? cz + .35 * k : cz, bx = side ? cx : cx - .35 * k, bz = side ? cz - .35 * k : cz;
    const bool flip = side > 0;
    const V one{ax, ya, az}, two_{bx, yb, bz}, l = side && !flip ? two_ : one, r = side && !flip ? one : two_, dir = side ? V{double(-side), 0, 0} : V{0, 0, 1};
    const auto out = [&](double m, double v) { return dir + (side ? V{0, 0, m * v * side} : V{m * v, 0, 0}); };
    const auto open = [&](double m) { return dir * -.3 + (side ? V{0, 0, m * side} : V{m, 0, 0}); };
    to->top[0] = palmOn(l, {0, -1, 0}, open(1), 1, rig.fist, k, {6, 10, 8, 10, 4, 0, 2}), to->top[1] = palmOn(r, {0, -1, 0}, open(-1), -1, rig.fist, k, {6, 10, 8, 10, 4, 0, 2});
    to->o = (to->top[0].p + to->top[1].p) * .5, to->long_ = L, to->under = (ya + yb) / 2, to->wide = side > 0 ? hi.x - cx : side ? cx - lo.x : 0;
    if (!side) return found;
    const auto at = [&](double z) {  // under the sill: the lowest thing a hand's breadth in from the side
        for (const double d : {.06, .1, .16, .24}) { const double x = cx + side * (to->wide - d); double y; if (up(x, z, &y) && y < lo.y + .5 * H) return V{x, y, z}; }
        return V{cx + side * (to->wide - .1), lo.y + .2 * H, z};
    };
    const V a = at(cz + .34 * k), b = at(cz - .34 * k), p = flip ? a : b, q = flip ? b : a;
    const double y = std::max(a.y, b.y);
    to->low[0] = palmOn({p.x, y, p.z}, {0, -1, 0}, out(1, .1), 1, rig.fist, k, {30, 58, 40, 26, 8, 0, -14}), to->low[1] = palmOn({q.x, y, q.z}, {0, -1, 0}, out(-1, .1), -1, rig.fist, k, {30, 58, 40, 26, 8, 0, -14});
    to->lowY = y;
    return found;
}

class Lift : public Air_ {
public:
    enum class How { Car, Under, Air };
    enum class Phase { Take, Air, Hold, Cock, Hurl, Gone };
    struct World { V at, speed, drive; Q turn; double floor = 0, face = 0; bool ground = false, faces = false; };  // at, turn, speed: how it flies before he has it; drive: how fast he wants to go with it; ground, floor: what is under his feet
    How how = How::Car;
    Phase phase = Phase::Gone;
    LiftAt at;
    double t = 0, th = 0, big = 0, B = 1, T = 1, on = 1, fast = 0, base = 0;
    int events = 0;
    bool trod = false;  // a foot came down this frame
    double A = 0, g = 0;  // the walk: how much of one, and where in it he is
    bool going = false;
    bool wet = false;  // it lies in the water: no ground for his feet
    V p, C, Cv, acc, slip;  // p, q: how it lies; C: the middle of his hands
    Q q;
    Spring lean, bank, ext, pitch, roll, push, up, dip;

    bool held() const { return phase == Phase::Hold || phase == Phase::Cock || phase == Phase::Hurl; }
    bool taking() const { return phase == Phase::Take; }
    void take(How h, const LiftAt& a, double base_, const V& p_, const Q& q_, const From& f, bool wet_ = false) {
        how = h, at = a, base = base_, wet = wet_, p = p0 = p_, q = q0 = q_;
        big = clampd((a.long_ - 4) / 16, 0, 1.5), B = 1 / (1 + .5 * big);
        std::copy_n(f.x, kJoints, x), std::copy_n(f.v, kJoints, v);
        root0 = root = f.root, fromP = hips = f.hips, fromV = f.speed;
        phase = h == How::Air ? Phase::Air : Phase::Take, t = th = om = fast = 0, C = Cv = acc = slip = {}, events = 0, on = h == How::Air ? 0 : 1;
        hasSlack = fresh = skip = lifted = hasGave = false, reach = 0, time = 0, soft = .5, w[0] = w[1] = 0;
        lean = bank = pitch = roll = push = up = dip = {}, ext = {.8}, A = g = 0, going = trod = false;
        for (int s = 0; s < 2; ++s) letGo(s), feet[s] = Foot{}, feet[s].yaw = (s ? -1 : 1) * 12 * kD, nPlan[s] = 0;
        for (Lag& l : lags) l = {};
        T = 1 + .22 * big;
        if (h == How::Car) car();
        if (h == How::Under) under();
    }
    bool toss(double yaw, double upTo) {
        aimYaw = yaw, aimUp = clampd(upTo, -.8, .9);
        if (phase != Phase::Hold) return false;
        phase = Phase::Cock, t = 0, kick({{rflight::j_bend, -120}});
        return true;
    }
    void aim(double yaw, double upTo) { if (phase == Phase::Cock || phase == Phase::Hurl) aimYaw = yaw, aimUp = clampd(upTo, -.8, .9); }
    // How high its underside is when he stands under it with his arms up.
    double tall() const {
        Air_ a;
        a.of(rig);
        std::copy_n(kLStand, kJoints, a.x);
        const V s = a.shoulder(0, a.pose());
        const double w_ = .35 * k - s.x, L = rig.arm + rig.fore;
        return .912 * k + s.y + std::sqrt(sq(.955 * L) - w_ * w_) + .03 * k;
    }
    void step(double dt, const World& e) {
        events = 0, skip = false;
        const int n = std::max(1, int(std::ceil(dt * 240 - 1e-6)));
        if (phase == Phase::Air) p = e.at, q = e.turn, sp = e.speed;
        for (int i = 0; i < n; ++i) part(dt / n, e);
    }
    const Body& build(double dt, double floor) {
        const double L = rig.arm + rig.fore, tt = t / T;
        gap = 0, trod = false;
        const bool take_ = taking();
        if (take_) {
            const auto m = [&](int i) { double a[8], b[8]; for (int j = 0; j < nm; ++j) a[j] = mk[j][0], b[j] = mk[j][i]; return curve(a, b, nm, tt); };
            q = mul(axis({1, 0, 0}, m(3)), q0);
            const V from{how == How::Car ? (at.top[0].p.x + at.top[1].p.x) / 2 : at.o.x, at.under, at.o.z};
            if (tt < mk[0][0]) p = p0;
            else {
                p = sub(V{0, m(1), m(2)}, rot(q, from));
                const V m0 = sub(V{0, mk[0][1], mk[0][2]}, rot(q0, from));
                p = p + sub(p0, m0) * (1 - ease((tt - mk[0][0]) / .5));
            }
        } else if (held()) q = lies(), p = sub(C + sway() + V{std::sin(th) * push.x, up.x + dip.x * .2, std::cos(th) * push.x}, rot(q, at.o));
        const V G = p + rot(q, at.o);
        Grip g[2];
        if (phase != Phase::Gone) for (int s = 0; s < 2; ++s) {
            g[s] = grip(at.top[s]);
            if (take_ && how == How::Car) {
                const double u = ease((tt - .56) / .25);
                if (u < 1) {
                    const Grip a = grip(at.low[s]);
                    g[s].p = mixv(a.p, g[s].p, u) + V{0, -.1 * k * std::sin(3.14159265358979323846 * u), 0}, g[s].q = nlerp(a.q, g[s].q, u);
                    for (int i = 0; i < 3; ++i) g[s].curl[i] = mixd(a.curl[i], g[s].curl[i], u), g[s].thumb[i] = mixd(a.thumb[i], g[s].thumb[i], u);
                    g[s].under = mixd(a.under, g[s].under, u), g[s].pole = mixv({.7, -.8, .1}, g[s].pole, u);
                }
            }
            if (take_ && w[s] < 1) g[s].p = g[s].p + (how == How::Car ? V{0, -.06 * k, -.24 * k} : V{0, -.2 * k, -.05 * k}) * (1 - w[s]);
            g[s] = wristed(s, along(s, g[s]));
        }
        const Q upright = heading(th, lean.x, bank.x);
        const double k0 = phase == Phase::Air ? ease(t / kMeet * 1.05) : take_ ? ease(tt / .16) : 1;
        root = k0 < 1 ? nlerp(root0, upright, k0) : upright;
        Body b = pose();
        const V was = hips;
        const auto blend3 = [](const V& a, const V& va, const V& to, double u, double h) { const double u2 = u * u, u3 = u2 * u; return a * (2 * u3 - 3 * u2 + 1) + va * ((u3 - 2 * u2 + u) * h) + to * (3 * u2 - 2 * u3); };
        if (take_) {
            const auto h = [&](int i) { double a[10], c[10]; for (int j = 0; j < nh; ++j) a[j] = hk[j][0], c[j] = hk[j][i]; return curve(a, c, nh, tt); };
            hips = {0, h(1) + dip.x * .12, h(2)};
            if (tt < hk[1][0]) { const double l = hk[1][0] * T; hips = blend3(fromP, fromV, {0, hk[1][1], hk[1][2]}, clampd(t / l, 0, 1), l); }
            plans(tt);
            for (int n = 0; n < 4; ++n) {
                double by = 0;
                V to;
                for (int s = 0; s < 2; ++s) {
                    if (w[s] < .5) continue;
                    const V d = sub(g[s].p, hips + shoulder(s, b));
                    if (const double l = length(d); l - .985 * L > by) by = l - .985 * L, to = d * (1 / l);
                }
                if (by < 1e-4) break;
                hips = hips + to * by;
            }
        } else if (phase == Phase::Gone) {
            slip = slip * std::exp(-2.4 * dt), hips = hips + slip * dt;
            if (on >= .5) hips.y += (floor + .93 * k - hips.y) * (1 - std::exp(-6 * dt));
            walk(dt);
        } else {  // under it, the arms as long as they should be
            const V U = rot(root, {0, 1, 0}), sh = (shoulder(0, b) + shoulder(1, b)) * .5;
            V far_[2];
            for (int s = 0; s < 2; ++s) far_[s] = sub(sub(g[s].p, G), sub(shoulder(s, b), sh));
            const double want = L * clampd(ext.x, .55, .985);
            double z = want;
            for (int i = 0; i < 6; ++i) {
                double f = 0, c = 0;
                for (const V& d : far_) { const V r = d + U * z; const double l = length(r); f += l / 2, c += dot(r, U) / l / 2; }
                z += clampd((want - f) / std::max(.3, c), -.1, .1);
            }
            for (int i = 0; i < 5; ++i) {
                double by = 0;
                for (const V& d : far_) { const V r = d + U * z; const double l = length(r); by = std::max(by, (l - .985 * L) / std::max(.3, dot(r, U) / l)); }
                if (by < 1e-4) break;
                z -= by;
            }
            const V to = sub(sub(G, U * z), sh);
            if (phase == Phase::Air) {
                const double u = clampd(t / kMeet, 0, 1), u2 = u * u, u3 = u2 * u;
                hips = blend3(fromP + p, fromV, to, u, kMeet) + V{0, (u3 - u2) * kMeet * 2.6 * k, 0};
            } else {
                if (fresh) slack = sub(hips, to), hasSlack = true, fresh = false;
                if (hasSlack) { slack = slack * std::exp(-6 * dt); if (length(slack) < 1e-4) hasSlack = false; }
                hips = hasSlack ? to + slack : to;
                const double rc = C.y + sway().y - to.y;
                reach = reach != 0 ? reach + (rc - reach) * (1 - std::exp(-5 * dt)) : rc;
                walk(dt);
            }
        }
        if (dt > 0 && phase != Phase::Gone) slip = slip * .7 + sub(hips, was) * (.3 / dt);
        if (take_) fresh = true;
        if (phase != Phase::Air) stand(b, floor);
        if (phase != Phase::Gone) for (int s = 0; s < 2; ++s) arm(s, b, g[s], w[s], dt);
        else {
            for (int s = 0; s < 2; ++s) letGo(s);
            if (hasGave && t < .2) loose(b, ease(t / .2));
        }
        bones = b;
        trail(dt);
        return bones;
    }

private:
    struct Foot { V p, a, b; double yaw = 0, ya = 0, yb = 0, u = 1, w = 0, lift = 0, long_ = .3, heel = 0, h0 = 0; bool fresh = false, st = true; } feet[2];  // p.x, p.z on the ground
    struct Moment { double t; const double* x; } keys[8];
    struct Mark { double t; int what; } marks[5];
    double hk[9][3], mk[7][4], plan[2][2][4], end = 1, om = 0, reach = 0, aimYaw = 0, aimUp = 0, yaw0 = 0, low0[kJoints];
    int nk = 0, nh = 0, nm = 0, nMarks = 0, nPlan[2] = {};
    bool hasSlack = false, fresh = false, skip = false, lifted = false, hasGave = false;
    V p0, fromP, fromV, sp, slack;
    Q q0, root0, rel;
    Body gave;

    template <size_t N, size_t M> static int fill(double (&to)[N][M], std::initializer_list<std::array<double, M>> all) { int n = 0; for (const auto& r : all) { std::copy_n(r.data(), M, to[n]); ++n; } return n; }
    void car() {
        const double W = at.wide, zs = -(W + .45 * k), zf = zs + .5 * k, b = base, top = tall();
        nh = fill(hk, {{0, .66 * k, zs - .06}, {.15, .47 * k, zs}, {.27, .46 * k, zs}, {.5, .9 * k, zs - .1 * k}, {.62, .96 * k, zs - .06 * k}, {.8, .6 * k, zf}, {.92, .53 * k, zf}, {1.08, .57 * k, zf}, {1.5, .912 * k, zf}});
        nm = fill(mk, {{.24, b, 0, 0}, {.5, std::max(b + .1, .8 * k - W * std::sin(20 * kD)), -.1, 20}, {.64, std::max(b + .5, 1.62 * k - W * std::sin(24 * kD)), -.34 * W - .1, 24}, {.79, 1.86 * k, mixd(-.34 * W, zf, .72), 9}, {.92, top - .4 * k, zf, 0}, {1.08, top - .36 * k, zf, -1}, {1.5, top, zf, 0}});
        const Moment K[] = {{0, kLComing}, {.12, kLGrip}, {.28, kLGrip}, {.46, kLPull}, {.62, kLThrown}, {.8, kLCaught}, {1.08, kLCaught}, {1.45, kLStand}};
        std::copy_n(K, nk = 8, keys), end = 1.62;
        const Mark M[] = {{.02, l_land}, {.24, l_grab}, {.5, l_heave}, {.9, l_caught}, {1.5, l_up}};
        std::copy_n(M, nMarks = 5, marks);
        nPlan[0] = fill(plan[0], {{-.02, .16 * k, zs - .1 * k, 14}, {.72, .19 * k, zf + .02, 16}}), nPlan[1] = fill(plan[1], {{0, -.17 * k, zs - .06 * k, -14}, {.93, -.2 * k, zf - .1 * k, -18}});
    }
    void under() {
        const double b = base, h = clampd(mixd(.42, .84, (b - 1.15 * k) / (.75 * k)), .4, .93) * k, top = tall() - std::fabs(at.top[0].p.y - at.top[1].p.y) / 2;
        nh = fill(hk, {{0, h + .12 * k, -.04}, {.16, h, -.02}, {.42, h - .02, 0}, {1, .912 * k, 0}});
        nm = fill(mk, {{.36, b, 0, 0}, {.55, b + .05, 0, 0}, {1.02, std::max(b, top), 0, 0}});
        const double* low = b < 1.6 * k ? kLAtlas : kLCaught;
        std::copy_n(low, kJoints, low0), low0[rflight::j_headPitch] = 10;
        const Moment K[] = {{0, low0}, {.4, low}, {.62, low}, {1, kLStand}};
        std::copy_n(K, nk = 4, keys), end = 1.12;
        const Mark M[] = {{.1, l_land}, {.24, l_grab}, {.4, l_heave}, {1, l_up}};
        std::copy_n(M, nMarks = 4, marks);
        nPlan[0] = fill(plan[0], {{.1, .18 * k, .04, 14}}), nPlan[1] = fill(plan[1], {{.13, -.18 * k, -.12, -16}});
    }
    Grip grip(Grip g) const { g.p = p + rot(q, g.p), g.q = mul(q, g.q); return g; }
    // No wrist bends back further than it can: its heel comes off what it holds, not its palm.
    Grip wristed(int s, const Grip& g) const {
        if (!fore[s].has) return g;
        const double m = s ? -1 : 1;
        const V y = fore[s].v, ax = rot(g.q, {m, 0, 0}), c = cross(ax, y);
        const double by = clampd(std::acos(clampd(dot(ax, y), -1, 1)) / kD - 78, 0, 50);
        if (by == 0 || length(c) < .05) return g;
        const Q r = axis(unit(c), by);
        const V palm = ax * (.75 * rig.fist);
        Grip o = g;
        o.p = sub(g.p + palm, rot(r, palm)), o.q = mul(r, g.q);
        return o;
    }
    // Letting go: joint by joint from how the arms held it into the pose.
    void loose(Body& b, double u) const {
        const Body own = b;
        for (int s = 0; s < 2; ++s) {
            const rflight::Side &a = gave.side[s], &o = own.side[s];
            rflight::Side& n = b.side[s];
            const auto on_ = [&](const Q& upWas, const Q& was, const Q& upOwn, const Q& mine, const Q& now) { return mul(now, nlerp(mul(conj(upWas), was), mul(conj(upOwn), mine), u)); };
            n.clavicle = on_(gave.spine[2], a.clavicle, own.spine[2], o.clavicle, b.spine[2]);
            n.upperArm = on_(a.clavicle, a.upperArm, o.clavicle, o.upperArm, n.clavicle);
            n.straight = on_(a.upperArm, a.straight, o.upperArm, o.straight, n.upperArm);
            n.forearm = on_(a.upperArm, a.forearm, o.upperArm, o.forearm, n.upperArm);
            n.hand = on_(a.forearm, a.hand, o.forearm, o.hand, n.forearm);
            for (int i = 0; i < 3; ++i) n.fingers[i] = on_(a.hand, a.fingers[i], o.hand, o.fingers[i], n.hand), n.thumb[i] = on_(a.hand, a.thumb[i], o.hand, o.thumb[i], n.hand);
        }
    }
    static void mixed(const double* a, const double* b, double u, double* to) { u = clampd(u, 0, 1); for (int i = 0; i < kJoints; ++i) to[i] = mixd(a[i], b[i], u); }
    void part(double dt, const World& e) {
        using namespace rflight;
        t += dt;
        const double now = time, br = std::sin(now * 1.9);
        double P[kJoints], give[kJoints] = {}, want = .55, leanTo = 0, bankTo = 0, extTo = .962, pitchTo = 0, rollTo = 0, pushTo = 0, upTo = 0;
        std::copy_n(kLHang, kJoints, P);
        give[j_bend] = -br * 1.1, give[j_Lshrug] = give[j_Rshrug] = br, give[j_headYaw] = 5 * waves(now, .5, .9, 1.7);
        if (phase == Phase::Air) {
            double a[kJoints];
            std::copy_n(kLHang, kJoints, a);
            a[j_headPitch] = -40, a[j_Lelbow] = a[j_Relbow] = 40, a[j_Lraise] = a[j_Rraise] = 160;
            mixed(a, kLHang, ease(t / kMeet), P), want = .85, extTo = .8, leanTo = 6;
            w[0] = w[1] = ease((t - kMeet + .13) / .12);
        } else if (taking()) {  // the take off the ground, moment by moment
            const double tt = t / T, was = tt - dt / T, a = tt + .07;
            int i = 0;
            while (i < nk - 2 && a > keys[i + 1].t) ++i;
            mixed(keys[i].x, keys[i + 1].x, ease((a - keys[i].t) / (keys[i + 1].t - keys[i].t)), P), want = 1.15;
            for (int m = 0; m < nMarks; ++m) if (was < marks[m].t && tt >= marks[m].t) {
                events |= marks[m].what;
                if (marks[m].what == l_caught) dip.v = -1.1 * B, kick({{j_headPitch, 160}, {j_bend, 120}, {j_Lelbow, 160}, {j_Relbow, 160}});
                if (marks[m].what == l_grab) kick({{j_headPitch, 60}});
            }
            w[0] = w[1] = how == How::Under ? ease((tt - .02) / .2) : ease((tt - .06) / .16) * (1 - .7 * ease((tt - .57) / .07) * (1 - ease((tt - .72) / .09)));
            const double tr = clampd((tt - .28) / .2, 0, 1) * (1 - clampd((tt - .9) / .5, 0, 1));
            give[j_bend] += 2.2 * tr * std::sin(now * 33), give[j_headRoll] = 1.6 * tr * std::sin(now * 29);
            if (tt >= end) C = p + rot(q, at.o), phase = Phase::Hold, t = 0, setRel(q), events |= l_held;
        } else if (held() && !skip) carry(dt, e);
        if (held()) {
            const double c = std::cos(th), s = std::sin(th), f = Cv.x * s + Cv.z * c, l = Cv.x * c - Cv.z * s, af = acc.x * s + acc.z * c, al = acc.x * c - acc.z * s, air = 1 - on, go = clampd(f / 34, -.3, 1);
            fast += (clampd(f / 30, 0, 1) * air - fast) * (1 - std::exp(-3 * dt));
            leanTo = air * (46 * go + clampd(af * .35, -14, 12)) + on * clampd(af * .5, -5, 5), bankTo = air * clampd(l * 1.1 + al * .4, -24, 24);
            pitchTo = clampd(-af * .28 * B - Cv.y * .35 * air + 5 * go * air, -12, 14) + air * 1.5 * (.5 + .5 * B) * waves(now + 3, .7, 1.3, 2.2), rollTo = clampd(-al * .45 * B - l * .35 * air, -20, 20) + (1.6 + 1.6 * air) * B * waves(now, .8, 1.5, 2.6);
            mixed(kLHang, kLTrail, fast, P), mixed(P, kLStand, on, P);
            give[j_Lhip] = air * 4 * waves(now, 1.1, 2.3, 3.7), give[j_Rhip] = air * 4 * waves(now + 5, 1.3, 2.1, 3.9), give[j_Lknee] = air * 5 * waves(now + 2, 1.2, 2.6, 4.1), give[j_Rknee] = air * 6 * waves(now + 7, 1, 2.4, 3.5), give[j_bend] += on * 1.5 * waves(now, 1.3, 2.9, 4.3);
            if (A > .001) {  // the walk goes through all of him
                const double a = A * on, d = side(), y = std::cos(g * 2 * kPi);
                give[j_pelvisYaw] = -7 * a * y, give[j_twist] = 7 * a * y, give[j_pelvisRoll] = 3.6 * a * d, give[j_side] = -4.6 * a * d, give[j_bend] += 3 * a;
                leanTo += 3.5 * a, rollTo += 1.5 * a * B * d, pitchTo += .9 * a * B * std::cos((g - .12) * 4 * kPi);
            }
            if (phase == Phase::Cock) {
                const double u = t / (.3 + .12 * big);
                mixed(P, kLCock, ease(u * 1.6) * (on > .5 ? .8 : 1), P), want = .95, extTo = .84, leanTo = -12 + 10 * go, pushTo = -.3 * k, upTo = -.02, pitchTo = -9;
                if (u >= 1 && std::fabs(wrap(aimYaw - th)) < .25) {
                    phase = Phase::Hurl, t = 0, events |= l_hurl, kick({{j_bend, 380}, {j_pelvisPitch, 160}, {j_Lshrug, 80}, {j_Rshrug, 80}, {j_Rhip, -200}});
                    if (on > .5) stepTo(0, .42 * k, .15);
                }
            }
            if (phase == Phase::Hurl) {
                std::copy_n(kLHurl, kJoints, P), want = 1.3, extTo = .985, leanTo = 20, pushTo = (on > .5 ? .4 : .62) * k, upTo = .1, pitchTo = 6;
                if (t >= .15) release();
            }
        }
        if (phase == Phase::Gone) {
            const double u = t;
            w[0] = w[1] = 0, std::copy_n(u < .16 ? kLHurl : u < .55 ? kLAfter : on > .5 ? kPose[p_stand] : kPose[p_hover], kJoints, P);
            want = u < .16 ? 1.1 : u < .55 ? .6 : .4, leanTo = u < .2 ? 26 : u < .6 ? 10 : 2, extTo = .98;
        }
        const bool hurl = phase == Phase::Hurl;
        const double hz = hurl ? 5 : 1.7;
        lean.to(leanTo, hurl || (phase == Phase::Gone && t < .2) ? 3 : 1.5, .85, dt), bank.to(bankTo, 1.3, .8, dt), ext.to(extTo, hurl ? 5 : 2.2, .6, dt), pitch.to(pitchTo, .95 * (.55 + .45 * B), .5, dt), roll.to(rollTo, .8 * (.55 + .45 * B), .5, dt);
        push.to(pushTo, hz, .9, dt), up.to(upTo, hz, .9, dt), dip.to(0, 2.2, .5, dt);
        joints(dt, P, want, give);
        if (phase == Phase::Air && t >= kMeet) {  // palms on: it bumps up, his arms give and push back
            w[0] = w[1] = 1, phase = Phase::Hold, skip = true, t = 0, events |= l_caught | l_held;
            const V f = rot(q, {0, 0, 1});
            th = std::atan2(f.x, f.z), setRel(mul(turnY(-th), q)), C = p + rot(q, at.o), Cv = sp + V{0, 2.4 * B, 0};
            ext.v = -1.6, pitch.v = -26 * B, roll.v = 18 * B;
            kick({{j_bend, 200}, {j_headPitch, 200}, {j_Lshrug, -140}, {j_Rshrug, -140}, {j_Lhip, 260}, {j_Rhip, 200}, {j_Lknee, 160}, {j_Rknee, 220}});
        }
    }
    void setRel(const Q& r) { rel = r; const V z = rot(r, {0, 0, 1}); yaw0 = std::atan2(z.x, z.z); }
    // It is his: where it goes, and whether he stands under it.
    void carry(double dt, const World& e) {
        const V was = Cv, d = e.drive;
        const double st = e.floor + (reach != 0 ? reach : tall() - .912 * k) + .912 * k, flat = std::hypot(d.x, d.z);
        V want = d;
        const bool near_ = e.ground && C.y < st + .25 && !lifted;
        if (near_ && d.y < .5) { const double m = std::min(1., 1.95 * k / (flat > 0 ? flat : 1)) * (.12 + .88 * std::max(0., std::cos((e.faces ? e.face : th) - th))); want = {d.x * m, 0, d.z * m}; }
        else if (e.ground && C.y > st + .7) lifted = false;
        if (near_ && d.y >= .5) lifted = true;
        if (!e.ground) lifted = false;
        if (!near_) want.y += .34 * (.4 + .6 * B) * waves(time, 1.1, 1.9, 3.1);  // it never hangs quite still
        const double r = 1 - std::exp(-(near_ ? 5 : 1.9 * (.5 + .5 * B)) * dt);
        Cv.x += (want.x - Cv.x) * r, Cv.z += (want.z - Cv.z) * r;
        if (e.ground && !lifted && want.y < 0) want.y = std::max(want.y, -.7 - std::max(0., C.y - st) * 1.6);  // coming down, the lower the slower
        Cv.y += (want.y - Cv.y) * (1 - std::exp(-3 * dt));
        if (e.ground && !lifted && (near_ || C.y < st)) { const double o = 1.5 * 6.2832; Cv.y += (o * o * (st - C.y) - 1.3 * o * Cv.y) * dt; }  // his legs take it
        C = C + Cv * dt;
        const V a = sub(Cv, was) * (1 / dt);
        const double l = 1 - std::exp(-dt / .06);
        acc.x += (clampd(a.x, -60, 60) - acc.x) * l, acc.y += (clampd(a.y, -60, 60) - acc.y) * l, acc.z += (clampd(a.z, -60, 60) - acc.z) * l;
        on += ((e.ground && !lifted ? ease(1 - (C.y - st - .02) / .42) : 0) - on) * (1 - std::exp(-14 * dt));
        const bool aims = phase == Phase::Cock || phase == Phase::Hurl;
        const double turn = wrap((aims ? aimYaw : e.faces ? e.face : th) - th), most = (phase == Phase::Cock ? 5.5 : near_ ? 1.8 : 2.4) * (.45 + .55 * B);
        om += (clampd(turn * 4, -most, most) - om) * (1 - std::exp(-8 * dt)), th += om * dt;
        rel = nlerp(rel, turnY(yaw0), 1 - std::exp(-2.6 * dt));
    }
    Q lies() const { return mul(turnY(th), mul(mul(axis({1, 0, 0}, pitch.x), axis({0, 0, 1}, roll.x)), rel)); }
    void release() {
        phase = Phase::Gone, t = 0, events |= l_thrown, gave = bones, hasGave = true, slip = {Cv.x, std::max(0., Cv.y), Cv.z};
        kick({{rflight::j_Lelbow, -120}, {rflight::j_Relbow, -120}, {rflight::j_bend, 90}});
    }
    static double out(int s) { return (s ? -13 : 13) * kD; }
    void stepTo(int i, double ahead, double long_) { Foot& f = feet[i]; f.a = f.p, f.ya = f.yaw, f.b = f.p + V{std::sin(th) * ahead, 0, std::cos(th) * ahead}, f.yb = th + out(i), f.u = 0, f.long_ = long_; }
    // One foot after the other, both on the ground in between: the heel comes down first, the sole rolls over, the heel comes up
    // behind him and pushes. g: where in the two steps he is, 0 to 1 (his left heel comes down at 0). A: how much of a walk it is.
    void walk(double dt) {
        const V v = phase == Phase::Gone ? slip : Cv;
        const bool gone = phase == Phase::Gone;
        const double c = std::cos(th), s = std::sin(th), go = std::hypot(v.x, v.z);
        const auto calm = [&](double a) { A += (a - A) * (1 - std::exp(-7 * dt)); };
        if (on < .4) {
            for (Foot& f : feet) { f.w -= f.w * (1 - std::exp(-16 * dt)), f.heel *= std::exp(-12 * dt); if (f.w < .02) f.fresh = true; f.u = 1, f.lift = 0; }
            going = false, calm(0);
            return;
        }
        const auto spot = [&](int i, double lead) { const double x_ = (i ? -.145 : .145) * k, z = (i ? -.05 : .04) * k * (1 - A); return V{hips.x + c * x_ + s * z + v.x * lead, 0, hips.z - s * x_ + c * z + v.z * lead}; };
        for (int i = 0; i < 2; ++i) {
            Foot& f = feet[i];
            if (f.fresh) f.p = spot(i, 0), f.yaw = th + out(i), f.fresh = false, f.u = 1, f.heel = 0;
            f.w += (1 - f.w) * (1 - std::exp(-14 * dt));
        }
        if (feet[0].u < 1 || feet[1].u < 1) {  // the one step into a throw
            for (Foot& f : feet) if (f.u < 1) { f.u = std::min(1., f.u + dt / f.long_); const double u = ease(f.u); f.p = mixv(f.a, f.b, u), f.yaw = f.ya + wrap(f.yb - f.ya) * u, f.lift = f.u < 1 ? std::sin(kPi * f.u) * .075 * k : 0, f.heel = 16 * std::sin(kPi * f.u); }
            going = false, calm(0);
            return;
        }
        double off[2];
        for (int i = 0; i < 2; ++i) { const V a = spot(i, 0); off[i] = std::hypot(a.x - feet[i].p.x, a.z - feet[i].p.z) + std::fabs(wrap(th + out(i) - feet[i].yaw)) * .35; }
        const bool wants = !(gone && t < .1) && (go > .15 || std::max(off[0], off[1]) > (going ? .05 : .13) * k);
        const auto behind = [&](int i) { return go > .15 ? -((feet[i].p.x - hips.x) * v.x + (feet[i].p.z - hips.z) * v.z) / go : off[i]; };
        if (!going && wants) { going = true, g = behind(0) >= behind(1) ? kDuty : kDuty - .5; for (Foot& f : feet) f.st = true; }
        if (!going) { for (Foot& f : feet) f.heel *= std::exp(-14 * dt), f.lift = 0; calm(0); return; }
        const double hz = std::max(1.05 - .5 * go / k, .74 + .24 * go / k) + .22 * std::fabs(om);
        calm(clampd(go / (1.25 * k), .12, 1)), g += hz * dt;
        if (g >= 1) g -= 1;
        for (int i = 0; i < 2; ++i) {
            Foot& f = feet[i];
            const double ph = std::fmod(g + i * .5, 1);
            if (ph < kDuty) {
                if (!f.st) f.st = true, f.p = f.b, f.yaw = f.yb, f.lift = 0, trod = true, ext.v -= .5 * A, kick({{rflight::j_bend, 34 * A}, {rflight::j_headPitch, 40 * A}});
                const double u = ph / kDuty;
                f.heel = A * (-17 * (1 - smooth(0, .2, u)) + 34 * smooth(.58, 1, u));
                continue;
            }
            if (f.st) {
                if (!wants) { going = false; return; }
                f.st = false, f.a = f.p, f.ya = f.yaw, f.h0 = f.heel;
            }
            const double u = (ph - kDuty) / (1 - kDuty), e = u * u * (3 - 2 * u), top = 14 + 38 * A;
            f.b = spot(i, (1 - ph) / hz + kDuty / (2 * hz)), f.yb = th + out(i), f.p = mixv(f.a, f.b, e), f.yaw = f.ya + wrap(f.yb - f.ya) * e;
            f.lift = std::sin(kPi * u) * (.05 + .035 * A) * k, f.heel = u < .3 ? mixd(f.h0, top, smooth(0, .3, u)) : mixd(top, -17 * A, smooth(.3, .96, u));
        }
    }
    double side() const { return std::cos((g - kDuty / 2) * 2 * kPi); }  // 1: his weight is on the left foot, -1: on the right one
    // How the walk carries what he holds: over the foot he stands on, and down as the next one comes.
    V sway() const {
        const double x_ = .036 * k * A * side();
        return {std::cos(th) * x_, -k * A * (.024 + .012 * (1 - std::cos((g - kDuty / 2) * 4 * kPi))), -std::sin(th) * x_};
    }
    void plans(double tt) {  // the take's own steps
        for (int i = 0; i < 2; ++i) {
            Foot& f = feet[i];
            if (wet) { f.w = 0, f.fresh = true; continue; }
            int n = 0;
            while (n < nPlan[i] - 1 && tt > plan[i][n + 1][0] - .2) ++n;
            const double* q_ = plan[i][n];
            f.heel = 0;
            if (!n) { f.w = ease((tt - q_[0] + .1) / .1), f.p = {q_[1], 0, q_[2]}, f.yaw = q_[3] * kD, f.lift = 0; continue; }
            const double *a = plan[i][n - 1], u0 = (tt - q_[0] + .2) / .2, u = ease(u0);
            f.w = 1, f.p = {mixd(a[1], q_[1], u), 0, mixd(a[2], q_[2], u)}, f.yaw = mixd(a[3], q_[3], u) * kD, f.lift = std::sin(3.14159265358979323846 * clampd(u0, 0, 1)) * .1 * k, f.heel = f.lift > 1e-3 ? 16 : 0, f.u = 1;
        }
    }
    void stand(Body& b, double floor) {  // legs on the ground
        const double L = (rig.thigh + rig.calf) * .985;
        V at_[2];
        double heel[2];
        for (int i = 0; i < 2; ++i) {
            const Foot& f = feet[i];
            const Q flat = turnY(f.yaw);
            const V at0{f.p.x, floor + f.lift + rig.ankle + rig.ball.y, f.p.z}, back{0, -rig.ankle, -.05 * k}, hp = hips + hip(i, b);
            heel[i] = f.heel;
            for (int n = 0;; ++n) {  // up on the ball of the foot, or toes up on the heel; out of reach: the heel comes up
                const Q q_ = mul(flat, axis({1, 0, 0}, heel[i]));
                at_[i] = heel[i] >= 0 ? sub(at0, rot(q_, rig.ball)) : sub(sub(at0, rot(flat, rig.ball)) + rot(flat, back), rot(q_, back));
                if (n >= 24 || heel[i] < 0 || f.lift > 0 || taking() || length(sub(at_[i], hp)) <= L) break;
                heel[i] += 1.5;
            }
        }
        double room = held() ? .02 : phase == Phase::Gone ? std::max(0., hips.y - floor - .76 * k) : 1;
        for (int n = 0; n < 3; ++n) {
            double drop = 0;
            for (int s = 0; s < 2; ++s) if (ease(feet[s].w) >= .98 && feet[s].lift <= 0) drop = std::max(drop, length(sub(at_[s], hips + hip(s, b))) - L);
            if (drop < .001) break;
            const double by = std::min({drop * 1.1, .08, room});
            room -= by, hips.y -= by;
        }
        for (int s = 0; s < 2; ++s) {
            if (!(feet[s].w > .001)) continue;
            const V h = hips + hip(s, b), d = sub(at_[s], h);
            if (length(d) > L) at_[s] = h + unit(d) * L;
            leg(s, b, at_[s], feet[s].yaw, heel[s], ease(feet[s].w));
        }
    }
};
}  // namespace rtoss
