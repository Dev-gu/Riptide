// Whoever you hold in flight, posed like you are (flightpose.cpp has the words). Not for victimpose.cpp itself.
#pragma once
#include "kerosene.h"
#include "rflight.h"
namespace rfight { struct Rig; }
namespace victimpose {
struct Fit { float low = -0.95f, hipHeight = 0.95f; Vector3 hips{}; };
bool show(const Ped& me, const rflight::Body& body, double tilt, double bank, float master, Fit* fit);
bool rig(const Ped& me, rfight::Rig* out);
void carry(double tilt, double bank, float up);
void turnRound();
void wind(bool on, Vector3 v);
void end();
bool running();
std::string state();
}  // namespace victimpose
