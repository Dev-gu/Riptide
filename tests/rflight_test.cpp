// Riptide Flight is the same in the game as in the desktop app: tools/rflight_trace.mjs flies every move of the app in
// its own code and writes the numbers, this flies them in rflight.h and compares (see that file for how to run it).
#include "../src/rflight.h"
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace rflight;
int main() {
    char word[64], id[64];
    double worst[4] = {}, d[256];
    long frames = 0;
    int moves = 0, hits = 0;
    Sim s;
    auto num = [](int n, double* o) { for (int i = 0; i < n; ++i) if (scanf("%lf", o + i) != 1) exit(3); };
    while (scanf("%63s", word) == 1) {
        if (std::string(word) == "move") {  // id, air, start boost, tune
            if (scanf("%63s", id) != 1) return 3;
            num(9, d);
            s = Sim();
            s.pos.y = d[0], s.ground = d[0] == 0;
            if (d[1] > 0) s.vel = {0, 0, 48};
            s.fl.tune.snap = d[2], s.fl.tune.loose = d[3], s.fl.tune.hover = d[4], s.fl.tune.wind = d[5], s.fl.tune.lean = d[6], s.fl.tune.boost = int(d[7]), s.fl.tune.arms = d[8];
            if (!s.ground) s.settle(d[1]);
            ++moves;
        } else {  // step: dt f s u boost turn pitch jump drop land steer face floor, then what the app got
            num(13, d);
            Pilot p;
            p.f = d[1], p.s = d[2], p.u = d[3], p.boost = int(d[4]), p.turn = d[5], p.pitch = d[6], p.jump = d[7] != 0, p.drop = d[8] != 0, p.land = d[9] != 0, p.steer = d[10] != 0, p.face = d[11];
            s.floor = d[12];
            s.step(d[0], p);
            double m[12];
            num(12, m);  // pos, vel, yaw, tilt, bank, bob, impact, ground
            const double me[12] = {s.pos.x, s.pos.y, s.pos.z, s.vel.x, s.vel.y, s.vel.z, s.yaw, s.fl.tilt, s.fl.bank, s.fl.bob, s.impact + (s.slam ? 1000 : 0), s.ground ? 1. : 0.};
            for (int i = 0; i < 12; ++i) worst[i < 7 ? 0 : 1] = std::max(worst[i < 7 ? 0 : 1], std::fabs(m[i] - me[i]));
            hits += s.impact > 0;
            double j[kJoints];
            num(kJoints, j);
            for (int i = 0; i < kJoints; ++i) worst[2] = std::max(worst[2], std::fabs(j[i] - s.fl.x[i]));
            Body b;
            solve(s.fl.x, b);
            Q q[34] = {b.pelvis, b.spine[0], b.spine[1], b.spine[2], b.neck, b.head};
            int n = 6;
            for (const Side& a : b.side) {
                for (const Q& k : {a.clavicle, a.upperArm, a.forearm, a.hand, a.thigh, a.calf, a.foot, a.toe}) q[n++] = k;
                for (const Q& k : a.fingers) q[n++] = k;
                for (const Q& k : a.thumb) q[n++] = k;
            }
            for (int i = 0; i < n; ++i) {
                double t[4];
                num(4, t);
                const double c = std::fabs(t[0] * q[i].x + t[1] * q[i].y + t[2] * q[i].z + t[3] * q[i].w);
                worst[3] = std::max(worst[3], 2 * std::acos(std::min(1., c)) / kD);
            }
            ++frames;
        }
    }
    printf("%d moves, %ld frames, %d take-offs and landings. Biggest differences: movement %.2g m, lean %.2g deg, joints %.2g deg, bones %.2g deg\n",
           moves, frames, hits, worst[0], worst[1], worst[2], worst[3]);
    return moves && worst[0] < 1e-3 && worst[1] < 1e-3 && worst[2] < 1e-3 && worst[3] < 1e-2 ? 0 : 1;
}
