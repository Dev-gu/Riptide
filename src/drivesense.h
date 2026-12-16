// Riptide - what Auto Drive knows about the road and the traffic round the car (drivesense.cpp).
#pragma once
#include "kerosene.h"

namespace dsense {
// ---- flat maths (the planner works in x, y) ----
struct V2 { float x = 0, y = 0; };
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, float k) { return {a.x * k, a.y * k}; }
inline float dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline float cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }  // > 0: b is to the left of a
inline float len(V2 a) { return std::sqrt(dot(a, a)); }
inline V2 unit(V2 a) { const float l = len(a); return l > 1e-4f ? a * (1.f / l) : V2{0, 1}; }
inline V2 flat(Vector3 v) { return {v.x, v.y}; }

struct Car {
    Vehicle e;
    Vector3 pos{}, vel{};
    V2 fwd{0, 1};
    float halfL = 2.4f, halfW = 1.0f;
    double since = 0;     // first noticed
    double seen = 0;      // when a nearby list last had it
    bool touching = false;
    double touchedAt = -100;
};
struct Self { Vehicle e; Vector3 pos{}, vel{}; V2 fwd{0, 1}; float halfL = 2.4f, halfW = 1.0f, speed = 0; };

void begin(const Vehicle& mine);           // start tracking for this vehicle
void end();
void update(double now);                   // every frame while driving
const Self& self();
const std::vector<Car>& cars();
struct Walker { Ped e; Vector3 pos{}, vel{}; };
const std::vector<Walker>& walkers();      // people on foot
bool spotted(const Vehicle& e, double now);  // a vehicle seen some other way (a ray): true if it was new
int contacts();                            // vehicles hit since begin()
float reach();                             // the furthest car seen last time, in metres

// One piece of road, as it runs in your direction.
struct Edge { Vector3 a{}, b{}; int ahead = 0, against = 0; };  // lanes with you and against you
bool closestRoad(Vector3 at, Edge* out);   // as the game stores it (a -> b)
std::string summary();
}  // namespace dsense
