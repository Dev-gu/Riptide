// Riptide - Hulk Mode: turn into Kyle's monster (the story's cs_kyle_monster, torn blue vest and cap) and back, with
// a Hulk's powers: kicks that send people and trucks flying, grabbing people and cars and throwing them, stomps,
// super stomps from the air, and a super jump that lands standing up. Every power and number is in the menu.
//
// How (all on calls proven in this game build, 2026-12-09, LARP):
//  * Turning into him is the Peds page's model changer (game::setPlayerModel): control moves into a cs_kyle_monster
//    ped, your story character is kept hidden next to you, and Back to Normal brings it back. As him you walk, run,
//    jump and fight with his own moves: the game gives the model its own movement set.
//  * This build can't play a single animation clip (no TASK_PLAY_ANIM), so his moves come from the game itself:
//    the game's controls can be pressed for you (SET_CONTROL_VALUE_NEXT_FRAME with the control's name hash, as the
//    game's scripts do; INPUT_JUMP and INPUT_ATTACK checked in game). A kick presses his attack, so he swings with
//    his own move, and the hit lands with a Hulk's force. (Pressing it next to someone didn't make him grab them
//    in testing, so the grab lifts people itself.)
//  * People and cars are thrown the way Superhuman and Fun throw them: a person is knocked out (TASK_KNOCKED_OUT) so
//    the body is loose, then given its speed (SET_ENTITY_VELOCITY); a car is made dynamic and woken first.
//  * Landing: the super jump's fall ends standing up through Superhuman's quick landing (sh_powers.h). A big landing
//    or a super stomp throws everything round you and kicks up Fun's dust rings.
#include "kerosene.h"
#include "persist.h"
#include "sh_powers.h"
#include "superhuman.h"

namespace hulk {
namespace {
constexpr uint64_t kTaskKnockedOut = 0xF5B6A5D706FBD80Full;   // (ped, float, BOOL permanently)
constexpr uint64_t kActivatePhysics = 0x0F1DF8CF8EFCEE52ull;  // (entity)
constexpr uint64_t kSetEntityDynamic = 0x09931CBB0403BB8Cull; // (entity, BOOL)
constexpr uint32_t kInputAttack = 0x07CE1E61u;                // joaat("INPUT_ATTACK"): left click / RT, checked in game
constexpr uint32_t kInputJump = 0xD9D0E1C0u;                  // joaat("INPUT_JUMP"), checked in game

// ---- settings (saved in options.ini) ---------------------------------------------------------------------------
struct Opts {
    bool anyone = false;        // the powers work as anyone, not only as the Hulk
    bool kick = true, grab = true, grabCars = true, stomp = true, superStomp = true, jump = true;
    bool landingWave = true;    // a big landing throws everything round you
    bool swing = true;          // a kick plays his attack move
    bool tough = true;          // the Hulk can't be hurt or knocked down
    bool transformWave = true;  // turning into him sends a shockwave out
    bool shake = true;
    int kickForce = 100;        // %
    int kickReach = 5;          // m
    int throwForce = 100;       // %
    int stompRadius = 12;       // m
    int stompForce = 100;       // %
    int superRadius = 30;       // m
    int jumpPower = 100;        // %
    int slamSpeed = 45;         // m/s straight down
};
Opts g_o;
const Opts kDefaults{};

enum Act { aKick, aGrab, aStomp, aTransform, aCount };
struct Bind { const char* label; const char* ini; int defKey, defPad; const char* desc; };
const Bind kBinds[aCount] = {
    {"Kick", "kick", 'Y', VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON, "A kick at whatever is in front of you: people fly, cars and trucks are kicked away."},
    {"Grab / Throw", "grab", 'H', VK_GAMEPAD_DPAD_RIGHT, "Grab the person or car in front of you; press again to throw it where you look."},
    {"Stomp / Super Stomp", "stomp", 'N', VK_GAMEPAD_DPAD_DOWN, "On the ground: a stomp that knocks everyone round you over. In the air: slam down for a super stomp."},
    {"Turn Into Hulk / Back", "transform", 0, 0, "Turns you into the Hulk, or back to your character."},
};
int g_key[aCount], g_pad[aCount];
bool g_was[aCount];
int g_labPress = -1;
// Under VODKA and larp, H is the headlights and N the horn (their stock bindings.ini): Grab is T and Stomp is Z there.
int defaultKey(int a) {
    if (ui::larpFamily()) {
        if (a == aGrab) return 'T';
        if (a == aStomp) return 'Z';
    }
    return kBinds[a].defKey;
}
const bool g_defaultsSet = [] {
    for (int a = 0; a < aCount; ++a) g_key[a] = defaultKey(a), g_pad[a] = kBinds[a].defPad;
    return true;
}();
int g_keysMoved = 0;  // hulk_keys_moved: 1 once H / N saved by an older Riptide were moved off Vodka's keys

// ---- state -----------------------------------------------------------------------------------------------------
uint64_t g_kyleKey = 0;
double g_now = 0;
bool g_lastHulk = false;
Entity g_held;              // what you're holding up
bool g_heldIsCar = false;
double g_heldAt = 0;
struct Launch { Entity e; Vector3 v; double until; bool ped, knocked; int frames; };
std::vector<Launch> g_launches;
struct PendingKick { double at; Vector3 dir; };
std::vector<PendingKick> g_kicks;
// the jump and stomps
bool g_air = false;         // after a Hulk jump or a stomp's hop: until you've landed
bool g_slam = false;        // a super stomp is under way
bool g_hop = false;         // a stomp's hop: the stomp lands with it
// What the game reads as his height above the ground while he stands (his body's middle: about 1.7 m for Kyle's
// model, 1.0 m for an ordinary person). Heights in the air are measured from it: pushing him down to "0 m above
// the ground" by the raw reading squashed him into a crouch on the ground, held there falling at 14 m/s, never
// landed (in game, 2026-12-14: the stomp's curl-up).
float g_standAbove = 1.0f;
float g_hopFromZ = 0.f;  // where the stomp's hop left the ground
// The super jump's and the stomp's hop's climb, flown by position (sh_powers.h: the game takes nearly all of a
// speed set on a jumping body; in game, 2026-12-14, his "super" jump rose 0.3 m).
features::Launch g_climb;
Entity g_pendingCar{};      // a car whose riders are being pulled out: lifted once they're clear
double g_pendingAt = 0;
bool g_ridersMoved = false;  // the riders who wouldn't get out were set down beside it
bool g_stompJump = false;   // the next jump is a stomp's (not boosted)
double g_stompAt = 0;
double g_launchAt = 0;
bool g_wasJumping = false;
float g_topZ = 0.f;
Vector3 g_prevPos;
double g_prevAt = 0;
features::QuickLand g_ql;
int g_pressFrames = 0;      // frames left of a pressed attack
uint32_t g_pressControl = 0;
std::string g_last;         // the last thing that happened (lab, menu line)

Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float len2d(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
Vector3 flat(Vector3 a) {
    const float l = len2d(a);
    return l > 1e-4f ? v3(a.x / l, a.y / l, 0.f) : v3(0, 1, 0);
}

uint64_t kyleKey() {
    if (!g_kyleKey) g_kyleKey = util::modelKey("cs_kyle_monster");
    return g_kyleKey;
}
bool isHulk() { return game::exists(game::me()) && game::modelOf(game::me()) == kyleKey(); }
bool powersOn() { return isHulk() || g_o.anyone; }

float camHeading() {  // radians, the way the camera looks (flat)
    const Vector3 d = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
    return std::atan2(-d.x, d.y);
}
Vector3 camDir() { return game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2)); }

// Of the game's shake names only JOLT_SHAKE moves the camera in this build (Kerosene 0.12's notes: LARGE_EXPLOSION_SHAKE
// and the others move it under 0.1 degree; JOLT_SHAKE at 2 about 2.8 degrees).
void shake(float amp) {
    if (g_o.shake && amp > 0.f) CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), std::min(amp * 1.6f, 2.4f));
}

