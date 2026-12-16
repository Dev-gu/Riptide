// Kerosene - Bodyguards: armed peds that follow you, ride with you and fight for you.
//
// Built on the engine (engine.h), not on the hook: no natives, no hook types, no build numbers here.
//
// Each guard takes the player's relationship group and joins the player's ped group when the game has one.
// Guards ignore the game's fear events and run only what the watchdog (tick) gives them:
//  * fight: anyone shooting, fighting or hurting you, or fighting a guard, is a foe until dead or calm.
//    The squad splits across them and shoots from where they stand. A bigger wave does not make them run:
//    the combat settings that make the game's combat task flee are switched off (kStandAndFight; the build
//    table in src/builds/ says what each one is called in the running game);
//  * regroup: if you move off during a fight, a guard left behind runs back to its slot, then fights again;
//  * follow: a follow task to their formation slot, used when nobody is shooting;
//  * ride: guards left outside your vehicle are seated in free passenger seats, and leave when you do;
//  * keep up: a guard left behind after a teleport, once the fight is over, is moved back.
// Guard references are kept in state.ini so a hot reload keeps control of them.
//
// Mind Control (Dev-gu, 2026-12-07): everyone within a radius joins you the same way, keeping their own health
// (and, by choice, their own weapons). Rampage turns every guard on everyone around: they hunt the nearest
// person who isn't you or one of them, then the next.
#include "core.h"
#include "engine.h"
#include "persist.h"

