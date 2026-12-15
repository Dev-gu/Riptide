// Riptide - Fun: meteor showers, meteor and orbital strikes, car and ped rain, a black hole, a tornado,
// shockwaves, launches, an earthquake and fireworks.
//
// Everything you see is in the game's own world, so it shows in recordings (OBS Game Capture records the game's
// picture, never Riptide's overlay). Built only on calls proven in this build (2026-12-08, LARP, lab commands boom /
// aboom / vel / create / vcreate / obj / objscan / objrow / efire / light / bolt):
//  * Real rocks: the game's object models have no known names, but objscan found rock and boulder keys on Mount
//    Kalaga; spawnObject makes them anywhere, START_ENTITY_FIRE sets them burning, and SET_ENTITY_COORDS_NO_OFFSET /
//    SET_ENTITY_ROTATION move them every frame (frozen, collision off). Meteors are burning boulders; the black hole
//    has a burning disc of rocks; the tornado whirls rocks and stones.
//  * ADD_EXPLOSION draws on the ground and in mid-air; small mid-air blasts (type 0 at 0.2-0.4) are fireballs,
//    type 12 a white flash with sparks, type 14 a puff of smoke (at size 2.5-5 a plume that spreads as it rises).
//    Inaudible and with damage 0 they are pure visuals: trails, funnels, beams, rings and sparkles. Never type 3 near
//    the ground: it sets grass on fire (a shockwave ring of them did, 2026-12-08).
//  * DRAW_LIGHT_WITH_RANGE lights the world (meteor glow, the black hole's violet light, firework colours) and
//    _FORCE_LIGHTNING_FLASH_AT_COORDS strikes real lightning on a spot (orbital strike, black hole, tornado storm).
//  * SHOOT_SINGLE_BULLET_BETWEEN_COORDS with launcher weapons fires nothing visible (no projectile asset), so
//    meteors are not rockets.
//  * SET_ENTITY_VELOCITY moves loose peds and vehicles (Superhuman's throws): a ped is knocked out first
//    (TASK_KNOCKED_OUT), a vehicle made dynamic and woken (SET_ENTITY_DYNAMIC, ACTIVATE_PHYSICS).
//  * Draw On Screen Too adds the old overlay glows on top (meteor streaks, the black hole's disc, the tornado's
//    silhouette, beams, sparks); those don't record.
// Never touched: you, your vehicle, your bodyguards, the Ped Spawner's preview.
#include "kerosene.h"
#include "persist.h"
#include "superhuman.h"

#include <map>
#include <set>

