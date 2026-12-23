// Hanging on to a plane in the game (src/rride.h) against the app's (ride.js), hold for hold and body for body:
//   g++ -std=c++20 -O2 -Isrc tests/rride_test.cpp -o rride_test && node tools/ride_trace.mjs <builds/3> | ./rride_test
#include "rride.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

using namespace rride;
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
    std::unique_ptr<Holds> hold[64];
    auto he = std::make_unique<Rider>();
    std::string line, what, name;
    long steps = 0, found = 0;
    double worst = 0, turn = 0, slowest = 0, finding = 0;
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        in >> what;
        const auto num = [&] { double d = 0; in >> d; return d; };
        const auto vec = [&] { V p; in >> p.x >> p.y >> p.z; return p; };
        double off = 0;
        const auto far = [&](const V& a) { const V b = vec(); off = std::max(off, length(sub(a, b))); };
        const auto near_ = [&](double a) { off = std::max(off, std::fabs(a - num())); };
        if (what == "rig") {
            Rig r;
            r.h = num(), r.ankle = num(), r.ball = vec(), r.hip = vec(), r.thigh = num(), r.calf = num(), r.spine0 = vec(), r.spine1 = vec(), r.spine2 = vec(), r.clav = vec(), r.upper = vec(), r.arm = num(), r.fore = num(), r.fist = num();
            rig = r;
        } else if (what == "plane") {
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
        } else if (what == "holds") {
            const int n = int(num());
            const V eye = vec();
            const double side = num(), k = num();
            const bool top = num() > 0;
            auto& h = hold[n * 2 + (side < 0)];
            h = std::make_unique<Holds>();
            const auto t = Clock::now();
            const bool ok = holds([&](const V& a, const V& b, Hit* q) { return planes[n].hit(a, b, q); }, eye, side, k, top, h.get());
            finding = std::max(finding, ms(t));
            for (const V* v : {&h->o, &h->x, &h->y, &h->z, &h->rest}) far(*v);
            near_(h->big);
            for (int s = 0; s < 2; ++s) far(h->hand[s].p), far(h->hand[s].n), far(h->foot[s].p), far(h->foot[s].n), far(h->foot[s].t), near_(h->foot[s].lift);
            for (const Hit& q : h->hit) far(q.p), far(q.n);
            far(h->eye.p);
            ++found;
            if (!ok || off > 1e-6) { if (!ok || off > 1e-6) printf("holds: plane %d side %.0f k %.3f: ok %d, %.6f off\n", n, side, k, ok, off); if (off > 1) return 1; }
        } else if (what == "grab") {
            const int n = int(num()), side = int(num());
            const V p = vec(), v = vec();
            Q q;
            in >> q.x >> q.y >> q.z >> q.w;
            double x[kJoints], s[kJoints];
            for (double& d : x) d = num();
            for (double& d : s) d = num();
            he->grab(rig, *hold[n * 2 + (side < 0)], p, v, q, x, s);
        } else if (what == "strike") he->strike(int(num()));
        else if (what == "lasers") he->lasers(num() > 0);
        else if (what == "explode") he->explode();
        else if (what == "leap") he->leap();
        else if (what == "ride") in >> name;
        else if (what == "step") {
            const double dt = num();
            Air e;
            e.acc = vec(), e.wind = num(), e.aims = num() > 0, e.aim = vec();
            const auto t = Clock::now();
            he->step(dt, e);
            slowest = std::max(slowest, ms(t));
            const int ev = int(num());
            if (ev != he->events) printf("%s %.2f: events %d, not %d\n", name.c_str(), he->time, he->events, ev), off = 1;
            const auto same = [&](const Q& a) { Q b; in >> b.x >> b.y >> b.z >> b.w; turn = std::max(turn, 1 - std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w)); };
            far(he->hips), near_(he->miss), near_(he->gap);
            for (const Q* q : {&he->body.pelvis, &he->body.spine[0], &he->body.spine[1], &he->body.spine[2], &he->body.neck, &he->body.head}) same(*q);
            for (const rflight::Side& s : he->body.side) for (const Q* q : {&s.clavicle, &s.upperArm, &s.forearm, &s.hand, &s.thigh, &s.calf, &s.foot, &s.toe}) same(*q);
            for (const rflight::Side& s : he->body.side) same(s.fingers[1]), same(s.thumb[2]);
            if (off > 1e-3 || turn > 1e-4) { printf("FAIL: %s after %.3f s (%ld bodies): %.6f m off, turn %.6f\n", name.c_str(), he->time, steps, off, turn); return 1; }
            worst = std::max(worst, off), ++steps;
        }
    }
    printf("%ld holds and %ld bodies the same: at most %.7f m and %.2g of a turn apart. A body takes %.2f ms at most, a hold %.0f ms\n", found, steps, worst, turn, slowest, finding);
    return steps > 1000 ? 0 : 1;
}
