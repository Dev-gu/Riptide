// Riptide 1.23.2 - what a fight leaves behind, tidied up once you are away from it.
//
// Seen in game on 2026-12-24: after a fight with the powers, torn and flickering geometry stood over the place, drawn from
// kilometres away and gone from close by. World > Clear Area there (Everything) took it away; moving the flight's rubble
// didn't. Which wreck, body or loose part the game draws wrong isn't known, so what Clear Area did there is done here for
// the place of a fight, when nobody sees it: you are far off, or away from it and looking elsewhere.
//
// Never taken: whoever lives, you and yours (fun::fairTarget), your last vehicle, a story mission's and a delivery (population
// types 7 and 8), and what you spawned, unless your powers wrecked it.
#include "kerosene.h"
#include "leftovers.h"

#include <algorithm>
#include <vector>

namespace leftovers {
namespace {
constexpr float kAway = 150.f;    // this far off, and not in view: tidied up
constexpr float kFar = 300.f;     // this far off: in view too
constexpr float kReach = 60.f;    // round a spot
constexpr double kRest = 5.;      // seconds after the last blow there: what flies has come down, what burns has blown up
constexpr int kClearFlags = 0x0B5C0583;  // CLEAR_AREA's, as Clear Area passes them (world.cpp)
constexpr uint32_t kPopMission = 7, kPopDelivery = 8;
struct Thing { Entity e; double at; };
struct Spot { Vector3 p; double at; };
std::vector<Thing> g_things;
std::vector<Spot> g_spots;
double g_next = 0;

bool dead(const Entity& e) { return (ENTITY::IS_ENTITY_DEAD(e) & 0xff) != 0; }
bool storys(const Entity& e) {
    const uint32_t pop = ENTITY::GET_ENTITY_POPULATION_TYPE(e);
    return pop == kPopMission || pop == kPopDelivery;
}
bool away(const Vector3& p, const Vector3& me, const Vector3& cam, const Vector3& look) {
    const float d = game::dist(p, me);
    if (d > kFar) return true;
    if (d < kAway) return false;
    const float l = std::max(1.f, game::dist(p, cam));
    return ((p.x - cam.x) * look.x + (p.y - cam.y) * look.y + (p.z - cam.z) * look.z) / l < .5f;  // over 60 degrees off the middle
}
// ours: the powers hit it. Else it only lies there.
bool takeAway(Entity e, bool ours) {
    if (!game::exists(e) || !fun::fairTarget(e) || storys(e)) return false;
    if (!dead(e) || (!ours && game::spawnedByKerosene(e))) return false;
    if (ENTITY::IS_ENTITY_A_VEHICLE(e)) {
        if (e == PLAYER::GET_PLAYERS_LAST_VEHICLE()) return false;
        for (int seat = -1; seat < 3; ++seat) {  // whoever died in it goes with it; somebody alive keeps it there
            Ped in = VEHICLE::GET_PED_IN_VEHICLE_SEAT(e, seat);
            if (!in.valid() || !game::exists(in)) continue;
            if (!dead(in) || !fun::fairTarget(in) || storys(in)) return false;
        }
        for (int seat = -1; seat < 3; ++seat) {
            Ped in = VEHICLE::GET_PED_IN_VEHICLE_SEAT(e, seat);
            if (in.valid() && game::exists(in)) game::deleteEntity(in);
        }
    }
    return game::deleteEntity(e);
}
std::vector<Entity> near_(const Vector3& p, float r, int kind) {  // 1 people, 2 vehicles
    static int set = 0;
    std::vector<Entity> out;
    if (!set || !ITEMSET::IS_ITEMSET_VALID(set)) set = ITEMSET::CREATE_ITEMSET(TRUE);
    if (!ITEMSET::IS_ITEMSET_VALID(set)) return out;
    ITEMSET::_CLEAR_ITEMSET(set);
    ENTITY::_GET_ENTITIES_NEAR_POINT(p, r, set, kind);
    const int n = std::min(ITEMSET::GET_ITEMSET_SIZE(set), 256);
    for (int i = 0; i < n; ++i) {
        const auto item = ITEMSET::GET_INDEXED_ITEM_IN_ITEMSET(i, set);
        const Entity e = kind == 1 ? Entity(MISC::_GET_PED_FROM_INDEXED_ITEM(item)) : Entity(MISC::_GET_VEHICLE_FROM_INDEXED_ITEM(item));
        if (e.valid() && game::exists(e)) out.push_back(e);
    }
    ITEMSET::_CLEAR_ITEMSET(set);
    return out;
}
void tidy(const Spot& s) {
    const Entity last = PLAYER::GET_PLAYERS_LAST_VEHICLE();
    const bool lastThere = last.valid() && game::exists(last) && game::dist(game::coords(last), s.p) < kReach + 30.f;
    bool story = false;
    int n[2] = {};
    for (int kind = 1; kind <= 2; ++kind)
        for (const Entity& e : near_(s.p, kReach, kind)) {
            if (storys(e)) story = true;
            else if (takeAway(e, false)) ++n[kind - 1];
        }
    // Doors, limbs and other loose parts, fires and marks: the game's own clear.
    const bool parts = !lastThere && !story;
    if (parts) MISC::CLEAR_AREA(s.p, kReach, kClearFlags);
    FIRE::STOP_FIRE_IN_RANGE(s.p, kReach);
    GRAPHICS::REMOVE_DECALS_IN_RANGE(s.p, kReach);
    util::log("leftovers: a fight's place %.0f m away tidied up: %d bodies, %d wrecks%s", game::dist(s.p, game::coords(game::me())), n[0], n[1],
              parts ? ", loose parts" : story ? " (a story mission is there: parts left)" : " (your vehicle is there: parts left)");
}
}  // namespace

void note(const Entity& e) {
    if (!e.valid() || !game::exists(e)) return;
    const double now = util::now();
    const Vector3 p = game::coords(e);
    bool known = false;
    for (Thing& t : g_things)
        if (t.e == e) t.at = now, known = true;
    if (!known) {
        if (g_things.size() >= 256) g_things.erase(g_things.begin());
        g_things.push_back({e, now});
    }
    for (Spot& s : g_spots)
        if (game::dist(s.p, p) < kReach * .5f) return (void)(s.at = now);
    if (g_spots.size() >= 64) g_spots.erase(g_spots.begin());
    g_spots.push_back({p, now});
}

void tick(double now) {
    if ((g_things.empty() && g_spots.empty()) || (now < g_next && now > g_next - 1.)) return;
    g_next = now + .5;
    const Ped who = game::me();
    if (!game::exists(who)) return;
    const Vector3 me = game::coords(who), cam = CAM::GET_FINAL_RENDERED_CAM_COORD(), look = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    for (size_t i = 0; i < g_things.size();) {
        const Thing t = g_things[i];
        const bool there = game::exists(t.e);
        if (there && (now - t.at < kRest || !away(game::coords(t.e), me, cam, look))) { ++i; continue; }
        if (there) takeAway(t.e, true);
        g_things.erase(g_things.begin() + long(i));
    }
    for (size_t i = 0; i < g_spots.size(); ++i) {
        const Spot s = g_spots[i];
        if (now - s.at < kRest || !away(s.p, me, cam, look)) continue;
        g_spots.erase(g_spots.begin() + long(i));
        tidy(s);
        break;  // one at a time
    }
}
}  // namespace leftovers
