// What he does to vehicles and people from the air in the game (src/rtoss.h) and src/rlift.h against the app's (toss.js, acts.js, rag.js, lift.js):
//   g++ -std=c++20 -O2 -Isrc tests/rtoss_test.cpp -o rtoss_test && node tools/toss_trace.mjs <builds/3> | ./rtoss_test
#include "rlift.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

using namespace rtoss;
namespace {
struct Tri { V a, e, f, n, lo, hi; };
struct Mesh {
    std::vector<Tri> all;
    bool hit(const V& from, const V& to, Hit* h) const {
        const V d = sub(to, from), lo{std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z)}, hi{std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z)};
        double best = 1.0001;
        const Tri* on = nullptr;
        for (const Tri& t : all) {
            if (t.lo.x > hi.x || t.hi.x < lo.x || t.lo.y > hi.y || t.hi.y < lo.y || t.lo.z > hi.z || t.hi.z < lo.z) continue;
            const V p = cross(d, t.f);
            const double det = dot(t.e, p);
            if (std::fabs(det) < 1e-12) continue;
            const V s = sub(from, t.a);
            const double u = dot(s, p) / det;
            if (u < 0 || u > 1) continue;
            const V q = cross(s, t.e);
            const double v = dot(d, q) / det, w = dot(t.f, q) / det;
            if (v < 0 || u + v > 1) continue;
            if (w >= 0 && w < best) best = w, on = &t;
        }
        if (!on) return false;
        h->n = dot(on->n, d) > 0 ? on->n * -1 : on->n, h->p = from + d * best;
        return true;
    }
};
}  // namespace