// ---- throwing things ---------------------------------------------------------------------------------------------
// A person is knocked out first (its body goes loose a frame or two later), then given the speed for a few frames
// so its getting-knocked-over animation can't eat it. A car is woken and given the speed at once.
void launch(const Entity& e, Vector3 v) {
    if (!game::exists(e)) return;
    const bool ped = ENTITY::IS_ENTITY_A_PED(e) != FALSE;
    if (ped && PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) return;  // riders go with their car
    for (Launch& l : g_launches)
        if (l.e == e) { l.v = v; l.until = g_now + 0.6; l.frames = 0; return; }
    if (g_launches.size() >= 64) return;
    Launch l{e, v, g_now + 0.6, ped, false, 0};
    if (ped) {
        PED::SET_PED_CAN_RAGDOLL(e, TRUE);
        if (PED::IS_PED_HUMAN(e) && !ENTITY::IS_ENTITY_DEAD(e)) {
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(e, FALSE, FALSE);
            vh::invoke<void>(kTaskKnockedOut, e, 1.0f, FALSE);
        }
        l.knocked = true;
    } else {
        vh::invoke<void>(kSetEntityDynamic, e, TRUE);
        vh::invoke<void>(kActivatePhysics, e);
    }
    g_launches.push_back(l);
}
void tickLaunches() {
    for (size_t i = 0; i < g_launches.size();) {
        Launch& l = g_launches[i];
        if (g_now > l.until || l.frames >= 3 || !game::exists(l.e)) {
            g_launches.erase(g_launches.begin() + long(i));
            continue;
        }
        const bool loose = !l.ped || PED::IS_PED_RAGDOLL(l.e) || ENTITY::IS_ENTITY_DEAD(l.e) || !PED::IS_PED_HUMAN(l.e);
        if (loose) {
            if (!l.ped) vh::invoke<void>(kActivatePhysics, l.e);
            ENTITY::SET_ENTITY_VELOCITY(l.e, l.v);
            ++l.frames;
        }
        ++i;
    }
}

// Everything within `radius` of `at` is thrown out and up, harder the closer it is.
int blast(Vector3 at, float radius, float force) {
    int n = 0;
    const float reach = radius + len2d(sub(at, game::coords(game::me())));
    auto hit = [&](const Entity& e) {
        if (!fun::fairTarget(e) || e == g_held) return;
        Vector3 out = sub(game::coords(e), at);
        const float d = len2d(out);
        if (d > radius || std::fabs(out.z) > radius * 0.6f + 3.f) return;
        const float k = force * std::clamp(1.15f - d / radius, 0.3f, 1.f);
        launch(e, add(mul(flat(out), k), v3(0, 0, k * 0.5f)));
        ++n;
    };
    for (const Ped& p : game::nearbyPeds(reach, 48)) hit(p);
    for (const Vehicle& v : game::nearbyVehicles(reach, 32)) hit(v);
    return n;
}

void groundWave(bool super, const char* what) {
    const Vector3 me = game::coords(game::me());
    float gz = me.z - 1.f;
    game::groundZ(v3(me.x, me.y, me.z + 2.f), &gz);
    const Vector3 at = v3(me.x, me.y, std::fabs(gz - me.z) < 4.f ? gz : me.z - 1.f);
    const float radius = float(super ? g_o.superRadius : g_o.stompRadius);
    const float force = (super ? 30.f : 18.f) * float(g_o.stompForce) / 100.f;
    const int n = blast(at, radius, force);
    // A low cloud of dust rolling out over the ground (the game's own particle effect); the camera shake is below.
    fun::dustRing(at, super, 0.f);
    shake(super ? 1.2f : 0.5f);
    g_last = util::fmt("%s: %d thrown", what, n);
    util::log("hulk: %s", g_last.c_str());
}

