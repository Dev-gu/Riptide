// Riptide Motion (1.21.0): grabbing planes in flight (planeride.cpp). rfly.cpp flies you there and shows the body.
#pragma once

#include "kerosene.h"
#include "rride.h"

namespace planeride {
struct Buttons { bool hit = false, jump = false; };  // hit: X is down; jump: jumping off was asked for this frame
// What rfly.cpp shows this frame, in the flight's own space (rflight.h): the bones as seen from the whole body, how that
// is turned, and where the hips are.
struct Show { rflight::Body body; rflight::Q turn; rflight::V hips; };
// What the camera has to know.
struct View {
    Entity plane;
    double yawAlong = 0;        // radians the plane turned this frame: the camera goes along
    double yaw = 0, pitch = 0;  // where it is best seen from, radians
    double back = 4.6;          // m behind you
    bool tumbling = false;      // it falls: the camera follows where it goes, not how it turns
    Vector3 middle{};           // of what falls
    double shake = 0;           // since this frame, 0 to 1.1
};

bool& on();                     // the menu's switch
// X in flight. from, aim: where you look from and to. True: on the way to a plane.
bool lock(const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips);
bool active();                  // on the way to a plane, on it, or jumping off
bool holding();                 // on it
// One frame of it. sim: the flight, kept where you are, and yours again when this returns false. hips: over sim.pos.
bool tick(const Ped& me, double now, float dt, const Buttons& in, rflight::Sim& sim, double hips, Show* show, View* view);
void wrecks(const Ped& me, double now, float dt);  // every frame: burning planes you have left go down
void heat(bool held);           // the laser eyes' own button
bool beams(Vector3* at, Vector3* out);  // your eyes burn: where, and which way the hull faces there
void reset();
void recoverAfterReload();      // the hidden copy an unloaded Riptide left: removed
void labState();
#ifdef KEROSENE_LAB
void labAct(const std::string& what, const std::string& value);
Buttons labButtons();           // what the lab presses
#endif
}  // namespace planeride
