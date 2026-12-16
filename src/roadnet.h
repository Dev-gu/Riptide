// Riptide - the road network round you and a route through it, for Auto Drive (roadnet.cpp).
#pragma once
#include "drivesense.h"

namespace roadnet {
using dsense::V2;

struct Road {            // one piece of road between two junction or bend points
    int a = -1, b = -1;
    int ahead = 0;       // lanes a -> b
    int against = 0;     // lanes b -> a
    float len = 0;
};
// A road taken in one direction: road * 2, + 1 when driven b -> a.
using Leg = int;

const Vector3& nodeAt(int node);
int from(Leg l);
int to(Leg l);
int lanes(Leg l);        // in the direction it's taken
int oncoming(Leg l);
float length(Leg l);
V2 dir(Leg l);

Leg legAt(Vector3 at, V2 heading, float* side = nullptr);  // the road you're on, the way you're facing (-1: none)
const std::vector<int>& roadsAt(int node);                 // every road meeting there (looked up the first time)
bool crossing(int node);                                   // three or more roads of a street junction (not a motorway fork)
Leg straightOn(Leg l);                                     // the road that carries on from this one (-1: it ends)

// Finds a route a little at a time: call step() every frame until it says it's done.
class Search {
public:
    void begin(Leg start, Vector3 goal, bool hurry);
    bool running() const { return running_; }
    bool step(double budgetMs);                            // true when finished (found or not)
    bool reached() const { return reached_; }              // false: the route goes to the nearest point it could find
    const std::vector<Leg>& route() const { return route_; }
private:
    struct State { float g = 0; Leg prev = -1; bool closed = false; };
    void finish(Leg end, bool reached);
    std::unordered_map<int, State> seen_;
    std::vector<std::pair<float, Leg>> open_;
    std::vector<Leg> route_;
    Vector3 goal_{};
    Leg best_ = -1;
    float bestH_ = 0, top_ = 30;
    int asked_ = 0;
    bool running_ = false, reached_ = false, hurry_ = false;
};
void avoid(Leg l, double until);                           // routes keep off this road until then
std::string summary();
}  // namespace roadnet
