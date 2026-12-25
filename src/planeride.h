// Riptide Motion (1.21.0): grabbing planes in flight (planeride.cpp). rfly.cpp flies you there and shows the body.
#pragma once

#include "kerosene.h"
#include "rride.h"

namespace planeride {
// hit: X is down; jump: jumping off was asked for this frame; x, y: X or Y went down this frame; hold: Y is down; up: so is Up.
struct Buttons { bool hit = false, jump = false, x = false, y = false, hold = false, up = false; };
enum class Button { X, Y, A, B, HoldB };  // HoldB: B kept down at somebody (B alone is the hammer, for vehicles)
// What rfly.cpp shows this frame, in the flight's own space (rflight.h): the bones as seen from the whole body, how that
// is turned, and where the hips are.
struct Show { rflight::Body body; rflight::Q turn; rflight::V hips; };
// What the camera has to know.
struct View {
    Entity plane;
    double yawAlong = 0;        // radians the plane turned this frame: the camera goes along
    double back = 4.6;          // m behind you
    bool tumbling = false;      // it falls: the camera follows where it goes, not how it turns
    Vector3 middle{};           // of what falls
    double shake = 0;           // since this frame, 0 to 1.1
    bool clear = false;         // vehicles don't push the camera closer: he swings one round
};

bool& on();                     // the menu's switch
// X in flight. from, aim: where you look from and to. True: on the way to a plane.
bool lock(const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips);
bool active();                  // on the way to a plane, on it, or jumping off
bool holding();                 // on it
// What you do from the air besides riding (1.23.0, airmoves.inc). Grabbed by the end or the feet, swung and thrown; swatted;
// burst through; hammered down.
bool& people();                 // the menu's switches: people, and what Y, A and B do to vehicles
bool& moves();
// A button in flight. True: on the way to somebody or something. X only answers for people: a vehicle is lock()'s.
bool start(Button b, const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips);
// Flying free: the ring round what the next press would take, all the time. shown: false keeps the choice without a ring.
void seek(const Ped& me, Vector3 from, Vector3 aim, bool shown);
bool personAhead();             // what the ring is on is somebody (and what X, Y and a held B do to people is on)
bool& ringOn();                 // the menu's switch
void reach(double speed, bool again);  // before start() and lock(): how fast he flies (m/s): what is fast looks further ahead. again: the same press, tried once more
bool airborne();                // at one of those
bool ending();  // its blow is done, it only plays out
bool holdsForThrow(Entity* what);  // something in his hands: the lock shows what it would be thrown at
void look(Vector3 from, Vector3 dir, rflight::V drive);  // every frame: the camera, and where the stick wants to go (0 to 1, the flight's space)
// One frame of it. sim: the flight, kept where you are, and yours again when this returns false. hips: over sim.pos.
bool tick(const Ped& me, double now, float dt, const Buttons& in, rflight::Sim& sim, double hips, Show* show, View* view);
void wrecks(const Ped& me, double now, float dt);  // every frame: burning planes you have left go down
bool away(double now);  // the game's eye is on something you threw far off: rays find no ground under you meanwhile
void heat(bool held);           // the laser eyes' own button
bool beams(Vector3* at, Vector3* out);  // your eyes burn: where, and which way the hull faces there
void reset();
void forget();                      // and what still falls is the game's from here on
void recoverAfterReload();      // the hidden copy an unloaded Riptide left: removed
void labState();
#ifdef KEROSENE_LAB
void labAct(const std::string& what, const std::string& value);
Buttons labButtons();           // what the lab presses
int labStart();                 // 3: A, 4: B
#endif
}  // namespace planeride
