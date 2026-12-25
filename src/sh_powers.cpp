// Riptide - Superhuman powers (from the owner's Superhuman mod 1.7.2, src/features.cpp, unchanged apart from names).
// The four powers, all through the game's own script natives on ViceHook's script fiber.
//
// What this builds on (tried in game by others on GTA VI 1.0.2.1 under VIctory/darner):
// - Invincibility: SET_ENTITY_INVINCIBLE + SET_ENTITY_CAN_BE_DAMAGED, re-applied every 500 ms because the game's
//   own scripts set them back (ViceMenu and Kerosene ship it this way).
// - Super jump: SET_ENTITY_VELOCITY up and along the forward vector on the first frame of a jump (ViceMenu).
// - Fast running: GTA VI drives on-foot speed from the animation, ignores SET_PED_MOVE_RATE_OVERRIDE above 1.15 and
//   overwrites SET_ENTITY_VELOCITY every frame. A small relative forward force of type 1 does move a running
//   player (Kerosene measured it). Here that force is held by a feedback loop toward the speed asked for, so it
//   never runs away: it drops as soon as you're above the target, in the air, swimming, climbing or ragdolling.
// - Super strength: who you hit is read with HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY on the peds and cars of the game's
//   own nearby lists (GET_PED_NEARBY_PEDS / _VEHICLES, read the way Kerosene found, MIT), then flung, hurt where
//   the punch landed, or dented. See the strength section for what the game showed and what's still unseen.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "natives.h"
#include "player_ped.h"
#include "product.h"
#include "sh_powers.h"

namespace game { Vector3 bone(const Entity& ped, int tag); }  // game.cpp: the only way to ask for a bone

namespace ui { bool keyDown(int vk); bool usingPad(); }  // core.h: input as ViceHook reports it

// Riptide's merged pad reader (core.h), declared here because this file doesn't include the menu's headers.
namespace util {
struct Pad { WORD buttons; BYTE leftTrigger, rightTrigger; SHORT lx, ly, rx, ry; };
bool padState(Pad* out);
double now();  // seconds, high resolution
}
namespace hulk { bool active(); }  // kerosene.h: you are the Hulk (hulk.cpp)
namespace hero { bool superpowersJumps(); bool flying(); }  // kerosene.h: the Superpowers mod jumps or flies now; Riptide's flight has you
namespace strike { bool active(); }  // kerosene.h: one of Riptide's own moves is playing
namespace game {  // kerosene.h
bool rayHit(Vector3 from, Vector3 to, int flags, const Entity& ignore, Entity* hitEnt, Vector3* hitAt, Vector3* normal);
}

// Riptide's bodyguards (bodyguards.cpp): No Disarms leaves their weapons alone.
bool riptideIsBodyguard(uint64_t a, uint64_t b);

namespace features {
namespace {

using mods::State;

Options g_opt;  // the pause menu's finer switches (see features.h)
}  // namespace

Options& options() { return g_opt; }

namespace {

Vector3 vec(float x, float y, float z) {
    Vector3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

void logf(const char* fmt, ...) {
    char buf[400];
    int n = std::snprintf(buf, sizeof(buf), "[" PRODUCT "] Superhuman: ");
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    logLine(buf);
}

// ---- what we have applied, so switching something off undoes exactly that -------------------------------
Ped g_ped;                    // the player ped the flags below belong to
bool g_invApplied = false;    // our SET_ENTITY_INVINCIBLE(TRUE) is in force
bool g_noRagdoll = false;     // our SET_PED_CAN_RAGDOLL(FALSE) is in force
bool g_moveRate = false;      // our SET_PED_MOVE_RATE_OVERRIDE is in force
uint64_t g_nextSlow = 0;      // the 500 ms re-apply rhythm

void undoOn(const Ped& p) {
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return;
    if (g_invApplied) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE);
    }
    if (g_noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    if (g_moveRate) PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
}

void setInvincible(const Ped& p, bool want, bool reapply) {
    if (want) {
        if (!g_invApplied || reapply) {
            ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
            ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE);
            g_invApplied = true;
        }
    } else if (g_invApplied) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE);
        g_invApplied = false;
    }
}

void setNoRagdoll(const Ped& p, bool want, bool reapply) {
    // Never while already down: a ped that can't ragdoll can't get up from one either (1.3.0 left you stuck).
    if (want && PED::IS_PED_RAGDOLL(p)) want = false;
    if (want) {
        if (!g_noRagdoll || reapply) {
            PED::SET_PED_CAN_RAGDOLL(p, FALSE);
            g_noRagdoll = true;
        }
    } else if (g_noRagdoll) {
        PED::SET_PED_CAN_RAGDOLL(p, TRUE);
        g_noRagdoll = false;
    }
}

// ---- super jump --------------------------------------------------------------------------------------
const float kJump[3][2] = {{6.f, 14.f}, {8.f, 20.f}, {10.f, 30.f}};  // forward, up (m/s); ViceMenu's is 8, 16
bool g_wasJumping = false;
bool g_airGuard = false;  // after a boosted jump: no damage, no ragdoll, until you've landed
uint64_t g_launchAt = 0, g_groundSince = 0;

// Coming down from a super jump: you can't be hurt until you've landed. The fall is shaped: held to a steady
// 14 m/s (the game's own high-fall tumble starts above that), then eased over the last 6 m to a 2.5 m/s touch-down,
// so even a Sky jump (about 45 m up) lands on its feet in a normal landing (Dev-gu, 2026-12-09: one step above
// Higher "I will ragdoll"). Speeds come from where you were last frame.
Vector3 g_jumpPos, g_jumpPrev;
uint64_t g_jumpPosAt = 0;
float g_vz = 0.f, g_vx = 0.f, g_vy = 0.f, g_dt = 0.f;

void trackFall(const Ped& p, uint64_t now) {
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    const Vector3 was = g_jumpPos;
    const uint64_t wasAt = g_jumpPosAt;
    g_jumpPrev = was;
    g_jumpPos = at;
    g_jumpPosAt = now;
    g_vx = g_vy = g_vz = g_dt = 0.f;
    if (!wasAt || now <= wasAt || now - wasAt > 200) return;
    g_dt = float(now - wasAt) / 1000.f;
    g_vx = (at.x - was.x) / g_dt, g_vy = (at.y - was.y) / g_dt, g_vz = (at.z - was.z) / g_dt;
}

// The jump's own animation drives the fall (a velocity set mid-air is overwritten the next frame), so the fall is
// held by position: if the game took you down faster than the allowed speed this frame, you're put back to where
// that speed would have got you. 14 m/s on the way down, easing over the last 6 m to 2.5 m/s.
void softLanding(const Ped& p) {
    if (g_vz >= -2.5f || g_dt <= 0.f) return;  // going up, or already slow
    float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(p, FALSE);
    if (above >= 0.f) above += g_jumpPos.z < g_jumpPrev.z ? (g_jumpPrev.z - g_jumpPos.z) : 0.f;  // from where it was
    float cap = -14.f;
    if (above >= 0.f && above < 6.f) cap = -std::max(2.5f, above * 2.0f);
    if (g_vz >= cap) return;
    const float z = g_jumpPrev.z + cap * g_dt;
    const float k = above >= 0.f && above < 6.f ? 0.9f : 1.f;
    const Vector3 to = vec(g_jumpPrev.x + g_vx * k * g_dt, g_jumpPrev.y + g_vy * k * g_dt, z);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, to, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_VELOCITY(p, vec(g_vx * k, g_vy * k, cap));
    g_jumpPos = to;  // the next frame's speed is from here
}

bool canFallFree(const Ped& p) {  // on foot and not climbing, swimming or under a parachute
    return PED::IS_PED_ON_FOOT(p) && !PED::IS_PED_SWIMMING(p) && !PED::IS_PED_CLIMBING(p) &&
           !PED::_IS_PED_CLIMBING_LADDER(p) && !PED::IS_PED_IN_PARACHUTE_FREE_FALL(p) &&
           PED::GET_PED_PARACHUTE_STATE(p) <= 0;
}

// ---- landing standing up (sh_powers.h) ------------------------------------------------------------------
int g_qlMode = 1;        // 1: end the tracked fall a few metres up (lab: qland)
float g_qlHeight = 4.f;  // metres above the ground
bool g_jumpHeld = false;  // Hulk Mode jumps instead (holdJump)
}  // namespace

bool quickLand(const Ped& p, QuickLand& q, float vx, float vy, float vz, float taller) {
    if (q.done || g_qlMode <= 0 || vz > -9.f) return false;
    float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(p, FALSE);
    if (above < 0.f) return false;
    above -= taller;
    // This frame's step down, so a fast fall doesn't skip the window between two frames.
    const float step = std::min(3.f, -vz / 30.f);
    if (above > g_qlHeight + step) return false;
    q.done = true;
    q.mode = g_qlMode;
    if (above < 0.6f) return false;  // already touching down: too late to change the landing
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
    const float down = g_qlMode == 2 ? std::max(vz, -12.f) : vz;
    ENTITY::SET_ENTITY_VELOCITY(p, vec(vx, vy, down));
    logf("quick land: at %.1f m, falling %.1f m/s (mode %d)", above, -vz, g_qlMode);
    return true;
}
void holdJump(bool hold) { g_jumpHeld = hold; }

void startLaunch(Launch& l, const Ped& p, Vector3 v) {
    l.on = true;
    l.from = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    l.v = v;
    l.t0 = util::now();
    l.topZ = l.from.z + (v.z > 0.f ? v.z * v.z / 19.6f : 0.f);
    ENTITY::SET_ENTITY_VELOCITY(p, v);
}
bool tickLaunch(Launch& l, const Ped& p) {
    if (!l.on) return false;
    const float t = float(util::now() - l.t0);
    const float vz = l.v.z - 9.8f * t;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    if (vz <= 0.f || t > 6.f || !ENTITY::DOES_ENTITY_EXIST(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) ||
        PED::IS_PED_SWIMMING(p) || PED::IS_PED_CLIMBING(p) || PED::GET_PED_PARACHUTE_STATE(p) > 0) {
        l.on = false;  // the top (or something else took over): the game flies the rest
        ENTITY::SET_ENTITY_VELOCITY(p, vec(l.v.x, l.v.y, std::max(0.f, vz)));
        return false;
    }
    const Vector3 to = vec(l.from.x + l.v.x * t, l.from.y + l.v.y * t, l.from.z + l.v.z * t - 4.9f * t * t);
    // what's in the way between here and there (the head's height too): stop short of it
    Entity hitE;
    Vector3 hitAt, nrm;
    const Vector3 lift = vec(0, 0, 0.9f);
    const Vector3 dir = vec(to.x - at.x, to.y - at.y, to.z - at.z);
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len > 0.001f) {
        const float k = (len + 0.5f) / len;  // half a metre past it: room for the body
        const Vector3 reach = vec(at.x + dir.x * k, at.y + dir.y * k, at.z + dir.z * k);
        if (game::rayHit(vec(at.x + lift.x, at.y + lift.y, at.z + lift.z), vec(reach.x, reach.y, reach.z + lift.z), 1 | 16, p,
                         &hitE, &hitAt, &nrm) ||
            game::rayHit(at, reach, 1 | 16, p, &hitE, &hitAt, &nrm)) {
            l.on = false;
            ENTITY::SET_ENTITY_VELOCITY(p, vec(0, 0, 0));
            logf("jump: the climb stopped at %.1f m: something in the way", at.z - l.from.z);
            return false;
        }
    }
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, to, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_VELOCITY(p, vec(l.v.x, l.v.y, vz));
    return true;
}
void labQuickLand(int mode, float height) {
    g_qlMode = mode;
    g_qlHeight = std::clamp(height, 1.f, 12.f);
    logf("quick land: mode %d at %.1f m", g_qlMode, g_qlHeight);
}

namespace {
int g_labLaunch = -1;
QuickLand g_ql;
float g_jumpTop = 0.f;  // the highest it got
float g_jumpFrom = 0.f;  // where it left from
struct JumpLog { int eased = 0, notFree = 0, ragdoll = 0, falling = 0; float fastest = 0.f, touch = 0.f; } g_jl;
void tickJump(const State& s, const Ped& p, uint64_t now) {
    if (!s.on[mods::kJump] || g_jumpHeld || hero::superpowersJumps()) {
        g_airGuard = g_wasJumping = false;
        return;
    }
    const bool jumping = PED::IS_PED_JUMPING(p) != FALSE;
    if (g_labLaunch >= 0 || (jumping && !g_wasJumping && PED::IS_PED_ON_FOOT(p))) {
        const float* j = kJump[std::clamp(g_labLaunch >= 0 ? g_labLaunch : s.level[mods::kJump], 0, 2)];
        g_labLaunch = -1;
        const Vector3 f = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
        const float jp = float(std::clamp(g_opt.jumpPct, 10, 1000)) / 100.f;  // Advanced: Super Jump Power
        if (g_opt.jumpLandOnFeet) PED::SET_PED_CAN_RAGDOLL(p, FALSE);  // before the launch: the kick itself can tumble you
        ENTITY::SET_ENTITY_VELOCITY(p, vec(f.x * j[0] * jp, f.y * j[0] * jp, j[1] * jp));
        g_airGuard = true;
        g_jl = JumpLog{};
        g_jumpTop = g_jumpFrom = ENTITY::GET_ENTITY_COORDS(p, FALSE).z;
        g_launchAt = now;
        g_groundSince = 0;
        g_ql = QuickLand{};
    }
    g_wasJumping = jumping;
    if (!g_airGuard) {
        g_jumpPosAt = 0;
        return;
    }
    trackFall(p, now);
    {
        const bool free = canFallFree(p), rag = PED::IS_PED_RAGDOLL(p) != FALSE;
        if (g_opt.softLanding && free && !rag) { softLanding(p); ++g_jl.eased; }
        else if (g_opt.jumpLandOnFeet && !rag) quickLand(p, g_ql, g_vx, g_vy, g_vz);
        else if (g_vz < -2.5f) ++(rag ? g_jl.ragdoll : g_jl.notFree);
        if (g_vz < g_jl.fastest) g_jl.fastest = g_vz;
        g_jumpTop = std::max(g_jumpTop, g_jumpPos.z);
        const float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(p, FALSE);
        if (above >= 0.f && above < 0.8f && g_vz < -0.5f && !g_jl.touch) g_jl.touch = g_vz;
        if (PED::IS_PED_FALLING(p)) ++g_jl.falling;
    }
    const bool airborne = jumping || ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_FALLING(p) || PED::IS_PED_RAGDOLL(p);
    if (airborne || now - g_launchAt < 400) {
        g_groundSince = 0;
    } else if (!g_groundSince) {
        g_groundSince = now;
    }
    if ((g_groundSince && now - g_groundSince > 700) || now - g_launchAt > 30000) {
        g_airGuard = false;
        logf("jump: landed after %.1f s, %.1f m up: fastest fall %.1f m/s, touch-down %.1f m/s; eased %d frames, not free %d, "
             "ragdoll %d, falling %d", float(now - g_launchAt) / 1000.f, g_jumpTop - g_jumpFrom, -g_jl.fastest, -g_jl.touch,
             g_jl.eased, g_jl.notFree, g_jl.ragdoll, g_jl.falling);
    }
}

// ---- a heavy body ------------------------------------------------------------------------------------------
// You're 5 times as heavy as a person (Dev-gu, 1.6.1). This build has no native for a ped's mass, so the physics
// is done by hand: when something knocks you loose (a car, a blast, a big punch) your speed jumps up in a frame; a
// body 5 times heavier takes a fifth of that kick, so the jump is cut to a fifth. Only while you're knocked loose
// (ragdolled, or thrown into the air without jumping): on your feet a sudden speed-up is your own move (a melee
// lunge, a vault) and is left alone, and so is a super jump's launch. Only gains are cut, never stopping. The speed
// is the game's own (GET_ENTITY_SPEED), so a slow or uneven frame can't fake a kick; the direction is where you
// went since last frame.
constexpr float kKickMin = 2.5f;  // m/s gained in one frame that counts as a kick
Vector3 g_bodyPos;
uint64_t g_bodyAt = 0;
float g_bodySpeed = 0.f;
int g_heavyLogs = 0;
void tickHeavy(const Ped& p, uint64_t now) {
    if (!g_opt.heavy || g_opt.weight <= 1) {  // switched off (Heavy Body, or a weight of 1x)
        g_bodyAt = 0;
        return;
    }
    const float heavy = float(std::min(g_opt.weight, 50));
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    const Vector3 was = g_bodyPos;
    const uint64_t wasAt = g_bodyAt;
    const float before = g_bodySpeed, speed = ENTITY::GET_ENTITY_SPEED(p);
    g_bodyPos = at;
    g_bodyAt = now;
    g_bodySpeed = speed;
    if (!wasAt || now <= wasAt || now - wasAt > 100) return;  // the first frame, or after a pause
    const float gain = speed - before;
    if (gain < kKickMin || speed > 80.f) return;  // not a kick (or a teleport)
    if (now - g_launchAt < 300 || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) ||
        PED::IS_PED_GETTING_INTO_A_VEHICLE(p) || PED::IS_PED_SWIMMING(p) || PED::IS_PED_CLIMBING(p) ||
        PED::GET_PED_PARACHUTE_STATE(p) > 0)
        return;
    const bool loose = PED::IS_PED_RAGDOLL(p) ||
                       (ENTITY::IS_ENTITY_IN_AIR(p) && !PED::IS_PED_JUMPING(p) && !g_airGuard);
    if (!loose) return;
    const float dx = at.x - was.x, dy = at.y - was.y, dz = at.z - was.z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 0.001f) return;  // no direction to go by
    const float cut = before + gain / heavy;
    ENTITY::SET_ENTITY_VELOCITY(p, vec(dx / len * cut, dy / len * cut, dz / len * cut));
    g_bodySpeed = cut;
    if (g_heavyLogs < 6) ++g_heavyLogs, logf("heavy: a kick of %.1f m/s cut to %.1f m/s", gain, cut - before);
}

