// The Hulk's super jump over real ground (src/rhulk.h, Jump): the body leaves and lands on time and in one piece, on the flat,
// uphill, off a roof, into a wall, slammed down from the top, and out of a plain fall.
//   cl /std:c++20 /O2 /EHsc /Isrc tests/rhulk_jump_test.cpp
#include "rhulk.h"

#include <cstdio>
using namespace rhulk;

int fails = 0;
void check(bool ok, const char* what, const char* where, double v) {
    if (!ok) ++fails, printf("FAIL: %s, %s: %.3f\n", where, what, v);
}
struct Case { const char* name; int move; double floor, from, power, wall, slam, fall; };  // floor: how much lower it is from `from` m on

int main() {
    const Case all[] = {{"flat", h_leap, 0, 0, 1, 1e9, 0, 0}, {"standing", h_hop, 0, 0, 1, 1e9, 0, 0}, {"uphill", h_leap, -14, 40, 1, 1e9, 0, 0}, {"off a roof", h_leap, 60, 20, 1, 1e9, 0, 0},
                        {"small", h_hop, 0, 0, .5, 1e9, 0, 0}, {"huge", h_leap, 0, 0, 3, 1e9, 0, 0}, {"into a wall", h_leap, 0, 0, 1, 50, 0, 0}, {"slammed", h_leap, 0, 0, 1, 1e9, 1.9, 0}, {"a fall", h_hop, 30, -1, 1, 1e9, 0, 1}};
    for (const double fps : {30., 60., 144.})
        for (const Case& c : all) {
            Brute f;
            rfight::Rig r = rfight::kStandIn;
            f.reset(r, {3, 0, 5}, .7);
            const V from = f.hips, way = f.ahead();
            f.begin(c.move, nullptr, .7);
            Jump j;
            const double dt = 1 / fps;
            double floor = 0, top = 0, jumpy = 0, sunk = 0, slid = 0, landAt = 0, t = 0, far = 0;
            bool was = false, landed = false;
            V feet[2], last = f.hips;
            if (c.fall) f.hips.y += c.floor, floor = c.floor, j.fall(f, {4, -9, 0});
            while (!f.done && t < 40) {
                t += dt;
                const Arc& a = f.move()->arc;
                if (!was && !j.on && !landed && f.t >= a.t0 - 1e-9) j.begin(f, c.power);
                bool down = false;
                if (j.on) {
                    if (dot(sub(j.p, from), way) > c.wall) j.stopped();
                    if (c.slam && j.up > c.slam && !j.slam) j.down(45);
                    if (!c.fall) {
                        const V land = j.at(j.until(f));
                        const double is = dot(sub(land, from), way) > c.from ? c.floor : 0;
                        if (std::fabs(is - floor) > .01) j.ground(f, is - floor), floor = is, last.y = f.hips.y;
                    }
                    if (!landed) last = f.hips;
                    down = j.fly(f, dt);
                    was = true;
                }
                const V before = f.hips;
                f.step(dt);
                if (down) f.flown = false, landed = true, landAt = t;
                const double most = std::max(9., length(j.v)) * dt * 1.6 + .02;
                if (getenv("SEE") && c.fall && fps == 60 && was && length(sub(f.hips, before)) > most) printf("t %.3f move %.3f: %.3f %.3f %.3f\n", t, f.t, f.hips.x - before.x, f.hips.y - before.y, f.hips.z - before.z);
                if (was) jumpy = std::max(jumpy, length(sub(f.hips, before)) - most);
                top = std::max(top, f.hips.y - (floor - 0)), far = dot(sub(f.hips, from), way);
                sunk = std::min(sunk, std::min(f.feet[0].p.y, f.feet[1].p.y));
                if (landed && t > landAt + .15)
                    for (int s = 0; s < 2; ++s) {
                        if (f.feet[s].on && length(feet[s]) > 0) slid = std::max(slid, std::hypot(f.feet[s].p.x - feet[s].x, f.feet[s].p.z - feet[s].z));
                        feet[s] = f.feet[s].on ? f.feet[s].p : V{};
                    }
                if (!std::isfinite(f.hips.x + f.hips.y + f.body.head.w)) { check(false, "not a number", c.name, t); break; }
                if (landed && t > landAt + .3) for (int s = 0; s < 2; ++s) {
                    const double l = std::hypot(f.feet[s].p.x - f.hips.x, f.feet[s].p.z - f.hips.z);
                    check(l < 1.3, "a foot left behind", c.name, l);
                    if (l >= 1.3) return 1;
                }
            }
            check(landed && f.done, "never finished", c.name, t);
            check(jumpy <= 0, "the hips jump (m)", c.name, jumpy);
            check(sunk > -.02, "a foot in the ground", c.name, sunk);
            check(slid < .02, "a planted foot slides", c.name, slid);
            if (fps == 60) printf("%-12s %5.1f m far, %5.1f m over where he lands, down after %.2f s, done after %.2f s\n", c.name, far, top, landAt, t);
        }
    printf(fails ? "%d failed\n" : "all fine\n", fails);
    return fails != 0;
}
