#include "../src/laserheat.h"
#include <cmath>
#include <cstdio>
using namespace laserheat;
static int bad = 0;
#define OK(x) do { if (!(x)) ++bad, std::printf("line %d: %s\n", __LINE__, #x); } while (0)
static double boom(Kind k, int power, double dt, double* smoke = nullptr) {
    Heat h;
    for (int i = 0; i * dt < 10; ++i) {
        const double f = h.add(5 + i * dt, secondsFor(k, power));
        if (smoke && *smoke < 0 && engineLeft(f) < 1) *smoke = i * dt;
        if (f >= 1) return i * dt;
    }
    return -1;
}
int main() {
    for (double fps : {20., 30., 60., 144.}) {
        const double dt = 1 / fps;
        const struct { Kind k; double s; } all[] = {{Kind::Car, .35}, {Kind::Aircraft, .5}, {Kind::Big, .6}};
        for (auto& a : all) {
            double smoke = -1;
            const double t = boom(a.k, 100, dt, &smoke);
            OK(t >= a.s - 1e-6 && t <= a.s + dt + 1e-6);
            OK(smoke >= 0 && smoke <= .1 + 1e-6);
            OK(std::fabs(boom(a.k, 200, dt) - a.s / 2) <= dt + 1e-6);
            OK(std::fabs(boom(a.k, 50, dt) - a.s * 2) <= dt + 1e-6);
            OK(boom(a.k, 0, dt) < 0);
        }
    }
    Heat h;  // slipping off for half a second neither starts it again nor finishes it
    const double need = secondsFor(Kind::Car, 100);
    for (int i = 0; i <= 10; ++i) h.add(i / 60., need);
    const double before = h.spent;
    OK(h.add(10 / 60. + .5, need) < 1);
    OK(h.spent > before && h.spent <= before + .0601);
    h.add(h.last + 1.5, need);
    OK(h.spent == 0);
    OK(std::fabs(bodyLeft(1) - .06f) < 1e-5 && bodyLeft(0) == 1 && engineLeft(0) == 1);
    for (int i = 1; i <= 100; ++i) OK(engineLeft(i / 100.) > .6f && engineLeft(i / 100.) < 1);  // damaged, never out
    std::printf(bad ? "laser heat: %d FAILED\n" : "laser heat: ok\n", bad);
    return bad != 0;
}