// ---- kick ---------------------------------------------------------------------------------------------------------
void pressAttack(int frames) {
    g_pressControl = kInputAttack;
    g_pressFrames = frames;
}

void kick() {
    const Ped me = game::me();
    if (!PED::IS_PED_ON_FOOT(me)) return;
    const float h = camHeading();
    ENTITY::SET_ENTITY_HEADING(me, h);  // face where you look
    const Vector3 dir = v3(-std::sin(h), std::cos(h), 0.f);
    if (g_o.swing) {
        // His own attack move, unless someone is right in front (next to a person the attack is a grab).
        bool close = false;
        for (const Ped& p : game::nearbyPeds(3.f, 8))
            if (fun::fairTarget(p) && len2d(sub(game::coords(p), game::coords(me))) < 2.2f) close = true;
        if (!close) pressAttack(2);
    }
    g_kicks.push_back({g_now + 0.22, dir});
}
void landKick(const PendingKick& k) {
    const Ped me = game::me();
    const Vector3 at = game::coords(me);
    const float reach = float(g_o.kickReach), force = 26.f * float(g_o.kickForce) / 100.f;
    int n = 0;
    auto inCone = [&](const Entity& e, float extra) {
        const Vector3 d = sub(game::coords(e), at);
        const float dist = len2d(d);
        if (dist > reach + extra || dist < 0.01f) return false;
        const Vector3 f = flat(d);
        return f.x * k.dir.x + f.y * k.dir.y > (dist < 1.6f + extra ? 0.0f : 0.55f);  // close: anything in front
    };
    for (const Ped& p : game::nearbyPeds(reach + 2.f, 16))
        if (fun::fairTarget(p) && p != g_held && inCone(p, 0.f)) {
            launch(p, add(mul(k.dir, force), v3(0, 0, force * 0.45f)));
            ++n;
        }
    for (const Vehicle& v : game::nearbyVehicles(reach + 6.f, 12))
        if (fun::fairTarget(v) && v != g_held && inCone(v, 2.5f)) {
            launch(v, add(mul(k.dir, force * 0.9f), v3(0, 0, force * 0.35f)));
            ++n;
        }
    if (!n) {  // nothing in the game's nearby lists: whatever a ray straight ahead meets (an object too)
        for (float z : {0.3f, -0.4f}) {
            Entity hitE;
            Vector3 hitAt, nrm;
            const Vector3 from = add(at, v3(0, 0, z));
            if (!game::rayHit(from, add(from, mul(k.dir, reach + 1.f)), 2 | 4 | 8 | 16, me, &hitE, &hitAt, &nrm)) continue;
            if (!game::exists(hitE) || !fun::fairTarget(hitE) || hitE == g_held) continue;
            const bool ped = ENTITY::IS_ENTITY_A_PED(hitE) != FALSE;
            launch(hitE, add(mul(k.dir, force * (ped ? 1.f : 0.9f)), v3(0, 0, force * (ped ? 0.45f : 0.35f))));
            ++n;
            break;
        }
    }
    if (n) {
        shake(0.35f);
        fun::dustPuff(add(at, add(mul(k.dir, 1.6f), v3(0, 0, -0.9f))), 0.3f);  // a scuff of dust where the kick lands
    }
    g_last = n ? util::fmt("Kick: %d sent flying", n) : "Kick: nothing in reach";
    util::log("hulk: %s", g_last.c_str());
}

// ---- grab and throw -----------------------------------------------------------------------------------------------
// A car that can be lifted: not hitched to anything (a trailer, a tow truck) and not pulling a trailer of its own.
bool carGrabbable(const Entity& v) {
    if (ENTITY::IS_ENTITY_ATTACHED(v)) return false;
    Entity trailer{};
    if (VEHICLE::GET_VEHICLE_TRAILER_VEHICLE(v, reinterpret_cast<Any>(&trailer)) && game::exists(trailer)) return false;
    return true;
}

Entity pickTarget(bool* car) {
    const Ped me = game::me();
    const Vector3 at = game::coords(me);
    const float h = camHeading();
    const Vector3 dir = v3(-std::sin(h), std::cos(h), 0.f);
    Entity best;
    float bestScore = 1e9f;
    auto consider = [&](const Entity& e, float maxD, bool isCar) {
        if (!fun::fairTarget(e)) return;
        if (isCar && !carGrabbable(e)) return;
        const Vector3 d = sub(game::coords(e), at);
        const float dist = len2d(d);
        if (dist > maxD || std::fabs(d.z) > 2.5f) return;
        const Vector3 f = flat(d);
        const float dot = f.x * dir.x + f.y * dir.y;
        if (dot < 0.f && dist > (isCar ? 4.f : 2.6f)) return;  // close by: any side; further: in front
        const float score = dist - dot * 1.5f + (isCar ? 1.5f : 0.f);  // people first when both are there
        if (score < bestScore) { bestScore = score; best = e; *car = isCar; }
    };
    for (const Ped& p : game::nearbyPeds(5.f, 16))
        if (!PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) consider(p, 3.2f, false);
    if (g_o.grabCars)
        for (const Vehicle& v : game::nearbyVehicles(9.f, 12)) consider(v, 5.5f, true);
    // The game's nearby lists can lag behind (someone who just arrived): a ray straight ahead, at chest and waist
    // height, along where you face and where you look.
    if (!game::exists(best)) {
        const Vector3 fwd = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        const Vector3 dirs[2] = {flat(fwd), dir};
        for (const Vector3& d : dirs)
            for (float z : {0.4f, -0.2f}) {
                Entity hitE;
                Vector3 hitAt, n;
                const Vector3 from = add(at, v3(0, 0, z));
                if (!game::rayHit(from, add(from, mul(d, g_o.grabCars ? 6.f : 3.5f)), 2 | 4 | 8, me, &hitE, &hitAt, &n)) continue;
                if (!game::exists(hitE)) continue;
                const bool isCar = ENTITY::IS_ENTITY_A_VEHICLE(hitE) != FALSE;
                if (!isCar && !ENTITY::IS_ENTITY_A_PED(hitE)) continue;
                if (isCar && (!g_o.grabCars || !carGrabbable(hitE))) continue;
                if (!fun::fairTarget(hitE)) continue;
                *car = isCar;
                return hitE;
            }
    }
    return best;
}

