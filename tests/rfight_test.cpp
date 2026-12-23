// The game's fighting engine (src/rfight.h) against the app's (fight.js), body for body:
//   g++ -std=c++20 -O2 -Isrc tests/rfight_test.cpp -o rfight_test && node tools/fight_trace.mjs <builds/3> | ./rfight_test
#include "rfight.h"

#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

int main() {
    using namespace rfight;
    Fighter f;
    std::string line, what;
    long steps = 0;
    double worst = 0, turn = 0, slide = 0;
    int move = 0;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        in >> what;
        const auto num = [&] { double d = 0; in >> d; return d; };
        const auto vec = [&] { V p; in >> p.x >> p.y >> p.z; return p; };
        if (what == "new") {
            Rig r;
            r.h = num(), r.ankle = num(), r.ball = vec(), r.hip = vec(), r.thigh = num(), r.calf = num(), r.spine0 = vec(), r.spine1 = vec(), r.spine2 = vec(), r.clav = vec(), r.upper = vec(), r.arm = num(), r.fore = num(), r.fist = num();
            f = Fighter();
            f.reset(r);
        } else if (what == "move") {
            move = int(num());
            const bool has = num() > 0;
            V t;
            t.x = num(), t.z = num();
            const double yaw = num(), high = num();
            f.begin(move, has ? &t : nullptr, yaw, high);
        } else if (what == "step") {
            const double dt = num();
            const bool moved = num() > 0;
            V t;
            t.x = num(), t.z = num();
            if (moved) f.follow(t, f.high);
            f.feet[0].g = num();
            const Foot was[2] = {f.feet[0], f.feet[1]};
            f.step(dt);
            for (int s = 0; s < 2; ++s) if (was[s].on && f.feet[s].on && f.landed) slide = std::max(slide, std::hypot(f.feet[s].p.x - was[s].p.x, f.feet[s].p.z - was[s].p.z));
            const bool landed = num() > 0, done = num() > 0;
            double off = landed != f.landed || done != f.done ? 1 : 0;
            const auto far = [&](const V& a) { const V b = vec(); off = std::max(off, length(sub(a, b))); };
            const auto same = [&](const Q& a) { Q b; in >> b.x >> b.y >> b.z >> b.w; turn = std::max(turn, 1 - std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w)); };
            far(f.hips);
            off = std::max(off, std::fabs(f.miss - num()));
            for (const Q* q : {&f.body.pelvis, &f.body.spine[0], &f.body.spine[1], &f.body.spine[2], &f.body.neck, &f.body.head}) same(*q);
            for (const rflight::Side& s : f.body.side) for (const Q* q : {&s.clavicle, &s.upperArm, &s.forearm, &s.hand, &s.thigh, &s.calf, &s.foot, &s.toe}) same(*q);
            for (int s = 0; s < 2; ++s) same(f.body.side[s].fingers[1]), same(f.body.side[s].thumb[2]), far(f.feet[s].p), far(f.hand(s));
            if (off > 1e-5 || turn > 1e-9) { printf("FAIL: %s at %.3f s: %.6f m off, turn %.9f\n", kMove[move].name, f.t, off, turn); return 1; }
            worst = std::max(worst, off), ++steps;
        }
    }
    printf("%ld bodies the same: at most %.9f m and %.2g of a turn apart; planted feet moved %.6f m at most\n", steps, worst, turn, slide);
    return steps > 1000 ? 0 : 1;
}
