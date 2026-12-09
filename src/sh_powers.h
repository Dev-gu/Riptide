// The four powers. Called once per game frame from the script fiber.
#pragma once
#include <cstdint>

#include "sh_state.h"

namespace features {

// The finer switches and numbers (1.7.0: Dev-gu wanted every part of the mod switchable in the pause menu, and
// advanced settings). The defaults are how 1.6.4 played. Written by the mod's tick before features::tick, on the
// same thread.
struct Options {
    // Super Strength
    bool throwPeople = true, throwCars = true, throwObjects = true;
    bool dents = true;        // a punched car dents where you hit it
    bool blood = true;
    bool punchesKill = true;  // off: a punch badly hurts but doesn't kill
    bool pushCars = true;     // walking into a parked car pushes it away
    bool shoves = true;       // a melee move that meets someone without a hit still throws them
    bool noDisarms = true;    // people right next to you put their weapon away: punches and kicks only
    bool fistsOnly = true;    // guns that join you in a fight are removed
    bool ownHitGuard = true;  // your own hits (and the dent blast) can't knock you down
    // Super Jump
    bool jumpNoDamage = true;  // no damage until you've landed
    bool softLanding = false;  // the fall is held slow (off: falls at the game's own speed)
    bool jumpLandOnFeet = true; // no ragdoll from take-off to landing: you land on your feet from any height
    // Fast Running
    bool infiniteStamina = true;
    // Body
    bool heavy = true;
    // Advanced
    int weight = 5;         // times a person's weight (1: normal)
    int pedForcePct = 100;  // how hard people are thrown
    int carForcePct = 100;  // how hard cars and objects are thrown
    int dentPct = 100;      // the dent's size
    int hitsToExplode = 5;  // punches that blow a car up (0: never)
    int jumpPct = 100;      // super jump power
    int noDisarmM = 3;      // metres
    int fightTailS = 8;     // seconds a fight lasts after your last hit (for Fists Only)
};
Options& options();

// You can't be hurt, set on fire or knocked down for the next `ms` (Fun's strikes: Keep Me Safe). Undone by itself.
void guardFor(uint64_t ms);

// `now` is GetTickCount64(). Applies what `s` asks for and undoes what was switched off since the last call.
void tick(const mods::State& s, uint64_t now);
void labLaunch(int level);  // the lab: a super jump's launch right now, as if you had just jumped
}  // namespace features
