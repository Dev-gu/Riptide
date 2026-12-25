// Hulk Mode on the ground (hulkfight.cpp, 1.26.0): the heavy hits, the finishers, throwing people and cars, and the super jump.
#pragma once
#include "kerosene.h"

#include <string>

namespace hulkfight {
enum Act { Hit, Jump, RagDoll, Crush, Pound, Hurl, Clap, Roar, Count };
struct Options {
    bool on[Count] = {true, true, true, true, true, true, true, true};
    bool cars = true;         // cars too: hits, and Grab & Hurl
    bool ram = true;          // a hit on somebody out of reach is a charge
    bool heads = true;        // the two finishers take the head off
    bool kills = true;        // what he hits doesn't get up again
    bool dents = true, blood = true, shake = true;
    bool landing = true;      // a landing throws everything round him
    bool cracks = true;       // the ground breaks
    int force = 100;          // % of the app's throws
    int jump = 100;           // %: how high, and how far
    int slam = 45;            // m/s straight down
    int radius = 100;         // % of the app's reach for pounds, claps and landings
};
Options& options();
struct In {
    bool pressed[Count] = {};
    bool held = false;        // the hit button is down
    bool blocked = false;     // the menu, typing or Builder Mode has the buttons
    float x = 0, y = 0;       // the way the stick is pushed
};
// Every frame he is the Hulk. stand: how far over the ground the game keeps him, standing.
void tick(const Ped& me, double now, float dt, float stand, const In& in);
bool can(const Ped& me);      // on his feet, with nothing in his hands
bool personNear(const Ped& me);  // somebody he could take hold of: with nobody, the button stays the game's
bool broken();                // his skeleton can't be posed on this game version
bool busy();                  // a move has the body
bool airborne();              // he is in a jump, or falling
void wave(const Ped& me, const char* what, float reach, float strong, bool onlyAhead, bool big, bool voice = false);  // everything round him is thrown
void reset();
std::string last();
void labMove(const std::string& name);
void labState();
}  // namespace hulkfight
