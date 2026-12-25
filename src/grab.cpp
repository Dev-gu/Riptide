// Unbreakable Grab. In a fight the game's own grab (hold R, or the right trigger) ends after two or three seconds: the
// person shoves you away, and the choke and the slam only come up on someone who is weak. The buttons are the game's own, as its
// help says it: hold the grab to hold them; a tap of the punch button in the hold is a headlock, and one more the slam; holding
// it gets you behind them, for the choke, and tapping it there chokes on. (1.22.1 had other uses for them: the grab button held
// choked at once and the punch button in the choke was a tackle, so the game's choke prompt tackled.) The game has all of
// it as named moves, one for each of the two people, and TASK_PUT_PED_DIRECTLY_INTO_GRAPPLE starts a move for one person.
// Started for both in the same frame they go straight into it, whatever they were doing. The one thing set on anyone is that
// fists don't hurt you while you hold someone (the melee bit of the entity's proofs), taken back when the hold ends, the setting
// goes off or the mod unloads. With the setting off none of this runs.
#include "grab.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "kerosene.h"
#include "sh_powers.h"
#include "superhuman.h"

namespace grab {
namespace {
// ---- the game's moves: yours and theirs ----
struct Move { uint32_t mine, theirs; };
constexpr Move kChokeIn{0x0120270Au, 0xB9B31C1Eu};    // round them and an arm round the neck, then the choke by itself
constexpr Move kChoke{0x54C84E58u, 0xC9CEC1B3u};      // the choke, already on
constexpr Move kFront{0x19E65F39u, 0xAE21F92Au};      // held by the collar
constexpr Move kRear{0x38BF2214u, 0x8CA946E1u};       // the same, from behind
constexpr Move kHead{0x0955CD25u, 0xC49FCB53u};       // a headlock, where hits in the hold lead
constexpr Move kSlam{0xBF8C07B6u, 0x1147087Au};       // from the headlock down on the ground, then pinned there
constexpr Move kPin{0x37C778CBu, 0xC50A145Cu};        // pinned on the ground
// What _GET_PED_GRAPPLE_STYLE says during them.
constexpr uint32_t kFrontStyle = 0xC96747DDu, kRearStyle = 0x786B2FD7u, kChokeInStyle = 0x02958F2Bu, kChokeStyle = 0x9A4CE93Eu, kPinStyle = 0xB30D6732u, kHeadStyle = 0x36F06EFAu;

// What the game's scripts hand over to start a move: packed bytes, not script cells.
struct Request {
    Entity who, whom;                 // 00, 10
    uint8_t victim = 0, pad[3] = {};  // 20: this one is the person being held
    uint32_t move = 0;                // 24
    uint32_t rest[14] = {};           // 28: flags at 40, all 0
};
static_assert(sizeof(Entity) == 16 && offsetof(Request, victim) == 0x20 && offsetof(Request, move) == 0x24, "the game's layout");

constexpr uint64_t kStart = 0x776285A45FA0C0DFull;  // TASK_PUT_PED_DIRECTLY_INTO_GRAPPLE

enum class Hold { None, Front, Choke, Pin, Other };
Ped g_who;                // who you hold
Hold g_hold = Hold::None;
int g_state = -1;
uint32_t g_style = 0;
double g_since = 0;       // when g_hold / g_state last changed
double g_styleAt = 0;     // when g_style did
double g_taken = 0;       // when you took hold of them
bool g_drop = false;      // the grab button was held and let go: so are they
bool g_theyLeft = false;  // they were out of it before you: choked out, or dropped
double g_backTo = -9, g_backAt = 0;  // getting back into the choke: until when, and the next try
double g_cleared = -9;                // when they were last taken out of a stagger
int g_theirs0 = 0;                    // their health while you had them
double g_choked = 0, g_last = 0;      // how long they have been choked, over all of those
double g_down = -9;      // when the grab button went down, and whether that press has had its grab
bool g_used = false;
double g_hitAt = -9;     // your last press of the punch button
bool g_hitUsed = true;   // and whether it has done something
double g_slamAt = -9;    // the last slam, and whether it has hurt them yet
bool g_slamHurt = true;
double g_seen = -9;       // the last frame of the hold
int g_health = 0;         // yours, then
bool g_wasGrab = false, g_wasHit = false;

bool here() {
    static const bool k = game::nativeOk(kStart) && game::nativeOk(0x68E5597FDCEE0EA2ull) && game::nativeOk(0xEE449C98F1661C40ull) && game::nativeOk(0x4A74FBEAC42030DAull) &&
                          game::nativeOk(0xF0290C1C8AC4EA52ull) && game::nativeOk(0x9DD62CE82F48514Aull) && game::nativeOk(0xED6802C6E75C1611ull);
    return k;
}
int state(const Entity& p) { return PED::GET_PED_GRAPPLE_STATE(p); }  // 3 a move, 1 the hold, 4 the choke, 7 letting go, -1 none
bool holding(const Entity& p) { return (PED::GET_PED_IS_GRAPPLING(p) & 0xff) != 0; }
bool held(const Entity& p) { return (PED::GET_PED_IS_BEING_GRAPPLED(p) & 0xff) != 0; }
uint32_t style(const Entity& p) { return uint32_t(PED::_GET_PED_GRAPPLE_STYLE(p)); }

void start(const Ped& me, const Ped& them, const Move& m) {
    static Request r[2];
    r[0] = r[1] = Request{};
    r[0].who = r[1].whom = me, r[0].whom = r[1].who = them;
    r[0].move = m.mine, r[1].move = m.theirs, r[1].victim = 1;
    for (Request& q : r) vh::invoke<void>(kStart, &q);
}
Ped partner(const Ped& me) {
    const Entity t = PED::GET_MELEE_TARGET_FOR_PED(me);
    for (const Ped& p : game::pedsNear(me, 24))
        if (!(p == me) && held(p) && (p == t || PED::_GET_PED_GRAPPLER(p) == me)) return p;
    return Ped{};
}
struct In { bool grab = false, hit = false, move = false; };
In readInput() {
    In in;
    if (ui::isOpen()) return in;
    const auto k = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    util::Pad p{};
    if (!util::padState(&p)) p = util::Pad{};
    in.grab = k('R') || p.rightTrigger > 80;
    in.hit = k(VK_LBUTTON) || (p.buttons & 0x4000 /* X */);
    in.move = k('W') || k('A') || k('S') || k('D') || std::hypot(p.lx / 32767.f, p.ly / 32767.f) > .4f;
    return in;
}
Hold holdOf(uint32_t s) {
    return s == kFrontStyle || s == kRearStyle || s == kHeadStyle ? Hold::Front : s == kChokeInStyle || s == kChokeStyle ? Hold::Choke : s == kPinStyle ? Hold::Pin : Hold::Other;
}
const Move& keepOf(uint32_t s) { return s == kPinStyle ? kPin : s == kRearStyle ? kRear : s == kHeadStyle ? kHead : kFront; }
constexpr double kTap = .28;    // s the punch button is down: shorter is a tap
constexpr double kSlamHit = .5;  // s into the slam they meet the ground
bool slamming(double now) { return now - g_slamAt < 1.6; }
// Someone else's fists don't hurt you while you hold a person. Guns, cars and falls still do.
constexpr int kFists = 16;
struct Proof { Ped who; bool on = false; };
Proof g_mine;
void proof(Proof& f, const Ped& p, bool on) {
    if (f.on && (!on || !(f.who == p))) {
        if (game::exists(f.who)) ENTITY::SET_ENTITY_PROOFS(f.who, int(ENTITY::GET_ENTITY_PROOFS(f.who)) & ~kFists, FALSE);
        f = Proof{};
    }
    if (on && !f.on && !(int(ENTITY::GET_ENTITY_PROOFS(p)) & kFists)) ENTITY::SET_ENTITY_PROOFS(p, int(ENTITY::GET_ENTITY_PROOFS(p)) | kFists, FALSE), f.who = p, f.on = true;
}
void unproof() { proof(g_mine, Ped{}, false); }
void forget() {
    unproof();
    g_who = Ped{}, g_hold = Hold::None, g_state = -1;
}

// Both of you can go on with it: neither down, and nothing worse than a punch met you.
bool fit(const Ped& me, int health, bool falling = false) {
    return g_health - health < 30 && game::exists(g_who) && !ENTITY::IS_ENTITY_DEAD(g_who) && ENTITY::GET_ENTITY_HEALTH(g_who) > 20 && !PED::IS_PED_RAGDOLL(me) &&
           (falling || !PED::IS_PED_RAGDOLL(g_who)) && game::dist(game::coords(me), game::coords(g_who)) < 2.2f;
}

// Mid-fight the game often answers the button with a heavy punch instead, most of all with several people around. Held, it is
// a grab all the same: the one it has you facing, or whoever of them stands right in front of you.
Ped reach(const Ped& me) {
    const Entity aimed = PED::GET_MELEE_TARGET_FOR_PED(me);
    const Vector3 at = game::coords(me);
    Ped best;
    float score = 1.75f;
    for (const Ped& p : game::pedsNear(me, 24)) {
        if (p == me || !fun::fairTarget(p) || p == PLAYER::VI_GET_SECONDARY_PLAYER_PED() || !PED::IS_PED_HUMAN(p) || ENTITY::IS_ENTITY_DEAD(p) || PED::IS_PED_RAGDOLL(p) ||
            PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) || ENTITY::GET_ENTITY_HEALTH(p) <= 20 || state(p) >= 0)
            continue;
        if (!(p == aimed) && !(PED::IS_PED_IN_COMBAT(p, me) & 0xff)) continue;
        const Vector3 q = game::coords(p), l = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(me, q);
        const float d = std::hypot(q.x - at.x, q.y - at.y);
        if (d > 1.75f || std::fabs(q.z - at.z) > .6f || (l.y < .3f && !(p == aimed))) continue;
        const float k = d - (p == aimed ? .8f : 0.f);
        if (k < score) score = k, best = p;
    }
    return best;
}
bool fists(const Ped& me) { return !WEAPON::IS_PED_ARMED(me, 7); }  // no blade, gun or grenade: the button does something else then

// Someone else's punch can still knock you both out of it. You go straight back in: a few tries, because the two of you stagger
// a moment apart. A choke or a slam goes on to its end by itself, a hold as long as you don't let go. A shot, a car or a fall
// takes more than a punch does, or puts you on the ground, and ends it as before. False: not this, or it's over.
bool back(const Ped& me, int health, double now) {
    const bool slam = slamming(now), choke = g_hold == Hold::Choke;
    if (!(slam || choke || g_hold == Hold::Front) || g_drop || g_theyLeft) return false;
    if (now > g_backTo || g_seen > g_cleared) {  // a new knock: the first, or one after you had them again
        if (now - g_seen > .1 || !fit(me, health, true) || g_theirs0 - ENTITY::GET_ENTITY_HEALTH(g_who) >= 30) return false;
        g_backTo = now + 1.6, g_backAt = now + .05, g_cleared = now;
        // Out of the stagger or the start of a fall, once: no move starts in it. The way in from standing takes, the choke
        // itself often doesn't.
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(g_who, FALSE, FALSE);
        util::log("grab: knocked out of the %s", slam ? "slam" : choke ? "choke" : "hold");
    }
    if (!fit(me, health, true)) return false;
    if (now >= g_backAt) start(me, g_who, slam ? kSlam : choke ? kChokeIn : keepOf(g_style)), g_backAt = now + .4;
    return true;
}

void run(double now) {
    const Ped me = game::me();
    // With Super Strength on, R and the right trigger are its punches and the game's grab never starts.
    if (!features::options().unbreakableGrab || superhuman::strengthOn() || hulk::active() || !me.valid() || !here() || ENTITY::IS_ENTITY_DEAD(me)) return forget();
    const In in = readInput();
    struct Last { double now; ~Last() { g_last = now; } } last{now};
    const bool grabNow = in.grab && !g_wasGrab, grabUp = !in.grab && g_wasGrab, hitNow = in.hit && !g_wasHit;
    g_wasGrab = in.grab, g_wasHit = in.hit;
    if (hitNow) g_hitAt = now, g_hitUsed = false;
    if (grabNow) g_down = now, g_used = false;
    const int s = state(me), health = ENTITY::GET_ENTITY_HEALTH(me);
    if (s >= 0 && s != 7 && holding(me)) {
        const Ped p = partner(me);
        if (!p.valid()) {
            // Out of your hands while you still hold on: a shove, or the pin let go of with the button. Choked out, dropped,
            // knocked out, or walked away from is an end.
            if (((g_hold == Hold::Front && !g_drop) || (g_hold == Hold::Pin && (!in.move || slamming(now)))) && !g_theyLeft && now - g_seen < .3 && fit(me, health)) {
                start(me, g_who, keepOf(g_style));
                g_state = 0, g_since = g_seen = now;
                util::log("grab: %s", g_hold == Hold::Pin ? "kept down (they were getting out)" : "kept (they were getting out)");
                g_theyLeft = true;  // once: if that doesn't take, it's over
            } else if (now < g_backTo) {
                back(me, health, now);
            } else if (g_hold != Hold::None && now - g_seen > .08) {
                g_theyLeft = true;
            }
            return;
        }
        g_used = true;
        const uint32_t st = style(me);
        const Hold h = holdOf(st);
        proof(g_mine, me, true);  // not them: the choke and your punches in the hold hurt them the same way
        if (g_hold == Hold::None || !(p == g_who)) g_who = p, g_taken = now, g_drop = false, g_slamAt = -9, g_hitUsed = true, g_hold = Hold::None, g_choked = 0, g_backTo = -9;
        // Held and let go: they are free, as in the game. (A tap of the grab button holds on.) Not in the middle of a finisher.
        if (grabUp && now - g_taken > .35 && h == Hold::Front) g_drop = true;
        if (grabNow) g_drop = false;
        const bool hitting = in.hit || now - g_hitAt < .5;  // your own doing, not theirs
        const bool shove = h == Hold::Front && g_hold == h && g_state == 1 && s == 3 && !hitting && !g_drop;  // they start to push you off
        if (h != g_hold || s != g_state) g_hold = h, g_state = s, g_since = now;
        if (st != g_style) g_styleAt = now;
        g_style = st, g_theyLeft = false, g_seen = now, g_health = health, g_theirs0 = ENTITY::GET_ENTITY_HEALTH(p);
        const auto go = [&](const Move& m, const char* what) {
            start(me, p, m);
            g_state = 0, g_since = now;
            util::log("grab: %s", what);
        };
        if (h == Hold::Front) {
            if (st == kHeadStyle && !g_hitUsed) {
                if (now - g_styleAt > .3) return g_hitUsed = true, g_slamAt = now, g_slamHurt = false, go(kSlam, "slam");
            } else if (st == kRearStyle && !g_hitUsed) {
                return g_hitUsed = true, go(kChokeIn, "choke, from behind");
            } else if (!g_hitUsed && in.hit && now - g_hitAt > kTap) {
                return g_hitUsed = true, go(kChokeIn, "round them, and the choke");
            } else if (!g_hitUsed && !in.hit) {
                return g_hitUsed = true, go(kHead, "headlock");
            }
            if (shove) return go(keepOf(st), "kept (they pushed)");
            if (s == 1 && now - g_since > 1.4 && !hitting && !g_drop) return go(keepOf(st), "kept");
        } else if (h == Hold::Choke) {
            g_hitUsed = true;  // tapping it here is the game's: it chokes on
            // The game ends a choke as the button goes up. Started again without it, it goes on to its end.
            if (grabUp) return g_cleared = now, go(kChoke, "the choke goes on");
            // The game counts a choke from its start (5.7 s); after a knock this adds the pieces up.
            g_choked += (std::min)(.1, now - g_last);
            if (g_cleared > g_taken && g_choked > 6.8 && now - g_since > .3 && ENTITY::GET_ENTITY_HEALTH(p) > 10) ENTITY::SET_ENTITY_HEALTH(p, 10, Entity{}, 0, 0), g_theyLeft = true, util::log("grab: choked out, in pieces");
        } else if (h == Hold::Pin) {
            if (!g_slamHurt && now - g_slamAt > kSlamHit) {
                const int left = ENTITY::GET_ENTITY_HEALTH(p);
                g_slamHurt = true, ENTITY::SET_ENTITY_HEALTH(p, (std::max)(10, left - 35), me, 0, 0);
            }
            // Walk off and they get up by themselves; until then they stay down.
            if (s == 1 && now - g_since > 1.4 && !in.move) return go(kPin, "kept down");
        }
        return;
    }
    if (g_hold == Hold::None) {
        const double d = now - g_down;
        if (s < 0 && in.grab && !g_used && d > .18 && d < 3 && PED::IS_PED_ON_FOOT(me) && !PED::IS_PED_RAGDOLL(me) && fists(me)) {
            const Ped p = reach(me);
            if (p.valid() && ((PED::IS_PED_IN_MELEE_COMBAT(me) & 0xff) || (PED::IS_PED_IN_COMBAT(p, me) & 0xff))) start(me, p, kFront), g_used = true, util::log("grab: hold (reached for them)");
        }
        return;
    }
    if (s != 7 && back(me, health, now)) return;  // 7: the game's own end of a hold, choked out or let go
    if (now - g_seen > .6) {
        forget();
    }
}
}  // namespace