namespace bodyguards {
namespace {
using engine::Handle;
using engine::Vec3;
namespace ent = engine::entity;
namespace pd = engine::ped;
namespace wd = engine::world;
namespace cb = engine::combat;

constexpr int kMax = 7;      // hired at once (Squad Size); the game's group took 12 in a test
constexpr int kMaxAll = 30;  // everyone with you, mind-controlled people included (only the first 7 join the game's group)
constexpr float kCatchUp = 30.f, kThreatRadius = 150.f;  // Dev-gu: shooters from far away must count
constexpr float kAirRadius = 400.f;  // attackers in a vehicle or aircraft (a helicopter's gunner) count out to here

// Stand and shoot: no flee decision, no cover, no charge, no chase, no backing off, no flinching.
// The security models use the game's GUARD combat profiles, which can be overwhelmed and have a 30%
// last-man flee: that was the "more cops arrive and they run" decision.
const cb::Style& standAndFight() {
    static const cb::Style s = [] {
        using F = cb::Flag;
        using V = cb::Float;
        cb::Style st;
        st.ability = cb::Ability::Professional;
        st.movement = cb::Movement::Stationary;  // shoot from where they stand
        st.range = cb::Range::VeryFar;           // people spraying from down the street still get shot
        st.targetLoss = cb::TargetLoss::NeverLoseTarget;
        st.on = {F::AlwaysFight, F::DisableFleeFromCombat, F::DisableBulletReactions, F::DisableEntryReactions,
                 F::DisablePinnedDown, F::DisableReactToBuddyShot, F::DisableSeekDueToLineOfSight,
                 F::CanFightArmedPedsWhenNotArmed, F::UseVehicle, F::LeaveVehicles, F::DoDrivebys, F::CanShootFromBoat};
        st.off = {F::AlwaysFlee, F::CanBeOverwhelmed, F::CanCharge, F::CanChaseTargetOnFoot, F::CanCommandeerVehicles,
                  F::CanInvestigate, F::FleeIfVehicleDamaged, F::FleeWhilstInVehicle, F::MaintainMinDistanceToTarget,
                  F::OpenCombatWhenDefensiveAreaIsReached, F::PermitChargeBeyondDefensiveArea,
                  F::QuitWhenTargetFleesInteractionFight, F::SwitchToAdvanceIfCantFindCover, F::UseCover,
                  F::FleeIfAnyPassengerDamagedByTarget, F::WaitToFleeUntilSiege, F::WaitToFleeUntilBreach,
                  F::AllowFleeAsAmbientBoatOwner, F::FleeIfAmbientAndInDifferentInteriorThanTarget,
                  F::IntimidatedWhenDisarmed};
        st.floats = {{V::ChanceOfLastManFleeFromCombat, 0.f}, {V::BulletReactionChance, 0.f},
                     {V::StumbleOnShotAtChance, 0.f}, {V::DisarmWhenShotChance, 0.f},
                     {V::MinimumDistanceToTarget, 0.f}, {V::PinnedDownHeavilySuppressedAmount, -1.f},
                     {V::PinnedDownModeratelySuppressedAmount, -1.f}, {V::StartStandAndFireDistance, 300.f},
                     {V::MaxShootingDistance, 300.f}, {V::TriggerChargeTimeFar, 100000.f},
                     {V::TriggerChargeTimeNear, 100000.f}};
        return st;
    }();
    return s;
}

// Rampage: the same, but they go after their target (fists need to reach it): advance, chase and charge.
const cb::Style& rampageStyle() {
    static const cb::Style s = [] {
        cb::Style st = standAndFight();
        st.movement = cb::Movement::WillAdvance;
        for (cb::Flag f : {cb::Flag::CanChaseTargetOnFoot, cb::Flag::CanCharge}) {
            st.off.erase(std::remove(st.off.begin(), st.off.end(), f), st.off.end());
            st.on.push_back(f);
        }
        return st;
    }();
    return s;
}

struct Preset { const char* label; const char* models[3]; };
const Preset kPresets[] = {
    {"Private Security", {"s_m_x_aa_privatesecurityhighend_00", "s_m_x_aa_privatesecurityhigh_00", nullptr}},
    {"SWAT (Armored)", {"s_m_x_aa_armoredswat_00", nullptr, nullptr}},
    {"SWAT (Light)", {"s_m_x_aa_lightarmoredswat_00", nullptr, nullptr}},
    {"Elite Coast Guard", {"s_m_x_aa_elitecoastguardheavy_00", "s_m_x_aa_elitecoastguardlight_00", "s_m_x_aa_elitecoastguard_00"}},
    {"Penthouse Security", {"g_m_m_penthouse_security_00", "g_m_m_penthouse_security_01", nullptr}},
    {"Bouncers", {"s_m_m_aa_bouncerhigh_00", "s_m_x_aa_bouncerlow_00", nullptr}},
    {"Guardia", {"g_m_m_guardia_grd_00", "g_m_m_guardia_00", "g_f_m_guardia_00"}},
    {"Hitman", {"cs_the_hitman", "cs_hitman", nullptr}},
    {"Valentina's Bodyguard", {"cs_valentinabodyguard", nullptr, nullptr}},
    {"Female Security", {"s_f_x_aa_privatesecurityhighend_00", "s_f_x_di_privatesecurity_00", "s_f_x_aa_securityguard_00"}},
};
const char* const kHealthNames[] = {"Normal", "Tough (2x)", "Tank (4x)", "Invincible"};
// Formation slots around the leader: x right, y forward (metres).
// A little wider than at first (Dev-gu: "they don't avoid me"): nobody within an arm's reach of your path.
const float kSlots[kMax][2] = {{-1.9f, -1.6f}, {1.9f, -1.6f}, {-2.9f, -3.0f}, {2.9f, -3.0f}, {0.f, -3.6f}, {-3.9f, -0.6f}, {3.9f, -0.6f}};
// Past the first 7: rings of 10 behind you, 1.5 m further out each ring.
Vec3 slotOffset(int slot) {
    if (slot < kMax) return Vec3{kSlots[slot][0], kSlots[slot][1], 0.f};
    const int k = slot - kMax, ring = k / 10, idx = k % 10;
    const float r = 4.5f + 1.5f * float(ring), a = 3.14159265f * (0.1f + 0.8f * float(idx) / 9.f);
    return Vec3{r * std::cos(a), -r * std::sin(a), 0.f};
}

struct Guard {
    Handle ped;
    std::string name;
    Handle target;              // who it was told to fight
    double deadAt = 0, seatSince = 0, exitSince = 0;
    double taskedAt = 0;        // when we last gave it a follow or combat task
    double stuckSince = 0;      // following, far from you and not moving
    double leashAt = 0;         // last time we put them back in their slot
    float lastDist = 0;         // distance to you last tick, to catch a guard bolting away
    Handle ride;                // the vehicle it rides in with you
    int followPace = 0;         // the pace of its follow task (1 walk, 2 run, 3 sprint), 0: none
    bool regrouping = false;    // in a fight, running back to its slot because you moved off
    bool recruit = false;       // mind-controlled: keeps its own health (and weapons, by choice)
    bool fists = false;         // mind-controlled with Their Weapons: Fists Only
    bool hadGun = false;        // mind-controlled: carried a gun when taken (only they get the Weapons Above gun)
    int armTries = 0;           // gun gives queued for it (at most 3)
    double armCheckAt = 0;      // next look at whether it holds a gun
    int flees = 0;              // times it ran from its target instead of fighting, since fleeSince
    double fleeSince = 0;
    double noCopsUntil = 0;     // a cop who won't fight cops: not sent at police until then
    double noFightUntil = 0;    // runs from whoever it's sent at: just follows you until then
    int giveUps = 0;            // targets given up on since giveUpSince
    double giveUpSince = 0;
    Handle refused;             // the target it kept running from, left to the others until refusedUntil
    double refusedUntil = 0;
    uint32_t homeSide = 0;      // taken over: its relationship group before it joined you (it won't fight its own)
    double shotAt = 0;          // last think it was seen firing
    double regroupSince = 0;    // when its run back to you (or step aside) started
    bool stepping = false;      // the run is a step aside: out of your way, or out of the line of fire through you
    bool posted = false;        // stepped aside in this fight: post (your frame) is its place until the fight ends
    Vec3 post;
    double postAt = 0;          // its last step aside
    int fights = 0;             // combat tasks given since the last state dump (ViceHook.log)
};
std::vector<Guard> g_guards;

// Everyone the squad is fighting. A ped becomes a foe by fighting or hurting you or a guard, or by being
// shot at by you; it stays one until dead, gone, out of range, or calm for kForget seconds.
struct Foe {
    Handle ped;
    double seen = 0;
    bool ordered = false;  // Attack Aimed Target: everyone's priority until it's dead
};
std::vector<Foe> g_foes;
constexpr double kForget = 8.0;
int g_preset = 0, g_weapon = 1, g_health = 1, g_count = 2;  // weapon: a weapon-set index, or the last entry for none
bool g_defend = true, g_assist = true, g_rideAlong = true, g_keepUp = true, g_hold = false;
int g_mcRadius = 40, g_mcWeapons = 0;  // Mind Control: radius (m); weapons 0 their own, 1 the Weapons loadout, 2 fists only
bool g_rampage = false;              // the guards go after people around you on their own (g_hunt says who)
// Who they go after (Dev-gu, 2026-12-08: "only attack gangs"): 0 nobody (they defend you), then a group. Saved.
int g_hunt = 0;
const std::vector<std::string> kHuntNames = {"Off", "Gangs", "Police", "Civilians", "Everyone"};
double g_logStateAt = 0;             // log the squad's state then (after an attack order)
constexpr float kRampageRadius = 80.f;
Handle g_leader;
double g_nextThink = 0, g_nextRegroup = 0, g_nextRegister = 0;
bool g_loaded = false, g_dirty = false;  // dirty: the guard list changed, refresh the open menu (UI fiber)
int g_pending = 0;  // hires queued on the worker fiber, not created yet

std::string ref(const Handle& e) { return util::fmt("%016llX:%016llX", (unsigned long long)e.a, (unsigned long long)e.b); }

void save() {
    g_dirty = true;
    std::string v;
    for (const Guard& g : g_guards) v += (v.empty() ? "" : ",") + ref(g.ped);
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    ini.set("bodyguards", v);
    ini.save(util::dataDir() + L"state.ini", "# Riptide runtime state (used to recover after a hot reload)\n");
}

bool isGuard(const Handle& e) {
    for (const Guard& g : g_guards) if (g.ped == e) return true;
    return false;
}

// Police, by its model: peds.txt's "Police & Law", or a police kit filed elsewhere (the tactical units are under
// "Service & Workers").
bool isCop(const Handle& p) {
    const models::Model* md = models::find(models::PEDS, ent::model(p));
    if (!md) return false;
    if (models::isCopCategory(md->category)) return true;
    for (const char* k : {"police", "tactical", "sheriff", "swat", "trooper", "marshal"})
        if (md->name.find(k) != std::string::npos) return true;
    return false;
}

// A gang member, by its model (peds.txt's "Gangs").
bool isGang(const Handle& p) {
    const models::Model* md = models::find(models::PEDS, ent::model(p));
    return md && md->category == "Gangs";
}

// Whether p belongs to the group the squad is going after (g_hunt).
bool huntable(const Handle& p) {
    switch (g_hunt) {
        case 1: return isGang(p);
        case 2: return isCop(p);
        case 3: return !isGang(p) && !isCop(p);
        case 4: return true;
        default: return false;
    }
}

int alive() {
    int n = 0;
    for (const Guard& g : g_guards) n += g.deadAt == 0 ? 1 : 0;
    return n;
}

// You can't be hurt by your own side while you have guards. A squad firing at someone past you hits you (Dev-gu:
// "they start shooting me"); the guards already can't hurt each other (harden). Put back when the last one goes.
Handle g_shieldPed;
uint32_t g_shieldSide = 0;
void shieldPlayer(bool on, bool force = false) {
    const Handle m = wd::player();
    if (g_shieldPed.valid() && (!on || g_shieldPed != m || g_shieldSide != pd::side(m))) {
        if (ent::exists(g_shieldPed)) ent::damageFromSide(g_shieldPed, g_shieldSide, true);
        g_shieldPed = Handle{};
        g_shieldSide = 0;
    }
    if (!on || !ent::exists(m)) return;
    if (!g_shieldPed.valid() || force) {
        g_shieldPed = m;
        g_shieldSide = pd::side(m);
        ent::damageFromSide(m, g_shieldSide, false);
    }
}

// Guns. The 2026-12-07 log: mind-controlled tourists on "Weapons Above" never held a gun (the game's loadout give
// does nothing for them), so the combat task sent them in with fists. Guards who should carry a gun and don't are
// queued here and armed on the worker fiber (the inventory give waits for the game), with an endless clip.
std::vector<Handle> g_toArm;
bool g_arming = false;
int g_scanTurn = 0;  // whose nearby list scanFoes reads next
// Dev-gu: on Weapons Above only the people who had a gun when taken get the new one; the rest keep their fists.
bool wantsGun(const Guard& g) { return g.recruit ? g_mcWeapons == 1 && g.hadGun : g_weapon < pd::weaponSetCount(); }
void queueArm(const Handle& p) {
    for (const Handle& h : g_toArm)
        if (h == p) return;
    g_toArm.push_back(p);
}
void armQueued() {
    if (g_toArm.empty() || g_arming) return;
    std::vector<Handle> who;
    who.swap(g_toArm);
    g_arming = true;
    const int set = g_weapon < pd::weaponSetCount() ? g_weapon : 0;
    jobs::post("Arming bodyguards", [who, set] {
        int ok = 0;
        uint32_t gun = 0;
        std::string refused;
        for (const Handle& p : who) {
            if (!ent::exists(p) || !isGuard(p) || ent::isDead(p)) continue;
            std::string why;
            bool upgrade = false;
            for (const Guard& g : g_guards) upgrade = upgrade || (g.ped == p && g.recruit);
            const uint32_t w = pd::armGun(p, set, &why, upgrade);
            if (w) ++ok, gun = w;
            else if (!why.empty()) refused = why;
        }
        g_arming = false;
        static int logs = 0;
        if (logs < 20) ++logs, util::log("bodyguards: armed %d of %zu (gun %08X)%s%s", ok, who.size(), gun,
                                         refused.empty() ? "" : "; refused: ", refused.c_str());
    });
}

Vec3 slotPos(const Handle& around, int slot) {
    const Vec3 o = slotOffset(slot);
    Vec3 p = ent::offset(around, o.x, o.y, 0.f);
    float z;
    if (wd::groundZ(p, &z) && std::fabs(z - p.z) < 2.5f) p.z = z;  // not a roof above you
    return p;
}

int maxHealth() { return g_health == 2 ? 800 : g_health == 1 ? 400 : 200; }

// No fear. They ignore the game's fear and shock events and run only our tasks: follow, or fight;
// the watchdog spots threats for them.
void harden(const Handle& p) {
    pd::ignoreEvents(p);
    // No friendly fire: nobody on your side (you, the other guards) can hurt it. Dev-gu: "sometimes they accidentally
    // shoot themselves" (a crowd of 30 firing past each other).
    ent::damageFromSide(p, pd::side(wd::player()), false);
    pd::setAim(p, 100, 400);
    cb::apply(p, g_rampage ? rampageStyle() : standAndFight());
    pd::resistKnockdown(p);
}

// Bullets must not knock an invincible guard around. Re-applied every tick: a burst of fire clears it.
void brace(const Handle& p, bool recruit = false) {
    pd::ignoreEvents(p);
    if (recruit) return;  // mind-controlled: their own health, no Toughness
    const bool god = g_health == 3;
    ent::setInvincible(p, god);
    pd::setRagdoll(p, !god);
}

// Someone who just became yours is nobody's target any more. The 2026-12-07 logs: attacking cops taken over by Mind
// Control stayed on the foe list, so the rest of the squad kept shooting them, and they (on your side now, unable to
// fire back) only ran: "cops I mind control don't fight". Their old fight and damage flags go too.
void forgetFoe(const Handle& p) {
    g_foes.erase(std::remove_if(g_foes.begin(), g_foes.end(), [&](const Foe& f) { return f.ped == p; }), g_foes.end());
    for (Guard& g : g_guards)
        if (g.target == p) g.target = Handle{}, g.taskedAt = 0;  // a new target (or follow) below, replacing that fight
    ent::clearDamage(p);
}

// What makes a ped ours rather than the game's, re-applied every couple of seconds (from Kerosene 0.13.0):
//  * no law role: police, SWAT and security models carry law flags, and the game's law system runs them over our tasks
//    (they go after you when you're wanted). Cleared, they're plain armed peds;
//  * your side is also the group the game puts them back in;
//  * nobody on your side can hurt them, so a stray shot or a punch of yours never turns them on you.
// side 0: no player ped this frame, leave the sides alone.
void makeOurs(const Handle& p, uint32_t side) {
    pd::stripLaw(p);
    if (!side) return;
    pd::setSide(p, side);
    pd::setHomeSide(p, side);
    ent::shieldFrom(p, side);
}

// Everything that makes a ped one of yours. No waits: callable from either fiber.
void enlist(const Handle& p, bool arm) {
    forgetFoe(p);
    ent::keep(p);
    const Handle m = wd::player();
    makeOurs(p, pd::side(m));
    // The player's ped group. The game takes it away during a wanted chase (and won't make the player the
    // leader of a new one); guards then follow on our own task until it's back.
    const Handle group = pd::groupOf(m);
    if (!g_hold && group.valid()) {
        pd::joinGroup(p, group);
        // The game's own "catch up to the leader" teleport is the pop that looks like a respawn.
        pd::setGroupTeleport(p, group, false);
    }
    harden(p);
    ent::setHealth(p, maxHealth());
    brace(p);
    // A ped created into gunfire is already fleeing by the time we get the handle. Drop that task
    // before the watchdog gives them a real one, or the first thing they do is run.
    pd::clearTasks(p, true);
    if (arm && g_weapon < pd::weaponSetCount()) pd::giveWeaponSet(p, g_weapon);
    if (arm) pd::drawBestWeapon(p);
    if (arm && g_weapon < pd::weaponSetCount()) queueArm(p);  // the loadout give alone may leave them empty-handed
}

void applyHealth() {
    for (Guard& g : g_guards) {
        if (g.deadAt != 0 || !ent::exists(g.ped) || g.recruit) continue;
        ent::setHealth(g.ped, maxHealth());
        brace(g.ped);
    }
}

// Their Weapons on a mind-controlled person, now: the Weapons loadout given and drawn, or fists only.
void armRecruit(Guard& g) {
    g.fists = g_mcWeapons == 2;
    if (g.fists) pd::fistsOnly(g.ped);
    else pd::drawBestWeapon(g.ped);
    if (wantsGun(g)) g.armTries = 0, queueArm(g.ped);
}

// A mind-controlled person: one of yours like a hired guard, with their own health; weapons by Their Weapons.
void enlistRecruit(Guard& g) {
    const Handle p = g.ped;
    forgetFoe(p);
    ent::keep(p);
    const Handle m = wd::player();
    if (!g.homeSide) g.homeSide = pd::side(p);
    makeOurs(p, pd::side(m));
    // Not in the game's group (it takes about 12, and its own formation fights the slots): our follow task only.
    harden(p);
    brace(p, true);
    pd::clearTasks(p, true);
    if (pd::inAnyVehicle(p)) pd::leaveVehicle(p);
    g.recruit = true;
    g.hadGun = pd::isArmed(p);  // before anything is given or taken
    armRecruit(g);
}

// Everyone within the radius: your nearby list, then the lists of the people found (yours is short), up to
// the room left. Not you, not animals, not the dead or downed, not people already yours.
int mindControl() {
    const Handle m = wd::player();
    if (!ent::exists(m)) return 0;
    const Vec3 here = ent::position(m);
    const float r = float(g_mcRadius);
    std::vector<Handle> found;
    auto consider = [&](const Handle& p) {
        if (!p.valid() || p == m || !ent::exists(p) || pd::isPlayer(p) || isGuard(p) || pd::isDown(p) || !pd::isHuman(p)) return;
        if (engine::dist(ent::position(p), here) > r) return;
        for (const Handle& f : found) if (f == p) return;
        found.push_back(p);
    };
    for (const Handle& p : wd::nearbyPeds(r, 64)) consider(p);
    for (size_t i = 0; i < found.size() && i < 24 && found.size() < 120; ++i)
        for (const Handle& p : wd::pedsNear(found[i], 64)) consider(p);
    std::sort(found.begin(), found.end(), [&](const Handle& a, const Handle& b) {
        return engine::dist(ent::position(a), here) < engine::dist(ent::position(b), here);
    });
    int n = 0;
    for (const Handle& p : found) {
        if (int(g_guards.size()) + g_pending >= kMaxAll) break;
        Guard g;
        g.ped = p;
        g.name = models::prettyName(peds::nameOf(ent::model(p)));
        enlistRecruit(g);
        g_guards.push_back(g);
        ++n;
    }
    if (n) save();
    util::log("bodyguards: mind control: %zu people within %d m, %d taken (%zu with you)", found.size(), g_mcRadius, n, g_guards.size());
    return n;
}

// One ped joins you (the Ped Spawner's "Join Your Bodyguards"): enlisted like a mind-controlled person.
bool adoptOne(const Handle& p) {
    if (!p.valid() || !ent::exists(p) || pd::isPlayer(p) || isGuard(p)) return false;
    if (int(g_guards.size()) + g_pending >= kMaxAll) return false;
    Guard g;
    g.ped = p;
    g.name = models::prettyName(peds::nameOf(ent::model(p)));
    enlistRecruit(g);
    g_guards.push_back(g);
    save();
    return true;
}

// Mind-controlled people let go: back to the game, alive and where they are.
int releaseRecruits() {
    int n = 0;
    for (size_t i = 0; i < g_guards.size();) {
        Guard& g = g_guards[i];
        if (!g.recruit) { ++i; continue; }
        if (ent::exists(g.ped)) {
            pd::leaveGroup(g.ped);
            pd::clearTasks(g.ped, false);
            ent::damageFromSide(g.ped, pd::side(wd::player()), true);
            ent::release(g.ped);
            ++n;
        }
        g_guards.erase(g_guards.begin() + long(i));
    }
    save();
    return n;
}

// The model to use for the n-th guard of a preset: its variants in turn, skipping ones the game rejects.
uint64_t presetModel(int preset, int n, std::string* name) {
    const Preset& pr = kPresets[preset];
    int count = 0;
    while (count < 3 && pr.models[count]) ++count;
    for (int k = 0; k < count; ++k) {
        const char* nm = pr.models[(n + k) % count];
        const uint64_t key = util::modelKey(nm);
        const models::Model* m = models::find(models::PEDS, key);
        if (m && m->state < 0) continue;
        *name = models::prettyName(nm);
        return key;
    }
    return 0;
}

int freeSeat(const Handle& v) {
    for (int s = 0; s < 8; ++s)
        if (engine::vehicle::seatFree(v, s)) return s;
    return -2;
}

bool seat(Guard& g, const Handle& v) {
    const int s = freeSeat(v);
    if (s < 0 || !pd::putInVehicle(g.ped, v, s)) return false;
    g.ride = v;
    return true;
}

void fight(Guard& g, const Handle& t, double now, bool clear) {
    // Clearing every tick, which a stuck flee flag used to do under heavy fire, snaps the ped to idle
    // and back: they stand in place and twitch. Clear only on a direct order.
    if (clear) pd::clearTasks(g.ped, true);
    ++g.fights;
    g.target = t;
    g.followPace = 0;
    g.taskedAt = now;
    g.regrouping = false;
    g.stepping = false;
    pd::fight(g.ped, t);
    // The task loads the profile's own settings; put ours back. They go after the target in a rampage, on an order
    // (Attack Aimed Target) and when they have no gun (fists don't reach from where they stand).
    bool ordered = false;
    for (const Foe& f : g_foes) ordered = ordered || (f.ped == t && f.ordered);
    cb::apply(g.ped, g_rampage || ordered || !pd::isArmed(g.ped) ? rampageStyle() : standAndFight());
}

// refresh: this ped is hostile right now, so the forget-timer starts over. A ped only "in combat" because
// our guards are shooting them is recorded once and then ages out, so a downed body doesn't pin the squad.
void markFoe(const Handle& p, double now, bool ordered = false, bool refresh = true) {
    for (Foe& f : g_foes)
        if (f.ped == p) {
            if (refresh) f.seen = now;
            f.ordered = f.ordered || ordered;
            return;
        }
    g_foes.push_back({p, now, ordered});
}

// Group membership is kept for the game's own help (seat entry); following itself is our task, so it holds
// whether or not the game lets them in the group.
void regroup() {
    const Handle m = wd::player();
    const uint32_t side = pd::side(m);
    if (g_guards.empty()) return;
    const Handle group = pd::groupOf(m);
    shieldPlayer(true, true);  // again now and then, in case the game reset it
    for (Guard& g : g_guards) {
        if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
        // Resetting combat style in the middle of a firefight restarts the shooting animation.
        if (g_foes.empty()) harden(g.ped);
        makeOurs(g.ped, side);
        // In a fight the group follow task cancels combat, so they only rejoin the group once it's over.
        if (g.recruit || g_hold || g_rampage || !group.valid() || !g_foes.empty()) continue;
        if (!pd::inGroup(g.ped, group)) pd::joinGroup(g.ped, group);
        pd::setGroupTeleport(g.ped, group, false);
    }
}

void loadSaved() {
    g_loaded = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    for (const std::string& s : util::split(ini.get("bodyguards"), ',')) {
        if (s.size() != 33 || s[16] != ':') continue;
        Handle p;
        p.a = strtoull(s.substr(0, 16).c_str(), nullptr, 16);
        p.b = strtoull(s.substr(17).c_str(), nullptr, 16);
        if (!ent::exists(p) || ent::isDead(p) || p == wd::player() || isGuard(p)) continue;
        Guard g;
        g.ped = p;
        g.name = models::prettyName(peds::nameOf(ent::model(p)));
        harden(p);
        g_guards.push_back(g);
    }
    if (!g_guards.empty()) {
        util::log("bodyguards: %zu taken back after a reload", g_guards.size());
        regroup();
    } else if (ent::exists(wd::player())) {
        ent::damageFromSide(wd::player(), pd::side(wd::player()), true);  // a reload drops the shield's record: put it back
    }
    save();
}

// Update the foe list: anyone in combat with you or a guard, anyone who hurt you or a guard, and the ped
// you're shooting at. Damage is only looked up when the game says you or a guard took some.
void scanFoes(double now) {
    const Handle m = wd::player();
    if (g_assist && wd::playerShooting()) {
        const Handle t = wd::aimedEntity();
        if (ent::isPed(t) && t != m && !isGuard(t) && !pd::isDown(t)) markFoe(t, now);
    }
    if (g_defend) {
        std::vector<Handle> side{m}, hurt;
        for (const Guard& g : g_guards)
            if (g.deadAt == 0) side.push_back(g.ped);
        for (const Handle& e : side)
            if (ent::damagedByAnyPed(e)) hurt.push_back(e);
        // Who to look at. Your nearby list is short (about 16) and a crowd of guards fills it (the 2026-12-07 log), so
        // the lists of the foes and of three guards (in turn) are read too, and the people in the vehicles around
        // you out to kAirRadius: a helicopter's crew is never on a list of people near you.
        const Vec3 at = ent::position(m);
        std::vector<Handle> look;
        auto add = [&](const Handle& p) {
            if (!p.valid() || p == m || look.size() >= 200 || isGuard(p)) return;
            for (const Handle& q : look)
                if (q == p) return;
            look.push_back(p);
        };
        for (const Handle& p : wd::nearbyPeds(kThreatRadius, 64)) add(p);
        int lists = 0;
        for (const Foe& f : g_foes)
            if (lists < 10 && ent::exists(f.ped)) ++lists, [&] { for (const Handle& p : wd::pedsNear(f.ped, 32)) add(p); }();
        for (int k = 0; k < 5 && !g_guards.empty(); ++k) {
            const Guard& g = g_guards[size_t(g_scanTurn++) % g_guards.size()];
            if (g.deadAt == 0 && ent::exists(g.ped))
                for (const Handle& p : wd::pedsNear(g.ped, 32)) add(p);
        }
        for (const Handle& v : wd::nearbyVehicles(kAirRadius, 24)) {
            if (!ent::exists(v)) continue;
            const int top = ent::inAir(v) ? 7 : 3;
            for (int seat = -1; seat <= top; ++seat) add(engine::vehicle::pedInSeat(v, seat));
        }
        for (const Handle& p : look) {
            if (!ent::exists(p) || !ent::isPed(p) || pd::isPlayer(p) || pd::isDown(p)) continue;
            const Handle pv = pd::vehicleUsing(p);
            const bool flying = pv.valid() && ent::inAir(pv);
            if (engine::dist(ent::position(p), at) > (pv.valid() ? kAirRadius : kThreatRadius)) continue;
            // Hostile: shooting, fighting you, or the one who just hurt you or a guard. That refreshes
            // the timer. Fighting a guard only counts once, so guards shooting a corpse don't keep it.
            const char* why = pd::isShooting(p) ? "shooting" : pd::inCombatWith(p, m) ? "fighting you" : nullptr;
            for (size_t i = 0; i < hurt.size() && !why; ++i)
                if (ent::damagedBy(hurt[i], p) || (flying && ent::damagedBy(hurt[i], pv))) why = i == 0 ? "hurt you" : "hurt a guard";
            // Invincible, you take no damage the game could report, and its combat flag misses fist fights: a
            // person in a melee fight within 4 m of you counts too.
            if (!why && pd::inMelee(p) && engine::dist(ent::position(p), ent::position(m)) < 4.f) why = "in a fist fight next to you";
            if (why) {
                const size_t before = g_foes.size();
                markFoe(p, now);
                if (g_foes.size() > before) {
                    static int logs = 0;
                    if (logs < 30) ++logs, util::log("bodyguards: foe %s (%s%s), %.0f m from you, %d guards", ref(p).c_str(), why,
                                                     flying ? ", in an aircraft" : pv.valid() ? ", in a vehicle" : "",
                                                     engine::dist(ent::position(p), ent::position(m)), alive());
                    if (g_logStateAt == 0) g_logStateAt = now + 3.0;  // what the squad does about it, in the log
                }
                continue;
            }
            for (size_t i = 1; i < side.size(); ++i)
                if (pd::inCombatWith(p, side[i])) { markFoe(p, now, false, false); break; }
        }
        // A guard's shot that hit you: the shield should stop it, so this is in the log if it ever doesn't.
        if (!hurt.empty() && hurt[0] == m)
            for (size_t i = 1; i < side.size(); ++i)
                if (ent::damagedBy(m, side[i])) {
                    static int logs = 0;
                    if (logs < 10) ++logs, util::log("bodyguards: guard %s hurt you (friendly fire)", ref(side[i]).c_str());
                }
        for (const Handle& e : hurt) ent::clearDamage(e);  // the flags stay set otherwise
    }
    // A cop among the foes: your side and the police's are set to hate each other both ways, so mind-controlled
    // cops fight cops and the police fight them back (GTA's own police won't otherwise turn on a fellow cop).
    {
        static bool copWar = false;
        static uint32_t warMine = 0, warCops = 0;
        uint32_t cops = 0;  // the relationship group of a police foe (by its model's category in peds.txt)
        for (const Foe& f : g_foes) {
            if (!ent::exists(f.ped)) continue;
            const models::Model* md = models::find(models::PEDS, ent::model(f.ped));
            if (md && models::isCopCategory(md->category)) { cops = pd::side(f.ped); break; }
        }
        const uint32_t mine = pd::side(m);
        if (cops && cops != mine && (!copWar || warMine != mine || warCops != cops)) {
            wd::setRelationship(5, mine, cops);
            wd::setRelationship(5, cops, mine);
            copWar = true;
            warMine = mine, warCops = cops;
            util::log("bodyguards: a cop is attacking: your side %08X and the police's %08X now fight", mine, cops);
        } else if (!cops && copWar && wd::wantedLevel() == 0) {
            wd::setRelationship(3, warMine, warCops);  // neutral again
            wd::setRelationship(3, warCops, warMine);
            copWar = false;
        }
    }
    const Vec3 here = ent::position(m);
    g_foes.erase(std::remove_if(g_foes.begin(), g_foes.end(), [&](const Foe& f) {
        if (!ent::exists(f.ped) || pd::isDown(f.ped) || isGuard(f.ped)) return true;
        if (f.ordered) return false;
        const float reach = pd::vehicleUsing(f.ped).valid() ? kAirRadius * 1.2f : kThreatRadius * 1.5f;
        return now - f.seen > kForget || engine::dist(ent::position(f.ped), here) > reach;
    }), g_foes.end());
}

// Pace to follow at: yours, one step up when they've fallen behind.
int followPace(const Handle& m, float behind) {
    const float v = ent::speed(m);
    int pace = v < 2.2f ? 1 : v < 5.f ? 2 : 3;
    if (behind > 7.f) pace = std::min(3, pace + 1);
    return pace;
}

void think(double now) {
    g_rampage = g_hunt != 0;  // Go After is saved: on from the start when it was left on
    const Handle m = wd::player();
    if (!ent::exists(m)) return;
    // A model change, a story switch, or the game dropping the group during a chase:
    // put the guards back with the current player ped.
    if (m != g_leader || now >= g_nextRegroup) {
        g_leader = m;
        g_nextRegroup = now + 2.0;
        regroup();
    }
    bool changed = false;
    for (size_t i = 0; i < g_guards.size();) {
        Guard& g = g_guards[i];
        if (!ent::exists(g.ped)) {
            g_guards.erase(g_guards.begin() + long(i));
            changed = true;
            continue;
        }
        // Killed: this build leaves most at 6-10 health and not flagged dead (pd::isKilled). The 21:19 log had 17 of the
        // 30 places held by such bodies, never cleared: no room to hire, and no "Bodyguard down".
        if (g.deadAt == 0 && (ent::isDead(g.ped) || pd::isKilled(g.ped))) {
            g.deadAt = now;
            g_dirty = true;
            util::notify("Bodyguard down (%d left)", alive());
        }
        if (g.deadAt != 0 && now - g.deadAt > 10.0) {  // leave the body a moment, then clean up
            Handle p = g.ped;
            ent::remove(p);
            g_guards.erase(g_guards.begin() + long(i));
            changed = true;
            continue;
        }
        ++i;
    }
    if (changed) save();
    if (g_guards.empty()) return;
    // Anyone who should hold a gun and doesn't (a give that didn't take, a gun lost in a fight): again, up to 3 times.
    // Not while a give job runs: it hasn't reached everyone yet, and the 2026-12-07 log showed guards who already held
    // the gun being given it two and three times.
    for (Guard& g : g_guards) {
        if (g_arming || !g_toArm.empty()) break;
        if (g.deadAt != 0 || g.fists || !wantsGun(g) || now < g.armCheckAt || !ent::exists(g.ped)) continue;
        g.armCheckAt = now + 5.0;
        if (g.armTries < 3 && !pd::isArmed(g.ped)) ++g.armTries, queueArm(g.ped);
    }
    armQueued();

    const Handle veh = wd::playerVehicle();
    const Vec3 here = ent::position(m);
    const bool grounded = !ent::inAir(m) && !pd::isFalling(m);  // no catching up mid-air
    scanFoes(now);
    const bool tell = now >= g_nextRegister;
    // Ordered targets first, then whoever is closest to you. Stable enough that the squad does not
    // reshuffle every shot. Each guard keeps one until that ped is down, then takes the next free one.
    // air: in a flying vehicle or past on-foot range; only a guard with a gun can reach them.
    struct Cand { Handle ped; bool ordered; float d; bool air; bool cop; uint32_t side; };
    std::vector<Cand> cands;
    for (const Foe& f : g_foes) {
        if (!ent::exists(f.ped) || pd::isDown(f.ped) || isGuard(f.ped)) continue;  // one of yours now: never a target
        const Handle fv = pd::vehicleUsing(f.ped);
        const float d = engine::dist(ent::position(f.ped), here);
        cands.push_back({f.ped, f.ordered, d, (fv.valid() && ent::inAir(fv)) || d > kThreatRadius, isCop(f.ped), pd::side(f.ped)});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        if (a.ordered != b.ordered) return a.ordered;
        return a.d < b.d;
    });
    std::vector<Handle> taken;  // the target of each guard handed one this think: the loads
    // Guards who can still fight (a guard on the ground at 10 health is out): the split counts only them.
    int aliveNow = 0;
    for (const Guard& g : g_guards) aliveNow += g.deadAt == 0 && ent::exists(g.ped) && !pd::isDown(g.ped) ? 1 : 0;
    const uint32_t mySide = pd::side(m);
    const auto candOf = [&](const Handle& p) -> const Cand* {
        for (const Cand& c : cands) if (c.ped == p) return &c;
        return nullptr;
    };
    const auto load = [&](const Handle& p) {
        int n = 0;
        for (const Handle& u : taken) n += u == p ? 1 : 0;
        return n;
    };
    // Who a guard may be sent at. Fists don't reach a helicopter; a target it kept running from, and police for a cop
    // who won't fight them, are left to the others for a while. Someone you took over is never sent at their own kind:
    // their old gang, or the police for a cop (they only ever run from them: the 21:10 log, gang members taken over
    // ran from their own gang again and again, then stood out of the fight for a minute).
    const auto canTake = [&](const Guard& g, const Cand& c, bool armed, bool guardCop, bool guardGang) {
        const bool takenOver = g.recruit || g.homeSide != 0;
        const bool kin = takenOver && ((guardGang && g.homeSide != 0 && g.homeSide != mySide && c.side == g.homeSide) ||
                                       (c.cop && guardCop));
        return !kin && now >= g.noFightUntil && (armed || !c.air) && !(c.ped == g.refused && now < g.refusedUntil) &&
               !(c.cop && now < g.noCopsUntil);
    };
    // The split (Dev-gu: "if there's multiple attackers, they'll divide up"). An ordered target (Attack Aimed Target) gets
    // everyone when nobody else is attacking you, else half the squad (at least 3): the 21:13 log had 28 guards on the one
    // you pointed at while three others went on attacking you. The rest share the other attackers evenly.
    int nOrdered = 0;
    for (const Cand& c : cands) nOrdered += c.ordered ? 1 : 0;
    const int nOthers = int(cands.size()) - nOrdered;
    const int ordCap = nOrdered == 0 ? 0 : nOthers == 0 ? aliveNow : std::min(aliveNow, std::max(3, (aliveNow + 1) / 2));
    const int ordShare = nOrdered ? std::max(1, (ordCap + nOrdered - 1) / nOrdered) : 0;
    const int share = nOthers ? std::max(1, (aliveNow - ordCap + nOthers - 1) / nOthers) : 0;
    const auto capOf = [&](const Cand& c) { return c.ordered ? ordShare : share; };
    // First, who keeps the target it has (up to that target's share, in squad order), so a guard further down the list
    // isn't pulled off a target by one above it taking the place first.
    std::vector<Handle> keep(g_guards.size());
    for (size_t i = 0; i < g_guards.size(); ++i) {
        const Guard& g = g_guards[i];
        if (g.deadAt != 0 || !g.target.valid() || g.regrouping || !ent::exists(g.ped) || pd::isDown(g.ped)) continue;
        const Cand* c = candOf(g.target);
        if (!c || !canTake(g, *c, pd::isArmed(g.ped), isCop(g.ped), isGang(g.ped)) || load(c->ped) >= capOf(*c)) continue;
        keep[i] = c->ped;
        taken.push_back(c->ped);
    }
    // Rampage: everyone around you who isn't you or one of yours (people only; refreshed every think).
    std::vector<Handle> victims;
    if (g_rampage) {
        for (const Handle& p : wd::nearbyPeds(kRampageRadius, 64))
            if (p != m && !isGuard(p) && !pd::isPlayer(p) && !pd::isDown(p) && pd::isHuman(p) && huntable(p)) victims.push_back(p);
        for (const Guard& g : g_guards) {
            if (g.deadAt != 0 || !ent::exists(g.ped) || victims.size() >= 64) continue;
            for (const Handle& p : wd::pedsNear(g.ped, 32)) {
                if (p == m || isGuard(p) || pd::isPlayer(p) || pd::isDown(p) || !pd::isHuman(p) || !huntable(p)) continue;
                bool dup = false;
                for (const Handle& v : victims) dup = dup || v == p;
                if (!dup) victims.push_back(p);
            }
        }
    }
    // Your right and forward, for a guard's place in your frame (the follow task's offset is in it).
    const Vec3 rightOf = ent::offset(m, 1.f, 0.f, 0.f), aheadOf = ent::offset(m, 0.f, 1.f, 0.f);
    const float rx = rightOf.x - here.x, ry = rightOf.y - here.y, fx = aheadOf.x - here.x, fy = aheadOf.y - here.y;
    int slot = 0;
    for (Guard& g : g_guards) {
        if (g.deadAt != 0) continue;
        const int mySlot = slot++;
        const Handle gv = pd::vehicleUsing(g.ped);
        const Vec3 at = ent::position(g.ped);
        brace(g.ped, g.recruit);
        if (g.fists) pd::fistsOnly(g.ped);  // they'd draw a gun again in a fight
        if (pd::isDown(g.ped)) { g.lastDist = engine::dist(at, here); continue; }  // hurt and on the ground: out of it

        // Ride with you: give the group AI a moment to walk in, then seat them.
        if (g_rideAlong && !g_hold && veh.valid()) {
            if (gv == veh) { g.seatSince = 0; g.ride = veh; }
            else if (!gv.valid()) {
                if (g.seatSince == 0) g.seatSince = now;
                if (now - g.seatSince > 2.5 && engine::dist(at, here) < 60.f && seat(g, veh)) g.seatSince = 0;
            }
        } else {
            g.seatSince = 0;
        }
        // Get out when you do.
        if (!veh.valid() && gv.valid() && gv == g.ride) {
            if (g.exitSince == 0) {
                g.exitSince = now;
                pd::leaveVehicle(g.ped);
            } else if (now - g.exitSince > 4.0 && grounded) {
                ent::teleport(g.ped, slotPos(m, mySlot));
                g.exitSince = 0;
                g.ride = Handle{};
            }
        } else if (!gv.valid()) {
            g.exitSince = 0;
            if (!veh.valid()) g.ride = Handle{};
        }

        // Rampage: the nearest person who isn't you or one of yours, until they're down, then the next.
        if (g_rampage && !g_hold) {
            const bool ridingFast = veh.valid() && gv == veh && ent::speed(veh) > 3.f;
            if (ridingFast) { g.lastDist = engine::dist(at, here); continue; }
            const bool targetOk = g.target.valid() && ent::exists(g.target) && !pd::isDown(g.target) &&
                                  engine::dist(ent::position(g.target), at) < kRampageRadius;
            if (!targetOk) {
                Handle best;
                float bestD = kRampageRadius;
                for (const Handle& p : victims) {
                    if (!ent::exists(p) || pd::isDown(p)) continue;
                    const float d = engine::dist(ent::position(p), at);
                    if (d < bestD) bestD = d, best = p;
                }
                if (best.valid()) {
                    const Handle group = pd::groupOf(m);
                    if (group.valid() && pd::inGroup(g.ped, group)) pd::leaveGroup(g.ped);
                    pd::clearDefensiveArea(g.ped);
                    fight(g, best, now, false);
                } else if (g.target.valid()) {
                    g.target = Handle{};  // nobody left: follow you to find more
                }
            } else if (now - g.taskedAt >= 6.0 && !pd::isShooting(g.ped) && !pd::inCombatWith(g.ped, g.target)) {
                fight(g, g.target, now, false);  // gone quiet: again
            }
            if (g.target.valid()) { g.lastDist = engine::dist(at, here); continue; }
        }

        // Tell them about new arrivals, but not every foe every tick: re-registering restarts their aim.
        if (tell)
            for (const Foe& f : g_foes) pd::registerTarget(g.ped, f.ped);

        // Fight. One combat task, kept until that target is down. Not while riding in your moving vehicle:
        // a combat task gets them out.
        const bool riding = veh.valid() && gv == veh && ent::speed(veh) > 3.f;
        const bool armed = pd::isArmed(g.ped);
        const bool guardCop = isCop(g.ped), guardGang = isGang(g.ped);
        const size_t gi = size_t(&g - g_guards.data());
        if (pd::isShooting(g.ped)) g.shotAt = now;
        const auto isFoe = [&](const Handle& p) { return candOf(p) != nullptr; };
        const auto mayTake = [&](const Cand& c) { return canTake(g, c, armed, guardCop, guardGang); };
        if (g.target.valid() && (!isFoe(g.target) || !mayTake(*candOf(g.target)))) g.target = Handle{};
        if (!g_foes.empty()) {
            const Handle group = pd::groupOf(m);
            if (group.valid() && pd::inGroup(g.ped, group)) pd::leaveGroup(g.ped);
            // A defensive sphere makes them path around you. That path is the "running away".
            pd::clearDefensiveArea(g.ped);
        }
        // Where it stands in a fight: its slot, or the place it stepped aside to (posted) until the fight is over.
        if (g_foes.empty()) g.posted = false;
        const Vec3 off = g.posted ? g.post : slotOffset(mySlot);
        const float fromSlot = engine::dist2d(at, ent::offset(m, off.x, off.y, 0.f));
        bool orderedTarget = false;
        for (const Cand& c : cands) orderedTarget = orderedTarget || (c.ordered && c.ped == g.target);
        const bool onFootFight = !g_foes.empty() && !g_hold && !veh.valid() && !gv.valid() && !orderedTarget && armed;
        // You moved off during a fight (they stand still while fighting): run back, then fight again from there. Not a
        // teleport: that is what looked like respawning. Only once you're well away (12 m; it was 7, and the 21:16 log had
        // half the squad running after you instead of shooting), back in the fight 4 m out, or after 8 s whatever happens.
        if (onFootFight && !g.regrouping && fromSlot > 12.f && now - g.taskedAt > 1.5) {
            pd::follow(g.ped, m, off, 3.f);
            g.regrouping = true;
            g.stepping = false;
            g.regroupSince = now;
            g.taskedAt = now;
        } else if (g.regrouping && (!onFootFight || fromSlot < (g.stepping ? 1.5f : 4.f) ||
                                    now - g.regroupSince > (g.stepping ? 4.0 : 8.0))) {
            g.regrouping = false;
            g.stepping = false;
            g.taskedAt = 0;  // a combat task below, on the same target if it's still its turn
        }
        // Step aside (Dev-gu: "they start shooting me", "they don't avoid me"): you between it and its target, so it would
        // fire past you or into you, or you walking into it. It moves 3.5 m to your side of the line of fire and fights
        // from there; at most every 3 s.
        if (onFootFight && !g.regrouping && g.target.valid() && now - g.postAt > 3.0 && now - g.taskedAt > 1.0) {
            const Vec3 tp = ent::position(g.target);
            const float gx = at.x - here.x, gy = at.y - here.y;
            const float lx = gx * rx + gy * ry, ly = gx * fx + gy * fy;  // the guard in your frame (x right, y ahead)
            const char* why = nullptr;
            Vec3 to;
            // In the line of fire: you within 1.3 m of the line from the guard to its target, between the two.
            const float dx = tp.x - at.x, dy = tp.y - at.y, len2 = dx * dx + dy * dy;
            if (len2 > 4.f) {
                const float t = ((here.x - at.x) * dx + (here.y - at.y) * dy) / len2;
                const float px = at.x + t * dx - here.x, py = at.y + t * dy - here.y;
                const float z = at.z + t * (tp.z - at.z);
                if (t > 0.f && t < 0.95f && t * std::sqrt(len2) < 30.f && px * px + py * py < 1.3f * 1.3f &&
                    std::fabs(here.z - z) < 2.5f) {
                    const float len = std::sqrt(len2), nx = -dy / len, ny = dx / len;  // across the line of fire
                    const float s = gx * nx + gy * ny < 0.f ? -1.f : 1.f;              // the guard's side of it
                    to = Vec3{here.x + nx * s * 3.5f, here.y + ny * s * 3.5f, here.z};
                    why = "you in its line of fire";
                }
            }
            // In your way: within 1.8 m ahead of you while you walk or run.
            if (!why && ent::speed(m) > 1.2f && ly > 0.2f && ly < 1.8f && std::fabs(lx) < 1.2f) {
                const float s = lx < 0.f ? -1.f : 1.f;
                to = Vec3{here.x + rx * s * 2.8f, here.y + ry * s * 2.8f, here.z};
                why = "in your way";
            }
            if (why) {
                const float tx = to.x - here.x, ty = to.y - here.y;
                g.post = Vec3{tx * rx + ty * ry, tx * fx + ty * fy, 0.f};  // the follow task's offset is in your frame
                g.posted = true;
                g.postAt = now;
                pd::follow(g.ped, m, g.post, 3.f);
                g.regrouping = true;
                g.stepping = true;
                g.regroupSince = now;
                g.taskedAt = now;
                static int logs = 0;
                if (logs < 20) ++logs, util::log("bodyguards: %s %s steps aside (%s)", g.name.c_str(), ref(g.ped).c_str(), why);
            }
        }
        if (!riding && !cands.empty() && !g.regrouping) {
            // A guard keeps its target while that target has no more than its share of guards (the keep pass above), else
            // takes the ordered target if it has room, else the attacker with the fewest guards on it (nearest you first).
            Handle best = keep[gi];
            if (best.valid()) {
                // A far attacker while one near you has nobody on it (the 21:17 log: guards on people 60-70 m off while
                // seven within 17 m of you were left alone): the near one first.
                const Cand* cur = candOf(best);
                if (cur && !cur->ordered && cur->d > 40.f)
                    for (const Cand& c : cands)
                        if (!c.ordered && c.d < 30.f && load(c.ped) == 0 && mayTake(c)) {
                            taken.erase(std::find(taken.begin(), taken.end(), best));
                            best = c.ped;
                            taken.push_back(best);
                            break;
                        }
            } else {
                // Its target, if there's still room on it (back from a run to you, or a target nobody kept).
                if (g.target.valid() && isFoe(g.target) && load(g.target) < capOf(*candOf(g.target))) best = g.target;
                for (size_t k = 0; k < cands.size() && !best.valid(); ++k)
                    if (cands[k].ordered && mayTake(cands[k]) && load(cands[k].ped) < ordShare) best = cands[k].ped;
                if (!best.valid()) {  // the others, evenly
                    int fewest = 1 << 30;
                    for (const Cand& c : cands) {
                        if (c.ordered || !mayTake(c)) continue;
                        const int l = load(c.ped);
                        if (l < fewest) fewest = l, best = c.ped;
                    }
                }
                for (size_t k = 0; k < cands.size() && !best.valid(); ++k)  // nobody else: the ordered one after all
                    if (mayTake(cands[k])) best = cands[k].ped;
                if (best.valid()) taken.push_back(best);
            }
            // "In combat" reads 0 for guards that are shooting in this build, so this check is slow on purpose: a fresh
            // combat task restarts the aim. Quiet: no combat flag, and not seen firing, for 5 s (it was a 3 s look at
            // whether it was firing that very moment, which re-sent guards that were fighting).
            const bool cooled = now - g.taskedAt >= 5.0;
            const bool lost = !g.target.valid() || g.target != best;
            const bool redo = best.valid() && best == g.target && g.taskedAt == 0;  // back from a run: fight again
            // Only nudge a guard who has gone quiet. Never clear: clearing under fire is the twitch.
            const bool quiet = cooled && best.valid() && best == g.target && now - g.shotAt >= 5.0 &&
                               !pd::inCombatWith(g.ped, best);
            const bool fled = best.valid() && best == g.target && pd::isFleeing(g.ped) && now - g.taskedAt > 1.0;
            // Running from it again and again (2026-12-07 logs: mind-controlled cops sent at cops read "flee 1" every time,
            // and being re-sent every second was the "stuck standing there, switching between things"): after the third
            // time in 10 s it's left to the others for 30 s, and a cop who won't fight a cop isn't sent at police for 60 s.
            bool giveUp = false;
            if (fled) {
                if (now - g.fleeSince > 10.0) g.fleeSince = now, g.flees = 0;
                giveUp = ++g.flees >= 3;
            }
            if (giveUp) {
                const bool copOnCop = isCop(g.ped) && isCop(best);
                g.refused = best;
                g.refusedUntil = now + 30.0;
                if (copOnCop) g.noCopsUntil = now + 60.0;
                g.flees = 0;
                // Running from a second target as well (2026-12-07, 18:20: the cops you took over ran from every target in
                // turn, re-sent every few seconds): no more fights for it for 60 s, it just stays with you.
                if (now - g.giveUpSince > 60.0) g.giveUpSince = now, g.giveUps = 0;
                const bool quit = ++g.giveUps >= 2;
                if (quit) g.noFightUntil = now + 60.0;
                static int logs = 0;
                if (logs < 20) ++logs, util::log("bodyguards: %s %s keeps running from %s instead of fighting%s", g.name.c_str(), ref(g.ped).c_str(),
                                                 ref(best).c_str(), quit ? ": it won't fight anyone, so it just follows you for 60 s"
                                                                  : copOnCop ? " (a cop against a cop): no police targets for it for 60 s"
                                                                             : ": left to the others for 30 s");
                g.target = Handle{};
                g.followPace = 0;
                g.taskedAt = now;
                pd::clearTasks(g.ped, false);
            } else if (best.valid() && (lost || quiet || fled || redo)) {
                fight(g, best, now, fled);
            }
        }

        if (g_foes.empty()) g.regrouping = false;
        // Keep Up: only once the fight is over (you teleported, or a guard got stuck far behind).
        if (g_keepUp && !g_hold && grounded && !gv.valid() && g_foes.empty()) {
            const float d = engine::dist(at, here);
            if (d > kCatchUp && now - g.leashAt > 4.0) {
                ent::teleport(g.ped, slotPos(m, mySlot));
                ent::setHeading(g.ped, ent::heading(m));
                g.leashAt = now;
                g.followPace = 0;
            }
        }

        // Follow when there is nobody to shoot. A guard keeping up with a sprint falls back, and
        // that must not reset the task every tick.
        if (gv.valid() || g.target.valid() || g.regrouping) g.followPace = 0;
        if (!g_hold && !g.target.valid() && !g.regrouping && !veh.valid() && !gv.valid()) {
            const float d = engine::dist(at, here);
            const float gs = ent::speed(g.ped);
            const bool bolting = g.followPace == 0 && g.lastDist > 1.f && d > g.lastDist + 1.2f && gs > 3.f;
            const int pace = followPace(m, d);
            const bool stalled = d > 6.f && gs < 0.3f;
            if (!stalled) g.stuckSince = 0;
            else if (g.stuckSince == 0) g.stuckSince = now;
            const bool cooled = now - g.taskedAt > 1.0;
            const bool drifted = cooled && d > 4.5f && gs < 0.4f;
            const bool refresh = g.followPace == 0 || drifted || (bolting && cooled) ||
                                 (pace != g.followPace && cooled) || (g.stuckSince != 0 && now - g.stuckSince > 1.5);
            if (refresh) {
                if (bolting) pd::clearTasks(g.ped, true);
                pd::follow(g.ped, m, off, float(pace));
                g.followPace = pace;
                g.taskedAt = now;
                g.stuckSince = 0;
            }
        }
        g.lastDist = engine::dist(at, here);
    }
    if (tell) g_nextRegister = now + 2.0;
}

void spawn(int n) {
    const int room = kMaxAll - int(g_guards.size()) - g_pending;
    if (room <= 0) return util::notify(g_pending ? "Still hiring: wait a moment" : "You already have %d bodyguards (the most)", kMaxAll);
    n = std::min(n, room);
    g_pending += n;
    const int preset = g_preset;
    jobs::post(n == 1 ? "Spawning a bodyguard" : "Spawning bodyguards", [n, preset] {
        int made = 0;
        for (int i = 0; i < n; ++i) {
            --g_pending;
            if (int(g_guards.size()) >= kMaxAll) continue;
            std::string name;
            const uint64_t key = presetModel(preset, int(g_guards.size()), &name);
            if (!key) {
                g_pending -= n - i - 1;
                return util::notify("This game build rejects the %s models", kPresets[preset].label);
            }
            engine::assets::loadModel(key, 6000);
            const Handle m = wd::player();
            const Handle veh = wd::playerVehicle();
            const int slot = int(g_guards.size());
            const Vec3 pos = veh.valid() ? ent::offset(veh, (slot % 2 ? 3.f : -3.f), -1.f - float(slot), 0.f) : slotPos(m, slot);
            Handle p;
            const bool ok = engine::assets::createPed(key, pos, ent::heading(m), &p);
            engine::assets::releaseModel(key);
            if (!ok || !ent::exists(p)) {
                util::log("bodyguards: couldn't create %s", name.c_str());
                continue;
            }
            Guard g;
            g.ped = p;
            g.name = name;
            enlist(p, true);
            if (veh.valid() && g_rideAlong) seat(g, veh);
            g_guards.push_back(g);
            ++made;
        }
        save();
        if (made == 0) return util::notify("Couldn't spawn bodyguards (ViceHook.log)");
        util::notify(made == 1 ? "Bodyguard ready (%d with you)" : "%d bodyguards ready", made == 1 ? alive() : made);
    });
}
}  // namespace

