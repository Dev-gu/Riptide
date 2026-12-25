// The four powers. Called once per game frame from the script fiber.
#pragma once
#include <cstdint>

#include "natives.h"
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
    bool headBursts = true;   // at Hulk strength, every punch to the face bursts the head
    bool limbBursts = true;   // at Hulk strength, every other hit bursts the arm or leg it met
    bool punchesKill = true;  // off: a punch badly hurts but doesn't kill
    bool pushCars = true;     // walking into a parked car pushes it away
    bool shoves = true;       // a melee move that meets someone without a hit still throws them
    bool noDisarms = true;    // people right next to you put their weapon away: punches and kicks only
    bool fistsOnly = true;    // guns that join you in a fight are removed
    bool unbreakableGrab = false;  // the game's own grab (grab.cpp): nobody pushes you off, choke and slam at once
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
    int spinPct = 100;      // how much a punched person turns in the air (0: not at all)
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
// Riptide Motion's fighting (strike.cpp): while it's on (say so every frame) every punch and kick of yours is one of its
// moves, and what the game would call a hit of yours isn't looked for. strike(): its blow meets `e`, thrown the way (dx,
// dy) as Super Strength throws, dented, hurt or burst like any other. false: nothing came of it.
struct Blow { float dx = 0, dy = 1, power = 1, up = 0.35f, height = 1.6f; int part = 0; float turnX = 0, turnY = 0, turnZ = 0; };  // part: 0 body, 1 head; height: where it lands (m); turn: how it turns over (rad/s, world)
void ownMoves(bool on);
bool strike(const Ped& me, const Entity& e, const Blow& b);
bool burstHeadOf(const Ped& me, const Entity& e, int way = 2);  // the round that takes a head off, now, whatever the menu says
void dentCar(const Ped& me, const Entity& car, float force);  // the Hulk's hit on a vehicle: the dent a Hulk strength punch leaves, without the throw
bool thrown(const Entity& e);       // already on its way
bool bareHanded(const Ped& me);     // nothing in your hands, not even a bat
int strengthLevel();                // 0 Strong, 1 Super, 2 Hulk
void labLimbs(int spinMode);  // the lab: how fast your fists and feet went since last asked; how a punched body is turned (-1: as it is)
void labLaunch(int level);  // the lab: a super jump's launch right now, as if you had just jumped

// Landing a big fall standing up (Superhuman's super jump and Hulk Mode's). The game picks its landing from how far
// you fell: past about 8 m it is the curl-up "hard landing" that holds you on the ground for several seconds (seen
// in play, 2026-12-09: a Sky jump curled up for 6 s, then crawled up). quickLand() is called every frame of the fall
// with the fall speed (m/s, from where you were last frame); a few metres up it ends the fall the game is tracking
// and lets you fall the rest of the way, so the game plays its ordinary landing. Returns true on the frame it acts.
struct QuickLand { bool done = false; int mode = -1; };
// `taller`: how much higher than an ordinary person's the body's middle sits when standing (the Hulk: about 0.65 m);
// the heights here are an ordinary person's (standing, the game reads 1.0 m above the ground).
bool quickLand(const Ped& p, QuickLand& q, float vx, float vy, float vz, float taller = 0.f);
void labQuickLand(int mode, float height);

// A super jump's climb, flown by position. Under Vodka (seen 2026-12-14, both an ordinary body and the Hulk's) the
// game takes nearly all of a speed set on a body that is jumping or standing: a Sky jump rose 0.2 m. So the climb
// is flown by hand: each frame the body is put where a throw at `v` would have it by now (gravity 9.8 m/s/s), with
// that speed, until the top, where the game takes over the fall (quickLand still lands it standing). A wall or a
// roof in the way ends the climb there.
struct Launch { bool on = false; Vector3 from{}, v{}; double t0 = 0; float topZ = 0; };
void startLaunch(Launch& l, const Ped& p, Vector3 v);
bool tickLaunch(Launch& l, const Ped& p);  // true while it is still climbing
void holdJump(bool hold);  // Hulk Mode's own super jump is on: Superhuman's waits  // the lab: try a variant (mode 0 off) at this height
}  // namespace features
