#pragma once
// How fast the laser eyes finish a vehicle (hero.cpp). Plain numbers, no game calls: tests/laser_heat_test.cpp.
#include <algorithm>

namespace laserheat {
enum class Kind { Car, Aircraft, Big };
// Seconds in the beams until it blows up, at `power` % Laser Damage; 0 % never does.
inline double secondsFor(Kind k, int power) {
    if (power <= 0) return -1;
    return (k == Kind::Big ? .60 : k == Kind::Aircraft ? .50 : .35) * 100. / power;
}
// How far along it is, 0 to 1. The beams may slip off for up to a second; that time itself counts for no more than a frame.
struct Heat {
    double spent = 0, last = -10;
    void restart() { spent = 0, last = -10; }
    double add(double now, double needs) {
        if (now < last || now - last > 1.) spent = 0;
        else spent += std::min(.06, now - last);
        last = now;
        return needs > 0 ? std::min(1., spent / needs) : 0.;
    }
};
// The most health left at that point. Health runs from 0 to 1 in this game; the engine only knows whole, damaged and out: .9 makes
// it damaged from the first moment, and .6 or less would put it out, which ends the vehicle before it blows up.
inline float bodyLeft(double k) { return float(1. - .94 * k); }
inline float engineLeft(double k) { return k > 0 ? .9f : 1.f; }
}  // namespace laserheat