// ---- fast running ------------------------------------------------------------------------------------
const float kRunMult[3] = {1.5f, 2.0f, 3.0f};
const float kRunMaxForce[3] = {2.0f, 4.0f, 8.0f};
float g_runI = 0.f;  // the loop's integral part: the push the current pace needs

void tickRun(const State& s, const Ped& p) {
    if (!s.on[mods::kFastRun]) {
        if (g_moveRate) {
            PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
            g_moveRate = false;
        }
        g_runI = 0.f;
        return;
    }
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.15f);  // the most the game takes
    g_moveRate = true;
    if (!PED::IS_PED_ON_FOOT(p) || ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_SWIMMING(p) ||
        PED::IS_PED_CLIMBING(p) || PED::IS_PED_FALLING(p)) {
        g_runI = 0.f;
        return;
    }
    const float base = TASK::IS_PED_SPRINTING(p) ? 7.0f : TASK::IS_PED_RUNNING(p) ? 4.5f : TASK::IS_PED_WALKING(p) ? 1.6f : 0.f;
    const float hs = ENTITY::GET_ENTITY_SPEED(p);
    if (base <= 0.f || hs < 0.8f) {
        g_runI = 0.f;
        return;
    }
    const int lv = std::clamp(s.level[mods::kFastRun], 0, 2);
    const float target = base * kRunMult[lv], fmax = kRunMaxForce[lv];
    if (hs > target + 0.5f || hs > 30.f) {  // above the pace: let go
        g_runI *= 0.6f;
        return;
    }
    if (hs < target - 0.3f) g_runI = std::min(fmax, g_runI + 0.05f);
    const float f = std::clamp(0.6f * (target - hs) + g_runI, 0.f, fmax);
    if (f > 0.f)
        ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, vec(0.f, f, 0.f), vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
}

// ---- super strength ----------------------------------------------------------------------------------
// How it works (every point below was seen in the game's log, 1.1.0-1.4.0, unless marked otherwise):
// - Hits are found three ways. Damage flags (HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY) cover the people and cars of the
//   game's nearby lists. Short rays in front of you (shape tests at chest, waist and shin height) find wrecks and
//   props. Shoves and pushes leave no damage, so they're seen as someone or something next to you suddenly moving
//   away from you (people, and cars rolling under GTA VI's own push: walk into a car's end, hold X).
// - A person who isn't limp (a fight) is knocked out on the hit frame (TASK_KNOCKED_OUT), then flung with
//   SET_ENTITY_VELOCITY once loose. Where the punch landed (GET_PED_LAST_DAMAGE_BONE: GTA VI's bones are hashes,
//   the head is 885341815) is judged by the bone's height; the harm is done once they're flying, because a person
//   killed first never went loose.
// - Cars, wrecks and props are made dynamic and woken (SET_ENTITY_DYNAMIC, ACTIVATE_PHYSICS) before the velocity.
//   A car's dent is a small invisible, silent explosion inside the panel you hit: GTA VI has no native that dents
//   a car directly. The car's health is lifted for 4 s so it crumples without being wrecked (an invincible car
//   doesn't dent), and you and everything else nearby are proof against the blast for 1.5 s.
// - You can't be knocked down or hurt for 1.5 s around your own hits (no ragdoll, invincible, all proofs), and
//   ragdoll normally otherwise.
// - No gore: nothing tried (EXPLODE_PED_HEAD with a fist or a gun, a bone shrunk, gun rounds through the hit spot,
//   an unseen blast) took a head or limb off in this build, only a visible blast did, and Dev-gu had it taken out
//   (2026-12-08).
const float kPedSpeed[3] = {12.f, 20.f, 32.f};  // m/s a punched person leaves at
const float kCarSpeed[3] = {7.f, 13.f, 22.f};   // m/s a punched or kicked car leaves at
const float kDentSize[3] = {0.35f, 0.55f, 0.85f};  // the dent's explosion scale (a shove: 60% of it)
const float kDentShake[3] = {0.15f, 0.3f, 0.6f};
constexpr float kPedUp = 0.35f, kCarUp = 0.3f;  // upward part, as a share of the speed
constexpr float kPedReach = 4.5f;                // a punch lands within this distance (centres)
constexpr float kCarReach = 6.0f;                // a car's centre can be further from you than its side
constexpr int kPedFrames = 24;                   // how long to wait for a knocked-out person to go loose
constexpr int kCarFrames = 6;                    // frames the car's velocity is given
constexpr int kMeasureFrames = 20;               // how far it went is measured after this many frames
constexpr uint64_t kShoveWait = 600;             // ms after your move meets someone with no damage: a shove

constexpr uint64_t kTaskKnockedOut = 0xF5B6A5D706FBD80Full;     // (ped, float, BOOL permanently)
// Only on a person on foot and alive: on an animal, a car's (possibly low-detail) rider or a corpse it can fault
// inside the game, which froze and then crashed it (Fun's black hole, 2026-12-08).
bool knockable(const Entity& p) {
    return PED::IS_PED_HUMAN(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !ENTITY::IS_ENTITY_DEAD(p);
}
constexpr uint64_t kActivatePhysics = 0x0F1DF8CF8EFCEE52ull;    // (entity)
constexpr uint64_t kSetEntityDynamic = 0x09931CBB0403BB8Cull;   // (entity, BOOL)
constexpr uint64_t kShovedRecently = 0x9EC01035D60317DAull;     // (ped, int) -> BOOL
constexpr uint64_t kRunningMeleeTask = 0x72CA8A3B6BECD283ull;   // IS_PED_RUNNING_MELEE_TASK (ped) -> BOOL

constexpr uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
        h += uint8_t(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

struct Known {
    Entity e;
    uint64_t seen;
    Vector3 pos;       // where it was last frame, to tell a sudden move away from you
    uint64_t posAt;
    float away;        // its speed away from you last frame (m/s)
    uint64_t contactAt;  // your melee move met it (0: not)
    uint64_t restAt = 0;   // a car: the last time it stood still, and where
    Vector3 restPos{};
    bool box = false;      // a car: its body box (from its model), in its own axes
    bool narrow = false;   // a bike or a scooter (under 1.3 m wide): tips over when you walk into it, never pushed
    uint64_t swingUsed = 0;  // the melee move (g_swingAt) that already hit it
    int hp = -1;             // its health last frame: a real punch takes a bite, a greeting doesn't
    float bx0 = -0.95f, bx1 = 0.95f, by0 = -2.3f, by1 = 2.3f;
};
// Where a punch landed on a person (see readHit).
struct Hit {
    int part = -1;  // -1: no hit waiting
    int bone = 0;
    float h = -1.f;
    bool burst = false;  // their head was burst (the round that kills them is already on its way)
};
struct Fling {
    Entity e;
    bool car;         // anything thrown as a body, not a person: cars, wrecks, objects
    bool obj;         // an object or a wreck (no dent, lighter: thrown at a person's speed)
    const char* why;  // "punch", "shove", ...
    float dx, dy;
    Vector3 start;
    int frame;
    int velocitySets;
    bool knockedOut;
    float best;
    float engineKeep;  // a dented car: engine health it's held at, so it doesn't burn (0: none)
    Hit hit;           // a punched person: the harm still to do once they're flying
    bool kill;         // the punch was lethal: checked again until they're dead
    float power;       // share of the level's speed (a gun-butt whip: less)
    float up;          // upward part of the speed
    int looseAt;       // a person: the frame they went limp (-1: not yet)
    int preHp = -1;    // a punched person: their health the frame before the hit (-1: not known)
    Vector3 spin{};    // a punched person: the turn the hit gives them (rad/s, world axes)
    int spins = 0;     // frames it was given
    Vector3 axis{};    // hips to head the last frame, and how far that has turned since they went limp (degrees)
    float turned = 0.f;
};
std::vector<Known> g_known;  // what was seen near you: a damage flag is only trusted after it's been seen once
std::vector<Fling> g_flings;
std::vector<Entity> g_nearPeds, g_nearCars;
uint64_t g_lastShot = 0;
unsigned g_frame = 0;
int g_flingLogs = 0, g_hitLogs = 0;
uint64_t g_flungAt[2] = {};  // the last shove fling of a person / a car, so one shove doesn't fling twice
bool g_wasMelee = false;
// Your last frame in a melee move (IS_PED_RUNNING_MELEE_TASK), and whether one was seen at all this session: a person
// is only thrown by damage that came with a melee move of yours (Dev-gu, 2026-12-07: greeting people threw them).
uint64_t g_meleeSeenAt = 0;
bool g_meleeEver = false;
int g_skipLogs = 0;
uint64_t g_skipLogAt = 0;
// Cars told to explode, checked again a moment later (EXPLODE_VEHICLE left one standing in 1.0.0's play).
struct PendingBlow { Entity car; uint64_t at; };
std::vector<PendingBlow> g_pendingBlows;
uint64_t g_swingAt = 0;       // your last melee move starting, or a hit of yours landing
uint64_t g_vehicleUseAt = 0;  // the last frame you were in, on, or getting into a vehicle
constexpr uint64_t kSwing = 900;        // ms a melee move can set something off without damage
constexpr uint64_t kVehicleCalm = 2500; // ms after a vehicle before touching things can fling them
constexpr uint64_t kAttackWindow = 1200; // ms after you press attack that a shove can still count
uint64_t g_attackAt = 0;                 // the last time an attack button was down
// Melee on keyboard and mouse: the left button or R; on a pad: the right trigger, and X (closePressed).
// Under LARP the mouse buttons reach Riptide only through ViceHook's key callback (ui::keyDown), never
// GetAsyncKeyState, so both are asked (before 1.5.3 a left-click punch never counted as pressed there).
bool g_own = false;             // the punches and kicks are Riptide Motion's now (ownMoves)
bool attackPressed() {
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState('R') & 0x8000)) return true;
    if (ui::keyDown(VK_LBUTTON) || ui::keyDown('R')) return true;
    if (g_own && ui::usingPad()) return false;  // Riptide's own moves: on a controller only X punches (closePressed), never RT
    // the game's own attack control, whatever key or button it's bound to (LARP maps its own keys)
    if (PAD::IS_CONTROL_PRESSED(0, 0x07CE1E61u)) return true;  // joaat("INPUT_ATTACK")
    util::Pad pad{};
    return util::padState(&pad) && pad.rightTrigger > 80;  // (B is the crouch; X is closePressed)
}
// A punch or kick of yours just happened: a melee move started, the game had you in a melee move or a fist fight,
// or an attack button was down, in the last 1.5 s. Damage on a car only counts as your hit with this (a burning car
// keeps taking damage "from you" after a Molotov).
// 1.6.0: an attack you pressed in the last 1.5 s, nothing else. The game's own melee flags stay on after a fight
// and come on by themselves in a crowd or next to a bike, and with them damage from a bump threw people and cars
// (Dev-gu, 2026-12-14: "still falsely triggering"). Every punch or kick of yours is an attack press (the left
// button, R, the pad's X or right trigger, or whatever the game's attack control is bound to).
// A pad's X (Space or X on the keyboard under Vodka) is a punch too when you stand next to someone, and a jump otherwise
// (seen in game with a pad, 2026-12-15: 23 damage, "not thrown"; the game's melee move flag stays off during it). It
// doesn't count when the press made you jump.
uint64_t g_closeAt = 0;       // the last time X was down while on your feet and not running
bool closePressed() {
    if (ui::keyDown(VK_SPACE) || (GetAsyncKeyState(VK_SPACE) & 0x8000) || ui::keyDown('X') || (GetAsyncKeyState('X') & 0x8000)) return true;
    util::Pad pad{};
    return util::padState(&pad) && (pad.buttons & 0x4000 /* XINPUT_GAMEPAD_X */);
}
uint64_t g_fightAt = 0;       // the last time the game had you in a fist fight
bool recentMove(uint64_t now) {
    // 1.6.3: longer in a fist fight, where he runs up to them first (a lunge from 4 m hits 1.6 s after the press).
    const uint64_t w = g_fightAt && now - g_fightAt < 300 ? 2500 : 1500;
    if (g_attackAt && now - g_attackAt < w) return true;
    // 1.6.2: X counts outside a fist fight too: punching a car with it sets none of the game's melee flags, so every
    // such punch was refused (Dev-gu's log, 2026-12-15). A press that makes you jump still doesn't count.
    return g_closeAt && now - g_closeAt < w;
}
// 1.6.3: every attack press is followed up. The game records no damage for some punches that clearly land (Dev-gu,
// 2026-12-15: "I hit things, and sometimes it didn't go off"), so a press that threw nothing within kPressWait, with
// someone or a vehicle right in front of you, is the hit itself. A press that made you jump, shoot or get in isn't.
constexpr uint64_t kPressWait = 600;
// 1.8.0: and only once your fist or foot really swung since the press. Before, a press in a fight counted as the hit
// after 0.6 s whether or not a punch came (Dev-gu, 2026-12-15: "I won't do the hitting animation and they'll go
// flying"). Up to kPressMost is waited for it: you may run up to them first.
constexpr uint64_t kPressMost = 2200;
constexpr uint64_t kSwingSettle = 180;  // ms after the swing's fastest moment for the game's own damage to come first

// ---- your fists and feet -------------------------------------------------------------------------------
// Each one's place and speed in your own axes (so running and turning don't count), every frame.
struct Limb {
    const char* name;
    const char* bone;
    bool foot;
    bool has = false;
    Vector3 at{}, local{}, vel{};  // world place, place in your axes, speed in your axes
    float peak = 0.f;              // the lab: the fastest it went while out in front
};
Limb g_limbs[4] = {{"left fist", "skel_l_hand", false}, {"right fist", "skel_r_hand", false}, {"left foot", "skel_l_foot", true}, {"right foot", "skel_r_foot", true}};
constexpr float kFistSpeed = 3.2f, kFootSpeed = 4.0f;  // m/s, out in front of you: a swing
double g_limbTime = 0;
uint64_t g_limbAt = 0;  // the last frame one was swinging
int g_limbIdx = -1;     // which
float g_limbTop = 0.f;  // its fastest in this swing
Vector3 g_limbDir{};    // the way it went then (world)
Vector3 g_limbPeakAt{}; // where it was then (world)
struct LimbTrail {
    uint64_t at = 0;
    Vector3 p[4]{};
    bool ok[4]{};
};
constexpr int kTrailLen = 90;  // about 1.5 s at 60 fps
LimbTrail g_trail[kTrailLen];
uint64_t g_trailNext = 0;
bool nearPed(const Vector3& w, const Vector3& root);
float dist2(const Vector3& a, const Vector3& b);
void tickLimbs(const Ped& me, uint64_t now) {
    const double t = util::now();
    const float dt = float(t - g_limbTime);
    g_limbTime = t;
    const Vector3 f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
    const bool running = ENTITY::GET_ENTITY_SPEED(me) > 2.5f;
    for (int i = 0; i < 4; ++i) {
        Limb& l = g_limbs[i];
        const Vector3 w = game::bone(me, int(joaat(l.bone)));
        const Vector3 p = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(me, w);
        const bool sane = std::fabs(p.x) < 2.f && std::fabs(p.y) < 2.f && std::fabs(p.z) < 2.f;
        if (l.has && sane && dt > 0.001f && dt < 0.2f) {
            l.vel = vec((p.x - l.local.x) / dt, (p.y - l.local.y) / dt, (p.z - l.local.z) / dt);
            const float sp = std::sqrt(l.vel.x * l.vel.x + l.vel.y * l.vel.y + l.vel.z * l.vel.z);
            const bool out = p.y > 0.3f && sp < 40.f && (l.foot ? p.z > -0.6f : !running || p.z > 0.3f);  // in front; a foot: off the ground (a step isn't a kick); on the run a fist at chest height (arms pump as fast as a running punch, but low)
            if (out) l.peak = std::max(l.peak, sp);
            if (out && l.vel.y > 0.f && sp > (l.foot ? kFootSpeed : kFistSpeed)) {
                if (now - g_limbAt > 300) g_limbTop = 0.f;
                g_limbAt = now;
                if (sp > g_limbTop) {
                    g_limbTop = sp, g_limbIdx = i, g_limbPeakAt = w;
                    g_limbDir = vec((f.y * l.vel.x + f.x * l.vel.y) / sp, (-f.x * l.vel.x + f.y * l.vel.y) / sp, l.vel.z / sp);
                }
            }
        }
        l.has = sane;
        l.local = p;
        l.at = w;
    }
    // Where your fists and feet have been lately (followPress: did one really meet them).
    LimbTrail& r = g_trail[g_trailNext++ % kTrailLen];
    r.at = now;
    for (int i = 0; i < 4; ++i) r.p[i] = g_limbs[i].at, r.ok[i] = g_limbs[i].has;
}
// 1.15.1 (Dev-gu, 2026-12-18: "they go flying before I actually hit them, so it doesn't do the head explosion"):
// a press the game recorded no damage for throws someone only if a fist or foot of yours really came within
// touching distance of their head or body in the last second, and where it touched says if it was the face.
// Their body: the head bone, the hips, and points between and below (a hand is ~0.2 m from what it touches).
float limbTouch(const Entity& e, uint64_t now, uint64_t within, bool* face) {
    static const int kHeadB = int(joaat("skel_head")), kHipsB = int(joaat("skel_pelvis"));
    const Vector3 h = game::bone(e, kHeadB);
    const Vector3 hp = game::bone(e, kHipsB);
    const Vector3 root = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    if (!nearPed(h, root) || !nearPed(hp, root)) return 99.f;
    const auto mix = [&](float k) { return vec(hp.x + (h.x - hp.x) * k, hp.y + (h.y - hp.y) * k, hp.z + (h.z - hp.z) * k); };
    const Vector3 body[] = {mix(0.35f), mix(0.7f), hp, vec(hp.x, hp.y, hp.z - 0.45f)};
    float best = 99.f, bestHead = 99.f;
    for (const LimbTrail& r : g_trail) {
        if (!r.at || now - r.at > within) continue;
        for (int i = 0; i < 4; ++i) {
            if (!r.ok[i]) continue;
            bestHead = std::min(bestHead, std::sqrt(dist2(r.p[i], h)));
            for (const Vector3& b : body) best = std::min(best, std::sqrt(dist2(r.p[i], b)));
        }
    }
    if (face) *face = bestHead < 0.4f && bestHead <= best;
    return std::min(best, bestHead);
}
bool swungLately(uint64_t now, uint64_t ms) { return g_limbAt && now - g_limbAt < ms; }