bool isBodyguard(const engine::Handle& e) { return isGuard(e); }

void dismissAll() {
    for (Guard& g : g_guards) {
        Handle p = g.ped;
        if (ent::exists(p)) ent::remove(p);
    }
    g_guards.clear();
    g_foes.clear();
    save();
}

void spawnSquad(int n) { spawn(n); }
bool adopt(const engine::Handle& p) { return adoptOne(p); }

void logState() {
    const Handle m = wd::player();
    const Handle group = pd::groupOf(m);
    util::log("bg: me %s rel %08X group %s wanted %d foes %zu build %u%s", ref(m).c_str(), pd::side(m), ref(group).c_str(),
              wd::wantedLevel(), g_foes.size(), engine::build::id(), engine::build::known() ? "" : " (no table: using the newest)");
    for (const Foe& f : g_foes) {
        const Handle fv = pd::vehicleUsing(f.ped);
        util::log("bg:   foe %s dist %.1f hp %d shoot %d ragdoll %d ordered %d veh %d air %d seen %.1f s ago", ref(f.ped).c_str(),
                  engine::dist(ent::position(f.ped), ent::position(m)), ent::health(f.ped), pd::isShooting(f.ped) ? 1 : 0,
                  pd::isRagdoll(f.ped) ? 1 : 0, f.ordered ? 1 : 0, fv.valid() ? 1 : 0, fv.valid() && ent::inAir(fv) ? 1 : 0,
                  util::now() - f.seen);
    }
    for (Guard& g : g_guards) {
        if (!ent::exists(g.ped)) continue;
        // The combat settings as the game holds them now: 1 1 0 0 0 and last-man 0 mean the stand-and-shoot style stuck.
        util::log("bg:   %s alwaysFight %d noFlee %d overwhelmed %d alwaysFlee %d cover %d lastMan %.2f move %d regroup %d",
                  ref(g.ped).c_str(), cb::flag(g.ped, cb::Flag::AlwaysFight), cb::flag(g.ped, cb::Flag::DisableFleeFromCombat),
                  cb::flag(g.ped, cb::Flag::CanBeOverwhelmed), cb::flag(g.ped, cb::Flag::AlwaysFlee), cb::flag(g.ped, cb::Flag::UseCover),
                  cb::value(g.ped, cb::Float::ChanceOfLastManFleeFromCombat), cb::movement(g.ped), g.regrouping ? 1 : 0);
        util::log("bg: %s %s pace %d flee %d dead %d member %d rel %08X relToMe %d dist %.1f hp %d veh %d combat %d target %s", g.name.c_str(),
                  ref(g.ped).c_str(), g.followPace, pd::isFleeing(g.ped) ? 1 : 0, ent::isDead(g.ped) ? 1 : 0,
                  pd::inGroup(g.ped, group) ? 1 : 0, pd::side(g.ped), pd::relationTo(g.ped, m),
                  engine::dist(ent::position(g.ped), ent::position(m)), ent::health(g.ped), pd::vehicleUsing(g.ped).valid() ? 1 : 0,
                  g.target.valid() && pd::inCombatWith(g.ped, g.target) ? 1 : 0, g.target.valid() ? ref(g.target).c_str() : "-");
        // Does it have a gun, and is it using it: armed, the weapon in hand, its rounds, shooting now, out of the fight.
        // fights: combat tasks since the last dump (many means it was re-sent and kept restarting its aim); fired: seconds
        // since it was last seen firing; home: its group before it joined you; posted: it stepped aside in this fight.
        util::log("bg:   %s armed %d weapon %08X ammo %d shooting %d down %d recruit %d fists %d armTries %d fights %d fired %.0f "
                  "home %08X posted %d", ref(g.ped).c_str(),
                  pd::isArmed(g.ped) ? 1 : 0, pd::weaponInHand(g.ped), pd::ammoInHand(g.ped), pd::isShooting(g.ped) ? 1 : 0,
                  pd::isDown(g.ped) ? 1 : 0, g.recruit ? 1 : 0, g.fists ? 1 : 0, g.armTries, g.fights,
                  g.shotAt > 0 ? util::now() - g.shotAt : -1.0, g.homeSide, g.posted ? 1 : 0);
        g.fights = 0;
    }
}

