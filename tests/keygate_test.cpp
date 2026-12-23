// The buttons' gate (src/keygate.h): RB + d-pad left in every order, tapped and held, opening and closing the menu, never flies.
//   g++ -std=c++17 -O2 -Isrc tests/keygate_test.cpp -o keygate_test && ./keygate_test
#include "keygate.h"
#include <algorithm>
#include <cstdio>

int main() {
    int bad = 0, n = 0;
    const auto run = [](double fps, double a0, double a1, double b0, double b1, double menu, bool partnered) {
        // a: the button; b: the shortcut's other one; menu: both down opens the menu for this long (<0: no menu)
        keygate::Gate g;
        double bAt = -9, openUntil = -1; bool was = false, wasBoth = false; int edges = 0;
        for (double t = 0; t < 3; t += 1 / fps) {
            const bool a = t >= a0 && t < a1, b = t >= b0 && t < b1;
            if (b) bAt = t;
            if (a && b && !wasBoth && menu >= 0) openUntil = t + menu;
            wasBoth = a && b;
            const bool on = g.step(a, partnered, bAt, t < openUntil, t);
            edges += on && !was, was = on;
        }
        return edges;
    };
    for (double fps : {20., 30., 60., 144.})
        for (double menu : {-1., 0., .3, 1.})
            for (double gap = -.19; gap < .11; gap += .01)          // b before a (minus), or after
                for (double ha : {.03, .08, .2, .6}) for (double hb : {.03, .08, .2, .6}) {
                    const double a0 = 1, b0 = 1 + gap;
                    if (b0 >= a0 + ha) continue;                     // a was let go before b came: a tap of its own
                    if (gap < 0 && b0 + hb + 1 / fps + .19 < a0) continue;
                    if (hb < 1.01 / fps || ha < 1.01 / fps) continue;
                    ++n; if (run(fps, a0, a0 + ha, b0, b0 + hb, menu, true)) ++bad;
                }
    printf("%d shortcuts in every order, %d of them flew\n", n, bad);
    int lost = 0, m = 0;
    for (double fps : {20., 30., 60., 144.}) for (double h : {.06, .1, .12, .13, .3, 1.}) for (bool p : {true, false}) ++m, lost += run(fps, 1, 1 + h, 9, 9, -1, p) != 1;
    printf("%d presses of the button alone, %d didn't count exactly once\n", m, lost);
    keygate::Gate g; int held = 0;  // held through the menu closing: nothing until it is let go and pressed again
    for (double t = 0; t < 2; t += .01) held += g.step(t > .2 && t < 1.5, false, -9, t < 1, t);
    const bool again = (g.step(false, false, -9, false, 2.1), g.step(true, false, -9, false, 2.2));
    printf("held as the menu closed: %d frames counted; pressed again: %d\n", held, again);
    const bool ok = n > 1000 && !bad && !lost && !held && again;
    puts(ok ? "OK" : "FAILED");
    return !ok;
}