// One person a swing (Dev-gu, 2026-12-15: "if there's two NPCs standing next to me, both of them will go flying").
// Someone else flies only after a new press, or a new swing of a combo.
Entity g_personLast;
uint64_t g_personAt = 0, g_pressEdgeAt = 0;
bool g_edgeDown = false;
int g_oneLogs = 0;
bool swingSpent(const Entity& e, uint64_t now) {
    if (!g_personAt || e == g_personLast) return false;
    if (g_pressEdgeAt > g_personAt) return false;
    return now - g_personAt < 450 || g_limbAt < g_personAt + 150;
}
int g_spinMode = 1;  // the lab: 0 none, 1 the game's angular velocity, 2 a pair of forces
uint64_t g_pressAt = 0;       // the press being followed (0: none)
bool g_pressFace = false;     // the person it counted was touched on the face
bool g_pressDown = false;     // the button was down last frame
bool g_pressClose = false;    // it was X / Space: the only button that swings at a vehicle (seen in photos)
bool g_pressMelee = false;    // the game had you in a melee move since the press
uint64_t g_punchFlungAt = 0;  // the last time a punch of yours threw something
uint64_t g_guardUntil = 0;  // you're damage-proof and can't ragdoll until then (your own hits)
uint64_t g_extGuardUntil = 0;  // the same, asked for by another feature (Fun's strikes: Keep Me Safe)
// A dented car's health is lifted out of reach for a few seconds so the blast can crumple it without wrecking
// it. (1.3.1 made it invincible instead, and an invincible car doesn't dent.)
constexpr int kLiftedHealth = 100000;
struct Protected {
    Entity car;
    uint64_t until;
    float engineKeep;
    int oldMax, oldHealth;
};
std::vector<Protected> g_protected;

// While you're guarded you're proof against everything (SET_ENTITY_PROOFS, RDR2's (entity, bits, BOOL) form):
// in 1.3.2 the dent's blast and the person you'd just launched still knocked you over, as a fall the game plays
// when a ped can't ragdoll. Your own proofs are put back after.
bool g_proofed = false;
int g_savedProofs = 0;
// Proof against everything; the player's own proofs are saved once and put back by unguardMe.
void proofMe(const Ped& me, bool reapply) {
    const bool fresh = !g_proofed;
    if (fresh) {
        g_savedProofs = int(ENTITY::GET_ENTITY_PROOFS(me));
        g_proofed = true;
    }
    if (fresh || reapply) ENTITY::SET_ENTITY_PROOFS(me, 0xFFFF, FALSE);
}
void guardMe(const Ped& me, uint64_t now) {
    g_guardUntil = std::max(g_guardUntil, now + 1500);  // also marks a fight (Fists Only), so kept when switched off
    if (!g_opt.ownHitGuard) return;
    setInvincible(me, true, true);
    setNoRagdoll(me, true, true);
    proofMe(me, true);
}
// Everyone and everything else near a dent's blast is proof against it for a moment (1.4.0's play: a car parked
// next to the one punched blew up, people near it were hurt). Their own proofs are put back after.
struct Shielded {
    Entity e;
    uint64_t until;
    int saved;
};
std::vector<Shielded> g_shielded;
void shield(const Entity& e, uint64_t now, uint64_t ms = 1500) {
    for (Shielded& s : g_shielded)
        if (s.e == e) {
            s.until = std::max(s.until, now + ms);
            return;
        }
    if (g_shielded.size() >= 32) return;
    g_shielded.push_back({e, now + ms, int(ENTITY::GET_ENTITY_PROOFS(e))});
    ENTITY::SET_ENTITY_PROOFS(e, 0xFFFF, FALSE);
}
void tickShielded(uint64_t now) {
    for (size_t i = 0; i < g_shielded.size();) {
        Shielded& s = g_shielded[i];
        if (now < s.until && ENTITY::DOES_ENTITY_EXIST(s.e)) {
            ++i;
            continue;
        }
        if (ENTITY::DOES_ENTITY_EXIST(s.e)) ENTITY::SET_ENTITY_PROOFS(s.e, s.saved, FALSE);
        g_shielded.erase(g_shielded.begin() + i);
    }
}

void unguardMe(const Ped& me) {
    if (!g_proofed) return;
    g_proofed = false;
    if (ENTITY::DOES_ENTITY_EXIST(me)) ENTITY::SET_ENTITY_PROOFS(me, g_savedProofs, FALSE);
}

void tickProtected(uint64_t now) {
    for (size_t i = 0; i < g_protected.size();) {
        Protected& p = g_protected[i];
        if (!ENTITY::DOES_ENTITY_EXIST(p.car)) {
            g_protected.erase(g_protected.begin() + i);
            continue;
        }
        if (VEHICLE::GET_VEHICLE_ENGINE_HEALTH(p.car) < p.engineKeep) VEHICLE::SET_VEHICLE_ENGINE_HEALTH(p.car, p.engineKeep);
        if (VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH(p.car) < 600.f) VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(p.car, 600.f);
        if (now < p.until) {
            ++i;
            continue;
        }
        // Back to its own health, less some of what the blast took, never down to a wreck.
        const int lost = std::max(0, kLiftedHealth - ENTITY::GET_ENTITY_HEALTH(p.car));
        ENTITY::SET_ENTITY_MAX_HEALTH(p.car, p.oldMax);
        ENTITY::SET_ENTITY_HEALTH(p.car, std::max(std::max(1, p.oldHealth * 4 / 10), p.oldHealth - lost), Entity{}, FALSE, FALSE);
        g_protected.erase(g_protected.begin() + i);
    }
}

// GET_PED_NEARBY_PEDS / _VEHICLES don't fill the buffer passed: they write a pointer to the game's own array into
// its first cell, {.., .., count, .., .., then 16-byte entity references from qword 5} (Kerosene, MIT, seen in game
// 2026-12-02). Every pointer is checked before it's read and every reference with DOES_ENTITY_EXIST.
bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}

float dist2(const Vector3& a, const Vector3& b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

void readArray(const uint64_t* buf, std::vector<Entity>& out, const Ped& me, bool cars, const Vector3& at, float radius) {
    out.clear();
    const uint64_t arr = buf[0];
    if (!readable(arr, 0x30)) return;
    const uint64_t* q = reinterpret_cast<const uint64_t*>(arr);
    const uint64_t count = q[2];
    if (count == 0 || count > 512 || !readable(arr + 0x28, size_t(count) * 16)) return;
    for (uint64_t i = 0; i < count && out.size() < 16; ++i) {
        Entity e;
        e.a = q[5 + i * 2];
        e.b = q[6 + i * 2];
        if (!e.valid() || e == me || !ENTITY::DOES_ENTITY_EXIST(e)) continue;
        if (cars ? !ENTITY::IS_ENTITY_A_VEHICLE(e) : (!ENTITY::IS_ENTITY_A_PED(e) || PED::IS_PED_A_PLAYER(e))) continue;
        if (dist2(ENTITY::GET_ENTITY_COORDS(e, FALSE), at) > radius * radius) continue;
        out.push_back(e);
    }
}

void scanNear(const Ped& me, const Vector3& at) {
    alignas(16) uint64_t peds[8] = {}, cars[8] = {};
    PED::GET_PED_NEARBY_PEDS(me, reinterpret_cast<Any>(peds), -1);
    readArray(peds, g_nearPeds, me, false, at, 6.f);
    PED::GET_PED_NEARBY_VEHICLES(me, reinterpret_cast<Any>(cars));
    readArray(cars, g_nearCars, me, true, at, 16.f);  // a trailer's centre can be 8 m from where you hit it
}

bool flinging(const Entity& e) {
    for (const Fling& f : g_flings)
        if (f.e == e) return true;
    return false;
}

// The record of `e`; `isNew` is true the first time it's seen near you (its damage flag may be from before).
Known& known(const Entity& e, uint64_t now, bool* isNew) {
    for (Known& k : g_known)
        if (k.e == e) {
            k.seen = now;
            *isNew = false;
            return k;
        }
    Known k{};
    k.e = e;
    k.seen = now;
    g_known.push_back(k);
    *isNew = true;
    return g_known.back();
}

Hash fistHash(const Ped& me) {
    const Hash h = WEAPON::_GET_DEFAULT_UNARMED_WEAPON_HASH(me);
    return h ? h : 0x5595784Fu;  // "Unarmed" in this build's weapon list (Kerosene)
}

// ---- where a punch landed, and what it does to a person ----------------------------------------------
enum Part { kBody, kHead, kArm, kLeg };
const char* const kPartName[] = {"body", "head", "arm", "leg"};

bool nearPed(const Vector3& w, const Vector3& root) {
    const float d = dist2(w, root);
    return d > 0.0001f && d < 2.5f * 2.5f;
}

Part partHit(const Entity& e, int* boneOut, float* heightOut) {
    alignas(8) uint64_t cell = 0;
    PED::GET_PED_LAST_DAMAGE_BONE(e, reinterpret_cast<Any>(&cell));
    const int bone = int(int32_t(uint32_t(cell & 0xFFFFFFFFull)));
    *boneOut = bone;
    *heightOut = -1.f;
    if (bone == 0) return kBody;
    // GTA V's and RDR2's head and neck numbers, in case GTA VI kept one of them.
    // GTA VI's head bone (a hashed number, seen at 1.5-1.65 m on head punches in 1.3.x's logs), and GTA V's and
    // RDR2's head and neck numbers in case some peds use them.
    const bool knownHead = bone == 885341815 || bone == 31086 || bone == 39317 || bone == 12844 || bone == 21030 ||
                           bone == 14283;
    const Vector3 root = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    Vector3 w = game::bone(e, bone);
    if (!nearPed(w, root)) {
        const int idx = PED::GET_PED_BONE_INDEX(e, bone);
        if (idx >= 0) w = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, idx);
    }
    if (!nearPed(w, root)) return knownHead ? kHead : kBody;
    const float above = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(e, FALSE);
    // Height of the bone above the ground (a standing adult: head 1.5-1.8 m, shoulders 1.4, hips 0.9).
    const float h = (above > 0.2f && above < 2.0f) ? w.z - (root.z - above) : w.z - root.z + 1.0f;
    *heightOut = h;
    const Vector3 local = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(e, w);
    if (knownHead || h > 1.52f) return kHead;
    if (h < 0.82f) return kLeg;
    if (std::fabs(local.x) > 0.24f) return kArm;
    return kBody;
}

void blood(const Entity& e, bool lots) {
    PED::APPLY_PED_DAMAGE_PACK(e, joaat("BigHitByVehicle"), 0.f, 1.f);
    if (lots) {
        PED::APPLY_PED_DAMAGE_PACK(e, joaat("Explosion_Large"), 0.f, 1.f);
        PED::APPLY_PED_DAMAGE_PACK(e, joaat("SCR_Torture"), 0.f, 1.f);
    }
}

// A punch with the force of the level wears a person down (see hurt: no one-hit kills since 2026-12-08).
// Where the punch landed is read at once (the game's last-damage record changes), what it does waits until the
// person is flying: in 1.3.1's play a killed person (head hits) never went loose and wasn't flung.
const Hit* g_ownHit = nullptr;  // where a move of Riptide Motion's lands: it knows, the game doesn't
bool g_ownNow = false;          // and one of them is playing, or just did: a punch of the game's own that slips in between still counts
int g_level = 1;
Hit readHit(const Entity& e) {
    if (g_ownHit) return *g_ownHit;
    Hit hit;
    hit.part = partHit(e, &hit.bone, &hit.h);
    return hit;
}

void killPed(const Ped& me, const Entity& e) {
    ENTITY::SET_ENTITY_HEALTH(e, 0, me, FALSE, FALSE);
    PED::APPLY_DAMAGE_TO_PED(e, 10000, 0, me, FALSE, fistHash(me));  // (ped, damage, armour first, by, ?, weapon)
}

// No one-hit kills (Dev-gu, 2026-12-08): every punch still throws and ragdolls, but takes only a share of the
// person's health (Strong 34%, Super 40%, Hulk 45%, a head hit 50%). With Punches Can Kill on, the punch that would
// take them to nothing kills: about the third to the body, the second to the head. A person left alive is proof
// against everything while they fly and land (3 s), so the landing doesn't finish what the punch didn't.
constexpr int kPunchShare[3] = {34, 40, 45};

// A head burst (Dev-gu, 2026-12-18): at Superhuman's Hulk strength, every punch to the face bursts the head.
// What does it in this build (tried in game 2026-12-18): a Heavy Sniper Rifle round of yours (Fairview FF-50) into
// the head, silent, with the last flag set. EXPLODE_PED_HEAD, blasts and other guns' rounds left the head on (the
// 1.5.0 try used GTA V's Heavy Sniper number, which isn't a weapon here). Without the last flag the round missed.
constexpr Hash kHeavySniperVI = 0xF6F083A9u;
int g_burstLogs = 0;

bool burstHead(const Ped& me, const Entity& e) {
    static const int kHeadBone = int(joaat("skel_head"));
    const Vector3 h = game::bone(e, kHeadBone);
    const Vector3 m = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float dx = m.x - h.x, dy = m.y - h.y;
    const float l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.05f || dist2(h, ENTITY::GET_ENTITY_COORDS(e, FALSE)) > 2.5f * 2.5f) return false;  // no head to aim at
    dx /= l, dy /= l;
    const Vector3 from = vec(h.x + dx * 0.5f, h.y + dy * 0.5f, h.z), to = vec(h.x - dx * 0.2f, h.y - dy * 0.2f, h.z);
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, to, 1000, TRUE, kHeavySniperVI, me, FALSE, 300.f, TRUE);
    return true;
}