// Attack Aimed Target: everyone on the person you aimed at (held LT on, or looked at) in the last 20 s.
void attackAimed() {
    const Handle t = wd::recentAimedPed(20.0);
    if (!ent::isPed(t) || isGuard(t)) return util::notify("Aim at someone first (hold LT on them)");
    const double now = util::now();
    // The newest order is the one that counts: earlier ordered targets go back to being ordinary attackers.
    for (Foe& f : g_foes) f.ordered = false;
    markFoe(t, now, true);
    // Everyone, unless others are attacking you too: then the half of the squad nearest the target (at least 3), and
    // the rest stay on the others (think splits them the same way).
    std::vector<Guard*> up;
    for (Guard& g : g_guards)
        if (g.deadAt == 0 && ent::exists(g.ped) && !pd::isDown(g.ped)) up.push_back(&g);
    bool others = false;
    for (const Foe& f : g_foes) others = others || (f.ped != t && ent::exists(f.ped) && !pd::isDown(f.ped) && !isGuard(f.ped));
    const int all = int(up.size());
    const int cap = others ? std::min(all, std::max(3, (all + 1) / 2)) : all;
    const Vec3 tp = ent::position(t);
    std::sort(up.begin(), up.end(), [&](const Guard* a, const Guard* b) {
        return engine::dist(ent::position(a->ped), tp) < engine::dist(ent::position(b->ped), tp);
    });
    int n = 0;
    for (Guard* g : up) {
        if (n >= cap) break;
        fight(*g, t, now, true);
        ++n;
    }
    g_logStateAt = now + 3.0;  // what they're doing 3 s later, in ViceHook.log
    util::log("bodyguards: attack aimed target %s: %d guards", ref(t).c_str(), n);
    util::notify(n ? "Guards attacking" : "You have no bodyguards");
}

