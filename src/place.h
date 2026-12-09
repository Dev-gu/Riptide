// Riptide - placement adjustments shared by the spawners' live previews and Builder Mode: where a thing goes
// relative to the spot it would land on (left / right, forward / back, up / down) and how it's turned (turn,
// tilt, roll, flipped). Each spawner keeps its own (peds turn only; vehicles turn and flip; objects every way).
#pragma once
#include "kerosene.h"

namespace place {

enum Allow : unsigned { kMove = 1, kTurn = 2, kTilt = 4, kFlip = 8, kAll = 15 };

struct Adjust {
    float right = 0.f, fwd = 0.f, up = 0.f;  // metres, in the frame of the base heading
    int turn = 0, tilt = 0, roll = 0;        // degrees
    bool any() const { return right != 0.f || fwd != 0.f || up != 0.f || turn || tilt || roll; }
    void clear() { *this = Adjust{}; }
};

// The base spot moved by the adjustment, `baseHeading` (radians) giving its axes.
Vector3 moved(Vector3 base, float baseHeading, const Adjust& a);
// The heading (radians) after the adjustment's turn.
float heading(float baseHeading, const Adjust& a);
// Puts an entity at `pos`, turned to `baseHeading` + turn, tilted and rolled (Euler order 2, the game's unit).
void pose(const Entity& e, Vector3 pos, float baseHeading, const Adjust& a);
// The rows for an adjustment: what `allow` lets this kind of thing do. `what` names it ("object", "vehicle").
void addRows(ui::Menu& m, Adjust* a, unsigned allow, const char* what);
// One line saying how it's adjusted ("" when it isn't): for a preview's label.
std::string describe(const Adjust& a);

// A preview a copy of Riptide unloaded by a hot reload left standing: its handle is kept in an environment
// variable of the game's process while it's up, and the next copy deletes it once.
void notePreview(const char* var, const Entity& e, uint64_t key);  // e invalid: none up
void recoverPreview(const char* var);

}  // namespace place