// Lifts a car over his head, sideways, once nobody is in it. Riders are pulled out first and the lift waits a few
// frames for them to be clear: lifting a car in the same frame its driver is pulled out crashed the game in testing.
void liftCar(const Entity& e) {
    const Ped me = game::me();
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    // Its underside just over his head: the model's box says how far below its middle that is (checked in game; a
    // fixed height had a sedan floating far over him).
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e);  // GET_ENTITY_MODEL
    alignas(16) float mn[8] = {}, mx[8] = {};
    vh::invoke<void>(0x2FAB58182347222Aull, model, &mn[0], &mx[0]);  // GET_MODEL_DIMENSIONS(model, &min, &max)
    const float below = -mn[2];
    const float up = below > 0.2f && below < 2.5f ? 0.85f + below : 1.6f;
    ENTITY::ATTACH_ENTITY_TO_ENTITY(e, me, 0, v3(0.f, 0.2f, up), v3(0.f, 0.f, 90.f), FALSE, FALSE, FALSE, FALSE, 2);
    g_held = e;
    g_heldIsCar = true;
    g_heldAt = g_now;
    g_last = "Holding a car";
    util::log("hulk: lifted a car (%.2f m up, %.2f below its middle)", up, below);
}

void hold(const Entity& e, bool car) {
    const Ped me = game::me();
    if (car) {
        int riders = 0;
        for (int seat = -1; seat < 3; ++seat) {
            const Ped rider = VEHICLE::GET_PED_IN_VEHICLE_SEAT(e, seat);
            // flag 16: straight out, no door animation (wiping their tasks didn't get a driver out in this build)
            if (game::exists(rider) && rider != me) { TASK::TASK_LEAVE_ANY_VEHICLE(rider, 0, 16); ++riders; }
        }
        if (riders == 0) { liftCar(e); return; }
        g_pendingCar = e;  // tick() lifts it once they're out
        g_pendingAt = g_now;
        g_ridersMoved = false;
        g_last = "Pulling them out";
        util::log("hulk: grabbing a car: %d out first", riders);
        return;
    } else {
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(e, FALSE, FALSE);
        ENTITY::ATTACH_ENTITY_TO_ENTITY(e, me, 0, v3(0.f, 0.75f, 0.55f), v3(0.f, 0.f, 180.f), FALSE, FALSE, FALSE, TRUE, 2);
    }
    g_held = e;
    g_heldIsCar = car;
    g_heldAt = g_now;
    g_last = car ? "Holding a car" : "Holding someone";
    util::log("hulk: grabbed a %s", car ? "car" : "person");
}

void throwHeld() {
    Entity e = g_held;
    g_held = Entity{};
    if (!game::exists(e)) return;
    ENTITY::DETACH_ENTITY(e, TRUE, TRUE);
    const Vector3 d = camDir();
    const float speed = (g_heldIsCar ? 30.f : 34.f) * float(g_o.throwForce) / 100.f;
    const Vector3 v = add(mul(d, speed), v3(0, 0, speed * 0.25f));
    // out of your arms first, so it doesn't hit you on the way
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, add(game::coords(e), add(mul(flat(d), g_heldIsCar ? 1.5f : 0.8f), v3(0, 0, 0.3f))), FALSE, FALSE, FALSE, 0.f);
    launch(e, v);
    shake(0.25f);
    superhuman::guardFor(1.5);  // a thrown car that clips you can't knock you down
    g_last = g_heldIsCar ? "Threw a car" : "Threw someone";
    util::log("hulk: %s at %.0f m/s", g_last.c_str(), speed);
}

void grab() {
    if (game::exists(g_held)) { throwHeld(); return; }
    if (g_pendingCar.valid()) return;  // already lifting one
    const Ped me = game::me();
    if (!PED::IS_PED_ON_FOOT(me)) return;
    bool car = false;
    const Entity e = pickTarget(&car);
    if (!game::exists(e)) {
        g_last = "Grab: nobody in reach";
        return;
    }
    const Vector3 to = sub(game::coords(e), game::coords(me));
    ENTITY::SET_ENTITY_HEADING(me, std::atan2(-to.x, to.y));  // turn to face them
    hold(e, car);
}

// ---- jump, slam, landing ----------------------------------------------------------------------------------------
void startStomp() {
    const Ped me = game::me();
    if (g_air || ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me)) {
        if (!g_o.superStomp) return;
        if (ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) - g_standAbove < 1.0f) return;  // too low to slam
        if (!g_air) {  // a fall the Hulk didn't jump into (off a roof)
            g_launchAt = g_now;
            g_topZ = game::coords(me).z;
            g_ql = features::QuickLand{};
        }
        g_slam = true;
        g_air = true;
        g_last = "Super stomp!";
        return;
    }
    if (!PED::IS_PED_ON_FOOT(me)) return;
    // His own jump (pressed for you, not boosted), slammed back down: the stomp lands with it.
    g_pressControl = kInputJump;
    g_pressFrames = 2;
    g_stompJump = true;
    g_stompAt = g_now;
}