// The same for an arm or a leg (Dev-gu, 2026-12-19): the round goes into the limb your fist or foot met. A hit on the
// chest or belly takes the limb closest to it. It comes from the limb's outer side, so their body isn't in its way.
const char* burstLimb(const Ped& me, const Entity& e, const Hit& hit, uint64_t now) {
    struct Seg { const char* name; int a, b; };
    static const Seg kSegs[] = {
        {"left upper arm", int(joaat("skel_l_upperarm")), int(joaat("skel_l_forearm"))},
        {"left forearm", int(joaat("skel_l_forearm")), int(joaat("skel_l_hand"))},
        {"right upper arm", int(joaat("skel_r_upperarm")), int(joaat("skel_r_forearm"))},
        {"right forearm", int(joaat("skel_r_forearm")), int(joaat("skel_r_hand"))},
        {"left thigh", int(joaat("skel_l_thigh")), int(joaat("skel_l_calf"))},
        {"left shin", int(joaat("skel_l_calf")), int(joaat("skel_l_foot"))},
        {"right thigh", int(joaat("skel_r_thigh")), int(joaat("skel_r_calf"))},
        {"right shin", int(joaat("skel_r_calf")), int(joaat("skel_r_foot"))},
    };
    static const int kHipsB = int(joaat("skel_pelvis"));
    const Vector3 root = ENTITY::GET_ENTITY_COORDS(e, FALSE), m = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    // Where it landed: the bone the game names when that's an arm or a leg, else where your fists and feet just were.
    Vector3 at{};
    bool named = false;
    if ((hit.part == kArm || hit.part == kLeg) && hit.bone) {
        at = game::bone(e, hit.bone);
        named = nearPed(at, root);
    }
    const Seg* best = nullptr;
    Vector3 p{};
    float bestD = 1e9f;
    for (const Seg& s : kSegs) {
        const Vector3 a = game::bone(e, s.a), b = game::bone(e, s.b);
        if (!nearPed(a, root) || !nearPed(b, root)) continue;
        const Vector3 mid = vec((a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2);
        float d = 1e8f;
        if (named) {
            d = dist2(at, mid);
        } else {
            for (const LimbTrail& r : g_trail) {
                if (!r.at || now - r.at > 500) continue;
                for (int i = 0; i < 4; ++i)
                    if (r.ok[i]) d = std::min(d, dist2(r.p[i], mid));
            }
        }
        if (d < bestD) bestD = d, best = &s, p = mid;
    }
    if (!best) return nullptr;
    // Outward from their hips, and towards you.
    const Vector3 hips = game::bone(e, kHipsB);
    const Vector3 mid = nearPed(hips, root) ? hips : root;
    float ox = p.x - mid.x, oy = p.y - mid.y, tx = m.x - p.x, ty = m.y - p.y;
    const float ol = std::sqrt(ox * ox + oy * oy), tl = std::sqrt(tx * tx + ty * ty);
    if (ol > 0.03f) ox /= ol, oy /= ol; else ox = oy = 0.f;
    if (tl > 0.05f) tx /= tl, ty /= tl; else tx = ty = 0.f;
    float dx = ox + tx, dy = oy + ty, l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.2f) dx = ox, dy = oy, l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.05f) return nullptr;
    dx /= l, dy /= l;
    const Vector3 from = vec(p.x + dx * 0.5f, p.y + dy * 0.5f, p.z), to = vec(p.x - dx * 0.2f, p.y - dy * 0.2f, p.z);
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, to, 1000, TRUE, kHeavySniperVI, me, FALSE, 300.f, TRUE);
    return best->name;
}
constexpr int kHeadShare = 50;
constexpr uint64_t kSurviveMs = 3000;

// Returns whether the punch was lethal.
// The share is taken from their health before the hit (preHp): the game's own punch has already taken a bite by
// the time they're flying, and in the 13:25-13:49 play (Dev-gu, 2026-12-08) every first punch read as lethal.
bool hurt(const Ped& me, const Entity& e, int lv, const Hit& hit, int preHp = -1) {
    const Part part = Part(hit.part);
    const int bone = hit.bone;
    const float h = hit.h;
    const int mx0 = ENTITY::GET_ENTITY_MAX_HEALTH(e, FALSE), hpNow = ENTITY::GET_ENTITY_HEALTH(e);
    const int hp = std::max(hpNow, preHp);         // before the game's own punch, when known
    const int mx = std::max(mx0, hp);              // a max that reads 0 or below the health: the health is the max
    const int bite = mx * (part == kHead ? kHeadShare : kPunchShare[std::clamp(lv, 0, 2)]) / 100;
    // At Hulk strength, every punch to the face bursts the head (Hulk Head Bursts, on by default). It's the kill itself: the round has to be what kills them, or the head stays on.
    const bool burst = hit.burst;
    const bool lethal = burst || (g_opt.punchesKill && (hp <= 0 || hp - bite <= 0));
    if (burst) {
        if (part == kHead && g_burstLogs < 16) ++g_burstLogs, logf("strength: head burst (a Hulk punch to the face)");
    } else if (lethal) {
        killPed(me, e);
    } else if (hp > 0) {
        ENTITY::SET_ENTITY_HEALTH(e, std::max(1, hp - bite), me, FALSE, FALSE);
        shield(e, GetTickCount64(), kSurviveMs);
    }
    // As much blood as before: lots on a head, on an arm or leg at Super and Hulk, and on anything at Hulk.
    if (g_opt.blood) blood(e, part == kHead || ((part == kArm || part == kLeg) && lv >= 1) || lv >= 2);
    if (lethal && g_opt.blood) GRAPHICS::_ADD_BLOOD_POOLS_FOR_PED(e);
    if (g_hitLogs < 16) {
        ++g_hitLogs;
        logf("strength: hit the %s (bone %d, %.2f m up), health %d before, %d now, max %d, takes %d%s", kPartName[part], bone, h,
             preHp, hpNow, mx0, bite, lethal ? ", killed" : ", hurt");
    }
    return lethal;
}

// A vehicle's body box from its model (GET_MODEL_DIMENSIONS), when it looks like a vehicle's: trailers, trucks and
// buses too (up to 25 m long). False: use a car's size.
bool modelBox(const Entity& car, float* x0, float* x1, float* y0, float* y1) {
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, car);  // GET_ENTITY_MODEL
    alignas(16) float mn[8] = {}, mx[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, model, &mn[0], &mx[0]);  // (model, Vector3* min, Vector3* max)
    const float w = mx[0] - mn[0], l = mx[1] - mn[1];
    if (!(w > 0.8f && w < 6.f && l > 1.5f && l < 25.f && mn[0] < 0.f && mx[0] > 0.f && mn[1] < 0.f && mx[1] > 0.f)) return false;
    *x0 = mn[0], *x1 = mx[0], *y0 = mn[1], *y1 = mx[1];
    return true;
}

// ---- enough punches blow a car up (Dev-gu, 2026-12-07) ---------------------------------------------------
struct CarHits {
    Entity car;
    int n;
    uint64_t last;
};
std::vector<CarHits> g_carHits;
int g_blowLogs = 0;
// Counts a punch on a working car; true when it's the one that blows it up (Advanced: Car Hits to Explode).
bool countCarHit(const Entity& car, uint64_t now) {
    const int need = g_opt.hitsToExplode;
    if (need <= 0) return false;
    g_carHits.erase(std::remove_if(g_carHits.begin(), g_carHits.end(), [&](const CarHits& h) {
                        return now - h.last > 30000 || !ENTITY::DOES_ENTITY_EXIST(h.car);
                    }), g_carHits.end());
    for (CarHits& h : g_carHits)
        if (h.car == car) {
            if (now - h.last < 500) return false;  // 1.16.1: the game's damage for the hit that just threw it
            h.last = now;
            if (++h.n < need) return false;
            h.n = 0;
            return true;
        }
    if (g_carHits.size() >= 32) g_carHits.erase(g_carHits.begin());
    g_carHits.push_back({car, 1, now});
    return need <= 1;
}
void blowUp(const Ped& me, const Entity& car, uint64_t now) {
    guardMe(me, now);  // you're blast-proof and can't be floored for 1.5 s
    // Let go of what the dents hold up (lifted health, engine and tank), so it can burn and explode.
    for (size_t i = 0; i < g_protected.size(); ++i)
        if (g_protected[i].car == car) {
            ENTITY::SET_ENTITY_MAX_HEALTH(car, g_protected[i].oldMax);
            ENTITY::SET_ENTITY_HEALTH(car, 1, Entity{}, FALSE, FALSE);
            g_protected.erase(g_protected.begin() + i);
            break;
        }
    for (Fling& f : g_flings)
        if (f.e == car) f.engineKeep = 0.f;
    VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_DAMAGE(car, FALSE);
    VEHICLE::SET_VEHICLE_EXPLODES_ON_HIGH_EXPLOSION_DAMAGE(car, TRUE);
    VEHICLE::EXPLODE_VEHICLE(car, TRUE, FALSE, Entity{});
    g_pendingBlows.push_back({car, now + 1500});
}

// ---- a dent where you hit a car ----------------------------------------------------------------------
void dent(const Ped& me, const Entity& car, int lv, uint64_t now, float* engineKeep, float force) {
    // 1.3.0's cars blew up from the blast, 1.3.1's (invincible) didn't dent: now its health is lifted for 4 s.
    VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(car, TRUE);
    VEHICLE::SET_VEHICLE_EXPLODES_ON_HIGH_EXPLOSION_DAMAGE(car, FALSE);
    VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_DAMAGE(car, TRUE);
    const float engine = VEHICLE::GET_VEHICLE_ENGINE_HEALTH(car);
    *engineKeep = std::max(150.f, engine * 0.7f);
    bool held = false;
    for (Protected& p : g_protected)
        if (p.car == car) p.until = now + 4000, held = true;
    if (!held && g_protected.size() < 16) {
        const int mx = ENTITY::GET_ENTITY_MAX_HEALTH(car, FALSE), hp = ENTITY::GET_ENTITY_HEALTH(car);
        g_protected.push_back({car, now + 4000, *engineKeep, mx > 0 ? mx : 1000, hp > 0 ? hp : 1000});
        ENTITY::SET_ENTITY_MAX_HEALTH(car, kLiftedHealth);
        ENTITY::SET_ENTITY_HEALTH(car, kLiftedHealth, Entity{}, FALSE, FALSE);
    }
    VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(car, 1000.f);
    // The point on the car's side nearest you: your place in the car's own axes, held inside a car-sized box,
    // then a little into the panel, away from you.
    const Vector3 a = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    const Vector3 l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car, a);
    float bx0 = -0.95f, bx1 = 0.95f, by0 = -2.3f, by1 = 2.3f;
    modelBox(car, &bx0, &bx1, &by0, &by1);  // a trailer or a truck: its own length and width
    Vector3 s = vec(std::clamp(l.x, bx0, bx1), std::clamp(l.y, by0, by1), std::clamp(l.z, -0.3f, 0.5f));
    const float ox = l.x - s.x, oy = l.y - s.y, ol = std::sqrt(ox * ox + oy * oy);
    if (ol > 0.01f) s.x -= ox / ol * 0.15f, s.y -= oy / ol * 0.15f;
    const Vector3 at = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car, s);
    guardMe(me, now);
    for (const Entity& o : g_nearCars)
        if (!(o == car) && ENTITY::DOES_ENTITY_EXIST(o)) shield(o, now);
    for (const Entity& o : g_nearPeds)
        if (ENTITY::DOES_ENTITY_EXIST(o)) shield(o, now);
    const float size = float(std::clamp(g_opt.dentPct, 10, 1000)) / 100.f;  // Advanced: Dent Size
    FIRE::ADD_EXPLOSION(at, 0, kDentSize[lv] * force * size, FALSE, TRUE, kDentShake[lv] * force * size);
    // Glass and doors on the side you hit (the game's numbering: 0 front left, 1 front right, 2 rear left,
    // 3 rear right; doors 4 bonnet, 5 boot).
    const bool right = l.x > 0, front = l.y > 0;
    const int corner = (front ? 0 : 2) + (right ? 1 : 0);
    if (lv >= 1 && force > 0.9f) VEHICLE::REMOVE_VEHICLE_WINDOW(car, corner);
    if (lv >= 2 && force > 0.9f) VEHICLE::SET_VEHICLE_DOOR_BROKEN(car, std::fabs(s.y) > by1 - 0.2f || s.y < by0 + 0.2f ? (front ? 4 : 5) : corner, FALSE);
    const float body = VEHICLE::GET_VEHICLE_BODY_HEALTH(car);
    if (body > 0.f) VEHICLE::SET_VEHICLE_BODY_HEALTH(car, std::max(50.f, body - 250.f * float(lv + 1) * force));
}

// Holding a gun (not a fist or a melee weapon): its melee move is a whip with the butt.
bool gunInHand(const Ped& me) {
    alignas(8) uint64_t w = 0;
    WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(&w), 0, TRUE);
    const Hash h = Hash(w & 0xFFFFFFFFull);
    return h != 0 && h != fistHash(me) && !WEAPON::IS_WEAPON_MELEE_WEAPON(h);
}

// The head burst is shot the moment the punch is counted, before they're thrown (1.15.1: Dev-gu punched a crowd,
// mostly in the face, and only one head burst; the log showed the round fired as they flew at 25 m/s, so it
// missed and two "burst" people landed alive). A fist or foot that touched their face counts as a face punch
// too, whatever bone the game's own record names (it named the hips for a fist that met them 0.44 m up).
void earlyBurst(const Ped& me, Fling& f, int lv, uint64_t now) {
    if (f.hit.burst || lv < 2 || (!g_opt.headBursts && !g_opt.limbBursts)) return;
    // A shove has no hit of its own: it counts here when a fist or foot of yours really swung.
    const bool shove = f.hit.part < 0;
    if (shove && (!g_opt.limbBursts || !swungLately(now, 900))) return;
    if (ENTITY::IS_ENTITY_DEAD(f.e) || ENTITY::GET_ENTITY_HEALTH(f.e) <= 0) return;
    bool face = f.hit.part == kHead;
    if (!face && !g_ownHit) limbTouch(f.e, now, 500, &face);
    if (face && g_opt.headBursts) {
        f.hit.burst = burstHead(me, f.e);
        if (f.hit.burst || !shove) f.hit.part = kHead;
        return;
    }
    if (face || !g_opt.limbBursts) return;  // a face punch with Head Bursts off: just a punch
    if (const char* limb = burstLimb(me, f.e, f.hit, now)) {
        f.hit.burst = true;
        if (f.hit.part < 0 || f.hit.part == kBody) f.hit.part = std::strstr(limb, "arm") ? kArm : kLeg;
        static int s_logs = 0;
        if (s_logs < 40) ++s_logs, logf("strength: limb burst: the %s (%s)", limb, f.why);
    }
}

void startFling(const Ped& me, const Entity& e, bool car, const char* why, int lv, uint64_t now, bool obj = false) {
    const bool punch = std::strncmp(why, "punch", 5) == 0;
    g_punchFlungAt = now;
    // The punch that blows the car up still dents and throws it (below); it goes up as this returns.
    struct BlowAfter {
        const Ped& me;
        const Entity& e;
        uint64_t now;
        bool on;
        ~BlowAfter() { if (on) blowUp(me, e, now); }
    } blowAfter{me, e, now, car && punch && ENTITY::IS_ENTITY_A_VEHICLE(e) && !ENTITY::IS_ENTITY_DEAD(e) && countCarHit(e, now)};
    for (Fling& f : g_flings)
        if (f.e == e) {  // already on its way (a shove the punch's damage came after): just the damage
            if (punch && std::strncmp(f.why, "punch", 5) != 0) {
                f.why = "shove, then punch";
                if (car && !obj && g_opt.dents) dent(me, e, lv, now, &f.engineKeep, 1.f);
                else f.hit = readHit(e), earlyBurst(me, f, lv, now);
            }
            return;
        }
    // Switched off in the pause menu (Throw People / Cars / Objects): a punch still dents, hurts or kills, but
    // nothing is thrown, and a shove does nothing.
    const bool allowed = car ? (obj ? g_opt.throwObjects : g_opt.throwCars) : g_opt.throwPeople;
    if (!allowed) {
        if (!punch) return;
        guardMe(me, now);
        if (car && !obj && g_opt.dents) {
            float keep = 0.f;
            dent(me, e, lv, now, &keep, 1.f);
        } else if (!car) {
            const Hit h = readHit(e);
            if (h.part >= 0) hurt(me, e, lv, h);
        }
        return;
    }
    if (g_flings.size() >= 8) return;
    guardMe(me, now);
    const Vector3 a = ENTITY::GET_ENTITY_COORDS(me, FALSE), b = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    float dx = b.x - a.x, dy = b.y - a.y;
    float l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.2f) {  // on top of each other: use the way you face
        const Vector3 f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        dx = f.x, dy = f.y;
        l = std::sqrt(dx * dx + dy * dy);
    }
    if (l < 0.01f) return;
    float keep = 0.f;
    Hit hit;
    if (car) {
        if (!obj && g_opt.dents) dent(me, e, lv, now, &keep, punch ? 1.f : 0.6f);  // a shove is a lot of force too
        vh::invoke<void>(kSetEntityDynamic, e, TRUE);
        vh::invoke<void>(kActivatePhysics, e);
    } else {
        PED::SET_PED_CAN_RAGDOLL(e, TRUE);
        PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(e, TRUE);
        if (punch) hit = readHit(e);
    }
    // A whip with a gun's butt hits less hard and flatter than a fist (Dev-gu, 1.4.0's play).
    const bool whip = punch && gunInHand(me);
    if (!car) g_personLast = e, g_personAt = now;
    Fling fl{e, car, obj, why, dx / l, dy / l, b, 0, 0, false, 0.f, keep, hit, false, whip ? 0.55f : 1.f,
             whip ? 0.15f : car ? kCarUp : kPedUp, -1};
    if (!car && !PED::IS_PED_RAGDOLL(e) && knockable(e)) {  // in a fight: into a ragdoll now, not next frame
        // Locked on in a fist fight, the game's paired melee move holds them on their feet until it ends, so the
        // throw came late (2026-12-07 log: "limp late", one "never limp"). That move is cleared first.
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(e, FALSE, FALSE);
        vh::invoke<void>(kTaskKnockedOut, e, 1.0f, FALSE);
        fl.knockedOut = true;
    }
    if (!car && punch && g_opt.spinPct > 0) {
        // The turn: where the fist or foot met them, from their middle, crossed with the way it pushed. A hit to the
        // head tips them over backwards, one to the legs takes their feet away, one off to a side twists them.
        Vector3 r = vec(0, 0, hit.h > 0.f ? hit.h - 1.0f : 0.25f);
        Vector3 push = vec(fl.dx, fl.dy, 0.15f);
        const char* with = "no limb";
        if (swungLately(now, 700) && g_limbIdx >= 0) {
            const Limb& l = g_limbs[g_limbIdx];
            with = l.name;
            const Vector3 c = vec(l.at.x - b.x, l.at.y - b.y, l.at.z - b.z);
            if (c.x * c.x + c.y * c.y < 1.3f * 1.3f) {
                // only how far to the side it is of the line from you to them (the rest is reach, not where it hit)
                const float side = std::clamp(c.x * fl.dy - c.y * fl.dx, -0.35f, 0.35f);
                r = vec(side * fl.dy, -side * fl.dx, std::clamp(c.z, -0.9f, 0.75f));
            }
            push = vec(push.x + 0.6f * g_limbDir.x, push.y + 0.6f * g_limbDir.y, push.z + 0.6f * g_limbDir.z);
        }
        const float pl = std::sqrt(push.x * push.x + push.y * push.y + push.z * push.z);
        const float s = (lv == 0 ? 13.f : lv == 1 ? 17.f : 22.f) * fl.power * float(std::clamp(g_opt.spinPct, 0, 300)) / 100.f / std::max(0.1f, pl);
        Vector3 w = vec((r.y * push.z - r.z * push.y) * s, (r.z * push.x - r.x * push.z) * s, (r.x * push.y - r.y * push.x) * s);
        const float wl = std::sqrt(w.x * w.x + w.y * w.y + w.z * w.z), most = 25.f;
        if (wl > most) w = vec(w.x * most / wl, w.y * most / wl, w.z * most / wl);
        fl.spin = w;
        if (g_flingLogs < 60)
            logf("strength: %s at %.1f m/s, met them %.2f m up from the middle, %.2f m to the side: turn %.1f rad/s", with, g_limbTop, r.z,
                 std::sqrt(r.x * r.x + r.y * r.y), std::min(wl, most));
    }
    g_flings.push_back(fl);
    if (!car) earlyBurst(me, g_flings.back(), lv, now);
}