void stop() { forget(); }
void tick(double now) {
    static const bool s_unload = util::onPluginUnload(&stop);
    (void)s_unload;
    run(now);
#ifdef KEROSENE_LAB
    labTick();
#endif
}

#ifdef KEROSENE_LAB
namespace { bool g_watch = false; }
void labWatch(bool on) { g_watch = on; }
void labMove(unsigned mine, unsigned theirs) {
    const Ped me = game::me();
    Ped p = partner(me);
    if (!p.valid()) p = reach(me);
    if (p.valid()) start(me, p, Move{mine, theirs});
    util::log("lab: grab: move %08X %s", mine, p.valid() ? "started" : "has nobody");
}
void labTick() {
    if (!g_watch || !here()) return;
    static int a0 = -9, b0 = -9, h0 = -1;
    static uint32_t s0 = 0, s1 = 0;
    const Ped me = game::me();
    const Entity t = PED::GET_MELEE_TARGET_FOR_PED(me);
    const bool there = t.valid() && game::exists(t);
    const int a = state(me) * 4 + holding(me) * 2 + held(me), b = there ? state(t) * 4 + holding(t) * 2 + held(t) : -1, h = there ? int(ENTITY::GET_ENTITY_HEALTH(t)) : -1;
    const uint32_t sa = style(me), sb = there ? style(t) : 0;
    if (a == a0 && b == b0 && sa == s0 && sb == s1 && h == h0) return;
    a0 = a, b0 = b, s0 = sa, s1 = sb, h0 = h;
    util::log("lab: grab: you state %d holding %d held %d style %08X flags 0 | them state %d holding %d held %d style %08X flags 0 health %d", a >> 2, a >> 1 & 1, a & 1, sa, b >> 2, b < 0 ? 0 : b >> 1 & 1,
              b < 0 ? 0 : b & 1, sb, h);
}
#endif
}  // namespace grab