void tickAir(const Ped& me) {
    const bool jumping = PED::IS_PED_JUMPING(me) != FALSE;
    if (!g_air && !jumping && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) &&
        !PED::IS_PED_RAGDOLL(me) && ENTITY::GET_ENTITY_SPEED(me) < 3.f) {
        const float a = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        if (a > 0.5f && a < 3.f) g_standAbove += (a - g_standAbove) * 0.2f;  // eased: a step or a kerb moves it a little
    }
    if (g_stompJump && g_now - g_stompAt > 1.0) g_stompJump = false;  // the jump never came (blocked, in a menu)
    if (g_stompJump && jumping && !g_wasJumping) {
        g_stompJump = false;
        g_air = g_hop = true;
        g_slam = false;
        g_launchAt = g_now;
        g_topZ = g_hopFromZ = game::coords(me).z;
        features::startLaunch(g_climb, me, v3(0, 0, 7.f));  // a hop about 2.5 m up, then slammed down
        g_ql = features::QuickLand{};
    } else if (g_o.jump && jumping && !g_wasJumping && PED::IS_PED_ON_FOOT(me)) {
        const Vector3 f = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        // The climb is flown now (it used to be a speed the game mostly ignored), so the power scales the height
        // (100%: about 25 m up and 30 m on; 200%: twice the height), not the speed, which would square it.
        const float k = std::sqrt(float(g_o.jumpPower) / 100.f);
        features::startLaunch(g_climb, me, v3(f.x * 10.f * k, f.y * 10.f * k, 22.f * k));
        util::log("hulk: super jump (%d%%)", g_o.jumpPower);
        g_air = true;
        g_hop = g_slam = false;
        g_launchAt = g_now;
        g_topZ = game::coords(me).z;
        g_ql = features::QuickLand{};
    }
    g_wasJumping = jumping;
    // A fall he didn't jump into (off a roof, out of the sky): it lands standing and shakes the ground too. (Tested:
    // without this a 22 m drop curled him up on the ground for three seconds.)
    if (!g_air && PED::IS_PED_FALLING(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) &&
        ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) > 3.f) {
        g_air = true;
        g_hop = g_slam = false;
        g_launchAt = g_now;
        // the game calls it a fall only once it's going: the drop so far, from the speed it has (v^2 / 2g)
        const float v = ENTITY::GET_ENTITY_SPEED(me);
        g_topZ = game::coords(me).z + std::min(40.f, v * v / 19.6f);
        g_ql = features::QuickLand{};
    }
    if (!g_air) { g_prevAt = 0; return; }
    superhuman::guardFor(0.8);  // nothing hurts or tumbles you until you've landed

    const Vector3 pos = game::coords(me);
    float vx = 0, vy = 0, vz = 0;
    const float dt = g_prevAt > 0 ? float(g_now - g_prevAt) : 0.f;
    if (dt > 0.f && dt < 0.2f) vx = (pos.x - g_prevPos.x) / dt, vy = (pos.y - g_prevPos.y) / dt, vz = (pos.z - g_prevPos.z) / dt;
    g_topZ = std::max(g_topZ, pos.z);
    if (g_slam) g_climb.on = false;  // slammed down from the climb
    const bool climbing = features::tickLaunch(g_climb, me);
    Vector3 now = pos;
    // The stomp's hop comes down hard once it has topped out (it rose and has started down), or at 0.9 s. (In game his
    // jump hasn't left the ground at 0.3 s: pulled down then, the hop never got off the ground.)
    const bool hopDown = g_hop && !climbing && g_now - g_launchAt > 0.2 &&
                         ((g_topZ - g_hopFromZ > 0.4f && pos.z < g_topZ - 0.05f) || g_now - g_launchAt > 0.9);
    const float rawAbove = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
    const float clear = rawAbove - g_standAbove;  // his feet's height above the ground (about)
    if ((g_slam || hopDown) && dt > 0.f && dt < 0.2f && rawAbove >= 0.f) {
        // straight down, fast: held by position (the fall's animation overwrites a speed set mid-air), down to where
        // his feet touch, not further
        const float speed = g_slam ? float(g_o.slamSpeed) : 14.f;
        const float step = speed * dt;
        if (clear > 0.1f) {
            const float down = std::min(step, clear - 0.05f);
            now = v3(pos.x, pos.y, pos.z - down);
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(me, now, FALSE, FALSE, FALSE, 0.f);
            ENTITY::SET_ENTITY_VELOCITY(me, v3(0, 0, -speed));
            vz = -speed;
            vx = vy = 0.f;
        } else {
            ENTITY::SET_ENTITY_VELOCITY(me, v3(0, 0, 0));  // feet down: the stomp lands here
            vz = 0.f;
            vx = vy = 0.f;
        }
    }
    if (!climbing) features::quickLand(me, g_ql, vx, vy, vz, std::max(0.f, g_standAbove - 1.0f));
    g_prevPos = now;
    g_prevAt = g_now;

    // Up in the air by any sign: the jump's own flags drop before the top of a boosted jump, so the height counts too.
    const float clearNow = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE) - g_standAbove;
    // (still and high up: standing on a car roof or a ledge counts as landed)
    const bool airborne = climbing || jumping || ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_FALLING(me) || (clearNow > 0.6f && std::fabs(vz) > 0.4f);
    static int groundFrames = 0;
    groundFrames = airborne ? 0 : groundFrames + 1;
    if ((groundFrames >= 2 && g_now - g_launchAt > 0.25) || g_now - g_launchAt > 30.0) {
        const float fell = g_topZ - pos.z;
        if (g_slam) groundWave(true, "Super stomp");
        else if (g_hop) groundWave(false, "Stomp");
        else if (g_o.landingWave && fell > 8.f) groundWave(fell > 20.f, "Landing");
        util::log("hulk: landed after %.1f s, fell %.1f m%s", g_now - g_launchAt, fell, g_slam ? " (super stomp)" : "");
        g_air = g_slam = g_hop = false;
        g_climb.on = false;
        g_prevAt = 0;
    }
}

