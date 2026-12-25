// The game's Hulk (src/rhulk.h) against the app's (hulk.js), body for body:
//   g++ -std=c++20 -O2 -Isrc tests/rhulk_test.cpp -o rhulk_test && node tools/hulk_trace.mjs <builds/N> | ./rhulk_test
#include "rhulk.h"

#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

int main() {
    using namespace rhulk;
    Brute f;
    Grip g;
    Rig theirs;
    std::string line, what;
    long steps = 0, held = 0, men = 0, cars = 0;
    double worst = 0, turn = 0, man = 0;
    int move = 0;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        in >> what;
        const auto num = [&] { double d = 0; in >> d; return d; };
        const auto vec = [&] { V p; in >> p.x >> p.y >> p.z; return p; };
        const auto quat = [&] { Q b; in >> b.x >> b.y >> b.z >> b.w; return b; };
        const auto rig = [&] {
            Rig r;
            r.h = num(), r.ankle = num(), r.ball = vec(), r.hip = vec(), r.thigh = num(), r.calf = num(), r.spine0 = vec(), r.spine1 = vec(), r.spine2 = vec(), r.clav = vec(), r.upper = vec(), r.arm = num(), r.fore = num(), r.fist = num();
            return r;
        };
        double off = 0, spun = 0;
        const auto far = [&](const V& a) { off = std::max(off, length(sub(a, vec()))); };
        const auto same = [&](const Q& a) { const Q b = quat(); spun = std::max(spun, 1 - std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w)); };
        const auto whole = [&] {
            far(f.hips);
            for (const Q* q : {&f.body.pelvis, &f.body.spine[0], &f.body.spine[1], &f.body.spine[2], &f.body.neck, &f.body.head}) same(*q);
            for (const rflight::Side& s : f.body.side) for (const Q* q : {&s.clavicle, &s.upperArm, &s.forearm, &s.hand, &s.thigh, &s.calf, &s.foot, &s.toe}) same(*q);
            for (int s = 0; s < 2; ++s) same(f.body.side[s].fingers[1]), same(f.body.side[s].thumb[2]);
            far(f.feet[0].p), far(f.feet[1].p), far(f.hand(0)), far(f.hand(1));
        };
        if (what == "new") f = Brute(), f.reset(rig()), g = Grip{};
        else if (what == "theirs") theirs = rig();
        else if (what == "move") {
            move = int(num());
            const bool has = num() > 0;
            V t;
            t.x = num(), t.z = num();
            const double yaw = num(), high = num();
            f.begin(move, has ? &t : nullptr, yaw, high);
        } else if (what == "step") {
            f.step(num());
            const bool landed = num() > 0, done = num() > 0;
            if (landed != f.landed || done != f.done) off = 1;
            whole(), ++steps;
        } else if (what == "grip") { const int m = int(num()); g.begin(m, num() > 0); }
        else if (what == "hold") {
            const double dt = num();
            for (V& p : g.they) p = vec();
            if (!g.has) g.carAt = vec(), g.carTurn = quat();
            g.before(f, dt, &theirs), f.step(dt), g.after(f, dt);
        } else if (what == "held") whole(), ++held;
        else if (what == "car") far(g.carAt), same(g.carTurn), cars += g.has;
        else if (what == "man") {
            if (!g.has) continue;
            // slammed into the ground, or thrown, a limp body makes more and more of the last decimal: only until then
            if (f.t > (move == h_thrash ? kSlams[0] : move == h_squeeze ? kShut : 1.2)) continue;
            far(g.man.hips);
            for (const V& p : g.man.p) far(p);
            man = std::max(man, off), ++men;
            if (off < .001) off = 0;
        }
        if (off > 1e-5 || spun > 1e-9) { printf("FAIL: %s, %s at %.3f s: %.6f m off, turn %.9f (after %ld bodies, %ld held)\n", what.c_str(), kHulk[move].name, f.t, off, spun, steps, held); return 1; }
        worst = std::max(worst, off), turn = std::max(turn, spun);
    }
    printf("%ld bodies the same, %ld with somebody or a car in his hands (%ld limp bodies, %ld cars): at most %.9f m (a limp body %.6f m) and %.2g of a turn apart\n", steps, held, men, cars, worst, man, turn);
    return steps > 1000 && men > 250 && cars > 30 ? 0 : 1;
}