namespace fun {
namespace {
constexpr uint64_t kTaskKnockedOut = 0xF5B6A5D706FBD80Full;   // (ped, float, BOOL permanently)
constexpr uint64_t kActivatePhysics = 0x0F1DF8CF8EFCEE52ull;  // (entity)
constexpr uint64_t kSetEntityDynamic = 0x09931CBB0403BB8Cull; // (entity, BOOL)

double g_now = 0;
float frand(float a, float b) { return a + (b - a) * float(rand()) / float(RAND_MAX); }
Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float len(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
float len2d(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
Vector3 unit(Vector3 a) { const float l = len(a); return l > 1e-4f ? mul(a, 1.f / l) : v3(0, 0, 1); }
engine::Vec3 ev(Vector3 v) { return engine::Vec3{v.x, v.y, v.z}; }

float groundAt(float x, float y, float hint) {
    float z = 0;
    if (game::groundZ(v3(x, y, hint + 50.f), &z) && std::fabs(z - hint) < 120.f) return z;
    return hint - 1.0f;  // unknown ground (not streamed): about your feet
}
Vector3 myFeet() {
    const Vector3 p = game::coords(game::me());
    return v3(p.x, p.y, groundAt(p.x, p.y, p.z));
}

void boom(Vector3 at, int type, float size, bool audible, float shake, bool harmful = true) {
    FIRE::ADD_EXPLOSION(at, type, harmful ? size : 0.f, audible ? TRUE : FALSE, FALSE, shake);
}
// A visual-only puff (no damage, no sound): trails, funnels and sparks.
void puff(Vector3 at, int type, float size) { FIRE::ADD_EXPLOSION(at, type, size, FALSE, FALSE, 0.f); }

// The centre of the screen, as a point in the world (what you aim at), up to 300 m.
bool aimPoint(Vector3* out) {
    const Vector3 from = CAM::GET_FINAL_RENDERED_CAM_COORD();
    const Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    const Vector3 to = add(from, mul(d, 300.f));
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, game::me(), 7);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, normal, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    memcpy(out, end, sizeof(Vector3));
    return true;
}
// Strikes: the spot you aim at, or with the sky in the middle of the screen, the ground 80 m ahead that way.
bool strikePoint(Vector3* out) {
    if (aimPoint(out)) return true;
    const Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    const float l = std::sqrt(d.x * d.x + d.y * d.y);
    if (l < 0.05f) return false;
    const Vector3 me = game::coords(game::me());
    const float x = me.x + d.x / l * 80.f, y = me.y + d.y / l * 80.f;
    *out = v3(x, y, groundAt(x, y, me.z));
    return true;
}
bool waypointPoint(Vector3* out) {
    engine::Vec3 w;
    if (!engine::world::waypoint(&w)) return false;
    *out = v3(w.x, w.y, groundAt(w.x, w.y, w.z != 0.f ? w.z : game::coords(game::me()).z));
    return true;
}

// Who the effects may move: not you, your ride, your guards or the spawner's preview.
bool fair(const Entity& e) {
    if (!game::exists(e) || e == game::me() || e == game::vehicle()) return false;
    if (bodyguards::isBodyguard(e)) return false;
    return !peds::isPreview(e);
}
// A ped that may be knocked out (TASK_KNOCKED_OUT): a person, on foot and alive. On 2026-12-08 the black hole
// knocked out swamp animals (birds) every frame and the call faulted inside the game (0xC0000005 in
// TASK_KNOCKED_OUT), which froze it for 20 s and then crashed it, twice; with animals skipped, 2.5 minutes in the
// same place logged 148 animals skipped and no fault. Riders (possibly low-detail "dummy" drivers) and corpses are
// skipped too, to be safe: riders move with their car, and limp corpses are still pushed.
bool knockable(const Entity& p) {
    return PED::IS_PED_HUMAN(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && !ENTITY::IS_ENTITY_DEAD(p);
}


// A filled disc on the overlay (rectangles only: horizontal bars), radius in pixels.
void disc(float x, float y, float r, uint32_t col) {
    const int bars = std::clamp(int(r / 1.5f), 3, 12);
    const float h = 2.f * r / float(bars);
    for (int i = 0; i < bars; ++i) {
        const float cy = -r + h * (float(i) + 0.5f);
        const float half = std::sqrt(std::max(0.f, r * r - cy * cy));
        ui::rect(x - ui::PX(half), y + ui::PY(cy - h * 0.5f), ui::PX(2.f * half), ui::PY(h + 0.5f), col);
    }
}

// ---- loose bodies: a ped is knocked out before it can be moved; a vehicle is woken ----------------------
struct Loose { Entity e; bool ped; double until, knocked; };
std::vector<Loose> g_loose;
// Knock a ped out: at most once a second each (a black hole asks every frame), and only a knockable one.
void knockOut(Loose& l, double now, bool clearFirst) {
    if (now - l.knocked < 1.0) return;
    l.knocked = now;
    if (!knockable(l.e)) return;
    if (clearFirst) TASK::CLEAR_PED_TASKS_IMMEDIATELY(l.e, FALSE, FALSE);
    vh::invoke<void>(kTaskKnockedOut, l.e, 1.0f, FALSE);
}
Loose* loosen(const Entity& e, double now, double secs) {
    for (Loose& l : g_loose)
        if (l.e == e) { l.until = std::max(l.until, now + secs); return &l; }
    const bool ped = ENTITY::IS_ENTITY_A_PED(e) != FALSE;
    if (g_loose.size() >= 160) return nullptr;  // enough moving at once
    g_loose.push_back({e, ped, now + secs, -10.0});
    Loose& l = g_loose.back();
    if (ped) {
        PED::SET_PED_CAN_RAGDOLL(e, TRUE);
        if (!PED::IS_PED_RAGDOLL(e)) knockOut(l, now, true);
    } else {
        vh::invoke<void>(kSetEntityDynamic, e, TRUE);
        vh::invoke<void>(kActivatePhysics, e);
    }
    return &l;
}
// Push: the velocity is applied once the body is free to move (a ped: ragdolled). Riders aren't pushed (their car
// is) and neither is a ped still on its feet.
void push(const Entity& e, Vector3 vel, double now, double holdSecs = 2.0) {
    const bool ped = ENTITY::IS_ENTITY_A_PED(e) != FALSE;
    if (ped && PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) return;
    Loose* l = loosen(e, now, holdSecs);
    if (!l) return;
    if (ped && !PED::IS_PED_RAGDOLL(e)) {
        knockOut(*l, now, false);
        return;
    }
    if (!ped) vh::invoke<void>(kActivatePhysics, e);
    ENTITY::SET_ENTITY_VELOCITY(e, vel);
}
void tickLoose(double now) {
    g_loose.erase(std::remove_if(g_loose.begin(), g_loose.end(), [&](const Loose& l) { return now > l.until || !game::exists(l.e); }),
                  g_loose.end());
}

std::vector<Entity> around(Vector3 c, float r, int maxPeds, int maxVehs) {
    std::vector<Entity> out;
    const Vector3 me = game::coords(game::me());
    const float reach = r + len2d(sub(c, me));
    for (const Ped& p : game::nearbyPeds(reach, maxPeds))
        if (fair(p) && len(sub(game::coords(p), c)) <= r) out.push_back(p);
    for (const Vehicle& v : game::nearbyVehicles(reach, maxVehs))
        if (fair(v) && len(sub(game::coords(v), c)) <= r) out.push_back(v);
    return out;
}

// ---- props: rocks and stones from the game's own map, spawned and moved by Fun -----------------------------
// The game's object models have no known names, only 64-bit keys. These were found in game (2026-12-08, Mount
// Kalaga, with the lab's objscan and objrow) and load anywhere on the map. A prop is created on the job fiber
// (spawnObject waits for the game), frozen with its collision off, and moved every frame from tick.
constexpr uint64_t kBoulder = 0xF06F52240DD65668ull;    // grey boulder, 3.4 x 3.2 x 2.6 m
constexpr uint64_t kRock = 0x67C2B2AEF843637Aull;       // rock, 1.9 x 2.1 x 1.4 m
constexpr uint64_t kRockSmall = 0xC7B89D52D6468238ull;  // rock, 1.7 x 1.6 x 1.1 m
constexpr uint64_t kSlab = 0x7B353D7B208D714Bull;       // flat rock, 2.2 x 2.3 x 1.0 m
constexpr uint64_t kStones[] = {0xEFC63DB957C4D5C7ull, 0x23D3738CA6ED9CB5ull, 0x02CEB89E5349CCC3ull,
                                0x6D422F8D6D8527EDull, 0xB3EB7717B33790D7ull};  // stones, 0.4-0.5 m
uint64_t stone(int i) { return kStones[size_t(i) % (sizeof(kStones) / sizeof(kStones[0]))]; }

struct PropReq { int id; uint64_t model; Vector3 at; bool fire; };
std::vector<PropReq> g_propQueue;
std::map<int, Object> g_propReady;  // id -> its object (an invalid one: the game refused it)
std::set<int> g_propDropped;        // ids given up while their job was under way
std::vector<Object> g_props;        // every prop alive, so reset() removes them all
int g_nextPropId = 1, g_propGen = 0;
bool g_propJob = false, g_propFailTold = false;

// The props alive, kept in this process's environment: an Insert reload unloads Riptide without a chance to call
// the game, so the next copy finds them there and removes them (recoverAfterReload) instead of leaving burning
// rocks hanging in the sky.
constexpr const char* kPropsVar = "RIPTIDE_FUN_PROPS";
void noteProps() {
    std::string v;
    char buf[48];
    for (const Object& o : g_props) {
        snprintf(buf, sizeof buf, "%llx:%llx,", (unsigned long long)o.a, (unsigned long long)o.b);
        v += buf;
    }
    SetEnvironmentVariableA(kPropsVar, v.empty() ? nullptr : v.c_str());
}
bool isFunRock(uint64_t model);

// Real lightning on a spot, unless that's within 15 m of you (its strike can blow up and set fire to what's there).
bool bolt(Vector3 at) {
    if (len2d(sub(at, game::coords(game::me()))) < 15.f) return false;
    MISC::_FORCE_LIGHTNING_FLASH_AT_COORDS(at);
    return true;
}

int requestProp(uint64_t model, Vector3 at, bool fire) {
    const int id = g_nextPropId++;
    g_propQueue.push_back({id, model, at, fire});
    return id;
}
void removeProp(Object& o) {
    if (game::exists(o)) {
        FIRE::STOP_ENTITY_FIRE(o, FALSE, FALSE);
        game::deleteEntity(o);
    }
    if (o.valid()) {
        g_props.erase(std::remove(g_props.begin(), g_props.end(), o), g_props.end());
        noteProps();
    }
    o = Object{};
}
// 0: not made yet; 1: *out is the prop (now the caller's); -1: the game refused it.
int takeProp(int id, Object* out) {
    auto it = g_propReady.find(id);
    if (it == g_propReady.end()) return 0;
    *out = it->second;
    g_propReady.erase(it);
    return game::exists(*out) ? 1 : -1;
}
void dropProp(int& id) {
    if (!id) return;
    Object o;
    const int r = takeProp(id, &o);
    if (r == 1) {
        removeProp(o);
    } else if (r == 0) {
        auto q = std::find_if(g_propQueue.begin(), g_propQueue.end(), [&](const PropReq& p) { return p.id == id; });
        if (q != g_propQueue.end()) g_propQueue.erase(q);
        else g_propDropped.insert(id);  // its job is under way: the job deletes it
    }
    id = 0;
}
// Hands this frame's requests to one job (they're made one after another, a few frames each).
void pumpProps() {
    if (g_propJob || g_propQueue.empty()) return;
    std::vector<PropReq> batch;
    batch.swap(g_propQueue);
    g_propJob = true;
    const int gen = g_propGen;
    jobs::post("Fun props", [batch, gen] {
        for (const PropReq& r : batch) {
            const bool wanted = gen == g_propGen && !g_propDropped.count(r.id);
            Object o;
            const bool ok = wanted && game::loadModel(r.model, 3000) && spawnObject(r.model, r.at, &o) && game::exists(o);
            if (ok) {
                ENTITY::SET_ENTITY_AS_MISSION_ENTITY(o, TRUE, TRUE);
                ENTITY::FREEZE_ENTITY_POSITION(o, TRUE);
                ENTITY::SET_ENTITY_COLLISION(o, FALSE, FALSE, FALSE);
                ENTITY::SET_ENTITY_LOD_DIST(o, 1500);  // seen from far away as it comes in
                if (r.fire) FIRE::START_ENTITY_FIRE(o, 1.0f, 0, 0);
            } else if (wanted && !g_propFailTold) {
                g_propFailTold = true;
                util::log("fun: prop 0x%016llX wasn't created (effects go on without it)", (unsigned long long)r.model);
            }
            if (gen != g_propGen || g_propDropped.count(r.id)) {  // given up meanwhile
                g_propDropped.erase(r.id);
                if (ok) {
                    FIRE::STOP_ENTITY_FIRE(o, FALSE, FALSE);
                    game::deleteEntity(o);
                }
                continue;
            }
            if (ok) {
                g_props.push_back(o);
                noteProps();
            }
            g_propReady[r.id] = ok ? o : Object{};
        }
        g_propJob = false;
    });
}
void clearProps() {
    ++g_propGen;  // a job under way deletes what it still makes
    g_propQueue.clear();
    g_propDropped.clear();
    g_propReady.clear();  // all of them are in g_props too
    for (Object& o : g_props)
        if (game::exists(o)) {
            FIRE::STOP_ENTITY_FIRE(o, FALSE, FALSE);
            game::deleteEntity(o);
        }
    g_props.clear();
    noteProps();
}
// Move a prop; rot in degrees (the game wants radians in this build: game::rotIsDegrees).
void placeProp(const Object& o, Vector3 at, Vector3 rotDeg) {
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(o, at, FALSE, FALSE, FALSE, 0.f);
    const float k = game::rotIsDegrees() ? 1.f : 0.01745329252f;
    ENTITY::SET_ENTITY_ROTATION(o, v3(rotDeg.x * k, rotDeg.y * k, rotDeg.z * k), 2, FALSE);
}
Vector3 randomSpin(float most) { return v3(frand(-most, most), frand(-most, most), frand(-most, most)); }
// How far below the ground a prop's origin goes so that `buried` of its height is underground (its bottom is
// origin + mn.z).
float sinkFor(uint64_t model, float buried) {
    engine::Vec3 mn{}, mx{};
    if (!hitbox::bounds(model, &mn, &mx)) return 0.5f;
    return mn.z + buried * (mx.z - mn.z);
}

// Rocks left in their craters (Rocks Stay After Impact): their fire goes out after 6 s (every fire uses the game's
// particle systems, of which there are only 512), and they're removed after 30 s, the last 12 kept.
struct Debris { Object o; double until, fireOut; };
std::vector<Debris> g_debris;
void tickDebris(double now) {
    for (size_t i = 0; i < g_debris.size();) {
        Debris& d = g_debris[i];
        if (now > d.until || g_debris.size() > 12 || !game::exists(d.o)) {
            removeProp(d.o);
            g_debris.erase(g_debris.begin() + long(i));
            continue;
        }
        if (d.fireOut > 0 && now > d.fireOut) {
            FIRE::STOP_ENTITY_FIRE(d.o, FALSE, FALSE);
            d.fireOut = 0;
        }
        ++i;
    }
}

// The first thing on the line a -> b (ground, a building, a tree, a car), if any.
bool probe(Vector3 a, Vector3 b, Vector3* hitAt) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(a, b, -1, game::me(), 7);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, normal, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    memcpy(hitAt, end, sizeof(Vector3));
    return true;
}

bool isFunRock(uint64_t model) {
    if (model == kBoulder || model == kRock || model == kRockSmall || model == kSlab) return true;
    for (uint64_t k : kStones)
        if (model == k) return true;
    return false;
}

// ---- meteors ------------------------------------------------------------------------------------------
bool g_shower = false;
int g_rate = 2;          // per minute, by kRates
int g_area = 120;        // m around you
int g_safe = 2;          // by kSafe: how close to you they may land
int g_size = 1;          // 0 small, 1 large, 2 huge
bool g_hurt = true, g_trail = true, g_glow = true, g_shake = true, g_fires = false, g_rocksStay = true;
bool g_keepSafe = true;  // your own strikes can't hurt you or knock you down
bool g_overlay = false;  // also draw the overlay glows (not in recordings)
const std::vector<std::string> kRateNames = {"Drizzle (6 / min)", "Light (15 / min)", "Shower (30 / min)", "Storm (60 / min)", "Apocalypse (120 / min)"};
const float kRates[] = {6.f, 15.f, 30.f, 60.f, 120.f};
const std::vector<std::string> kSafeNames = {"None", "10 m", "25 m", "50 m"};
const float kSafe[] = {0.f, 10.f, 25.f, 50.f};
const std::vector<std::string> kSizeNames = {"Small", "Large", "Huge"};

struct Meteor {
    Vector3 from, to, dir, head, last;
    float speed, flight;  // m/s, seconds
    double start, nextTrail, nextSmoke;  // seconds; the trail's next fireball and smoke, in metres travelled
    int size;
    bool harmful;
    int rocks = 0;       // the first is the meteor; a huge one has three more flying with it
    int req[4] = {};     // prop requests not yet answered
    Object rock[4];
    uint64_t model[4] = {};
    Vector3 off[4], rot[4], spin[4];  // place relative to the head; degrees; degrees a second
};
std::vector<Meteor> g_meteors;
double g_nextMeteor = 0;
int g_trailBudget = 0;  // trail puffs still allowed this frame
int g_meteorCount = 0;

// A meteor onto `target`. They come in shallow (20-32 degrees below the horizon) from 230-290 m away, so they
// streak across your view rather than drop out of the sky above the screen. `inView`: it comes from beyond the
// target, as seen from the camera, so the whole flight is in front of you. Each one is a real rock from the
// game's map, burning, that moves along the path every frame.
void launchMeteor(Vector3 target, int size, bool harmful, double now, float delay = 0.f, bool inView = false) {
    if (g_meteors.size() >= 40) return;
    float az = frand(0.f, 6.2831853f);
    if (inView) {
        const Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
        // From beyond the target and off to one side, so it crosses your view with its tail showing.
        const float side = (rand() % 2 ? 1.f : -1.f) * frand(0.45f, 1.0f);
        az = std::atan2(target.y - cam.y, target.x - cam.x) + side;
    }
    const float flat = frand(1.6f, 2.8f);  // horizontal metres per metre of fall
    const float path = frand(230.f, 290.f);
    const Vector3 dir = unit(v3(-std::cos(az) * flat, -std::sin(az) * flat, -1.f));  // from the az side, travelling away from it
    Meteor m;
    m.to = target;
    m.from = sub(target, mul(dir, path));
    m.head = m.last = m.from;
    m.dir = dir;
    m.speed = frand(70.f, 90.f);  // slow enough to watch the rock come in
    m.flight = path / m.speed;
    m.start = now + delay;
    m.nextTrail = m.nextSmoke = 0.0;  // metres travelled
    m.size = std::clamp(size, 0, 2);
    m.harmful = harmful;
    const Vector3 side = unit(v3(-dir.y, dir.x, 0.f)), up = v3(0, 0, 1);
    m.rocks = m.size == 2 ? 4 : 1;
    m.model[0] = m.size == 0 ? kRock : kBoulder;
    m.model[1] = kRock;
    m.model[2] = kRockSmall;
    m.model[3] = kSlab;
    m.off[1] = add(add(mul(side, 4.5f), mul(up, 1.0f)), mul(dir, -3.0f));
    m.off[2] = add(add(mul(side, -4.0f), mul(up, -0.5f)), mul(dir, -4.5f));
    m.off[3] = add(add(mul(side, 0.8f), mul(up, 3.0f)), mul(dir, -6.0f));
    for (int k = 0; k < m.rocks; ++k) {
        m.rot[k] = v3(frand(0.f, 360.f), frand(0.f, 360.f), frand(0.f, 360.f));
        m.spin[k] = randomSpin(k == 0 ? 160.f : 260.f);
        m.req[k] = requestProp(m.model[k], add(m.from, m.off[k]), k == 0);  // escorts: smoking rocks, no fire of their own
    }
    g_meteors.push_back(m);
    ++g_meteorCount;
}

void impact(Meteor& m, double now) {
    const Vector3 p = m.to;
    const float shake = g_shake ? (m.size == 2 ? 1.2f : m.size == 1 ? 0.6f : 0.25f) : 0.f;
    // Types seen in game (2026-12-08): 4 a big rocket fireball, 7 a car bomb's blast with flying debris and sparks;
    // 2 and 8 hardly show.
    switch (m.size) {
        case 0: boom(p, 4, 0.7f, true, shake, m.harmful); break;
        case 1:
            boom(p, 7, 1.4f, true, shake, m.harmful);
            puff(add(p, v3(0, 0, 1.5f)), 4, 0.5f);
            break;
        default:
            boom(p, 7, 2.4f, true, shake, m.harmful);
            for (int i = 0; i < 6; ++i) {
                const float a = float(i) * 1.0472f + frand(0.f, 0.4f), r = frand(5.f, 9.f);
                boom(add(p, v3(std::cos(a) * r, std::sin(a) * r, 0.5f)), 4, 1.0f, i % 2 == 0, 0.f, m.harmful);
            }
            break;
    }
    if (g_fires && m.harmful) FIRE::START_SCRIPT_FIRE(p, 25.0f, 0, 1.0f, 0);
    // The rocks: into the crater (and scattered round it), or gone in the blast.
    const Vector3 me = game::coords(game::me());
    for (int k = 0; k < m.rocks; ++k) {
        dropProp(m.req[k]);
        if (!game::exists(m.rock[k])) continue;
        Vector3 at = p;
        if (k > 0) {  // a huge meteor's escorts land round the crater, where they flew beside it
            at.x += m.off[k].x;
            at.y += m.off[k].y;
            at.z = groundAt(at.x, at.y, p.z);
        }
        if (g_rocksStay && len2d(sub(at, me)) > 4.5f) {
            at.z -= sinkFor(m.model[k], 0.3f);
            placeProp(m.rock[k], at, m.rot[k]);
            ENTITY::SET_ENTITY_COLLISION(m.rock[k], TRUE, TRUE, FALSE);
            if (!m.harmful) FIRE::STOP_ENTITY_FIRE(m.rock[k], FALSE, FALSE);
            g_debris.push_back({m.rock[k], now + 30.0, m.harmful ? now + 6.0 : 0.0});
            m.rock[k] = Object{};
        } else {
            removeProp(m.rock[k]);
        }
    }
}

Vector3 meteorTarget() {
    const Vector3 me = game::coords(game::me());
    const float safe = kSafe[std::clamp(g_safe, 0, 3)];
    const float area = std::max(float(g_area), safe + 15.f);
    for (int tries = 0; tries < 8; ++tries) {
        const float a = frand(0.f, 6.2831853f), r = std::sqrt(frand(0.f, 1.f)) * area;
        if (r < safe) continue;
        const float x = me.x + std::cos(a) * r, y = me.y + std::sin(a) * r;
        return v3(x, y, groundAt(x, y, me.z));
    }
    const float a = frand(0.f, 6.2831853f), r = safe + 5.f;
    const float x = me.x + std::cos(a) * r, y = me.y + std::sin(a) * r;
    return v3(x, y, groundAt(x, y, me.z));
}

void tickMeteors(double now, float dt) {
    g_trailBudget = 4;
    if (g_shower && game::exists(game::me())) {
        if (g_nextMeteor == 0) g_nextMeteor = now + 0.5;
        if (now >= g_nextMeteor) {
            launchMeteor(meteorTarget(), g_size, g_hurt, now, 0.f, rand() % 10 < 6);
            const float mean = 60.f / kRates[std::clamp(g_rate, 0, 4)];
            g_nextMeteor = now + mean * frand(0.4f, 1.6f);
        }
    } else {
        g_nextMeteor = 0;
    }
    for (size_t i = 0; i < g_meteors.size();) {
        Meteor& m = g_meteors[i];
        for (int k = 0; k < m.rocks; ++k) {  // rocks arriving from the job
            if (!m.req[k]) continue;
            Object o;
            const int r = takeProp(m.req[k], &o);
            if (r == 0) continue;
            m.req[k] = 0;
            if (r == 1) {
                m.rock[k] = o;
                placeProp(o, add(m.head, m.off[k]), m.rot[k]);
            }
        }
        if (now < m.start) { ++i; continue; }
        const float t = float(now - m.start);
        m.head = add(m.from, mul(m.dir, m.speed * std::min(t, m.flight)));
        // Something in the way before the target (a building, a tree, a hill, a car): it hits that instead.
        Vector3 hitAt;
        bool hit = t >= m.flight;
        if (!hit && len(sub(m.head, m.to)) > 4.f && probe(m.last, add(m.head, mul(m.dir, 1.5f)), &hitAt)) {
            m.to = hitAt;
            hit = true;
        }
        if (hit) {
            impact(m, now);
            g_meteors.erase(g_meteors.begin() + long(i));
            continue;
        }
        m.last = m.head;
        for (int k = 0; k < m.rocks; ++k) {
            if (!game::exists(m.rock[k])) continue;
            m.rot[k] = add(m.rot[k], mul(m.spin[k], dt));
            placeProp(m.rock[k], add(m.head, m.off[k]), m.rot[k]);
        }
        // Its glow: a light just behind the rock, on the rock's back and on everything below it as it comes in.
        if (g_glow) {
            const float range = m.size == 2 ? 45.f : m.size == 1 ? 34.f : 24.f;
            GRAPHICS::DRAW_LIGHT_WITH_RANGE(sub(m.head, mul(m.dir, 3.f)), 255, 120, 40, range, m.size == 2 ? 40.f : 28.f);
        }
        // The trail (in the world, so it records): a fireball every few metres right behind the rock, and smoke
        // further back. At most a few new fireballs a frame across all meteors, so a storm can't use up the game's
        // explosions and leave impacts without their blasts.
        const float above = m.head.z - m.to.z;
        const float travelled = m.speed * t;
        if (g_trail && above > 8.f && travelled >= m.nextTrail && g_trailBudget > 0) {
            // A touch ahead of the rock's centre: by the time the fireball shows, the rock is in it.
            puff(add(m.head, mul(m.dir, 0.6f)), 0, m.size == 2 ? 0.42f : m.size == 1 ? 0.32f : 0.22f);
            m.nextTrail = travelled + (m.size == 2 ? 3.2f : 4.0f);
            --g_trailBudget;
        }
        if (g_trail && above > 14.f && travelled >= m.nextSmoke && g_trailBudget > 0) {
            puff(sub(m.head, mul(m.dir, 8.f)), 14, m.size == 2 ? 0.5f : 0.35f);
            m.nextSmoke = travelled + 12.f;
            --g_trailBudget;
        }
        ++i;
    }
}

// Overlay extras (Draw On Screen Too): a glowing tail and head on each meteor.
void drawMeteors(double now) {
    const Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
    for (const Meteor& m : g_meteors) {
        if (now < m.start) continue;
        const float t = float(now - m.start);
        const Vector3 head = m.head;
        const float tail = std::min(m.speed * t, (m.size == 2 ? 0.55f : 0.4f) * m.speed);
        const Vector3 back = sub(head, mul(m.dir, tail));
        const float d = std::max(5.f, len(sub(head, cam)));
        const float w = std::clamp(1600.f / d, 3.f, 22.f) * (m.size == 2 ? 1.4f : m.size == 1 ? 1.f : 0.7f);
        const Vector3 mid = sub(head, mul(m.dir, tail * 0.45f));
        hitbox::drawLine3(ev(back), ev(head), 0xFF4A1050, w * 2.0f);                 // smoke-red outer tail
        hitbox::drawLine3(ev(mid), ev(head), 0xFF7A22A8, w * 1.25f);                 // orange
        hitbox::drawLine3(ev(sub(head, mul(m.dir, tail * 0.22f))), ev(head), 0xFFD890F0, std::max(2.f, w * 0.55f));  // white-hot core
        float x, y;
        if (hitbox::projectPoint(ev(head), &x, &y)) {  // the head: a glowing ball
            const float s = std::max(4.f, w * 1.2f);
            disc(x, y, s * 1.7f, 0xFF601850);
            disc(x, y, s, 0xFF9A30C8);
            disc(x, y, s * 0.55f, 0xFFF0C8FF);
        }
    }
}

// ---- orbital strike: a beam out of the sky (lightning and flashes coming down), then rings of blasts ---------
struct Orbital { Vector3 at; double start; int stage; double nextFx; int bolts; };
std::vector<Orbital> g_orbitals;
void tickOrbitals(double now) {
    for (size_t i = 0; i < g_orbitals.size();) {
        Orbital& o = g_orbitals[i];
        const double t = now - o.start;
        if (o.stage == 0) {
            // The beam: three lightning strikes on the spot, white flashes running down from 80 m to the ground,
            // and a cold light on the spot that brightens until it hits.
            const float u = std::min(1.f, float(t / 0.9));
            GRAPHICS::DRAW_LIGHT_WITH_RANGE(add(o.at, v3(0, 0, 3.f)), 170, 215, 255, 35.f, 8.f + 52.f * u);
            if (o.bolts < 3 && t >= o.bolts * 0.3) {
                MISC::_FORCE_LIGHTNING_FLASH_AT_COORDS(o.at);
                ++o.bolts;
            }
            if (now >= o.nextFx) {
                puff(add(o.at, v3(frand(-0.6f, 0.6f), frand(-0.6f, 0.6f), 76.f * (1.f - u) + 4.f)), 12, 0.35f);
                o.nextFx = now + 0.045;
            }
        }
        if (o.stage == 0 && t >= 0.9) {
            boom(o.at, 7, 3.0f, true, g_shake ? 1.5f : 0.f);
            o.stage = 1;
        } else if (o.stage == 1 && t >= 1.15) {
            for (int k = 0; k < 8; ++k) {
                const float a = float(k) * 0.7854f;
                boom(add(o.at, v3(std::cos(a) * 7.f, std::sin(a) * 7.f, 0.4f)), 4, 1.2f, k % 3 == 0, 0.f);
            }
            o.stage = 2;
        } else if (o.stage == 2 && t >= 1.45) {
            for (int k = 0; k < 12; ++k) {
                const float a = float(k) * 0.5236f + 0.26f;
                boom(add(o.at, v3(std::cos(a) * 14.f, std::sin(a) * 14.f, 0.4f)), 4, 1.0f, k % 4 == 0, 0.f);
            }
            o.stage = 3;
        } else if (o.stage == 3 && t >= 2.4) {
            g_orbitals.erase(g_orbitals.begin() + long(i));
            continue;
        }
        ++i;
    }
}
void drawOrbitals(double now) {
    for (const Orbital& o : g_orbitals) {
        const float t = float(now - o.start);
        const float a = t < 0.9f ? t / 0.9f : std::max(0.f, 1.f - (t - 0.9f) / 1.2f);
        const uint32_t al = uint32_t(std::clamp(a, 0.f, 1.f) * 255.f);
        const Vector3 top = add(o.at, v3(0, 0, 400.f));
        const float d = std::max(10.f, len(sub(o.at, CAM::GET_FINAL_RENDERED_CAM_COORD())));
        const float w = std::clamp(1400.f / d, 3.f, 30.f) * (t < 0.9f ? 0.4f + 0.6f * a : 1.f);
        hitbox::drawLine3(ev(top), ev(o.at), 0x6FD8FF00 | (al * 2 / 5), w * 2.2f);
        hitbox::drawLine3(ev(top), ev(o.at), 0xC8F4FF00 | al, w);
        hitbox::drawLine3(ev(top), ev(o.at), 0xFFFFFF00 | al, std::max(1.5f, w * 0.3f));
    }
}

// ---- rain of cars and people ---------------------------------------------------------------------------
bool g_carRain = false, g_pedRain = false;
std::vector<Entity> g_rained;
double g_nextCar = 0, g_nextPed = 0;
std::vector<uint64_t> g_carPool, g_pedPool;

void buildPools() {
    if (!g_carPool.empty() && !g_pedPool.empty()) return;
    for (const models::Model& m : models::list(models::VEHICLES))
        if (m.state > 0 && (m.category == "Super" || m.category == "Sports" || m.category == "Muscle" || m.category == "Coupes & Sedans" ||
                            m.category == "SUVs & Pickups" || m.category == "Vans & Buses" || m.category == "Off-Road" || m.category == "Sports Classics"))
            g_carPool.push_back(m.key);
    for (const models::Model& m : models::list(models::PEDS))
        if (m.state > 0 && (m.category == "Ambient Male" || m.category == "Ambient Female")) g_pedPool.push_back(m.key);
}

void pruneRained(size_t keep) {
    g_rained.erase(std::remove_if(g_rained.begin(), g_rained.end(), [](const Entity& e) { return !game::exists(e); }), g_rained.end());
    while (g_rained.size() > keep) {
        Entity e = g_rained.front();
        g_rained.erase(g_rained.begin());
        game::deleteEntity(e);
    }
}

void rainOne(bool car) {
    buildPools();
    std::vector<uint64_t>& pool = car ? g_carPool : g_pedPool;
    if (pool.empty()) {
        static bool told = false;
        if (!told) util::log("fun: no %s models accepted yet for rain", car ? "vehicle" : "ped"), told = true;
        return;
    }
    const uint64_t key = pool[size_t(rand()) % pool.size()];
    // Most fall in front of the camera, where you can watch them come down.
    const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    const float a = rand() % 10 < 7 ? std::atan2(fwd.y, fwd.x) + frand(-1.0f, 1.0f) : frand(0.f, 6.2831853f);
    jobs::post(car ? "Car rain" : "Ped rain", [key, car, a] {
        const Vector3 me = game::coords(game::me());
        const float r = frand(10.f, 45.f);
        const Vector3 at = v3(me.x + std::cos(a) * r, me.y + std::sin(a) * r, me.z + frand(35.f, 55.f));
        if (!game::loadModel(key, 3000)) return util::log("fun: rain model 0x%016llX didn't load", (unsigned long long)key);
        Entity e;
        bool ok;
        if (car) { Vehicle v; ok = game::createVehicle(key, at, frand(0.f, 6.28f), &v); e = v; }
        else { Ped p; ok = game::createPed(key, at, frand(0.f, 6.28f), &p); e = p; }
        game::releaseModel(key);
        if (!ok || !game::exists(e)) return util::log("fun: rain create 0x%016llX failed", (unsigned long long)key);
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
        if (car) {
            vh::invoke<void>(kActivatePhysics, e);
            ENTITY::SET_ENTITY_VELOCITY(e, v3(frand(-3.f, 3.f), frand(-3.f, 3.f), -18.f));
        } else {
            PED::SET_PED_CAN_RAGDOLL(e, TRUE);
            vh::invoke<void>(kTaskKnockedOut, e, 1.0f, FALSE);
        }
        g_rained.push_back(e);
        pruneRained(car ? 14 : 18);
    });
}

void tickRain(double now) {
    if (g_carRain && now >= g_nextCar && !jobs::busy()) { rainOne(true); g_nextCar = now + 1.2; }
    if (g_pedRain && now >= g_nextPed && !jobs::busy()) { rainOne(false); g_nextPed = now + 0.8; }
}

// ---- black hole and tornado -------------------------------------------------------------------------------
bool g_hole = false, g_tornado = false;
int g_holePower = 1;  // 0 gentle, 1 strong, 2 extreme
const std::vector<std::string> kPowerNames = {"Gentle", "Strong", "Extreme"};
Vector3 g_holeAt{};
double g_nextGrab = 0, g_nextHoleBolt = 0, g_nextStormBolt = 0;
std::vector<Entity> g_caught;

Vector3 g_twister{}, g_twisterVel{};
double g_nextFunnel = 0, g_nextDust = 0;
int g_funnelBand = 0;
float g_spin = 0, g_holeTilt = 0;

// Rocks that circle something: the black hole's burning disc, the tornado's debris.
struct Orbiter {
    int req = 0;
    Object o;
    float r = 5.f, a = 0.f, w = 1.f;  // radius (m), angle, turn rate (rad/s)
    float h = 0.f, climb = 0.f;       // height above the base, m/s up (tornado)
    Vector3 rot, spin;                // degrees, degrees a second
};
std::vector<Orbiter> g_holeRocks, g_twistRocks;

void clearOrbiters(std::vector<Orbiter>& v) {
    for (Orbiter& o : v) {
        dropProp(o.req);
        removeProp(o.o);
    }
    v.clear();
}
void takeOrbiter(Orbiter& o) {
    if (!o.req) return;
    Object ob;
    const int r = takeProp(o.req, &ob);
    if (r == 0) return;
    o.req = 0;
    if (r == 1) o.o = ob;
}

// The hole's disc: twelve rocks and stones (every other one burning) on a tilted ring 3.5-9 m out, the inner ones
// fastest.
void openHoleRocks() {
    clearOrbiters(g_holeRocks);
    g_holeTilt = frand(0.f, 6.2831853f);
    for (int i = 0; i < 12; ++i) {
        Orbiter o;
        o.r = 3.5f + 5.5f * float(i) / 11.f + frand(-0.4f, 0.4f);
        o.a = frand(0.f, 6.2831853f);
        o.w = 2.6f * std::sqrt(5.f / o.r);
        o.rot = v3(frand(0.f, 360.f), frand(0.f, 360.f), frand(0.f, 360.f));
        o.spin = randomSpin(220.f);
        const uint64_t model = i % 4 == 0 ? kRockSmall : i % 4 == 2 ? kSlab : stone(i);
        o.req = requestProp(model, add(g_holeAt, v3(std::cos(o.a) * o.r, std::sin(o.a) * o.r, 0.f)), i % 2 == 0);
        g_holeRocks.push_back(o);
    }
}

void tickHole(double now, float dt) {
    if (!g_hole) {
        if (!g_holeRocks.empty()) clearOrbiters(g_holeRocks);
        return;
    }
    if (now >= g_nextGrab) {
        g_nextGrab = now + 0.35;
        g_caught = around(g_holeAt, 70.f, 40, 24);
    }
    const float pull[3] = {9.f, 18.f, 32.f};
    const float P = pull[std::clamp(g_holePower, 0, 2)];
    for (const Entity& e : g_caught) {
        if (!fair(e)) continue;
        const Vector3 p = game::coords(e);
        Vector3 to = sub(g_holeAt, p);
        const float d = len(to);
        to = unit(to);
        const Vector3 tang = unit(v3(-to.y, to.x, 0.f));
        Vector3 vel = d > 4.f ? add(mul(to, P * std::min(1.f, 25.f / d + 0.35f)), mul(tang, P * 0.45f))
                              : add(mul(tang, P * 0.9f), v3(0, 0, 3.f));  // at the centre: whirl around it
        vel.z += d > 4.f ? 2.5f : 0.f;
        push(e, vel, now, 1.0);
    }
    // What you see, all in the game's world: the burning disc, a violet light, dark smoke at the centre and
    // lightning striking into it.
    for (Orbiter& o : g_holeRocks) {
        takeOrbiter(o);
        o.a += o.w * dt;
        o.rot = add(o.rot, mul(o.spin, dt));
        if (game::exists(o.o))
            placeProp(o.o, add(g_holeAt, v3(std::cos(o.a) * o.r, std::sin(o.a) * o.r, std::sin(o.a + g_holeTilt) * o.r * 0.3f)), o.rot);
    }
    GRAPHICS::DRAW_LIGHT_WITH_RANGE(g_holeAt, 150, 70, 255, 30.f, 30.f);
    if (now >= g_nextFunnel) {
        g_nextFunnel = now + 0.18;
        puff(add(g_holeAt, v3(frand(-1.2f, 1.2f), frand(-1.2f, 1.2f), frand(-0.8f, 0.8f))), 14, 0.45f);
    }
    if (now >= g_nextHoleBolt) {
        bolt(g_holeAt);
        g_nextHoleBolt = now + frand(2.5f, 5.f);
    }
}

// Overlay extras (Draw On Screen Too): the black disc and its glowing rings.
void drawHole(double now) {
    if (!g_hole) return;
    g_spin = float(std::fmod(now * 2.4, 6.2831853));
    for (int ring = 0; ring < 3; ++ring) {
        const float r = 2.5f + float(ring) * 3.5f;
        const int seg = 28;
        const uint32_t col = ring == 0 ? 0x9A4DFFE0 : ring == 1 ? 0x6A2DD0A0 : 0x40209060;
        for (int i = 0; i < seg; ++i) {
            const float a0 = g_spin * (1.f + ring * 0.3f) + float(i) * 6.2831853f / seg, a1 = a0 + 6.2831853f / seg * 0.92f;
            const float squash = 0.35f;
            const Vector3 p0 = add(g_holeAt, v3(std::cos(a0) * r, std::sin(a0) * r, std::sin(a0 * 2.f) * squash));
            const Vector3 p1 = add(g_holeAt, v3(std::cos(a1) * r, std::sin(a1) * r, std::sin(a1 * 2.f) * squash));
            hitbox::drawLine3(ev(p0), ev(p1), col, ring == 0 ? 4.f : 3.f);
        }
    }
    float x, y;
    if (hitbox::projectPoint(ev(g_holeAt), &x, &y)) {
        const float d = std::max(5.f, len(sub(g_holeAt, CAM::GET_FINAL_RENDERED_CAM_COORD())));
        const float s = std::clamp(600.f / d, 6.f, 40.f);
        disc(x, y, s * 1.35f, 0x9A4DFF50);  // the glowing rim
        disc(x, y, s, 0x020004F8);          // the hole itself
        ui::rect(x - ui::PX(s * 1.8f), y - ui::PY(1), ui::PX(s * 3.6f), ui::PY(2), 0xC890FFC0);  // its disc, edge on
    }
}

// The funnel's radius at height h (m), as the overlay silhouette draws it.
float funnelRadius(float h) {
    const float k = std::clamp(h / 70.f, 0.f, 1.f);
    return 1.6f + 13.f * k * k + 3.f * k;
}

// The tornado's debris: rocks and stones whirling round the funnel, climbing, and falling back in at the foot.
void startTwisterRocks() {
    clearOrbiters(g_twistRocks);
    for (int i = 0; i < 16; ++i) {
        Orbiter o;
        o.h = frand(0.f, 50.f);
        o.climb = frand(5.f, 10.f);
        o.a = frand(0.f, 6.2831853f);
        o.rot = v3(frand(0.f, 360.f), frand(0.f, 360.f), frand(0.f, 360.f));
        o.spin = randomSpin(300.f);
        const uint64_t model = i % 5 == 0 ? kSlab : i % 5 == 1 ? kRockSmall : stone(i);
        o.req = requestProp(model, add(g_twister, v3(std::cos(o.a) * 4.f, std::sin(o.a) * 4.f, o.h)), false);
        g_twistRocks.push_back(o);
    }
}

void tickTornado(double now, float dt) {
    if (!g_tornado) {
        if (!g_twistRocks.empty()) clearOrbiters(g_twistRocks);
        return;
    }
    const Vector3 me = game::coords(game::me());
    // It wanders at up to 4 m/s, staying 25-60 m from you.
    if (len2d(g_twisterVel) < 0.1f) g_twisterVel = v3(frand(-2.f, 2.f), frand(-2.f, 2.f), 0.f);
    g_twisterVel = add(g_twisterVel, v3(frand(-2.f, 2.f) * dt, frand(-2.f, 2.f) * dt, 0.f));
    const float sp = len2d(g_twisterVel);
    if (sp > 4.f) g_twisterVel = mul(g_twisterVel, 4.f / sp);
    Vector3 off = sub(g_twister, me);
    off.z = 0;
    const float d = len2d(off);
    if (d > 60.f) g_twisterVel = add(g_twisterVel, mul(unit(off), -4.f * dt));
    if (d < 25.f) g_twisterVel = add(g_twisterVel, mul(unit(off), 4.f * dt));
    g_twister = add(g_twister, mul(g_twisterVel, dt));
    g_twister.z = groundAt(g_twister.x, g_twister.y, me.z);
    // Grab what's near the base; swirl it up and out.
    if (now >= g_nextGrab) {
        g_nextGrab = now + 0.3;
        g_caught = around(g_twister, 22.f, 30, 16);
    }
    for (const Entity& e : g_caught) {
        if (!fair(e)) continue;
        const Vector3 p = game::coords(e);
        Vector3 rel = sub(p, g_twister);
        const float h = rel.z;
        rel.z = 0;
        const float r = std::max(0.5f, len2d(rel));
        if (r > 24.f || h > 70.f) continue;
        const Vector3 in = mul(unit(rel), -1.f), tang = v3(-in.y, in.x, 0.f);
        const float lift = h < 45.f ? 14.f : -2.f;
        const Vector3 vel = add(add(mul(tang, 20.f), mul(in, r > 6.f ? 7.f : -3.f)), v3(0, 0, lift));
        push(e, vel, now, 1.0);
    }
    // What you see, all in the game's world: smoke and dust puffs on a rising spiral, debris whirling round the
    // funnel, and now and then lightning in the storm around it.
    const float t = float(now);
    for (Orbiter& o : g_twistRocks) {
        takeOrbiter(o);
        o.h += o.climb * dt;
        if (o.h > 55.f) o.h = frand(0.f, 4.f);
        const float r = funnelRadius(o.h) * 1.15f + 1.5f;
        o.a += (22.f / r) * dt;
        o.rot = add(o.rot, mul(o.spin, dt));
        const float sway = 5.f * (o.h / 70.f) * std::sin(t * 0.7f);
        if (game::exists(o.o)) placeProp(o.o, add(g_twister, v3(std::cos(o.a) * r + sway, std::sin(o.a) * r, o.h)), o.rot);
    }
    // The funnel: a big smoke puff (ADD_EXPLOSION type 14 at size 2.5-5.5) up its axis eight times a second. Each one's plume spreads as it rises, wide at the top and narrow at the foot, so together they make
    // a dark column that leans with the funnel (seen in game, 2026-12-08, at the Kelly County airfield). Small
    // puffs on a spiral round it give it its whirl.
    if (now >= g_nextFunnel) {
        g_nextFunnel = now + 0.12;
        g_funnelBand = (g_funnelBand + 1) % 6;  // up the funnel in turn, so the column has no gaps
        const float hgt = 4.f + 6.5f * float(g_funnelBand) + frand(0.f, 6.f), sway = 5.f * (hgt / 70.f) * std::sin(t * 0.7f);
        const float off = funnelRadius(hgt) * 0.45f, oa = float(std::fmod(now * 2.2, 6.2831853));  // wider as it rises
        puff(add(g_twister, v3(sway + std::cos(oa) * off, std::sin(oa) * off, hgt)), 14, 2.5f + 3.0f * hgt / 40.f);
        const float h2 = frand(0.f, 55.f), r = funnelRadius(h2), a = float(std::fmod(now * 3.0, 6.2831853));
        puff(add(g_twister, v3(std::cos(a) * r, std::sin(a) * r, h2)), 14, 0.5f + h2 * 0.01f);
    }
    if (now >= g_nextDust) {  // dust kicked up round its foot
        g_nextDust = now + 0.15;
        const float a = frand(0.f, 6.2831853f), r = frand(3.f, 8.f);
        puff(add(g_twister, v3(std::cos(a) * r, std::sin(a) * r, 1.0f)), 14, 0.5f);
    }
    if (now >= g_nextStormBolt) {
        const float a = frand(0.f, 6.2831853f), r = frand(15.f, 45.f);
        const float x = g_twister.x + std::cos(a) * r, y = g_twister.y + std::sin(a) * r;
        bolt(v3(x, y, groundAt(x, y, g_twister.z)));
        g_nextStormBolt = now + frand(4.f, 8.f);
    }
}

// Overlay extras (Draw On Screen Too): the funnel as a solid silhouette: a stack of horizontal slices (the overlay only has rectangles, and a
// vertical funnel seen from the side is a stack of horizontal bars), with darker bands sweeping across each slice
// to show it turning.
void drawTornado(double now) {
    if (!g_tornado) return;
    const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    const float fl = std::max(0.05f, std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y));
    const Vector3 right = v3(fwd.y / fl, -fwd.x / fl, 0.f);
    const float t = float(now);
    constexpr int kSlices = 110;
    constexpr float kTop = 70.f;
    float px = 0, py = 0;
    bool have = false;
    for (int i = 0; i <= kSlices; ++i) {
        const float h = kTop * float(i) / kSlices;
        const float k = h / kTop;
        const float rad = 1.6f + 13.f * k * k + 3.f * k + 0.5f * std::sin(t * 2.3f + h * 0.4f);
        const float sway = 5.f * k * std::sin(t * 0.7f) + 1.2f * std::sin(t * 1.9f + h * 0.15f);
        const Vector3 c = add(g_twister, v3(right.x * sway, right.y * sway, h));
        float cx, cy, ex, ey;
        if (!hitbox::projectPoint(ev(c), &cx, &cy) || !hitbox::projectPoint(ev(add(c, mul(right, rad))), &ex, &ey)) {
            have = false;
            continue;
        }
        if (have && py > cy) {
            const float half = std::fabs(ex - cx), top = cy, hgt = py - cy;
            const uint32_t a = uint32_t(225 - 60 * k);  // denser at the foot
            const uint32_t body = (k < 0.12f ? 0x4A3F3200u : 0x3C3A3800u) | a;
            ui::rect(cx - half * 1.18f, top, half * 2.36f, hgt + ui::PY(1), (body & 0xFFFFFF00u) | (a / 3));  // soft edge
            ui::rect(cx - half, top, half * 2.f, hgt + ui::PY(1), body);
            // Turning bands: three darker streaks that sweep across the slice.
            for (int b = 0; b < 3; ++b) {
                const float ph = t * 3.4f + float(b) * 2.094f - h * 0.09f;
                const float sx = std::sin(ph);
                if (std::cos(ph) < 0.f) continue;  // the far side, hidden behind the near one
                const float bw = half * 0.28f * (0.4f + 0.6f * std::cos(ph));
                ui::rect(cx + sx * half * 0.85f - bw * 0.5f, top, bw, hgt + ui::PY(1), 0x1E1B18D0);
            }
        }
        px = cx;
        py = cy;
        have = true;
    }
    // Dust kicked up round its foot.
    for (int k = 0; k < 28; ++k) {
        const float a0 = -t * 2.2f + float(k) * 0.2244f, a1 = a0 + 0.2f, rad = 6.5f + 1.8f * std::sin(t * 2.f + float(k));
        hitbox::drawLine3(ev(add(g_twister, v3(std::cos(a0) * rad, std::sin(a0) * rad, 0.6f))),
                          ev(add(g_twister, v3(std::cos(a1) * rad, std::sin(a1) * rad, 0.6f + 0.6f * std::sin(float(k))))), 0x8A7A5CA0, 6.f);
    }
}

// ---- shockwave, launch, earthquake -------------------------------------------------------------------------
// The shockwave's dust is one low cloud rolling out over the ground (dustRing). Before 1.6 it was five rings of
// type-14 smoke puffs, each a tall spout that hung in the air. A wave is kept 0.8 s for the on-screen ring.
struct Wave { Vector3 at; double start; };
std::vector<Wave> g_waves;
double g_lastWave = -100;
void shockwave(double now) {
    const Vector3 c = myFeet();
    int n = 0;
    for (const Entity& e : around(c, 45.f, 40, 24)) {
        Vector3 out = sub(game::coords(e), c);
        out.z = 0;
        const float d = std::max(1.f, len2d(out));
        const float k = std::clamp(32.f - d * 0.45f, 10.f, 32.f);
        push(e, add(mul(unit(out), k), v3(0, 0, k * 0.45f)), now, 2.0);
        ++n;
    }
    boom(add(c, v3(0, 0, -0.4f)), 12, 0.5f, true, g_shake ? 0.5f : 0.f, false);
    dustRing(v3(c.x, c.y, groundAt(c.x, c.y, c.z)), true, 0.f);
    g_waves.push_back({c, now});
    g_lastWave = now;
    util::notify(n == 1 ? "Shockwave: 1 thing thrown" : "Shockwave: %d things thrown", n);
}
void tickWaves(double now) {
    g_waves.erase(std::remove_if(g_waves.begin(), g_waves.end(), [now](const Wave& w) { return now - w.start > 0.8; }),
                  g_waves.end());
}
// Overlay extras (Draw On Screen Too): a bright ring racing out.
void drawWaves(double now) {
    for (const Wave& w : g_waves) {
        const float t = float(now - w.start);
        if (t > 0.8f) continue;
        const float r = 2.f + t * 55.f;
        const uint32_t al = uint32_t((1.f - t / 0.8f) * 230.f);
        const int seg = 48;
        for (int k = 0; k < seg; ++k) {
            const float a0 = float(k) * 6.2831853f / seg, a1 = float(k + 1) * 6.2831853f / seg;
            hitbox::drawLine3(ev(add(w.at, v3(std::cos(a0) * r, std::sin(a0) * r, 0.3f))), ev(add(w.at, v3(std::cos(a1) * r, std::sin(a1) * r, 0.3f))),
                              0x9FE8FF00 | al, 5.f);
        }
    }
}
}  // namespace

}  // namespace