// Turns a limp body, and measures how far it has turned (hips to head).
void spinBody(Fling& f) {
    static const int kHips = int(joaat("skel_pelvis")), kHead = int(joaat("skel_head"));
    const Vector3 a = game::bone(f.e, kHips), b = game::bone(f.e, kHead);
    Vector3 ax = vec(b.x - a.x, b.y - a.y, b.z - a.z);
    const float l = std::sqrt(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z);
    if (l > 0.1f && l < 2.f) {
        ax = vec(ax.x / l, ax.y / l, ax.z / l);
        if (f.axis.x || f.axis.y || f.axis.z)
            f.turned += std::acos(std::clamp(ax.x * f.axis.x + ax.y * f.axis.y + ax.z * f.axis.z, -1.f, 1.f)) * 57.3f;
        f.axis = ax;
    }
    const Vector3& w = f.spin;
    if (f.spins >= 10 || (!w.x && !w.y && !w.z)) return;
    ++f.spins;
    if (g_spinMode == 1) {
        ENTITY::SET_ENTITY_ANGULAR_VELOCITY(f.e, w);
    } else if (g_spinMode == 2) {
        const Vector3 p = vec(ax.x * 0.6f, ax.y * 0.6f, ax.z * 0.6f);
        const float k = 0.25f;
        const Vector3 v = vec((w.y * p.z - w.z * p.y) * k, (w.z * p.x - w.x * p.z) * k, (w.x * p.y - w.y * p.x) * k);
        ENTITY::APPLY_FORCE_TO_ENTITY(f.e, 1, v, p, 0, FALSE, FALSE, TRUE, FALSE, TRUE);
        ENTITY::APPLY_FORCE_TO_ENTITY(f.e, 1, vec(-v.x, -v.y, -v.z), vec(-p.x, -p.y, -p.z), 0, FALSE, FALSE, TRUE, FALSE, TRUE);
    }
}

void finish(const Fling& f, float T) {
    if (g_flingLogs >= 60) return;  // enough lines per session to tune the strength from one play
    ++g_flingLogs;
    const Vector3 now = ENTITY::GET_ENTITY_COORDS(f.e, FALSE);
    logf("strength: %s %s: moved %.1f m in %d frames, top speed %.1f m/s (asked %.0f), velocity given %d times%s%s%s%s",
         f.obj ? "object" : f.car ? "car" : "person", f.why, std::sqrt(dist2(now, f.start)), f.frame, f.best, T, f.velocitySets,
         f.car ? "" : f.knockedOut ? ", knocked out first" : "",
         f.car ? "" : f.looseAt >= 0 ? (f.looseAt <= 2 ? ", limp at once" : f.looseAt <= 8 ? ", limp within 8 frames" : ", limp late") : ", never limp",
         f.engineKeep > 0.f ? ", dented" : "",
         f.car ? "" : PED::IS_PED_DEAD_OR_DYING(f.e, TRUE) ? ", dead" : ", alive");
    if (!f.car) logf("strength: their body turned %.0f degrees", f.turned);
}

void tickFlings(const Ped& me, int level) {
    const int lv = std::clamp(level, 0, 2);
    for (size_t i = 0; i < g_flings.size();) {
        Fling& f = g_flings[i];
        if (!ENTITY::DOES_ENTITY_EXIST(f.e)) {
            g_flings.erase(g_flings.begin() + i);
            continue;
        }
        const int pct = std::clamp(f.car ? g_opt.carForcePct : g_opt.pedForcePct, 10, 1000);  // Advanced: Throw Force
        const float T = (f.car && !f.obj ? kCarSpeed[lv] : kPedSpeed[lv]) * f.power * float(pct) / 100.f, up = f.up;
        const float sp = ENTITY::GET_ENTITY_SPEED(f.e);
        f.best = std::max(f.best, sp);
        const Vector3 v = vec(f.dx * T, f.dy * T, T * up);
        if (f.car) {
            if (f.frame < kCarFrames) {
                if (f.frame == 0 || sp < T * 0.8f) {
                    if (f.frame % 2 == 0) vh::invoke<void>(kActivatePhysics, f.e);
                    ENTITY::SET_ENTITY_VELOCITY(f.e, v);
                    if (f.frame < 2 && (f.spin.x || f.spin.y || f.spin.z)) ENTITY::SET_ENTITY_ANGULAR_VELOCITY(f.e, f.spin);
                    ++f.velocitySets;
                }
            }
            if (f.engineKeep > 0.f && VEHICLE::GET_VEHICLE_ENGINE_HEALTH(f.e) < f.engineKeep)
                VEHICLE::SET_VEHICLE_ENGINE_HEALTH(f.e, f.engineKeep);  // dented, not burning
        } else if (f.velocitySets == 0 || (f.velocitySets < 3 && sp < T * 0.5f)) {
            const bool loose = PED::IS_PED_RAGDOLL(f.e) != FALSE;
            if (loose && f.looseAt < 0) f.looseAt = f.frame;
            if (loose) {
                ENTITY::SET_ENTITY_VELOCITY(f.e, v);
                ++f.velocitySets;
            } else if (!f.knockedOut) {  // in a fight: drop them into a ragdoll first
                if (knockable(f.e)) vh::invoke<void>(kTaskKnockedOut, f.e, 1.0f, FALSE);
                f.knockedOut = true;
            } else if (f.frame < kPedFrames) {
                if (f.frame == 3 && knockable(f.e)) {  // still on their feet: once more, from a clean slate
                    TASK::CLEAR_PED_TASKS_IMMEDIATELY(f.e, FALSE, FALSE);
                    vh::invoke<void>(kTaskKnockedOut, f.e, 1.0f, FALSE);
                }
                const float k = std::min(30.f, 0.5f * std::pow(1.5f, float(f.frame)));
                ENTITY::APPLY_FORCE_TO_ENTITY(f.e, 0, vec(f.dx * k, f.dy * k, up * k), vec(0, 0, 0), 0, FALSE, TRUE,
                                              TRUE, FALSE, TRUE);
            }
        }
        if (!f.car && f.looseAt >= 0) spinBody(f);
        if (!f.car && f.hit.part >= 0 && (f.velocitySets > 0 || f.frame >= kPedFrames)) {
            f.kill = hurt(me, f.e, lv, f.hit, f.preHp);  // flying now (or never will be): now the kill
            f.hit.part = -1;
        }
        // In 1.3.2 people killed mid-knockout often got up alive: the kill is repeated until it takes.
        if (f.kill && f.frame % 8 == 7 && !PED::IS_PED_DEAD_OR_DYING(f.e, TRUE)) killPed(me, f.e);
        if (++f.frame < kMeasureFrames + (f.car ? 0 : kPedFrames - kCarFrames)) {
            ++i;
            continue;
        }
        finish(f, T);
        g_flings.erase(g_flings.begin() + i);
    }
}

bool inFront(const Ped& me, const Vector3& at, const Entity& e, float reach) {
    const Vector3 b = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    if (dist2(b, at) > reach * reach) return false;
    const Vector3 f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
    const float dx = b.x - at.x, dy = b.y - at.y, l = std::sqrt(dx * dx + dy * dy);
    return l < 0.5f || (dx * f.x + dy * f.y) / l > 0.3f;  // roughly in front of you
}

// A car's body box from its model (GET_MODEL_DIMENSIONS), kept when it looks like a vehicle's; else 1.9 x 4.6 m.
void carBox(const Entity& car, Known& k) {
    if (k.box) return;
    k.box = true;
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, car);  // GET_ENTITY_MODEL
    alignas(16) float mn[8] = {}, mx[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, model, &mn[0], &mx[0]);  // (model, Vector3* min, Vector3* max)
    const float w = mx[0] - mn[0];
    k.narrow = w > 0.05f && w < 1.3f;
    modelBox(car, &k.bx0, &k.bx1, &k.by0, &k.by1);
}

// How far you are from the side of a car (its body box), and whether you face it.
float carGap(const Ped& me, const Entity& car, const Known& k, bool* facing) {
    const Vector3 a = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    const Vector3 l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car, a);
    const float ox = std::max({0.f, k.bx0 - l.x, l.x - k.bx1}), oy = std::max({0.f, k.by0 - l.y, l.y - k.by1});
    const Vector3 b = ENTITY::GET_ENTITY_COORDS(car, FALSE), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
    const float dx = b.x - a.x, dy = b.y - a.y, dl = std::sqrt(dx * dx + dy * dy);
    *facing = dl < 0.5f || (dx * f.x + dy * f.y) / dl > 0.2f;
    return std::sqrt(ox * ox + oy * oy);
}

// 1.16.1 (Dev-gu, 2026-12-18: "a slight delay from kicking and pushing vehicles"): the game records no damage for most
// kicks and punches at a car's body, and those waited for kPressWait. Now the car goes when your fist or foot meets its
// body box: as the swing slows down against it, 80 ms after the first touch at the latest.
constexpr float kCarTouch = 0.2f;      // m from the box: a hand or foot bone is that far from its knuckles or toes
constexpr uint64_t kCarTouchMost = 80;
constexpr uint64_t kCarPressWait = 250, kCarSettle = 120;  // a swing that never came that close: once it's over
uint64_t g_carTouchAt = 0;             // when this press's swing first met g_carTouch
Entity g_carTouch;
Entity carContact(const Ped& me, uint64_t now) {
    if (g_carTouchAt && g_carTouchAt < g_pressAt) g_carTouchAt = 0;
    if (!g_limbAt || g_limbAt < g_pressAt || g_limbIdx < 0) return Entity{};
    const Limb& l = g_limbs[g_limbIdx];
    if (!g_carTouchAt && l.has && now - g_limbAt < 60) {
        float best = kCarTouch;
        for (const Entity& e : g_nearCars) {
            if (!ENTITY::DOES_ENTITY_EXIST(e) || flinging(e)) continue;
            bool isNew = false, facing = false;
            Known& k = known(e, now, &isNew);
            carBox(e, k);
            if (carGap(me, e, k, &facing) > 1.2f || !facing) continue;
            const Vector3 c = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(e, l.at);
            const float ox = std::max({0.f, k.bx0 - c.x, c.x - k.bx1}), oy = std::max({0.f, k.by0 - c.y, c.y - k.by1});
            const float d = std::sqrt(ox * ox + oy * oy);
            if (d < best) best = d, g_carTouch = e, g_carTouchAt = now;
        }
    }
    if (!g_carTouchAt) return Entity{};
    const float sp = std::sqrt(l.vel.x * l.vel.x + l.vel.y * l.vel.y + l.vel.z * l.vel.z);
    if (sp > 0.7f * g_limbTop && now - g_carTouchAt < kCarTouchMost) return Entity{};
    return ENTITY::DOES_ENTITY_EXIST(g_carTouch) && !flinging(g_carTouch) ? g_carTouch : Entity{};
}

// The press being followed (g_pressAt): once kPressWait is over and it threw nothing, what it should have hit.
Entity followPress(const Ped& me, const Vector3& at, uint64_t now, bool melee, bool shot, bool vehicleUse) {
    if (g_ownNow) return g_pressAt = 0, g_pressDown = true, Entity{};
    const bool down = attackPressed() || closePressed();
    if (down && !g_pressDown && !g_pressAt) g_pressAt = now, g_pressMelee = false, g_pressClose = closePressed();
    g_pressDown = down;
    if (!g_pressAt) return Entity{};
    g_pressMelee = g_pressMelee || melee || PED::IS_PED_IN_MELEE_COMBAT(me);
    const char* drop = PED::IS_PED_JUMPING(me) || ENTITY::IS_ENTITY_IN_AIR(me) ? "jump"
                     : shot || WEAPON::IS_PED_ARMED(me, 6)                     ? "gun"
                     : vehicleUse                                             ? "vehicle"
                     : PED::IS_PED_RAGDOLL(me)                                ? "down"
                     : g_punchFlungAt >= g_pressAt                            ? "thrown"
                                                                              : nullptr;
    const bool swung = g_limbAt && g_limbAt >= g_pressAt;
    bool alone = true;  // nobody close: a swing with X can only be meant for a vehicle
    for (const Entity& e : g_nearPeds)
        if (ENTITY::DOES_ENTITY_EXIST(e) && !ENTITY::IS_ENTITY_DEAD(e) && !PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) &&
            dist2(ENTITY::GET_ENTITY_COORDS(e, FALSE), at) < 1.6f * 1.6f) alone = false;
    const bool carPress = g_pressClose && alone;
    if (!drop && carPress) {
        const Entity c = carContact(me, now);
        if (c.valid()) {
            logf("strength: your %s met a vehicle: thrown %lld ms after the press, %lld ms after the touch", g_limbs[g_limbIdx].name,
                 (long long)(now - g_pressAt), (long long)(now - g_carTouchAt));
            g_pressAt = 0;
            return c;
        }
    }
    const uint64_t wait = carPress ? kCarPressWait : kPressWait, settle = carPress ? kCarSettle : kSwingSettle;
    if (!drop && !(now - g_pressAt >= wait && swung && now - g_limbAt >= settle) && now - g_pressAt < kPressMost) return Entity{};
    const uint64_t pressAge = now - g_pressAt;
    g_pressAt = 0;
    // 1.14.1: a car on its roof or side right in front of you (Dev-gu, 2026-12-17: kicking a flipped car did
    // nothing). The game plays no kick at one, so no fist or foot moves and nothing was thrown: the press itself is
    // the kick, a car on its wheels still needs a real swing. Wrecks count too (a flipped car is often one).
    if (!drop && !swung) {
        Entity flipped;
        float gapBest = 1.2f;
        for (const Entity& e : g_nearCars) {
            if (!ENTITY::DOES_ENTITY_EXIST(e) || flinging(e)) continue;
            const Vector3 o = ENTITY::GET_ENTITY_COORDS(e, FALSE), u = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, vec(0.f, 0.f, 1.f));
            if (u.z - o.z > 0.5f) continue;  // on its wheels
            bool isNew = false, facing = false;
            Known& k = known(e, now, &isNew);
            carBox(e, k);
            const float gap = carGap(me, e, k, &facing);
            if (facing && gap < gapBest) gapBest = gap, flipped = e;
        }
        if (flipped.valid()) {
            logf("strength: a press at a car on its roof or side %.1f m away: counted as a kick", gapBest);
            return flipped;
        }
    }
    if (drop || !swung) {  // no fist or foot of yours moved: nobody was hit
        if (g_oneLogs < 20 && (!drop || drop[0] == 'j')) ++g_oneLogs, logf("strength: a press with no swing of yours (%s): nobody was hit", drop ? drop : "no fist or foot moved");
        return Entity{};
    }
    Entity best;
    float bestD = 1.6f;
    // Someone: only in a fight or a melee move (X next to people can also be a greeting).
    g_pressFace = false;
    if (g_pressMelee) for (const Entity& e : g_nearPeds) {
        if (!ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e) || riptideIsBodyguard(e.a, e.b)) continue;
        if (PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE) || e == PLAYER::VI_GET_SECONDARY_PLAYER_PED()) continue;
        const Vector3 pe = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        const float d = std::sqrt(dist2(pe, at));
        // 1.14.1: the fist or foot has to have reached them (Dev-gu, 2026-12-17: people flew on a swing that
        // never met them, so their hit didn't play out).
        // 1.15.1: and touched them, not just came near (a fist within 0.4 m of their head or body).
        bool face = false;
        const float touch = limbTouch(e, now, 1200, &face);
        if (d < bestD && inFront(me, at, e, 1.6f) && touch < 0.4f) best = e, bestD = d, g_pressFace = face;
        else if (d < bestD && g_oneLogs < 20) ++g_oneLogs, logf("strength: a press near someone %.1f m away, but no fist or foot of yours touched them (closest %.2f m): not thrown", d, touch);
    }
    float gapBest = 99.f;
    if (!best.valid() && g_pressClose)
        for (const Entity& e : g_nearCars) {
            if (!ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e)) continue;
            bool isNew = false, facing = false;
            Known& k = known(e, now, &isNew);
            carBox(e, k);
            const float gap = carGap(me, e, k, &facing);
            if (facing && gap < gapBest) gapBest = gap, best = gap <= 0.9f ? e : Entity{};
        }
    logf("strength: a press threw nothing in %lld ms: melee %d, fight %d, %.1f m/s, person %.1f m, vehicle %.1f m: %s", (long long)pressAge, g_pressMelee ? 1 : 0,
         PED::IS_PED_IN_MELEE_COMBAT(me) ? 1 : 0, ENTITY::GET_ENTITY_SPEED(me), bestD < 1.6f ? bestD : -1.f, gapBest < 99.f ? gapBest : -1.f,
         best.valid() ? "counted as a hit" : "nothing in front");
    return best;
}

