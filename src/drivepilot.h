// Riptide - Auto Drive's own driver (drivepilot.cpp): plans a path in its lane, round traffic, and follows it.
#pragma once
#include "roadnet.h"

namespace dpilot {
struct Manner {
    float side = 6.f;        // m/s2 it corners and changes lanes with
    float bend = 8.f;        // and takes bends with
    float push = 4.5f;       // accelerates
    float brake = 6.f;       // brakes when there's time
    float gap = 0.5f;        // seconds kept to the car in front
    float past = 20.f;       // m/s faster than the traffic it passes close by
    float room = 0.45f;      // metres kept beside other vehicles
    float crossing = 60.f;   // km/h at most over a street crossing
    bool squeeze = true;     // between lanes too
    bool oncoming = false;   // the other side of the road when it's clear
};
void begin(const Vehicle& v, const Manner& m, Vector3 goal, bool wander);
void end();
void set(const Manner& m, float speed);     // m/s; any time
enum class Step { Driving, Arrived, Lost, Stuck };
Step update(double now, float dt);          // every frame, after dsense::update
bool guard(const Vehicle& v, float dt);     // with the game's AI driving: brakes when it's about to hit a car (true: braking)
bool putBack();                             // out of a spot it can't drive out of: onto the road nearby
void contact();                             // it touched something: what it knew about it, to the log
std::string state();
}  // namespace dpilot