int buildMenu() {
    const int id = ui::create("Bodyguards", "bodyguards");
    const char* const* setNames = pd::weaponSetNames();
    std::vector<std::string> presets, weaponsL(setNames, setNames + pd::weaponSetCount()), health(kHealthNames, kHealthNames + 4);
    for (const Preset& p : kPresets) presets.push_back(p.label);
    weaponsL.push_back("Unarmed");

    ui::get(id).rebuild = [presets, weaponsL, health](ui::Menu& m) {
        m.list("Guard Type", &g_preset, presets, "Who you hire. Mixed outfits where the game has more than one.")
            .list("Weapons", &g_weapon, weaponsL, "The game's weapon loadout your hired guards carry (given to the ones you have now too).", [] {
                for (Guard& g : g_guards)
                    if (!g.recruit && g.deadAt == 0 && ent::exists(g.ped) && g_weapon < pd::weaponSetCount()) {
                        pd::giveWeaponSet(g.ped, g_weapon);
                        pd::drawBestWeapon(g.ped);
                        g.armTries = 0;
                        queueArm(g.ped);
                    }
            })
            .list("Toughness", &g_health, health, "Health of every guard, applied to the ones you have too.", [] { applyHealth(); })
            .integer("Squad Size", &g_count, 1, kMax, 1, "%d", "How many Spawn Squad hires.")
            .action("Spawn Squad", "Hire the squad above. They spawn in formation around you, or in your vehicle's free seats.",
                    [] { spawn(g_count); })
            .val([] { return util::fmt("%d / %d", alive(), kMaxAll); })
            .action("Spawn One Bodyguard", "Hire a single guard.", [] { spawn(1); })
            .action("Recruit Aimed Ped", "Aim at any ped, open the menu and press this (within 20 s): it joins you as a bodyguard.", [] {
                if (int(g_guards.size()) + g_pending >= kMaxAll) return util::notify("You already have %d bodyguards", kMaxAll);
                const Handle t = wd::recentAimedPed(20.0);
                if (!ent::isPed(t) || pd::isPlayer(t)) return util::notify("Aim at a ped first, then press this");
                if (isGuard(t)) return util::notify("That's already one of your bodyguards");
                Guard g;
                g.ped = t;
                g.name = models::prettyName(peds::nameOf(ent::model(t)));
                g.homeSide = pd::side(t);
                pd::clearTasks(t, false);
                enlist(t, true);
                g_guards.push_back(g);
                save();
                util::notify("%s works for you now", g.name.c_str());
            })
            // ---- mind control ----
            .action("Mind Control Everyone Nearby", "Everyone within the radius drops what they're doing, comes to you and follows you as a "
                    "bodyguard, with their own health. Up to 30 with you in all.", [] {
                if (int(g_guards.size()) + g_pending >= kMaxAll) return util::notify("You already have %d with you (the most)", kMaxAll);
                const int n = mindControl();
                if (!n) return util::notify("Nobody within %d m to take over", g_mcRadius);
                util::notify(n == 1 ? "1 person is under your control" : "%d people are under your control", n);
                ui::refresh();
            })
            .integer("Mind Control Radius", &g_mcRadius, 10, 150, 10, "%d m", "How far Mind Control reaches.")
            .list("Their Weapons", &g_mcWeapons, {"Their Own", "Weapons Above", "Fists Only"},
                  "Their Own: whatever they carry. Weapons Above: those who carry a gun get a new one, drawn, with an endless clip; the unarmed stay unarmed. Fists Only: guns emptied, fists "
                  "in hand (this game can't take weapons away). Changes the people you control now too.", [] {
                      for (Guard& g : g_guards)
                          if (g.recruit && g.deadAt == 0 && ent::exists(g.ped)) armRecruit(g);
                  })
            .list("Go After", &g_hunt, kHuntNames, "Your guards go after everyone of that group around you, nearest first, "
                  "until it's set back to Off: Gangs, Police, Civilians (everyone else) or Everyone. They still defend you "
                  "from anyone who attacks you.", [] {
                g_rampage = g_hunt != 0;
                if (g_rampage) {  // a new group: drop targets that aren't in it
                    for (Guard& g : g_guards)
                        if (g.deadAt == 0 && g.target.valid() && ent::exists(g.target) && !huntable(g.target)) g.target = Handle{};
                }
                if (!g_rampage) {  // called off: back to following you
                    for (Guard& g : g_guards) {
                        if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                        g.target = Handle{};
                        g.followPace = 0;
                        pd::clearTasks(g.ped, false);
                    }
                    g_foes.clear();
                    regroup();
                }
                if (g_rampage) util::notify("Your bodyguards go after: %s", kHuntNames[size_t(g_hunt)].c_str());
                else util::notify("Go After off: they follow you again");
            })
            .action("Release Mind-Controlled", "Let the people you took over go, alive, where they stand. Hired guards stay.", [] {
                const int n = releaseRecruits();
                util::notify(n ? "%d people let go" : "Nobody under mind control", n);
                ui::refresh();
            })
            // ---- orders ----
            .action("Attack Aimed Target", "Aim at a ped, open the menu and press this (within 20 s): your guards go for it until it's dead (half the "
                    "squad, at least 3, if others are attacking you too). Also RB + d-pad right: Settings > Hotkeys.", [] { attackAimed(); })
            .action("Follow Me", "Call off every fight and fall in behind you. They still defend you if attacked again.", [] {
                g_hold = false;
                g_foes.clear();
                for (Guard& g : g_guards) {
                    if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                    g.target = Handle{};
                    g.followPace = 0;
                    g.regrouping = false;
                    pd::clearTasks(g.ped, false);
                }
                regroup();
                ui::refresh();
            })
            .action("Hold Position", "They stay where they are and guard the spot until you say Follow Me.", [] {
                g_hold = true;
                for (Guard& g : g_guards) {
                    if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                    pd::leaveGroup(g.ped);
                    g.followPace = 0;
                    pd::standStill(g.ped);
                }
                ui::refresh();
            }).exp()
            .action("Bring Guards to Me", "Move every guard into formation around you.", [] {
                const Handle me = wd::player();
                int slot = 0;
                for (Guard& g : g_guards) {
                    if (g.deadAt != 0 || !ent::exists(g.ped)) continue;
                    if (pd::vehicleUsing(g.ped).valid()) { ++slot; continue; }
                    ent::teleport(g.ped, slotPos(me, slot++));
                    ent::setHeading(g.ped, ent::heading(me));
                }
            })
            .action("Dismiss All", "Send every bodyguard away (they're removed).", [] {
                const size_t n = g_guards.size();
                dismissAll();
                util::notify(n ? "Bodyguards dismissed" : "You have no bodyguards");
            })
            // ---- behaviour ----
            .toggle("Defend You", &g_defend, "The whole squad splits up and shoots anyone shooting you or a guard, from beside you. They don't run off.")
            .toggle("Back Up Your Shots", &g_assist, "Whoever you shoot at joins that same fight.")
            .toggle("Ride With You", &g_rideAlong, "Get in your vehicle's free seats, and out when you get out.")
            .toggle("Keep Up", &g_keepUp, "A guard left behind after you teleport is put back beside you once the shooting stops.")
            .info("Orders", "Hold Position or Follow Me.", [] { return std::string(g_hold ? "Holding position" : "Following you"); });
        int n = 0;
        for (const Guard& g : g_guards) {
            if (!ent::exists(g.ped)) continue;
            const Handle p = g.ped;
            const bool dead = g.deadAt != 0;
            m.info(util::fmt("%d. %s", ++n, g.name.c_str()), "One of your bodyguards: health and distance.", [p, dead] {
                if (dead || !ent::exists(p) || ent::isDead(p)) return std::string("Down");
                return util::fmt("HP %d  %.0f m", ent::health(p), engine::dist(ent::position(p), ent::position(wd::player())));
            });
        }
    };
    return id;
}