namespace pfx {
namespace {
constexpr uint32_t kCore = 0xC27BFEA1u;  // joaat("core")
constexpr uint64_t kLoopedAt = 0x98DF1D7AC33CD18Cull, kOnceAt = 0xAEF262DAD70A4BA1ull;
struct Timed { int h; double until; };
std::vector<Timed> g_timed;
}  // namespace
bool ready() {
    if (STREAMING::HAS_NAMED_PTFX_ASSET_LOADED(kCore)) return true;
    STREAMING::REQUEST_NAMED_PTFX_ASSET(kCore);
    return false;
}
int start(uint32_t fx, Vector3 at, float scale, Vector3 rot) {
    if (!ready()) return 0;
    GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
    return vh::invoke<int>(kLoopedAt, int(fx), at, rot, scale, FALSE, FALSE, FALSE, FALSE, 0);
}
void once(uint32_t fx, Vector3 at, float scale, Vector3 rot) {
    if (!ready()) return;
    GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
    vh::invoke<int>(kOnceAt, int(fx), at, rot, scale, FALSE, FALSE, FALSE, FALSE, 0);
}
void release(int& h) {
    if (h <= 0) return;
    GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE);
    h = 0;
}
void stop(int& h) {
    if (h <= 0) return;
    GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE);
    GRAPHICS::REMOVE_PARTICLE_FX(h, FALSE);
    h = 0;
}
void timed(uint32_t fx, Vector3 at, float scale, double secs, Vector3 rot) {
    const int h = start(fx, at, scale, rot);
    if (h > 0) g_timed.push_back({h, util::now() + secs});
}
void tick(double now) {
    for (size_t i = 0; i < g_timed.size();) {
        if (now >= g_timed[i].until) {
            release(g_timed[i].h);
            g_timed.erase(g_timed.begin() + long(i));
        } else {
            ++i;
        }
    }
}
void stopAll() {
    for (Timed& t : g_timed) stop(t.h);
    g_timed.clear();
}
}  // namespace pfx