// ---- everything else in reach: wrecks, props, whatever the nearby lists leave out ------------------------
// 1.3.3's play: a kicked wreck didn't move (wrecks aren't handled by the car code, props weren't handled at all).
// Three short rays from you (chest, waist, shin height, 1.4 m ahead) find what's right in front of you; then what
// you strike (its damage flag) or knock moving away from you is thrown. Ped rays are left to the people code.
struct Touch {
    Entity e;
    uint64_t seen;
    Vector3 pos;
    uint64_t posAt;
    float speed;
};
std::vector<Touch> g_touch;

bool inList(const std::vector<Entity>& v, const Entity& e) {
    for (const Entity& x : v)
        if (x == e) return true;
    return false;
}

Entity probe(const Ped& me, const Vector3& from, const Vector3& to) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, me, 7);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    // GET_SHAPE_TEST_RESULT (handle, &hit, &end, &normal, &entity): status 2 is done (Kerosene, seen in game).
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, &hit[0], &end[0], &normal[0], &ent[0], FALSE);
    Entity e;
    if (st == 2 && (hit[0] & 0xFF)) {
        e.a = ent[0];
        e.b = ent[1];
    }
    return e;
}

void tickTouch(const Ped& me, const Vector3& at, uint64_t now, int lv, bool shotRecently, bool swing,
               bool nearVehicleUse) {
    const Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
    // Head, chest, waist and shin height (at is about 1 m off the ground): a trailer's box is above your waist,
    // and the lower rays only met its wheels.
    const float heights[4] = {0.75f, 0.35f, 0.f, -0.55f};
    for (float z : heights) {
        const Entity e = probe(me, vec(at.x, at.y, at.z + z), vec(at.x + fw.x * 1.6f, at.y + fw.y * 1.6f, at.z + z));
        if (!e.valid() || e == me || !ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_A_PED(e)) continue;
        bool known = false;
        for (Touch& t : g_touch)
            if (t.e == e) t.seen = now, known = true;
        if (known || g_touch.size() >= 8) continue;
        Touch t{};
        t.e = e;
        t.seen = now;
        g_touch.push_back(t);
        ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(e);  // a flag from before it was in front of you doesn't count
    }
    for (Touch& t : g_touch) {
        if (!ENTITY::DOES_ENTITY_EXIST(t.e) || flinging(t.e)) continue;
        const bool veh = ENTITY::IS_ENTITY_A_VEHICLE(t.e) != FALSE;
        const bool wreck = veh && ENTITY::IS_ENTITY_DEAD(t.e);
        if (veh && !wreck && inList(g_nearCars, t.e)) continue;  // a working car: the car code has it
        const Vector3 p = ENTITY::GET_ENTITY_COORDS(t.e, FALSE);
        const float speed = ENTITY::GET_ENTITY_SPEED(t.e), before = t.speed;
        const float rx = p.x - at.x, ry = p.y - at.y, rl = std::sqrt(rx * rx + ry * ry);
        float away = 0.f;
        if (t.posAt && now > t.posAt && rl > 0.05f)
            away = ((p.x - t.pos.x) * rx + (p.y - t.pos.y) * ry) / rl / (float(now - t.posAt) / 1000.f);
        const bool tracked = t.posAt != 0;
        t.pos = p;
        t.posAt = now;
        t.speed = speed;
        const char* why = nullptr;
        if (ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(t.e, me, TRUE, FALSE)) {
            ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(t.e);
            // a burning wreck keeps taking damage "from you" after a Molotov: only a move of yours counts (1.5.3)
            const bool burning = FIRE::IS_ENTITY_ON_FIRE(t.e) || FIRE::GET_NUMBER_OF_FIRES_IN_RANGE(p, 5.f) > 0;
            // 1.6.0: a move of yours always (walking into a bin or a sign "damages" it too)
            (void)burning;
            if (!shotRecently && recentMove(now)) why = "punch";
        } else if (tracked && before < 0.15f && speed > 0.3f && away > 0.15f && rl < 3.5f && swing && !nearVehicleUse &&
                   g_opt.shoves) {
            why = "knock";  // your melee move set it moving (1.6.2: not just walking into it)
        }
        if (!why) continue;
        if (!veh && ENTITY::_IS_ENTITY_FROZEN(t.e)) continue;  // bolted down (poles, signs): stays put
        startFling(me, t.e, true, why, lv, now, !veh);
    }
    g_touch.erase(std::remove_if(g_touch.begin(), g_touch.end(), [&](const Touch& t) { return now - t.seen > 2000; }),
                  g_touch.end());
}

// No guns for you from a fight, layer 1 (see noSnatching): people near you keep their guns when they go down (once each, as they come near).
void noDrops(const Entity& e) {
    WEAPON::SET_PED_DROPS_WEAPONS_WHEN_DEAD(e, 0, FALSE);
    WEAPON::SET_ALLOW_ANY_WEAPON_DROP(e, FALSE);
}

// Punches and kicks only (Dev-gu, 1.6.4): no disarms. The game picks a disarm (you grab their gun or knife) when
// you swing at someone holding a weapon close to you, so a person within No-Disarm Distance (3 m) puts their weapon away
// every frame they're that close; they draw it again when you step back. Your punches and kicks are left alone.
int g_disarmLogs = 0;
void noDisarm(const Entity& e) {
    alignas(8) uint64_t cell = 0;
    WEAPON::GET_CURRENT_PED_WEAPON(e, reinterpret_cast<Any>(&cell), 0, TRUE);
    const Hash h = Hash(cell & 0xFFFFFFFFull);
    Hash fist = WEAPON::_GET_DEFAULT_UNARMED_WEAPON_HASH(e);
    if (!fist) fist = 0x5595784Fu;  // "Unarmed"
    if (h == 0 || h == fist || h == 0x5595784Fu) return;
    WEAPON::SET_CURRENT_PED_WEAPON(e, fist, TRUE, 0, FALSE, FALSE, 0);
    if (g_disarmLogs < 6) ++g_disarmLogs, logf("strength: someone close to you put away a weapon (0x%08X): no disarms", unsigned(h));
}