void tick(double now) {
    // The pad shortcut for Attack Aimed Target (RB + d-pad right, or a paddle), menu open or not.
    if (ui::padAttackPressed() && !ui::textInputActive()) attackAimed();
    if (!g_loaded) {
        if (!wd::player().valid()) return;
        loadSaved();
    }
    if (g_dirty) {
        g_dirty = false;
        if (ui::isOpen()) ui::refresh();
    }
    if (g_logStateAt > 0 && now >= g_logStateAt) {
        g_logStateAt = 0;
        logState();
    }
    if (g_guards.empty()) return shieldPlayer(false);
    if (now < g_nextThink) return;
    g_nextThink = now + 0.25;
    think(now);
}

// Saved and loaded by themselves (persist.h): the options, not the momentary effects.
const persist::Reg kPrefs([] {
    persist::addInt("bodyguards_type", &g_preset, 0, int(sizeof(kPresets) / sizeof(kPresets[0])) - 1);
    persist::addInt("bodyguards_weapons", &g_weapon, 0, pd::weaponSetCount());  // the last one is Unarmed
    persist::addInt("bodyguards_toughness", &g_health, 0, 3);
    persist::addInt("bodyguards_squad_size", &g_count, 1, kMax);
    persist::addBool("bodyguards_defend", &g_defend);
    persist::addBool("bodyguards_back_up_shots", &g_assist);
    persist::addBool("bodyguards_ride_along", &g_rideAlong);
    persist::addBool("bodyguards_keep_up", &g_keepUp);
    persist::addInt("bodyguards_mind_radius", &g_mcRadius, 10, 150);
    persist::addInt("bodyguards_mind_weapons", &g_mcWeapons, 0, 2);
    persist::addInt("bodyguards_go_after", &g_hunt, 0, 4);
});

}  // namespace bodyguards

bool riptideIsBodyguard(uint64_t a, uint64_t b) {
    engine::Handle h;
    h.a = a;
    h.b = b;
    return bodyguards::isBodyguard(h);
}