namespace fun {
namespace {
}  // namespace

// Hulk Mode's stomps and landings: a low cloud of dust rolling out along the ground from `at` (`at` on the ground).
// The game's own exp_extinguisher_powder burst, made big: in game (2026-12-14, airport apron) it spreads flat and wide
// and fades in about 2.5 s. Before 1.6 this was rings of type-14 explosion puffs, each a tall spout that hung there.
void dustRing(Vector3 at, bool big, float shake) {
    static const uint32_t kPowder = util::joaat("exp_extinguisher_powder");
    pfx::once(kPowder, add(at, v3(0, 0, 0.05f)), big ? 3.0f : 1.8f);
    if (shake > 0.f) CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("JOLT_SHAKE")), shake);
}
// A small one: a kick's scuff of dust.
void dustPuff(Vector3 at, float scale) {
    static const uint32_t kPowder = util::joaat("exp_extinguisher_powder");
    pfx::once(kPowder, at, scale);
}
bool fairTarget(const Entity& e) { return fair(e); }

namespace {
void launchAll(double now) {
    int n = 0;
    for (const Entity& e : around(game::coords(game::me()), 40.f, 40, 24)) {
        push(e, v3(frand(-2.f, 2.f), frand(-2.f, 2.f), frand(26.f, 34.f)), now, 2.0);
        ++n;
    }
    util::notify(n == 1 ? "1 thing launched" : "%d things launched", n);
}

bool g_quake = false;
double g_nextQuake = 0;
void tickQuake(double now) {
    if (!g_quake) return;
    if (now < g_nextQuake) return;
    g_nextQuake = now + 0.45;
    const Vector3 me = game::coords(game::me());
    // The camera shakes; cars jolt; some people fall. (No blasts: even a weak one underground throws cars about
    // and staggers you.)
    CAM::SHAKE_GAMEPLAY_CAM(int(util::joaat("LARGE_EXPLOSION_SHAKE")), 0.35f);
    for (const Entity& e : around(me, 60.f, 20, 20)) {
        const bool ped = ENTITY::IS_ENTITY_A_PED(e) != FALSE;
        if (ped) {
            if (rand() % 10 == 0) push(e, v3(frand(-2.f, 2.f), frand(-2.f, 2.f), 1.5f), now, 1.5);
        } else {
            // A parked or slow car hops; a moving one is left alone (no velocity read exists to add to it).
            if (ENTITY::GET_ENTITY_SPEED(e) < 3.f && rand() % 3 == 0) {
                vh::invoke<void>(kActivatePhysics, e);
                ENTITY::SET_ENTITY_VELOCITY(e, v3(frand(-1.0f, 1.0f), frand(-1.0f, 1.0f), frand(1.6f, 3.0f)));
            }
        }
    }
}

// ---- fireworks ---------------------------------------------------------------------------------------------
bool g_fireworks = false;
struct Rocket { Vector3 base; float height; double start, nextTrail; uint32_t colour; bool burst; };
std::vector<Rocket> g_rockets;
struct Spark { Vector3 at, vel; double start; uint32_t colour; };
std::vector<Spark> g_sparks;
// A burst in the world: its colour lighting up everything round it, and two rings of sparkling flashes.
struct Burst { Vector3 at; uint32_t colour; double start; int rings; };
std::vector<Burst> g_bursts;
double g_nextRocket = 0;
const uint32_t kSparkCols[] = {0xFF4060FF, 0x40FF80FF, 0x50A0FFFF, 0xFFE040FF, 0xFF60E0FF, 0xFFFFFFFF, 0xFF9030FF};

// Rockets go up 55-90 m out in front of the camera, so the bursts (24-40 m up) are in view.
void fireRocket(double now) {
    const Vector3 me = myFeet();
    const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    const float a = std::atan2(fwd.y, fwd.x) + frand(-0.6f, 0.6f), r = frand(55.f, 90.f);
    Rocket k;
    k.base = v3(me.x + std::cos(a) * r, me.y + std::sin(a) * r, me.z);
    k.base.z = groundAt(k.base.x, k.base.y, me.z);
    k.height = frand(24.f, 40.f);
    k.start = now;
    k.nextTrail = now;
    k.colour = kSparkCols[size_t(rand()) % (sizeof(kSparkCols) / sizeof(kSparkCols[0]))];
    k.burst = false;
    g_rockets.push_back(k);
}

void tickFireworks(double now) {
    if (g_fireworks && now >= g_nextRocket) {
        fireRocket(now);
        g_nextRocket = now + frand(0.5f, 1.3f);
    }
    for (size_t i = 0; i < g_rockets.size();) {
        Rocket& k = g_rockets[i];
        const float t = float(now - k.start), rise = 1.4f;
        const float h = std::min(1.f, t / rise) * k.height;
        const Vector3 head = add(k.base, v3(0, 0, h));
        if (t < rise && now >= k.nextTrail) {
            puff(head, 12, 0.08f);
            k.nextTrail = now + 0.12;
        }
        if (t >= rise && !k.burst) {
            k.burst = true;
            puff(head, 12, 0.6f);
            FIRE::ADD_EXPLOSION(head, 12, 0.f, TRUE, FALSE, 0.f);  // the bang (no damage)
            for (int s = 0; s < 48; ++s) {
                const float az = frand(0.f, 6.2831853f), el = frand(-1.2f, 1.2f), sp = frand(13.f, 20.f);
                g_sparks.push_back({head, v3(std::cos(az) * std::cos(el) * sp, std::sin(az) * std::cos(el) * sp, std::sin(el) * sp), now, k.colour});
            }
            for (int s = 0; s < 4; ++s) puff(add(head, v3(frand(-5.f, 5.f), frand(-5.f, 5.f), frand(-4.f, 4.f))), 12, 0.25f);
            g_bursts.push_back({head, k.colour, now, 0});
        }
        if (t > rise + 0.1f) { g_rockets.erase(g_rockets.begin() + long(i)); continue; }
        ++i;
    }
    for (size_t i = 0; i < g_bursts.size();) {
        Burst& b = g_bursts[i];
        const float t = float(now - b.start);
        if (t > 1.6f) {
            g_bursts.erase(g_bursts.begin() + long(i));
            continue;
        }
        const float fade = 1.f - t / 1.6f;
        GRAPHICS::DRAW_LIGHT_WITH_RANGE(b.at, int(b.colour >> 24), int((b.colour >> 16) & 0xFF), int((b.colour >> 8) & 0xFF), 95.f,
                                        150.f * fade * fade);
        const float ringAt[2] = {0.1f, 0.28f}, ringR[2] = {6.f, 11.f};
        const int ringN[2] = {8, 10};
        while (b.rings < 2 && t >= ringAt[b.rings]) {
            const int r = b.rings;
            for (int s = 0; s < ringN[r]; ++s) {
                const float az = frand(0.f, 6.2831853f), el = frand(-0.9f, 0.9f);
                puff(add(b.at, v3(std::cos(az) * std::cos(el) * ringR[r], std::sin(az) * std::cos(el) * ringR[r],
                                  std::sin(el) * ringR[r] - 1.5f * float(r))), 12, 0.12f);
            }
            ++b.rings;
        }
        ++i;
    }
    g_sparks.erase(std::remove_if(g_sparks.begin(), g_sparks.end(), [&](const Spark& s) { return now - s.start > 1.6; }), g_sparks.end());
    if (g_sparks.size() > 600) g_sparks.erase(g_sparks.begin(), g_sparks.begin() + long(g_sparks.size() - 600));
}

// Overlay extras (Draw On Screen Too): rocket trails and coloured sparks.
void drawFireworks(double now) {
    const Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
    for (const Rocket& k : g_rockets) {
        const float t = float(now - k.start);
        if (t >= 1.4f) continue;
        const Vector3 head = add(k.base, v3(0, 0, std::min(1.f, t / 1.4f) * k.height));
        hitbox::drawLine3(ev(sub(head, v3(0, 0, 4.f))), ev(head), (k.colour & 0xFFFFFF00) | 0x90, 3.f);
    }
    for (const Spark& s : g_sparks) {
        const float t = float(now - s.start);
        const float drag = 1.f - std::min(0.7f, t * 0.45f);
        const Vector3 p = add(s.at, add(mul(s.vel, t * drag), v3(0, 0, -4.9f * t * t * 0.5f)));
        const Vector3 q = sub(p, mul(s.vel, 0.06f));
        const float fade = std::max(0.f, 1.f - t / 1.6f);
        const float d = std::max(5.f, len(sub(p, cam)));
        hitbox::drawLine3(ev(q), ev(p), (s.colour & 0xFFFFFF00) | uint32_t(fade * 255.f), std::clamp(700.f / d, 2.f, 7.f));
    }
}

// ---- strikes from the menu ------------------------------------------------------------------------------
void meteorOn(const char* what, bool (*where)(Vector3*), int count, float spread) {
    Vector3 at;
    if (!where(&at)) return util::notify(where == waypointPoint ? "Set a waypoint first" : "Look at the ground where it should hit");
    for (int i = 0; i < count; ++i) {
        Vector3 p = at;
        if (i > 0) {
            const float a = frand(0.f, 6.2831853f), r = std::sqrt(frand(0.f, 1.f)) * spread;
            p.x += std::cos(a) * r;
            p.y += std::sin(a) * r;
            p.z = groundAt(p.x, p.y, at.z);
        }
        launchMeteor(p, i == 0 ? std::max(g_size, 1) : g_size, g_hurt, g_now, i == 0 ? 0.f : frand(0.2f, 4.f), true);
    }
    util::notify("%s incoming", what);
}
}  // namespace