// ---- input ----------------------------------------------------------------------------------------------------
bool pressed(int a) {
    if (g_labPress == a) { g_labPress = -1; return true; }
    const bool rb = builder::keyHeld(VK_GAMEPAD_RIGHT_SHOULDER);  // RB + d-pad is the menu's and the guards' shortcut
    const bool padOk = g_pad[a] && !(rb && g_pad[a] >= VK_GAMEPAD_DPAD_UP && g_pad[a] <= VK_GAMEPAD_DPAD_RIGHT);
    const bool down = (g_key[a] && builder::keyHeld(g_key[a])) || (padOk && builder::keyHeld(g_pad[a]));
    const bool edge = down && !g_was[a];
    g_was[a] = down;
    return edge;
}

// The model swaps themselves (on a job's thread: loading the model waits).
void becomeNow() {
    const uint64_t k = kyleKey();
    if (!game::modelValid(k) || !game::setPlayerModel(k)) {
        util::notify("Couldn't turn into the Hulk (the model didn't load)");
        return;
    }
    util::notify("HULK MODE: %s kick, %s grab, %s stomp", builder::keyText(g_key[aKick]).c_str(),
                 builder::keyText(g_key[aGrab]).c_str(), builder::keyText(g_key[aStomp]).c_str());
}
void normalNow() {
    if (game::restoreOriginal()) util::notify("Back to normal");
}

void turnInto(bool hulk) {
    if (jobs::busy()) { util::notify("Busy: %s", jobs::current()); return; }
    if (hulk) {
        if (isHulk()) return;
        if (game::vehicle().valid()) { util::notify("Get out of the vehicle first"); return; }
        jobs::post("Turning into the Hulk", becomeNow);
    } else {
        if (!game::transformed()) return;
        jobs::post("Back to normal", normalNow);
    }
}

// ---- Controls pages -------------------------------------------------------------------------------------------
int g_waiting = -1;
void bindRows(ui::Menu& m, bool pad) {
    for (int a = 0; a < aCount; ++a) {
        const int slot = a + (pad ? 100 : 0);
        m.action(kBinds[a].label, std::string(kBinds[a].desc) + (pad ? " Press this, then the controller button you want (Esc cancels)."
                                                                       : " Press this, then the key or mouse button you want (Esc cancels)."),
                 [a, pad, slot] {
                     g_waiting = slot;
                     ui::refresh();
                     ui::captureAnyKey([a, pad](int vk) {
                         g_waiting = -1;
                         if (!vk) return ui::refresh();
                         const bool isPad = vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT;
                         if (isPad != pad) {
                             util::notify(pad ? "That's a keyboard key: press a controller button" : "That's a controller button: use the Controller page");
                             return ui::refresh();
                         }
                         int* slots = pad ? g_pad : g_key;
                         for (int j = 0; j < aCount; ++j)
                             if (j != a && slots[j] == vk) {
                                 slots[j] = 0;
                                 util::notify("%s was on %s: it has no %s now", builder::keyText(vk).c_str(), kBinds[j].label, pad ? "button" : "key");
                             }
                         slots[a] = vk;
                         g_was[a] = true;  // the key that set it does nothing yet
                         util::notify("Hulk %s: %s", kBinds[a].label, builder::keyText(vk).c_str());
                         ui::refresh();
                     });
                 })
            .val([a, pad, slot] {
                if (g_waiting == slot && ui::capturingKey()) return std::string(pad ? "Press a button..." : "Press a key...");
                const int k = pad ? g_pad[a] : g_key[a];
                return k ? builder::keyText(k) : std::string("none");
            });
    }
    m.action(pad ? "Reset Controller Buttons" : "Reset Keys", "Every one back to its default.", [pad] {
        for (int a = 0; a < aCount; ++a) (pad ? g_pad : g_key)[a] = pad ? kBinds[a].defPad : defaultKey(a);
        util::notify(pad ? "Hulk controller buttons reset" : "Hulk keys reset");
        ui::refresh();
    });
}

const persist::Reg kPrefs([] {
    persist::addBool("hulk_anyone", &g_o.anyone);
    persist::addBool("hulk_kick", &g_o.kick);
    persist::addBool("hulk_grab", &g_o.grab);
    persist::addBool("hulk_grab_cars", &g_o.grabCars);
    persist::addBool("hulk_stomp", &g_o.stomp);
    persist::addBool("hulk_super_stomp", &g_o.superStomp);
    persist::addBool("hulk_jump", &g_o.jump);
    persist::addBool("hulk_landing_wave", &g_o.landingWave);
    persist::addBool("hulk_swing", &g_o.swing);
    persist::addBool("hulk_tough", &g_o.tough);
    persist::addBool("hulk_transform_wave", &g_o.transformWave);
    persist::addBool("hulk_shake", &g_o.shake);
    persist::addInt("hulk_kick_force", &g_o.kickForce, 25, 400);
    persist::addInt("hulk_kick_reach", &g_o.kickReach, 2, 10);
    persist::addInt("hulk_throw_force", &g_o.throwForce, 25, 400);
    persist::addInt("hulk_stomp_radius", &g_o.stompRadius, 4, 40);
    persist::addInt("hulk_stomp_force", &g_o.stompForce, 25, 400);
    persist::addInt("hulk_super_radius", &g_o.superRadius, 10, 80);
    persist::addInt("hulk_jump_power", &g_o.jumpPower, 50, 300);
    persist::addInt("hulk_slam_speed", &g_o.slamSpeed, 20, 90);
    static std::string names[aCount * 2];  // persist keeps the pointers
    for (int a = 0; a < aCount; ++a) {
        names[a * 2] = std::string("hulk_key_") + kBinds[a].ini;
        names[a * 2 + 1] = std::string("hulk_pad_") + kBinds[a].ini;
        persist::addInt(names[a * 2].c_str(), &g_key[a], 0, 255);
        persist::addInt(names[a * 2 + 1].c_str(), &g_pad[a], 0, 255);
    }
    persist::addInt("hulk_keys_moved", &g_keysMoved, 0, 1);
});
}  // namespace