void tickStrength(const State& s, const Ped& me, uint64_t now) {
    if (!s.on[mods::kStrength]) {
        g_known.clear();
        g_nearPeds.clear();
        g_nearCars.clear();
        g_flings.clear();
        g_touch.clear();
        g_wasMelee = false;
        const bool dents = hulk::active();  // the Hulk's hits dent cars too (dentCar): what holds them up runs out by itself
        tickProtected(dents ? now : UINT64_MAX);  // let any held car go
        tickShielded(dents ? now : UINT64_MAX);
        return;
    }
    const int lv = g_level = std::clamp(s.level[mods::kStrength], 0, 2);
    static uint64_t ownAt = 0;
    if (strike::active() || hero::flying()) ownAt = now;
    g_ownNow = g_own && ownAt && now - ownAt < 500;
    if (PED::IS_PED_SHOOTING(me)) g_lastShot = now;
    if (!PED::IS_PED_ON_FOOT(me)) g_vehicleUseAt = now;  // driving or riding: the calm after getting out starts here
    if (PED::IS_PED_ON_FOOT(me)) {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
        scanNear(me, at);  // every frame: a hit is seen a frame sooner
        tickLimbs(me, now);
        {
            const bool down = attackPressed() || closePressed();
            if (down && !g_edgeDown) g_pressEdgeAt = now;
            g_edgeDown = down;
        }
        const Ped other = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
        const bool shotRecently = now - g_lastShot < 500;
        const bool melee = vh::invoke<BOOL>(kRunningMeleeTask, me) != FALSE;
        const bool meleeStart = melee && !g_wasMelee;
        g_wasMelee = melee;
        if (meleeStart) guardMe(me, now), g_swingAt = now;  // whatever you're swinging at can't knock you down
        // In a fist fight counts too: the game's melee task flag misses some moves (2026-12-07 log: punches in a
        // crowd fight all read "no punch or kick of yours").
        if (PED::IS_PED_IN_MELEE_COMBAT(me)) g_fightAt = now;
        if (melee || PED::IS_PED_IN_MELEE_COMBAT(me)) g_meleeSeenAt = now, g_meleeEver = true;
        // 1.6.2: the game's melee task stays on for a while after a fight, so "in melee" alone flung cars and
        // things you walked up to after a fight. Now only a move that just started (or a hit that just landed)
        // counts, and nothing is flung by touch while you're using a vehicle: getting in or out, or standing on
        // or in one (a bus).
        // Shoves need an attack you pressed (Dev-gu, 2026-12-08: two people thrown in a club with no button pressed;
        // the game runs melee moves by itself there, pushing through the crowd). A punch that does damage doesn't.
        if (g_ownNow) g_attackAt = 0;
        else if (attackPressed()) g_attackAt = now;
        if (g_ownNow || PED::IS_PED_JUMPING(me) || ENTITY::IS_ENTITY_IN_AIR(me)) g_closeAt = 0;
        else if (closePressed()) g_closeAt = now;  // 1.6.3: running too (a punch on the run was refused)
        const bool pressed = g_attackAt && now - g_attackAt < kAttackWindow;
        const bool swing = melee && now - g_swingAt < kSwing && pressed;
        const Entity entering = PED::GET_VEHICLE_PED_IS_ENTERING(me, FALSE);
        if (PED::IS_PED_ON_VEHICLE(me, FALSE) || PED::IS_PED_GETTING_INTO_A_VEHICLE(me) ||
            (entering.valid() && ENTITY::DOES_ENTITY_EXIST(entering)))
            g_vehicleUseAt = now;
        const bool nearVehicleUse = g_vehicleUseAt && now - g_vehicleUseAt < kVehicleCalm;
        Entity missed = followPress(me, at, now, melee, shotRecently, nearVehicleUse);
        // 1.14.1: a person a press counted as hit flies once your move has played out (the game's hit and its
        // reaction first; Dev-gu, 2026-12-17: they flew and the animation didn't play out), at most 0.8 s later.
        static Entity s_waitPed;
        static uint64_t s_waitAt = 0;
        if (missed.valid() && ENTITY::IS_ENTITY_A_PED(missed)) s_waitPed = missed, s_waitAt = now, missed = Entity{};
        if (s_waitPed.valid() && !missed.valid()) {
            if (!ENTITY::DOES_ENTITY_EXIST(s_waitPed) || now - s_waitAt > 2000) s_waitPed = Entity{};
            else if (!melee || now - s_waitAt >= 800) missed = s_waitPed, s_waitPed = Entity{};
        }
        // Two people the same swing touched: the one your fist or foot is nearest to is the one you hit.
        Entity struck;
        float struckD = 99.f;
        for (const Entity& e : g_nearPeds) {
            if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ANY_PED(e) || !ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(e, me, TRUE, FALSE)) continue;
            Vector3 from = at;
            if (swungLately(now, 400) && g_limbIdx >= 0) from = g_limbs[g_limbIdx].at;
            const Vector3 p = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float dd = std::sqrt((p.x - from.x) * (p.x - from.x) + (p.y - from.y) * (p.y - from.y));
            if (dd < struckD) struckD = dd, struck = e;
        }
        for (const Entity& e : g_nearPeds) {
            if (!ENTITY::DOES_ENTITY_EXIST(e)) continue;
            bool isNew = false;
            Known& k = known(e, now, &isNew);
            if (isNew && g_opt.fistsOnly) noDrops(e);  // nothing for you to pick up when they go down
            const Vector3 pe = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float ddx = pe.x - at.x, ddy = pe.y - at.y, d = std::sqrt(ddx * ddx + ddy * ddy);
            float away = 0.f;
            if (!isNew && k.posAt && now > k.posAt && d > 0.05f)
                away = ((pe.x - k.pos.x) * ddx + (pe.y - k.pos.y) * ddy) / d / (float(now - k.posAt) / 1000.f);
            const float awayBefore = k.away;
            k.away = away;
            k.pos = pe;
            k.posAt = now;
            const int hpBefore = k.hp, hpNow = ENTITY::GET_ENTITY_HEALTH(e);
            k.hp = hpNow;
            if (e == other || PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) continue;
            // Your bodyguards are never thrown or burst by your punches (2026-12-07 log: in a crowd of 30, two guards
            // standing next to the person you were fighting took the hit, head explode and all).
            // Their damage flags are left alone: Bodyguards reads them to see who is shooting your guards (clearing them
            // here hid every attacker of the squad, 2026-12-07: 13 guards shot before anyone was seen).
            if (riptideIsBodyguard(e.a, e.b)) continue;
            if (g_opt.noDisarms && d < float(std::clamp(g_opt.noDisarmM, 1, 20)) && !ENTITY::IS_ENTITY_DEAD(e) &&
                !riptideIsBodyguard(e.a, e.b))  // your bodyguards keep their guns out
                noDisarm(e);
            bool hit = false;
            const char* why = "punch";
            if (missed.valid() && e == missed && !swingSpent(e, now)) {
                startFling(me, e, false, "punch (no damage recorded)", lv, now), g_swingAt = now;
                // No damage record to read where it landed: where your fist or foot touched them says (1.15.1).
                for (Fling& f : g_flings)
                    if (f.e == e) f.hit.part = g_pressFace ? kHead : kBody, f.hit.bone = 0, f.hit.h = -1.f, earlyBurst(me, f, lv, now);
                k.contactAt = 0;
                continue;
            }
            if (ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ANY_PED(e) && ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(e, me, TRUE, FALSE)) {
                hit = !isNew && !shotRecently;  // not from before it came near, not a gunshot
                // No melee move of yours in the last 1.5 s (a greeting, a bump): not a punch, nobody is thrown.
                // No melee move of yours in the last 1.5 s and hardly any health lost (a greeting, a bump): nobody is thrown.
                // 1.6.0: damage counts only with a punch or kick of yours in the last 1.5 s (an attack you pressed,
                // or the game's melee move). Before, damage of 8 or more counted on its own, and running or barging
                // into people, or a car door, threw them (still false throws, Dev-gu 2026-12-14).
                if (hit && !recentMove(now)) {
                    hit = false;
                    if (g_skipLogs < 8) ++g_skipLogs, logf("strength: damage on someone %.1f m away with no punch or kick of yours (health %d -> %d; in a fight %d, attack %lld ms ago, X %lld ms ago): not thrown", d, hpBefore, hpNow,
                                                              PED::IS_PED_IN_MELEE_COMBAT(me) ? 1 : 0, g_attackAt ? (long long)(now - g_attackAt) : -1LL, g_closeAt ? (long long)(now - g_closeAt) : -1LL);
                }
                if (hit && !swungLately(now, 700)) {
                    hit = false;
                    if (g_oneLogs < 20) ++g_oneLogs, logf("strength: damage on someone %.1f m away, but no fist or foot of yours swung: not thrown", d);
                }
                if (hit && (!(e == struck) || swingSpent(e, now))) {
                    hit = false;
                    if (g_oneLogs < 20) ++g_oneLogs, logf("strength: the same swing touched someone else %.1f m away: one person a swing", d);
                }
                if (hit && d <= kPedReach) {
                    startFling(me, e, false, why, lv, now), g_swingAt = now;  // reads the hit bone first
                    for (Fling& f : g_flings)
                        if (f.e == e && f.preHp < 0) f.preHp = hpBefore;
                }
                ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(e);                         // the flag stays set otherwise
                k.contactAt = 0;
                continue;
            }
            if (isNew || flinging(e) || now - g_flungAt[0] < 1200 || d > 2.6f || nearVehicleUse || !g_opt.shoves) {
                k.contactAt = 0;
                continue;
            }
            // Your melee move reached them: if no damage follows within kShoveWait, it was a shove.
            if (swing && !k.contactAt && d < 1.9f && inFront(me, at, e, 1.9f)) k.contactAt = now;
            if (k.contactAt && now - k.contactAt >= kShoveWait) {
                k.contactAt = 0;
                hit = true;
                why = "shove";
            } else if (pressed && (swing || !melee) && vh::invoke<BOOL>(kShovedRecently, e, 1000) && inFront(me, at, e, 3.0f)) {
                // (the game's own shove; not while a fight's melee task is just left over)
                // The game also sets this flag for greetings and bumps: a real shove sends them away from you.
                if (away > 1.0f) {
                    hit = true;
                    why = "shove (game flag)";
                } else if (g_skipLogs < 8 && now - g_skipLogAt > 2000) {
                    ++g_skipLogs, g_skipLogAt = now;
                    logf("strength: the game's shove flag on someone %.1f m away who didn't move off (a greeting?): not thrown", d);
                }
            } else if (d < 1.8f && away > 1.3f && awayBefore < 0.9f && inFront(me, at, e, 1.8f) &&
                       !TASK::IS_PED_RUNNING(e) && !TASK::IS_PED_SPRINTING(e) &&
                       swing) {
                hit = true;  // pushed away from you all at once: a shove or a barge
                why = "shove (pushed)";
            }
            if (hit && (swingSpent(e, now) || !swungLately(now, 900))) hit = false;  // 1.8.0: your hands have to move for a shove too
            if (hit) {
                g_flungAt[0] = now;
                startFling(me, e, false, why, lv, now);
            }
        }
        for (const Entity& e : g_nearCars) {
            if (!ENTITY::DOES_ENTITY_EXIST(e)) continue;
            bool isNew = false;
            if (ENTITY::IS_ENTITY_DEAD(e)) {  // a wreck: the touch code has it, unless a press counted as kicking it
                if (missed.valid() && e == missed) startFling(me, e, true, "kick (wreck)", lv, now), g_swingAt = now;
                continue;
            }
            Known& k = known(e, now, &isNew);  // the car you just got out of, or crashed into, starts here
            // How the car moves: GTA VI's own push (walk into a car's end; hold X to shove) starts it rolling
            // away from you at walking pace. That start is the shove signal for cars.
            const Vector3 pc = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float carSpeed = ENTITY::GET_ENTITY_SPEED(e), speedBefore = k.away;
            float carAway = 0.f;
            {
                const float rx = pc.x - at.x, ry = pc.y - at.y, rl = std::sqrt(rx * rx + ry * ry);
                if (!isNew && k.posAt && now > k.posAt && rl > 0.05f)
                    carAway = ((pc.x - k.pos.x) * rx + (pc.y - k.pos.y) * ry) / rl / (float(now - k.posAt) / 1000.f);
            }
            k.away = carSpeed;
            k.pos = pc;
            k.posAt = now;
            if (carSpeed < 0.15f) {  // standing: where a push would start from
                k.restAt = now;
                k.restPos = pc;
            }
            if (missed.valid() && e == missed) {
                startFling(me, e, true, "punch (no damage recorded)", lv, now), g_swingAt = now, k.swingUsed = now;
                k.contactAt = 0;
                continue;
            }
            if (ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(e, me, TRUE, FALSE)) {
                // In reach: its centre close (a car), or the side of its body box (a trailer, a truck, a bus).
                bool inReach = dist2(ENTITY::GET_ENTITY_COORDS(e, FALSE), at) <= kCarReach * kCarReach;
                if (!inReach) {
                    bool facingIt = false;
                    carBox(e, k);
                    inReach = carGap(me, e, k, &facingIt) <= 2.0f;
                }
                // Damage alone isn't a punch: a car you set on fire (a Molotov) keeps taking damage "from you" while
                // it burns, and walking up to it flung it (1.5.3 fix). It counts only with a melee move of yours
                // that just started or an attack you just pressed.
                // (1.5.4: 1.5.3 asked for the melee task at the damage frame itself, and the game's damage comes
                // after the move's task has ended, so every real punch was refused. Recent is enough.)
                // 1.5.5: the melee-move rule of 1.5.3/1.5.4 still refused real punches in play (the game's melee
                // flags aren't set for every punch), so damage counts as a punch again, as before 1.5.3, unless
                // the car is burning (on fire, or a fire within 5 m: a Molotov's fire keeps hurting it "from you").
                // A burning car still flies for a punch of yours that just happened.
                const bool burning = FIRE::IS_ENTITY_ON_FIRE(e) || FIRE::GET_NUMBER_OF_FIRES_IN_RANGE(pc, 5.f) > 0;
                const bool yourMove = recentMove(now);
                // 1.6.0: a move of yours is needed for every car, burning or not. Damage alone (walking or running into
                // a parked car, a car bumping into you, a door) flung cars (Dev-gu, 2026-12-14: still false throws).
                // 1.14.1: and a fist or foot of yours really swung (Dev-gu, 2026-12-17: running into a damaged car flung it:
                // X was down and the bump counted as damage from you).
                const bool swungAt = swungLately(now, 900);
                const bool fresh = !isNew && !shotRecently && inReach && yourMove && swungAt;
                logf("strength: car damage %.1f m away: in reach %d, new %d, shot %d, burning %d, your move %d (swing %lld ms, melee %lld ms, attack %lld ms, X %lld ms ago), you at %.1f m/s, melee task %d",
                     std::sqrt(dist2(pc, at)), inReach ? 1 : 0, isNew ? 1 : 0, shotRecently ? 1 : 0, burning ? 1 : 0, yourMove ? 1 : 0,
                     g_swingAt ? (long long)(now - g_swingAt) : -1LL, g_meleeSeenAt ? (long long)(now - g_meleeSeenAt) : -1LL,
                     g_attackAt ? (long long)(now - g_attackAt) : -1LL, g_closeAt ? (long long)(now - g_closeAt) : -1LL,
                     ENTITY::GET_ENTITY_SPEED(me), melee ? 1 : 0);
                if (fresh) startFling(me, e, true, "punch", lv, now), g_swingAt = now, k.swingUsed = now;
                else if (inReach && (!yourMove || !swungAt) && g_skipLogs < 12 && now - g_skipLogAt > 1500) {
                    ++g_skipLogs, g_skipLogAt = now;
                    logf("strength: damage on a car %.1f m away with no punch or kick of yours%s%s: not thrown",
                         std::sqrt(dist2(pc, at)), burning ? " (burning)" : "", yourMove ? " (no fist or foot swung: a bump)" : "");
                }
                ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(e);
                k.contactAt = 0;
                continue;
            }
            // Trailers, trucks and buses (over 7 m long): the game often records no damage when your fist or foot
            // meets their body (only their wheels did, Dev-gu 2026-12-07). A melee move of yours that's 0.25-0.7 s
            // old while you face the body within 1 m counts as the hit, once per move. Cars and bikes still need the
            // game's damage (the game starts melee moves by itself near bikes).
            // 1.5.3: cars too (punches on a car's body sometimes recorded no damage, so nothing happened), but only
            // with an attack you pressed, so the melee moves the game starts by itself near bikes still don't count,
            // and never bikes (narrow).
            if (!isNew && !shotRecently && !flinging(e) && melee && g_swingAt && k.swingUsed != g_swingAt &&
                now - g_swingAt >= 250 && now - g_swingAt < 700) {
                carBox(e, k);
                bool facingIt = false;
                const bool big = k.by1 - k.by0 > 7.f;
                if (pressed && (big || !k.narrow) && carGap(me, e, k, &facingIt) <= 1.0f && facingIt) {  // 1.6.0: pressed for big ones too
                    k.swingUsed = g_swingAt;
                    startFling(me, e, true, big ? "punch (big vehicle)" : "punch (no damage recorded)", lv, now);
                    continue;
                }
            }
            if (isNew || flinging(e) || now - g_flungAt[1] < 1500 || nearVehicleUse) {
                k.contactAt = 0;
                continue;
            }
            // A car someone is driving (a bus, traffic) is driven, not pushed.
            const Entity driver = VEHICLE::GET_PED_IN_VEHICLE_SEAT(e, -1);
            const bool driven = driver.valid() && ENTITY::DOES_ENTITY_EXIST(driver) && !ENTITY::IS_ENTITY_DEAD(driver);
            bool facing = false;
            carBox(e, k);
            const float gap = carGap(me, e, k, &facing);
            if (gap > 1.4f || !facing) {
                k.contactAt = 0;
                continue;
            }
            const bool touching = ENTITY::IS_ENTITY_TOUCHING_ENTITY(me, e) != FALSE;
            // 1.6.3: no more "a melee move met it, no damage: a shove" for vehicles. The game starts a melee move
            // by itself when you walk up to a bike (Dev-gu was thrown stepping behind one, log "car shove"), so a
            // vehicle is flung only by a punch that lands (damage, above) or a real push (below).
            // GTA VI's push starts a car rolling slowly, so it's not a jump in speed from one frame to the next
            // (1.5.4 wanted that and missed slow pushes): a car that stood still in the last 1.5 s and has since
            // rolled 5 cm or more, mostly away from you, while you're against it and walking with it (so a car
            // that drives off while you stand behind it isn't taken for a push).
            bool pushed = false;
            (void)speedBefore;
            if (g_opt.pushCars && !driven && !k.narrow && k.restAt && now - k.restAt < 1500 && carSpeed > 0.2f && carSpeed < 3.f && (touching || gap < 0.7f) &&
                ENTITY::GET_ENTITY_SPEED(me) > 0.15f && !PED::IS_PED_GETTING_INTO_A_VEHICLE(me)) {
                const float mx = pc.x - k.restPos.x, my = pc.y - k.restPos.y, moved = std::sqrt(mx * mx + my * my);
                const float rx = k.restPos.x - at.x, ry = k.restPos.y - at.y, rl = std::sqrt(rx * rx + ry * ry);
                // 1.16.1: with X held it's a push from the first 1.5 cm (walking into it still needs 5)
                pushed = moved > (closePressed() ? 0.015f : 0.05f) && rl > 0.05f && (mx * rx + my * ry) / rl > 0.6f * moved && carAway > 0.f;
            }
            if (pushed) {
                k.contactAt = 0;
                g_flungAt[1] = now;
                logf("strength: a push: thrown %lld ms after it started to roll", (long long)(now - k.restAt));
                startFling(me, e, true, "push", lv, now);
                continue;
            }
        }
        tickTouch(me, at, now, lv, shotRecently, swing, nearVehicleUse);
        g_known.erase(std::remove_if(g_known.begin(), g_known.end(), [&](const Known& k) { return now - k.seen > 3000; }),
                      g_known.end());
    }
    tickFlings(me, lv);
    // A car told to explode that's still standing 1.5 s later gets a car explosion of its own and its engine burnt out.
    for (size_t i = 0; i < g_pendingBlows.size();) {
        PendingBlow& b = g_pendingBlows[i];
        if (now < b.at) { ++i; continue; }
        if (ENTITY::DOES_ENTITY_EXIST(b.car)) {
            const bool wrecked = ENTITY::IS_ENTITY_DEAD(b.car) != FALSE;
            if (!wrecked) {
                guardMe(me, now);
                VEHICLE::SET_VEHICLE_ENGINE_HEALTH(b.car, -4000.f);
                VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(b.car, -1000.f);
                FIRE::ADD_EXPLOSION(ENTITY::GET_ENTITY_COORDS(b.car, FALSE), 7, 1.0f, TRUE, FALSE, 1.0f);  // 7: a car's
            }
            if (g_blowLogs < 6)
                ++g_blowLogs, logf("strength: car blown up after %d punches: %s", g_opt.hitsToExplode,
                                   wrecked ? "wrecked by the game's own explosion" : "still standing, so a car explosion was added");
        }
        g_pendingBlows.erase(g_pendingBlows.begin() + long(i));
    }
    tickProtected(now);
    tickShielded(now);
}

// ---- fists only: no guns from a fight ----------------------------------------------------------------------
// With Super Strength on you fight with your fists (Dev-gu, 1.5.2 - 1.6.0). In 1.5.3 / 1.5.4 guns still joined you
// in fights: taken from people by the game's disarm, or picked up off the ground, into your hands, your left hand
// (a second rifle) and your back. Four layers, each harmless where the game ignores it:
// 1. People within 6 m of you don't drop their guns (when they die or go down), so there's nothing to pick up.
// 2. A gun in your right hand during a fight is put away at once.
// 3. Your inventory (the story character's item tree, read as Kerosene reads the wardrobe: records with the item
//    at +0x10 and the child count at +0x38) is read a little each frame. A read made while calm is the list of the
//    guns you own; a gun that's new during a fight (or in the 8 s after it) is removed by its item id.
// 4. Faster: the item ids at your attach points (hands, back, holsters) are checked during a fight; one not in
//    your calm list is removed the same way. If it's still there next time, it's dropped and deleted.
// A fight is your own hits (and the 8 s after the last one) or the game's melee combat; guns you get when no fight
// is going on (shops, missions, the wheel) are left alone and join the calm list.
constexpr Hash kRemoveReasonDefault = 0xF77DE93D;  // joaat("REMOVE_REASON_DEFAULT")
constexpr Hash kUnarmed = 0x5595784Fu;
constexpr uint64_t kInvIdFromPed = 0x5C09919CEC2DCB5Dull;    // _INVENTORY_GET_INVENTORY_ID_FROM_PED (ped) -> int
constexpr uint64_t kInvGuidFromItem = 0xE7A37576779202C1ull;  // (inv, parent*, item, slot, out*) -> BOOL
constexpr uint64_t kInvGetItem = 0x3B546F7668FF1710ull;       // (inv, guid*, out*, BOOL) -> BOOL
constexpr uint64_t kInvGetChild = 0xD4C7C4BB3265B7A0ull;      // (inv, guid*, index, out*) -> BOOL
constexpr uint64_t kGuidAtAttach = 0xA71ADD9A96D61DDEull;     // GET_PED_WEAPON_GUID_AT_ATTACH_POINT (ped, point, out*, BOOL)
constexpr uint64_t kRemoveByGuid = 0x6E7EEB7AAE3C48EAull;     // _REMOVE_WEAPON_FROM_PED_BY_GUID (ped, guid*, reason)
constexpr uint32_t kWardrobeItem = 0x350BCC77u, kWardrobeSlot = 0x3DABBFA7u;
constexpr int kAttachPoints = 16;
constexpr int kWalkBudget = 40;        // inventory reads a frame
constexpr int kWalkMostNodes = 6000;   // a pass stops here (the wardrobe, the largest part, is skipped)

struct Guid {
    uint64_t a = 0, b = 0;
    bool empty() const { return (a | b) == 0; }
    bool operator==(const Guid& o) const { return a == o.a && b == o.b; }
};
struct InvRec {
    alignas(16) uint8_t b[160] = {};
    uint32_t u32(int o) const {
        uint32_t v;
        std::memcpy(&v, b + o, 4);
        return v;
    }
    Guid guid() const {
        Guid g;
        std::memcpy(&g.a, b, 8);
        std::memcpy(&g.b, b + 8, 8);
        return g;
    }
    Guid parent() const {
        Guid g;
        std::memcpy(&g.a, b + 0x14, 8);
        std::memcpy(&g.b, b + 0x1C, 8);
        return g;
    }
    Hash item() const { return u32(0x10); }
    uint32_t kids() const { return u32(0x38); }
};
struct WalkNode {
    Guid g;
    int depth;
    uint32_t kids, next;
};
struct Owned {
    Guid g;
    Hash item;
};

bool has(const std::vector<Owned>& v, const Guid& g) {
    for (const Owned& o : v)
        if (o.g == g) return true;
    return false;
}
bool hasItem(const std::vector<Owned>& v, Hash item) {
    for (const Owned& o : v)
        if (o.item == item) return true;
    return false;
}

struct Snatch {
    int inv = -1;
    Guid root;
    uint64_t retryAt = 0;                 // no inventory to read yet (loading, a switch): try again then
    bool toldNone = false;
    std::vector<WalkNode> stack;          // the pass under way
    std::vector<Owned> found;             // guns found by it
    int nodes = 0;
    bool fightDuringPass = false;
    std::vector<Owned> calm;              // the guns you owned at the last calm pass
    bool haveCalm = false;
    bool attachAgrees = true;             // attach point ids are the inventory's ids (else layer 4 is off)
    std::vector<std::pair<Guid, int>> tried;  // removals done: id, attempts
    std::vector<std::pair<Hash, bool>> gunItems;  // item -> is a gun (cached)
    uint64_t fightUntil = 0;
    Hash lastHand = 0;
    int logs = 0;
};
Snatch g_sn;