// ---- public ---------------------------------------------------------------------------------------------
void tick(double now) {
    pfx::tick(now);
    static double last = now;
    const float dt = float(std::clamp(now - last, 0.0, 0.1));
    last = now;
    g_now = now;
    if (!game::exists(game::me())) return;
    tickLoose(now);
    if (g_keepSafe) {  // a blast of yours about to land near you: you can't be hurt or knocked down meanwhile
        const Vector3 me = game::coords(game::me());
        bool close = now - g_lastWave < 1.5;
        for (const Meteor& m : g_meteors)
            if ((now + 0.6 >= m.start + m.flight && len(sub(m.to, me)) < 45.f) || (now >= m.start && len(sub(m.head, me)) < 50.f)) close = true;
        for (const Orbital& o : g_orbitals)
            if (len(sub(o.at, me)) < 50.f) close = true;
        if (close) superhuman::guardFor(1.2);
    }
    tickMeteors(now, dt);
    tickOrbitals(now);
    tickRain(now);
    tickHole(now, dt);
    tickTornado(now, dt);
    tickWaves(now);
    tickQuake(now);
    tickFireworks(now);
    tickDebris(now);
    pumpProps();
}

// Only with Draw On Screen Too: everything above is already in the game's world.
void draw() {
    if (ui::hidden() || !g_overlay) return;
    const double now = g_now;
    drawMeteors(now);
    drawOrbitals(now);
    drawHole(now);
    drawTornado(now);
    drawWaves(now);
    drawFireworks(now);
}