bool active() { return powersOn(); }

void tick(double now) {
    g_now = now;
    // Once: an older Riptide saved Grab on H and Stomp on N, Vodka's headlights and horn.
    if (!g_keysMoved && ui::larpFamily()) {
        g_keysMoved = 1;
        for (int a : {int(aGrab), int(aStomp)})
            if (g_key[a] == kBinds[a].defKey) {
                g_key[a] = defaultKey(a);
                util::log("hulk: %s key moved to %c (Vodka uses %c)", kBinds[a].label, char(g_key[a]), char(kBinds[a].defKey));
            }
    }
    const Ped me = game::me();
    if (!game::exists(me)) return;
    const bool hulk = isHulk();
    static bool seen = false;  // the first look after loading isn't a change (a hot reload finds you the Hulk)
    if (!seen) { seen = true; g_lastHulk = hulk; }
    if (hulk != g_lastHulk) {
        g_lastHulk = hulk;
        if (hulk && g_o.transformWave) {
            superhuman::guardFor(1.5);
            groundWave(false, "Transformed");
        }
        util::log("hulk: %s", hulk ? "turned into the Hulk" : "back to normal");
    }
    // a control pressed for you lasts a couple of frames
    if (g_pressFrames > 0) {
        PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, g_pressControl, 1.0f);
        --g_pressFrames;
    }
    tickLaunches();
    const bool typing = ui::textInputActive() || ui::capturingKey() || ui::isOpen();
    bool act[aCount] = {};
    for (int a = 0; a < aCount; ++a) act[a] = pressed(a) && !typing;
    if (act[aTransform]) turnInto(!hulk);

    features::holdJump(powersOn() && (g_o.jump || g_stompJump || g_hop));  // Superhuman's Super Jump stands down for the Hulk's
    if (!powersOn()) {
        if (game::exists(g_held)) { ENTITY::DETACH_ENTITY(g_held, TRUE, TRUE); g_held = Entity{}; }
        g_pendingCar = Entity{};
        g_air = g_slam = g_hop = false;
        g_climb.on = false;
        g_kicks.clear();
        return;
    }
    if (g_o.tough) superhuman::guardFor(0.5);
    if (game::exists(g_held) && (!ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(g_held, me) || ENTITY::IS_ENTITY_DEAD(me))) g_held = Entity{};
    if (g_held.valid() && !game::exists(g_held)) g_held = Entity{};
    if (g_pendingCar.valid()) {  // a car whose riders are on their way out
        const Entity v = g_pendingCar;
        bool empty = game::exists(v);
        for (int seat = -1; empty && seat < 3; ++seat)
            if (game::exists(VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, seat))) empty = false;
        const double waited = now - g_pendingAt;
        if (!empty && game::exists(v) && waited > 0.5 && !g_ridersMoved) {
            g_ridersMoved = true;
            // still in there: set down beside the car instead
            for (int seat = -1; seat < 3; ++seat) {
                const Ped rider = VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, seat);
                if (!game::exists(rider) || rider == me) continue;
                const float side = (seat == -1 || seat == 1) ? -2.6f : 2.6f;
                ENTITY::SET_ENTITY_COORDS(rider, ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(v, v3(side, 0.f, 0.f)), FALSE, FALSE, FALSE, FALSE, 0.f);
            }
            util::log("hulk: set the riders down beside the car");
        }
        if (!game::exists(v) || !PED::IS_PED_ON_FOOT(me) || waited > 1.5) {
            g_pendingCar = Entity{};  // gone, or they wouldn't get out
            if (waited > 1.5) g_last = "Grab: they wouldn't get out";
        } else if (empty && waited > 0.15) {
            g_pendingCar = Entity{};
            liftCar(v);
        }
    }

    if (act[aKick] && g_o.kick && !game::exists(g_held)) kick();
    if (act[aGrab] && g_o.grab) {
        grab();
    }
    if (act[aStomp] && g_o.stomp) startStomp();
    for (size_t i = 0; i < g_kicks.size();) {
        if (now >= g_kicks[i].at) {
            landKick(g_kicks[i]);
            g_kicks.erase(g_kicks.begin() + long(i));
        } else {
            ++i;
        }
    }
    tickAir(me);
}

void draw() {}

void reset() {
    if (game::exists(g_held)) ENTITY::DETACH_ENTITY(g_held, TRUE, TRUE);
    g_held = Entity{};
    g_pendingCar = Entity{};
    g_air = g_slam = g_hop = false;
    g_climb.on = false;
    g_kicks.clear();
    g_launches.clear();
    g_pressFrames = 0;
}

void labState() {
    util::log("lab: hulk: hulk %d powers %d held %d (car %d) air %d slam %d hop %d last '%s' kyle key %016llX me %016llX",
              isHulk(), powersOn(), game::exists(g_held), g_heldIsCar, g_air, g_slam, g_hop, g_last.c_str(),
              (unsigned long long)kyleKey(), (unsigned long long)game::modelOf(game::me()));
    const Ped me = game::me();
    const Vector3 p = game::coords(me);
    float gz = 0.f;
    const bool hasGround = game::groundZ(v3(p.x, p.y, p.z + 2.f), &gz);
    util::log("lab: hulk body: z %.2f ground %.2f (%d) above %.2f jumping %d in air %d falling %d ragdoll %d on foot %d "
              "speed %.1f since launch %.1f s",
              p.z, gz, int(hasGround), ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE), int(PED::IS_PED_JUMPING(me)),
              int(ENTITY::IS_ENTITY_IN_AIR(me)), int(PED::IS_PED_FALLING(me)), int(PED::IS_PED_RAGDOLL(me)),
              int(PED::IS_PED_ON_FOOT(me)), ENTITY::GET_ENTITY_SPEED(me), g_air ? g_now - g_launchAt : 0.0);
}
void labAct(const std::string& a) {
    // the lab runs as a job itself, so these swap right here instead of queueing behind it
    if (a == "become") { if (!isHulk()) becomeNow(); return; }
    if (a == "normal") { if (game::transformed()) normalNow(); return; }
    for (int i = 0; i < aCount; ++i)
        if (a == kBinds[i].ini) g_labPress = i;
}