void snatchLog(const char* fmt, ...) {
    if (g_sn.logs >= 12) return;
    ++g_sn.logs;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logf("strength: %s", buf);
}

bool gunItem(Hash h) {
    if (h == 0 || h == kUnarmed) return false;
    for (const auto& c : g_sn.gunItems)
        if (c.first == h) return c.second;
    const bool gun = WEAPON::IS_WEAPON_VALID(h) && !WEAPON::IS_WEAPON_MELEE_WEAPON(h) && !WEAPON::_IS_WEAPON_THROWABLE(h);
    if (g_sn.gunItems.size() < 4096) g_sn.gunItems.push_back({h, gun});
    return gun;
}

bool isGun(Hash h, Hash fist) {
    return h != 0 && h != fist && h != kUnarmed && !WEAPON::IS_WEAPON_MELEE_WEAPON(h) && !WEAPON::_IS_WEAPON_THROWABLE(h);
}

// The inventory's root: from the wardrobe up (the wardrobe's item and slot are Kerosene's, seen in game).
bool findRoot(const Ped& me) {
    g_sn.inv = vh::invoke<int>(kInvIdFromPed, me);
    if (g_sn.inv == -1) return false;
    alignas(16) uint64_t zero[4] = {}, g[4] = {};
    if (!vh::invoke<BOOL>(kInvGuidFromItem, g_sn.inv, &zero[0], kWardrobeItem, kWardrobeSlot, &g[0])) return false;
    Guid at{g[0], g[1]};
    for (int up = 0; up < 12; ++up) {
        InvRec r;
        alignas(16) uint64_t q[4] = {at.a, at.b, 0, 0};
        if (!vh::invoke<BOOL>(kInvGetItem, g_sn.inv, &q[0], &r.b[0], FALSE)) return false;
        const Guid p = r.parent();
        if (p.empty()) break;
        at = p;
    }
    g_sn.root = at;
    return true;
}

void removeGun(const Ped& me, const Guid& g, Hash item, const char* where) {
    int* attempts = nullptr;
    for (auto& t : g_sn.tried)
        if (t.first == g) attempts = &t.second;
    if (!attempts) {
        if (g_sn.tried.size() >= 64) g_sn.tried.erase(g_sn.tried.begin());
        g_sn.tried.push_back({g, 0});
        attempts = &g_sn.tried.back().second;
    }
    if (*attempts >= 3) return;  // the game won't let it go: leave it (it joins the calm list after the fight)
    ++*attempts;
    alignas(16) uint64_t q[4] = {g.a, g.b, 0, 0};
    if (*attempts == 1) {
        const int r = vh::invoke<int>(kRemoveByGuid, me, &q[0], kRemoveReasonDefault);
        snatchLog("a gun (0x%08X) joined you in a fight (%s): %s", unsigned(item), where, r ? "removed" : "remove refused");
        return;
    }
    // Still there: if it's on you somewhere, drop it and delete what fell.
    for (int ap = 0; ap < kAttachPoints; ++ap) {
        alignas(16) uint64_t a[4] = {};
        if (!vh::invoke<BOOL>(kGuidAtAttach, me, ap, &a[0], FALSE) || a[0] != g.a || a[1] != g.b) continue;
        Entity dropped = WEAPON::MAKE_PED_DROP_WEAPON(me, TRUE, ap, FALSE, FALSE);
        if (dropped.valid() && ENTITY::DOES_ENTITY_EXIST(dropped)) {
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(dropped, TRUE, TRUE);
            alignas(16) uint64_t d[2] = {dropped.a, dropped.b};
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&d[0]));
        }
        snatchLog("the gun (0x%08X) stayed at attach point %d: dropped and deleted", unsigned(item), ap);
        return;
    }
}

// One frame's share of an inventory pass. A whole pass takes a second or so.
void walkInventory(const Ped& me, bool fight, uint64_t now) {
    if (g_sn.root.empty()) {
        if (now < g_sn.retryAt) return;
        if (!findRoot(me) || g_sn.root.empty()) {
            g_sn.root = Guid{};
            g_sn.retryAt = now + 5000;
            if (!g_sn.toldNone) logf("strength: no inventory to read yet: guns from fights are put away, not removed");
            g_sn.toldNone = true;
            return;
        }
    }
    if (fight) g_sn.fightDuringPass = true;
    if (g_sn.stack.empty()) {  // a new pass
        g_sn.found.clear();
        g_sn.nodes = 0;
        g_sn.fightDuringPass = fight;
        InvRec r;
        alignas(16) uint64_t q[4] = {g_sn.root.a, g_sn.root.b, 0, 0};
        if (!vh::invoke<BOOL>(kInvGetItem, g_sn.inv, &q[0], &r.b[0], FALSE)) {
            g_sn.root = Guid{};  // gone (a character switch): found again next frame
            return;
        }
        g_sn.stack.push_back({g_sn.root, 0, std::min(r.kids(), 512u), 0});
    }
    int budget = kWalkBudget;
    while (budget > 0 && !g_sn.stack.empty()) {
        WalkNode& n = g_sn.stack.back();
        if (n.next >= n.kids || g_sn.nodes >= kWalkMostNodes) {
            g_sn.stack.pop_back();
            continue;
        }
        const uint32_t i = n.next++;
        const Guid parent = n.g;
        const int depth = n.depth;
        InvRec c;
        alignas(16) uint64_t q[4] = {parent.a, parent.b, 0, 0};
        --budget;
        ++g_sn.nodes;
        if (!vh::invoke<BOOL>(kInvGetChild, g_sn.inv, &q[0], int(i), &c.b[0])) continue;
        const Hash item = c.item();
        if (item == kWardrobeItem) continue;  // clothes: thousands of them, never guns
        if (gunItem(item)) {
            if (g_sn.found.size() < 512) g_sn.found.push_back({c.guid(), item});
            continue;
        }
        if (depth < 6 && c.kids() > 0) g_sn.stack.push_back({c.guid(), depth + 1, std::min(c.kids(), 512u), 0});
    }
    if (!g_sn.stack.empty()) return;
    // The pass is done.
    if (!g_sn.fightDuringPass) {
        if (!g_sn.haveCalm) logf("strength: inventory read (%d entries, %zu guns): guns from fights will be removed", g_sn.nodes, g_sn.found.size());
        g_sn.calm = g_sn.found;
        g_sn.haveCalm = true;
        g_sn.tried.clear();
        // Do the ids at your attach points match the inventory's? Only then are they used (layer 4).
        int seen = 0, matched = 0;
        for (int ap = 0; ap < kAttachPoints; ++ap) {
            alignas(16) uint64_t a[4] = {};
            if (!vh::invoke<BOOL>(kGuidAtAttach, me, ap, &a[0], FALSE) || (a[0] | a[1]) == 0) continue;
            ++seen;
            matched += has(g_sn.calm, Guid{a[0], a[1]}) ? 1 : 0;
        }
        if (seen > 0) g_sn.attachAgrees = matched == seen;
        return;
    }
    if (!g_sn.haveCalm) return;
    for (const Owned& o : g_sn.found)
        if (!has(g_sn.calm, o.g)) removeGun(me, o.g, o.item, "inventory");
}

void noSnatching(const Ped& me, uint64_t now) {
    const uint64_t kFightTail = uint64_t(std::clamp(g_opt.fightTailS, 0, 120)) * 1000;  // Advanced: Fight Length
    // A fight: your own hits (the guard) and the time after them, or the game's melee combat.
    if (now < g_guardUntil) g_sn.fightUntil = std::max(g_sn.fightUntil, g_guardUntil + kFightTail);
    if (PED::IS_PED_IN_MELEE_COMBAT(me)) g_sn.fightUntil = std::max(g_sn.fightUntil, now + kFightTail);
    const bool fight = now < g_sn.fightUntil;

    // Layer 2: the right hand.
    alignas(8) uint64_t cell = 0;
    WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(&cell), 0, TRUE);
    const Hash hand = Hash(cell & 0xFFFFFFFFull), fist = fistHash(me);
    // Only a gun you didn't own before the fight (1.6.2: in 1.6.0 / 1.6.1 your own guns were put away for 8 s after
    // a punch, so guns barely worked after melee). With no inventory read yet, only during your hits themselves.
    const bool yours = g_sn.haveCalm ? hasItem(g_sn.calm, hand) : now >= g_guardUntil;
    if (fight && isGun(hand, fist) && !yours && PED::IS_PED_ON_FOOT(me)) {
        WEAPON::SET_CURRENT_PED_WEAPON(me, fist, TRUE, 0, FALSE, FALSE, 0);
        if (hand != g_sn.lastHand) snatchLog("a gun (0x%08X) came into your hand in a fight: put away", unsigned(hand));
    }
    g_sn.lastHand = hand;

    // Layer 4: what hangs on you, every 4th frame of a fight.
    if (fight && g_sn.haveCalm && g_sn.attachAgrees && g_frame % 4 == 0) {
        for (int ap = 0; ap < kAttachPoints; ++ap) {
            alignas(16) uint64_t a[4] = {};
            if (!vh::invoke<BOOL>(kGuidAtAttach, me, ap, &a[0], FALSE) || (a[0] | a[1]) == 0) continue;
            const Guid g{a[0], a[1]};
            if (has(g_sn.calm, g)) continue;
            // Only an inventory gun (not something else carried there): its item, from the inventory.
            InvRec r;
            if (!vh::invoke<BOOL>(kInvGetItem, g_sn.inv, &a[0], &r.b[0], FALSE) || !gunItem(r.item())) continue;
            char where[24];
            std::snprintf(where, sizeof(where), "attach point %d", ap);
            removeGun(me, g, r.item(), where);
        }
    }
    // Layer 3: the inventory, a little each frame.
    walkInventory(me, fight, now);
}

}  // namespace
bool burstHeadOf(const Ped& me, const Entity& e, int way) {
    // Somebody limp in his hands has their arms anywhere, also before the face: down through the top of the head (0), or
    // from behind them, away from him (1). Level from his side (2, burstHead) an arm took the round now and then.
    if (way > 1) return burstHead(me, e);
    static const int kHeadBone = int(joaat("skel_head"));
    const Vector3 h = game::bone(e, kHeadBone), m = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float dx = h.x - m.x, dy = h.y - m.y;
    const float l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.05f || dist2(h, ENTITY::GET_ENTITY_COORDS(e, FALSE)) > 2.5f * 2.5f) return false;
    dx /= l, dy /= l;
    const float s = way ? .5f : .12f, up = way ? .12f : .55f;
    const Vector3 from = vec(h.x + dx * s, h.y + dy * s, h.z + .06f + up), to = vec(h.x - dx * s * .3f, h.y - dy * s * .3f, h.z + .06f - up * .4f);
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, to, 1000, TRUE, kHeavySniperVI, me, FALSE, 300.f, TRUE);
    return true;
}

void guardFor(uint64_t ms) { g_extGuardUntil = std::max(g_extGuardUntil, GetTickCount64() + ms); }

void tick(const State& s, uint64_t now) {
    ++g_frame;
    const Ped p = playerped::get();  // not PLAYER_PED_ID each frame: see player_ped.h
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return;
    if (p != g_ped) {  // a new character (switch, respawn): leave the old one as the game had it
        unguardMe(g_ped);
        undoOn(g_ped);
        g_ped = p;
        g_invApplied = g_noRagdoll = g_moveRate = false;
        g_airGuard = g_wasJumping = false;
        g_jumpPosAt = 0;
        g_sn = Snatch{};  // another character, another inventory
        g_runI = 0.f;
        g_known.clear();
        g_flings.clear();
        g_guardUntil = 0;
        g_extGuardUntil = 0;
        g_wasMelee = false;
        g_nextSlow = 0;
    }
    const bool slow = now >= g_nextSlow;
    if (slow) g_nextSlow = now + 500;

    tickJump(s, p, now);
    // Your own hits never knock you down or hurt you (1.5 s around each), nor do falls with Super Jump on;
    // anything else still can.
    const bool guard = (g_opt.ownHitGuard && now < g_guardUntil) || now < g_extGuardUntil;
    // A super jump with Land On Your Feet: proofs as well as no ragdoll (no-ragdoll alone makes the game play its
    // hard-fall landing instead). The game picks its landing from how far you fell, not how fast: anything past about
    // 8 m is the curl-up "hard landing" that keeps you on the ground for a couple of seconds. So about 4 m above the
    // ground the fall is cut short (quickLand: its tasks cleared, its speed kept) and the game lands it as a short
    // drop: you come down at full speed and land standing, checked in game from Sky height (1.5.0).
    const bool airFeet = g_airGuard && g_opt.jumpLandOnFeet;
    if (guard || airFeet) {
        proofMe(p, slow);
    } else {
        unguardMe(p);
    }
    setInvincible(p, s.on[mods::kInvincible] || (g_airGuard && g_opt.jumpNoDamage) || guard, slow);
    setNoRagdoll(p, guard || (g_airGuard && g_opt.jumpLandOnFeet), slow || (g_airGuard && g_opt.jumpLandOnFeet));
    if (slow && s.on[mods::kInvincible] && !ENTITY::IS_ENTITY_DEAD(p)) {
        const int hp = ENTITY::GET_ENTITY_HEALTH(p), mx = ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE);
        if (mx > 0 && hp > 0 && hp < mx) ENTITY::SET_ENTITY_HEALTH(p, mx, Entity{}, FALSE, FALSE);
    }
    tickRun(s, p);
    tickHeavy(p, now);
    if (slow && s.on[mods::kFastRun] && g_opt.infiniteStamina) PED::_RESTORE_PED_STAMINA(p, 100.f);
    // 1.6.0: not while you play an animal (a dog's bite threw people 19 m at Hulk strength); Animal Controls has
    // its own bite. Checked twice a second.
    static bool animal = false, toldAnimal = false;
    if (slow) animal = !PED::IS_PED_HUMAN(p);
    if (animal) {
        if (!toldAnimal) toldAnimal = true, logf("strength: you're an animal: Super Strength stands down (Animal Controls bite)");
        State off = s;
        off.on[mods::kStrength] = false;
        tickStrength(off, p, now);
    } else {
        toldAnimal = false;
        tickStrength(s, p, now);
    }
    if (s.on[mods::kStrength] && g_opt.fistsOnly) noSnatching(p, now);
}

void ownMoves(bool on) { g_own = on; }
bool thrown(const Entity& e) { return flinging(e); }
int strengthLevel() { return g_level; }
bool bareHanded(const Ped& me) {
    alignas(8) uint64_t cell = 0;
    WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(&cell), 0, TRUE);
    const Hash h = Hash(cell & 0xFFFFFFFFull);
    return h == 0 || h == 0x5595784Fu || h == fistHash(me);
}
bool strike(const Ped& me, const Entity& e, const Blow& b) {
    if (!ENTITY::DOES_ENTITY_EXIST(e) || flinging(e)) return false;
    const uint64_t now = GetTickCount64();
    const bool ped = ENTITY::IS_ENTITY_A_PED(e) != FALSE, veh = !ped && ENTITY::IS_ENTITY_A_VEHICLE(e) != FALSE;
    Hit at;
    at.part = b.part ? kHead : kBody, at.h = b.height;
    if (ped && PED::IS_PED_RAGDOLL(e)) at.part = kBody, at.h = 1.f;  // already down
    const int hp = ped ? ENTITY::GET_ENTITY_HEALTH(e) : -1;
    g_ownHit = &at;
    startFling(me, e, !ped, "punch (Riptide Motion)", g_level, now, !ped && (!veh || ENTITY::IS_ENTITY_DEAD(e)));
    g_ownHit = nullptr;
    ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(e);
    for (Fling& f : g_flings)
        if (f.e == e) f.dx = b.dx, f.dy = b.dy, f.power = b.power, f.up = b.up, f.preHp = hp, f.spin = vec(b.turnX * float(g_opt.spinPct) / 100.f, b.turnY * float(g_opt.spinPct) / 100.f, b.turnZ * float(g_opt.spinPct) / 100.f);
    return true;
}

void dentCar(const Ped& me, const Entity& car, float force) {
    if (!ENTITY::DOES_ENTITY_EXIST(car)) return;
    scanNear(me, ENTITY::GET_ENTITY_COORDS(me, FALSE));
    float engine = 0;
    dent(me, car, 2, GetTickCount64(), &engine, force);
}

void labLaunch(int level) { g_labLaunch = std::clamp(level, 0, 2); }

void labLimbs(int spinMode) {
    if (spinMode >= 0) g_spinMode = spinMode;
    for (Limb& l : g_limbs) logf("limbs: %s fastest %.1f m/s out in front, now (%.2f, %.2f, %.2f)", l.name, l.peak, l.local.x, l.local.y, l.local.z), l.peak = 0.f;
    logf("limbs: last swing %lld ms ago, spin mode %d", g_limbAt ? (long long)(GetTickCount64() - g_limbAt) : -1LL, g_spinMode);
}
}  // namespace features