void reset() {
    pfx::stopAll();
    g_shower = g_carRain = g_pedRain = g_hole = g_tornado = g_quake = g_fireworks = false;
    g_meteors.clear();
    g_orbitals.clear();
    g_caught.clear();
    g_waves.clear();
    g_rockets.clear();
    g_sparks.clear();
    g_bursts.clear();
    g_loose.clear();
    g_holeRocks.clear();
    g_twistRocks.clear();
    g_debris.clear();
    clearProps();  // every rock Fun made, wherever it is
}

void labMeteor(float dx, float dy, int size) {
    const Vector3 me = myFeet();
    launchMeteor(v3(me.x + dx, me.y + dy, me.z), std::clamp(size, 0, 2), g_hurt, g_now, 0.f, true);
}

// After an Insert reload: the rocks the last copy left (only rocks of Fun's own models, by their handles).
void recoverAfterReload() {
    char buf[8192];
    const DWORD n = GetEnvironmentVariableA(kPropsVar, buf, sizeof buf);
    if (n == 0 || n >= sizeof buf) return;
    int found = 0;
    for (const char* q = buf; *q;) {
        unsigned long long a = 0, b = 0;
        int used = 0;
        if (sscanf(q, "%llx:%llx,%n", &a, &b, &used) != 2 || used <= 0) break;
        q += used;
        Object o;
        o.a = a;
        o.b = b;
        if (game::exists(o) && isFunRock(game::modelOf(o))) {
            FIRE::STOP_ENTITY_FIRE(o, FALSE, FALSE);
            game::deleteEntity(o);
            ++found;
        }
    }
    SetEnvironmentVariableA(kPropsVar, nullptr);
    if (found) util::log("fun: removed %d rocks left by the copy before the reload", found);
}