int buildMenu() {
    const int id = ui::create("Hulk Mode", "hulk");
    const int powersM = ui::create("Hulk Powers", "hulk_powers");
    const int numsM = ui::create("Hulk Strength", "hulk_numbers");
    const int keysM = ui::create("Hulk Keys", "hulk_keys");
    const int padM = ui::create("Hulk Controller", "hulk_pad");
    ui::Menu& m = ui::get(id);
    m.action("Turn Into Hulk", "Become Kyle's monster: torn vest, cap, his walk, run and fight moves, and all the Hulk powers below.",
             [] { turnInto(true); })
        .val([] { return isHulk() ? std::string("you are") : std::string(); })
        .action("Back to Normal", "Turn back into your own character, where you stand.", [] { turnInto(false); })
        .info("Kick", "Kicks what's in front of you: people fly, cars and trucks are kicked away.",
              [] { return builder::keyText(g_key[aKick]) + " / " + builder::keyText(g_pad[aKick]); })
        .info("Grab / Throw", "Grab the person or car in front of you, then press again to throw it where you look.",
              [] { return builder::keyText(g_key[aGrab]) + " / " + builder::keyText(g_pad[aGrab]); })
        .info("Stomp / Super Stomp", "On the ground: a stomp. In the air (after a jump): slam down for a super stomp.",
              [] { return builder::keyText(g_key[aStomp]) + " / " + builder::keyText(g_pad[aStomp]); })
        .info("Super Jump", "The game's own jump, Hulk sized. You land on your feet, never curled up on the ground.",
              [] { return std::string("Jump"); })
        .info("Last", "The last thing the Hulk did.", [] { return g_last.empty() ? std::string("-") : g_last; })
        .link("Powers", powersM, "Switch each power on or off.")
        .link("Strength & Sizes", numsM, "How hard kicks, throws and stomps are, how far they reach, how high you jump.")
        .link("Keys", keysM, "Change the keyboard keys.")
        .link("Controller", padM, "Change the controller buttons.")
        .action("Restore Defaults", "Every Hulk setting and key back to how it first played.", [] {
            g_o = kDefaults;
            for (int a = 0; a < aCount; ++a) g_key[a] = defaultKey(a), g_pad[a] = kBinds[a].defPad;
            ui::refresh();
            util::notify("Hulk Mode settings restored");
        });
    ui::get(powersM)
        .toggle("Kick", &g_o.kick, "Kick what's in front of you.")
        .toggle("Kick Plays His Attack Move", &g_o.swing, "The kick plays Kyle's own attack swing (not right next to someone, where his attack is a grab).")
        .toggle("Grab & Throw", &g_o.grab, "Grab people and throw them.")
        .toggle("Grab Cars Too", &g_o.grabCars, "Lift cars and trucks over your head and throw them.")
        .toggle("Stomp", &g_o.stomp, "A stomp knocks everyone round you over.")
        .toggle("Super Stomp", &g_o.superStomp, "Stomp in the air to slam down: a much bigger shockwave.")
        .toggle("Hulk Super Jump", &g_o.jump, "Jump far higher. While you're the Hulk this takes over from Superhuman's Super Jump.")
        .toggle("Big Landings Shake The Ground", &g_o.landingWave, "Landing from high up throws everything round you.")
        .toggle("Can't Be Hurt", &g_o.tough, "Nothing hurts the Hulk or knocks him down.")
        .toggle("Shockwave When You Turn", &g_o.transformWave, "Turning into the Hulk knocks everyone near you over.")
        .toggle("Camera Shake", &g_o.shake, "Stomps, landings and kicks shake the camera.")
        .toggle("Powers For Any Character", &g_o.anyone, "The Hulk powers work as anyone, not only as the Hulk.");
    ui::get(numsM)
        .integer("Kick Force", &g_o.kickForce, 25, 400, 25, "%d%%", "How hard a kick sends things flying.")
        .integer("Kick Reach", &g_o.kickReach, 2, 10, 1, "%d m", "How far in front a kick reaches.")
        .integer("Throw Force", &g_o.throwForce, 25, 400, 25, "%d%%", "How hard you throw what you hold.")
        .integer("Stomp Radius", &g_o.stompRadius, 4, 40, 2, "%d m", "How far a stomp reaches.")
        .integer("Stomp Force", &g_o.stompForce, 25, 400, 25, "%d%%", "How hard stomps and landings throw things.")
        .integer("Super Stomp Radius", &g_o.superRadius, 10, 80, 5, "%d m", "How far a super stomp reaches.")
        .integer("Super Jump Power", &g_o.jumpPower, 50, 300, 10, "%d%%", "How high and far the Hulk jumps.")
        .integer("Super Stomp Speed", &g_o.slamSpeed, 20, 90, 5, "%d m/s", "How fast you slam down.");
    bindRows(ui::get(keysM), false);
    bindRows(ui::get(padM), true);
    return id;
}

// lab: grab this one (a car or a person) as Grab / Throw would, wherever it is
void labHold(const Entity& e) {
    if (!game::exists(e)) { util::log("lab: hulk hold: no such entity"); return; }
    if (game::exists(g_held) || g_pendingCar.valid()) { util::log("lab: hulk hold: already holding"); return; }
    hold(e, ENTITY::IS_ENTITY_A_VEHICLE(e) != FALSE);
}

}  // namespace hulk