int main() {
    std::vector<Mesh> planes;
    Rig rig;
    Tail tail;
    auto tow = std::make_unique<Tow>();
    auto act = std::make_unique<Act>();
    auto nab = std::make_unique<Nab>();
    auto lift = std::make_unique<Lift>();
    LiftAt spots;
    std::string line, what;
    long steps = 0, tails = 0, moves = 0;
    double worst = 0, turn = 0, slowest = 0, wild = 0;
    using Clock = std::chrono::steady_clock;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        in >> what;
        const auto num = [&] { double d = 0; in >> d; return d; };
        const auto vec = [&] { V p; in >> p.x >> p.y >> p.z; return p; };
        const auto quat = [&] { Q q; in >> q.x >> q.y >> q.z >> q.w; return q; };
        double x[kJoints], s[kJoints], miss = 0, bent = 0;
        const auto from = [&] { const V p = vec(), v = vec(); const Q q = quat(); for (double& d : x) d = num(); for (double& d : s) d = num(); return From{x, s, q, p, v}; };
        const auto far = [&](const V& a) { miss = std::max(miss, length(sub(a, vec()))); };
        const auto same = [&](const Q& a) { const Q b = quat(); const double c = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w); bent = std::max(bent, 1 - c); };
        const auto theBody = [&](const Body& b) {
            for (const Q* q : {&b.pelvis, &b.spine[0], &b.spine[1], &b.spine[2], &b.neck, &b.head}) same(*q);
            for (const rflight::Side& a : b.side) for (const Q* q : {&a.clavicle, &a.upperArm, &a.forearm, &a.hand, &a.thigh, &a.calf, &a.foot, &a.toe}) same(*q);
            for (const rflight::Side& a : b.side) for (int i = 0; i < 3; ++i) same(a.fingers[i]), same(a.thumb[i]);
        };
        const auto readBody = [&](Body& b) {
            for (Q* q : {&b.pelvis, &b.spine[0], &b.spine[1], &b.spine[2], &b.neck, &b.head}) *q = quat();
            for (rflight::Side& a : b.side) for (Q* q : {&a.clavicle, &a.upperArm, &a.forearm, &a.hand, &a.thigh, &a.calf, &a.foot, &a.toe}) *q = quat();
            for (rflight::Side& a : b.side) { for (int i = 0; i < 3; ++i) a.fingers[i] = quat(), a.thumb[i] = quat(); a.straight = a.forearm; }
        };
        const auto check = [&](const char* of, double t, double loose = 1) {  // loose: a limp body whirled round makes much of the last digit
            if (!in) return printf("FAIL: the trace of %s ends early\n", of), false;
            if (miss > 1e-3 * loose || bent > 1e-5 * loose * loose) return printf("FAIL: %s, move %ld, %.3f s: %.6f m off, turn %.8f\n", of, moves, t, miss, bent), false;
            if (loose > 1) wild = std::max(wild, miss); else worst = std::max(worst, miss), turn = std::max(turn, bent);
            ++steps;
            return true;
        };
        const auto t0 = Clock::now();
        const auto timed = [&] { slowest = std::max(slowest, std::chrono::duration<double, std::milli>(Clock::now() - t0).count()); };
        if (what == "plane") {
            Mesh m;
            for (int n = int(num()); n > 0 && std::getline(std::cin, line); --n) {
                std::istringstream t(line);
                V p[3];
                for (V& q : p) t >> q.x >> q.y >> q.z;
                Tri T{p[0], sub(p[1], p[0]), sub(p[2], p[0]), {}, {}, {}};
                const V c = cross(T.e, T.f);
                if (length(c) <= 1e-9) continue;
                T.n = c * (1 / length(c));
                T.lo = {std::min({p[0].x, p[1].x, p[2].x}), std::min({p[0].y, p[1].y, p[2].y}), std::min({p[0].z, p[1].z, p[2].z})};
                T.hi = {std::max({p[0].x, p[1].x, p[2].x}), std::max({p[0].y, p[1].y, p[2].y}), std::max({p[0].z, p[1].z, p[2].z})};
                m.all.push_back(T);
            }
            planes.push_back(m);
        } else if (what == "rig") {
            Rig r;
            r.h = num(), r.ankle = num(), r.ball = vec(), r.hip = vec(), r.thigh = num(), r.calf = num(), r.spine0 = vec(), r.spine1 = vec(), r.spine2 = vec(), r.clav = vec(), r.upper = vec(), r.arm = num(), r.fore = num(), r.fist = num();
            rig = r;
        } else if (what == "tail") {
            const int n = int(num());
            const V lo = vec(), hi = vec();
            long rays = 0;
            if (!tailOf([&](const V& a, const V& b, Hit* h) { ++rays; return planes[n].hit(a, b, h); }, lo, hi, rig, &tail)) return printf("FAIL: no tail on %d\n", n), 1;
            for (const Grip& g : tail.hand) { far(g.p), same(g.q); for (const double c : g.curl) miss = std::max(miss, std::fabs(c - num())); }
            far(tail.o);
            for (const double d : {tail.near_, tail.room, tail.apart, double(tail.under)}) miss = std::max(miss, std::fabs(d - num()));
            if (!check("tail", n)) return 1;
            ++tails;
        } else if (what == "take") {
            tow->begin(rig, tail, from()), ++moves;
        } else if (what == "first") {
            tow->pos = vec(), tow->q = quat(), tow->show(1 / 60.);
            far(tow->sw.hips), theBody(tow->sw.bones);
            if (!check("take", 0)) return 1;
        } else if (what == "tow") {
            const bool spins = num() > 0;
            const double dt = num();
            const V at = vec();
            const Q q = quat();
            const V speed = vec();
            const bool go = num() > 0;
            const double face = num(), yaw = num(), up = num();
            const V goAt = vec();
            tow->sw.flat = num();  // off the street: how flat he still lies, and how fast he is going up with it
            const V drive{0, num(), 0};
            if (spins) tow->sw.spin();
            tow->go = go;
            tow->step(dt, at, q, speed, true, go ? yaw : face, up, goAt, drive);
            timed();
            if (const int ev = int(num()); ev != tow->events) return printf("FAIL: tow, move %ld, %.3f s: events %d, not %d\n", moves, tow->sw.time, tow->events, ev), 1;
            if (num() > 0) far(tow->pos), same(tow->q); else vec(), quat();
            far(tow->sw.hips), theBody(tow->sw.bones);
            if (!check("tow", tow->sw.time)) return 1;
        } else if (what == "act") {
            const int id = int(num());
            act->of(rig), act->begin(id, from()), ++moves;
        } else if (what == "blow") {
            const bool steps_ = num() > 0;
            const double dt = num();
            if (steps_) act->step(dt);
            Grip g[2];
            act->fists(g), act->build(g, dt);
            timed();
            miss = std::max(miss, std::fabs(act->yaw - num()));
            far(act->hips), theBody(act->bones);
            if (!check("blow", act->t)) return 1;
        } else if (what == "lift") {
            const int n = int(num());
            const V lo = vec(), hi = vec();
            const int side = int(num());
            liftOf([&](const V& a, const V& b, Hit* h) { return planes[n].hit(a, b, h); }, lo, hi, side, rig, &spots);
            const auto hands = [&](const Grip (&g)[2]) { for (const Grip& a : g) { far(a.p), same(a.q); for (const double c : a.curl) miss = std::max(miss, std::fabs(c - num())); } };
            hands(spots.top), far(spots.o), miss = std::max(miss, std::fabs(spots.wide - num())), miss = std::max(miss, std::fabs(spots.under - num()));
            if (side) hands(spots.low), miss = std::max(miss, std::fabs(spots.lowY - num()));
            if (!check("where to lift it", n)) return 1;
        } else if (what == "up") {
            const int how = int(num());
            const double base = num();
            const V p = vec();
            const Q q = quat();
            lift->of(rig), lift->take(Lift::How(how), spots, base, p, q, from()), ++moves;
        } else if (what == "hoist") {
            const bool stepped = num() > 0, throws = num() > 0;
            const double yaw = num(), up = num(), dt = num();
            Lift::World e;
            e.at = vec(), e.turn = quat(), e.speed = vec(), e.drive = vec(), e.ground = num() > 0, e.floor = num(), e.faces = num() > 0, e.face = num();
            if (throws) lift->toss(yaw, up);
            if (stepped) lift->step(dt, e);
            const double dt2 = num(), floor = num();
            lift->build(dt2, floor);
            timed();
            if (const int ev = int(num()); stepped && ev != lift->events) return printf("FAIL: lift, move %ld, %.3f s: events %d, not %d\n", moves, lift->time, lift->events, ev), 1;
            far(lift->p), same(lift->q), far(lift->hips), theBody(lift->bones);
            if (!check("lift", lift->time)) return 1;
        } else if (what == "nab") {
            const Nab::How how = Nab::How(int(num()));
            const double t = num();
            nab->begin(rig, rig, how, from()), nab->clock = t, ++moves;
        } else if (what == "step") {
            const bool first = num() > 0, spins = num() > 0, go = num() > 0;
            const double face = num(), yaw = num(), up = num();
            const V goAt = vec();
            nab->now.shoulder = vec(), nab->now.ankle[0] = vec(), nab->now.ankle[1] = vec(), nab->now.wrist[0] = vec(), nab->now.wrist[1] = vec();
            if (num() > 0) nab->now.hips = vec(), readBody(nab->now.bones);
            if (spins) nab->sw.spin();
            nab->go = go;
            if (first) nab->show(1 / 60.);
            else nab->step(1 / 60., true, go ? yaw : face, up, goAt);
            timed();
        } else if (what == "is") {
            far(nab->hips), theBody(*nab->bones);
            const bool r = num() > 0;
            if (r != nab->limp) return printf("FAIL: limp too early or too late\n"), 1;
            if (r) { for (const V& p : nab->man.p) far(p); far(nab->man.hips), theBody(nab->man.bones); for (V& p : nab->man.p) p = vec(); for (V& v : nab->man.v) v = vec(); }  // and on from exactly there
            if (!check("nab", nab->phase == Nab::Phase::Act ? nab->act.t : nab->sw.time, nab->phase == Nab::Phase::Swing ? 5 : 1)) return 1;
        }
    }
    printf("%ld moves, %ld tails and %ld bodies the same: at most %.7f m and %.2g of a turn apart (a limp body being whirled round: %.4f m). A step takes %.2f ms at most\n", moves, tails, steps, worst, turn, wild, slowest);
    return steps > 1000 ? 0 : 1;
}