void labState() {
    int holeOn = 0, holeWait = 0, twistOn = 0, twistWait = 0, rocksOn = 0, rocksWait = 0;
    for (const Orbiter& o : g_holeRocks) { holeOn += game::exists(o.o) ? 1 : 0; holeWait += o.req ? 1 : 0; }
    for (const Orbiter& o : g_twistRocks) { twistOn += game::exists(o.o) ? 1 : 0; twistWait += o.req ? 1 : 0; }
    for (const Meteor& m : g_meteors)
        for (int k = 0; k < m.rocks; ++k) { rocksOn += game::exists(m.rock[k]) ? 1 : 0; rocksWait += m.req[k] ? 1 : 0; }
    const Vector3 me = game::coords(game::me());
    util::log("lab: fun props %d alive, %d queued, %d ready, job %d; meteors %d (rocks %d, waiting %d); debris %d", int(g_props.size()),
              int(g_propQueue.size()), int(g_propReady.size()), g_propJob ? 1 : 0, int(g_meteors.size()), rocksOn, rocksWait, int(g_debris.size()));
    util::log("lab: fun hole %d at (%.1f, %.1f, %.1f) %.0f m from you, rocks %d (waiting %d); tornado %d at (%.1f, %.1f, %.1f), rocks %d (waiting %d)",
              g_hole ? 1 : 0, g_holeAt.x, g_holeAt.y, g_holeAt.z, len(sub(g_holeAt, me)), holeOn, holeWait, g_tornado ? 1 : 0, g_twister.x,
              g_twister.y, g_twister.z, twistOn, twistWait);
    if (!g_holeRocks.empty() && game::exists(g_holeRocks[0].o)) {
        const Vector3 p = game::coords(g_holeRocks[0].o);
        util::log("lab: fun first hole rock at (%.1f, %.1f, %.1f)", p.x, p.y, p.z);
    }
}

int buildMenu() {
    const int id = ui::create("Fun", "fun");
    const int meteorM = ui::create("Meteor Shower", "meteor_shower");
    ui::get(meteorM)
        .toggle("Meteor Shower", &g_shower, "Burning rocks streak out of the sky and explode into the ground around you, "
                "until you switch it off.", [] { if (g_shower) util::notify("Meteor shower started"); })
        .list("Intensity", &g_rate, kRateNames, "How many meteors fall each minute.")
        .integer("Area", &g_area, 40, 400, 20, "%d m", "How far from you they can land.")
        .list("Safe Zone", &g_safe, kSafeNames, "None land closer to you than this.")
        .list("Meteor Size", &g_size, kSizeNames, "Small: a rock, a grenade's blast. Large: a boulder, a car bomb's blast. "
              "Huge: a boulder with three rocks beside it, and a ring of blasts that levels a street.")
        .toggle("Explosions Hurt", &g_hurt, "Off: the blasts look and sound the same but hurt nothing.")
        .toggle("Fire Trail", &g_trail, "Fireballs and a smoke trail behind each burning rock.")
        .toggle("Meteor Glow", &g_glow, "Each meteor lights up the ground and buildings below it as it comes in.")
        .toggle("Rocks Stay After Impact", &g_rocksStay, "The rock is left in its crater (burning, if the blasts hurt) for 30 s; "
                "the last 20 stay. Off: it breaks up in the blast.")
        .toggle("Camera Shake", &g_shake, "Impacts shake the camera (also Orbital Strike and Shockwave).")
        .toggle("Leave Fires", &g_fires, "Impacts set the ground on fire.")
        .info("Meteors So Far", "Meteors launched this session.", [] { return util::fmt("%d", g_meteorCount); });

    ui::get(id)
        .link("Meteor Shower", meteorM, "Fireballs out of the sky around you: intensity, area, size, safe zone.")
        .val([] { return std::string(g_shower ? "ON" : ""); })
        .action("Meteor Strike: Where You Aim", "One big meteor onto the spot in the middle of your screen (with sky there: the ground 80 m ahead).", [] {
            meteorOn("Meteor", strikePoint, 1, 0.f);
        })
        .action("Meteor Strike: Waypoint", "One big meteor onto your waypoint.", [] { meteorOn("Meteor", waypointPoint, 1, 0.f); })
        .action("Meteor Barrage: Where You Aim", "Twelve meteors onto the area you aim at, over four seconds.", [] {
            meteorOn("Barrage", strikePoint, 12, 22.f);
        })
        .action("Meteor Barrage: Waypoint", "Twelve meteors onto your waypoint's area.", [] { meteorOn("Barrage", waypointPoint, 12, 22.f); })
        .action("Orbital Strike: Where You Aim", "A beam of light from orbit, then rings of blasts across the spot you aim at.", [] {
            Vector3 at;
            if (!strikePoint(&at)) return util::notify("Look at the ground where it should hit");
            g_orbitals.push_back({at, g_now, 0, 0.0, 0});
        })
        .action("Shockwave", "Everything within 45 m is thrown away from you: people and cars.", [] { shockwave(g_now); })
        .action("Launch Everything Up", "Every person and car within 40 m goes flying straight up.", [] { launchAll(g_now); })
        .toggle("Black Hole", &g_hole, "A black hole opens 25 m in front of you (where you aim, if you aim at something "
                "close): a ring of burning rocks, violet light and lightning, pulling in everyone and every car around it.", [] {
                    if (!g_hole) return;
                    Vector3 at;
                    const Vector3 me = game::coords(game::me());
                    if (!aimPoint(&at) || len(sub(at, me)) > 60.f) at = game::offset(game::me(), 0.f, 25.f, 0.f);
                    g_holeAt = add(at, v3(0, 0, 6.f));
                    g_nextHoleBolt = g_now + 0.4;
                    openHoleRocks();
                    util::notify("Black hole open");
                })
        .list("Black Hole Pull", &g_holePower, kPowerNames, "How hard the black hole pulls.")
        .toggle("Tornado", &g_tornado, "A tornado touches down 45 m in front of you and wanders around you, whirling rocks and sucking up people and cars.", [] {
            if (!g_tornado) return;
            const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
            const Vector3 me = game::coords(game::me());
            const float l = std::max(0.05f, std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y));
            g_twister = v3(me.x + fwd.x / l * 45.f, me.y + fwd.y / l * 45.f, me.z);
            g_twister.z = groundAt(g_twister.x, g_twister.y, me.z);
            g_twisterVel = v3(0, 0, 0);
            g_nextStormBolt = g_now + 2.0;
            startTwisterRocks();
            util::notify("Tornado on the ground");
        })
        .toggle("Earthquake", &g_quake, "The ground rumbles: the camera shakes, cars jolt and people lose their footing.")
        .toggle("Fireworks", &g_fireworks, "A fireworks show around you: rockets rise and burst in colour.")
        .toggle("Car Rain", &g_carRain, "Cars fall out of the sky around you (the last 14 stay).")
        .toggle("Ped Rain", &g_pedRain, "People fall out of the sky around you (the last 18 stay).")
        .action("Clear Rained Cars & Peds", "Remove everything Car Rain and Ped Rain dropped.", [] {
            const int n = int(g_rained.size());
            pruneRained(0);
            util::notify(n ? "Cleared %d" : "Nothing to clear", n);
        })
        .toggle("Draw On Screen Too", &g_overlay, "Also draw the old glows over the game: meteor streaks, the black hole's "
                "disc, the tornado's shape, the orbital beam, the shockwave ring and firework sparks. They are on Riptide's "
                "overlay, so recordings (OBS Game Capture) don't show them; everything else on this page is in the game "
                "world and records.")
        .toggle("Keep Me Safe", &g_keepSafe, "Your own meteors, strikes and shockwaves can't hurt you or knock you down "
                "(while one lands within 45 m of you). Everyone else gets the full force.")
        .action("Stop Everything Fun", "Switch every effect on this page off.", [] {
            reset();
            util::notify("Fun effects off");
        });
    return id;
}

const persist::Reg kPrefs([] {
    persist::addInt("fun_meteor_rate", &g_rate, 0, 4);
    persist::addInt("fun_meteor_area", &g_area, 40, 400);
    persist::addInt("fun_meteor_safe", &g_safe, 0, 3);
    persist::addInt("fun_meteor_size", &g_size, 0, 2);
    persist::addBool("fun_meteor_hurt", &g_hurt);
    persist::addBool("fun_meteor_trail", &g_trail);
    persist::addBool("fun_meteor_glow", &g_glow);
    persist::addBool("fun_meteor_rocks_stay", &g_rocksStay);
    persist::addBool("fun_overlay", &g_overlay);
    persist::addBool("fun_shake", &g_shake);
    persist::addBool("fun_keep_safe", &g_keepSafe);
    persist::addBool("fun_meteor_fires", &g_fires);
    persist::addInt("fun_hole_power", &g_holePower, 0, 2);
});
}  // namespace fun
