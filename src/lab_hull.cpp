// Lab builds only: measures planes in flight for the plane grab (rays on the hull, the pilot's head, staying on it, what
// blowing up does, traffic, particle names). Commands: hull spawn|info|rays|lag|hold|boom|traffic|fx|end, see run() below.
// Everything is in the plane's own axes: x right, y ahead, z up, metres from its position.
#include "kerosene.h"
#include "superhuman.h"
#ifdef KEROSENE_LAB
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>

namespace rfly { void reset(); void labLookAt(Vector3 at); }
namespace labhull {
namespace {
constexpr uint64_t kSpeed = 0x95BE623A0D24F67Eull, kTurn = 0x9749C5EA51F1FB46ull;
Vehicle g_v;
Ped g_pilot;
Vector3 g_side{-25.f, 0, 0};
Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float len(Vector3 a) { return std::sqrt(dot(a, a)); }
Vector3 velocity(const Entity& e) { return vh::invoke<Vector3>(kSpeed, e, FALSE); }
struct Axes { Vector3 o, r, f, u; };
Axes axes(const Entity& e) {
    Axes a;
    a.o = game::coords(e);
    a.r = sub(game::offset(e, 1, 0, 0), a.o), a.f = sub(game::offset(e, 0, 1, 0), a.o), a.u = sub(game::offset(e, 0, 0, 1), a.o);
    return a;
}
Vector3 in(const Axes& a, Vector3 p) { const Vector3 d = sub(p, a.o); return v3(dot(d, a.r), dot(d, a.f), dot(d, a.u)); }
Vector3 turnIn(const Axes& a, Vector3 n) { return v3(dot(n, a.r), dot(n, a.f), dot(n, a.u)); }
Vector3 out(const Axes& a, Vector3 q) { return add(a.o, add(mul(a.r, q.x), add(mul(a.f, q.y), mul(a.u, q.z)))); }
bool there() { return g_v.valid() && game::exists(g_v); }
void put(Vector3 at) { ENTITY::SET_ENTITY_COORDS_NO_OFFSET(game::me(), at, FALSE, FALSE, FALSE, 0.f); }
int g_cam = -1;
Vector3 g_camAt{}, g_camTo{};
void labCam(Vector3 at, Vector3 to) {
    if (g_cam >= 0) CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0), CAM::DESTROY_CAM(g_cam, FALSE), g_cam = -1;
    if (len(at) < .01f) return;
    g_camAt = at, g_camTo = to;
    g_cam = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
    CAM::SET_CAM_ACTIVE(g_cam, TRUE);
    CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
}
void camTick() {  // rides along with the plane, where it will be when this frame is drawn
    static int held = -1;
    if (g_cam < 0 || !there() || held == g_cam) return;
    held = g_cam;
    CAM::ATTACH_CAM_TO_ENTITY(g_cam, g_v, g_camAt, TRUE);
    CAM::POINT_CAM_AT_ENTITY(g_cam, g_v, g_camTo, TRUE);
    CAM::SET_CAM_FOV(g_cam, 45.f);
}
void step() {  // one frame, with you flying along beside it
    superhuman::guardFor(3.0);
    if (there()) put(game::offset(g_v, g_side.x, g_side.y, g_side.z));
    camTick();
    WAIT(0);
}
void steps(double secs) { for (const double end = util::now() + secs; util::now() < end;) step(); }
int rawRay(Vector3 from, Vector3 to, int flags, int options, Entity* e, Vector3* at, Vector3* n) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, flags, game::me(), options);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, nrm[2] = {}, ent[2] = {};
    if (vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, nrm, ent, FALSE) != 2 || !(hit[0] & 0xFF)) return 0;
    memcpy(at, end, sizeof(Vector3)), memcpy(n, nrm, sizeof(Vector3)), e->a = ent[0], e->b = ent[1];
    return *e == g_v ? 1 : 2;
}
void state(const char* tag, double t) {
    if (!there()) { util::log("hull: %s %.1f s: the plane is gone", tag, t); return; }
    const Vector3 v = velocity(g_v), at = game::coords(g_v), r = ENTITY::GET_ENTITY_ROTATION(g_v, 2);
    util::log("hull: %s %.1f s: speed %.1f (up %.1f) height %.0f pitch %.0f roll %.0f | dead %d wrecked %d drivable %d fire %d engine %.0f body %.0f tank %.0f pilot %s", tag, t,
              len(v), v.z, at.z, r.x * 57.3f, r.y * 57.3f, int(ENTITY::IS_ENTITY_DEAD(g_v)), int(VEHICLE::IS_VEHICLE_WRECKED(g_v)), int(VEHICLE::IS_VEHICLE_DRIVEABLE(g_v, FALSE, FALSE)),
              int(FIRE::IS_ENTITY_ON_FIRE(g_v)), VEHICLE::GET_VEHICLE_ENGINE_HEALTH(g_v), VEHICLE::GET_VEHICLE_BODY_HEALTH(g_v), VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH(g_v),
              !game::exists(g_pilot) ? "gone" : ENTITY::IS_ENTITY_DEAD(g_pilot) ? "dead" : PED::IS_PED_IN_ANY_VEHICLE(g_pilot, FALSE, FALSE, FALSE) ? "in" : "out");
}
Vector3 headIn(const Axes& a) {
    static const int kHead = hero::boneTag("SKEL_Head");
    return in(a, PED::GET_PED_BONE_COORDS(g_pilot, kHead, v3(0, 0, 0)));
}
void end() {
    labCam({}, {});
    if (g_pilot.valid()) game::deleteEntity(g_pilot);
    if (g_v.valid()) game::deleteEntity(g_v);
    g_v = Vehicle{}, g_pilot = Ped{};
}
void spawn(const std::string& model, float speed, float height) {
    end();
    rfly::reset();  // out of a flight still going on
    WAIT(0);
    const uint64_t key = util::modelKey(model);
    const Ped me = game::me();
    Vector3 at = game::coords(me);
    at.z = height;
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    put(at);
    WAIT(0);
    if (!game::loadModel(key, 6000)) { util::log("hull: %s: model not loaded", model.c_str()); return; }
    const Vector3 spot = game::offset(me, 25.f, 10.f, 0);
    const bool ok = game::createVehicle(key, spot, game::heading(me), &g_v);
    game::releaseModel(key);
    if (!ok) { util::log("hull: %s: not created", model.c_str()); return; }
    ENTITY::FREEZE_ENTITY_POSITION(g_v, TRUE);
    static const char* const kPilots[] = {"cs_y_valet_svr", "a_m_y_aa_genpop_casual_mixed_mid_00"};
    for (const char* p : kPilots) {
        const uint64_t k = util::modelKey(p);
        if (game::loadModel(k, 4000) && game::createPed(k, game::offset(me, 0, 3.f, 0), 0.f, &g_pilot)) break;
    }
    if (game::exists(g_pilot)) {
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(g_pilot, TRUE);
        PED::SET_PED_INTO_VEHICLE(g_pilot, g_v, -1);
    }
    VEHICLE::SET_VEHICLE_ENGINE_ON(g_v, TRUE, TRUE, FALSE);
    steps(.4);
    ENTITY::FREEZE_ENTITY_POSITION(g_v, FALSE);
    VEHICLE::SET_VEHICLE_FORWARD_SPEED(g_v, speed, FALSE);
    const Vector3 far_ = game::offset(g_v, 0, 9000.f, 0), zero{};
    if (game::exists(g_pilot)) TASK::TASK_PLANE_MISSION(g_pilot, g_v, Entity(), Entity(), far_, 4, speed, 50.f, -1.f, 300, zero, zero);
    engine::Vec3 mn{}, mx{};
    const bool box = hitbox::bounds(key, &mn, &mx);
    util::log("hull: %s: made, box %d x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f", model.c_str(), int(box), mn.x, mx.x, mn.y, mx.y, mn.z, mx.z);
    for (int i = 0; i < 6; ++i) {
        steps(.5);
        state(model.c_str(), (i + 1) * .5);
    }
}
void info(const std::string& tag) {
    if (!there()) return util::log("hull: no plane"), void();
    {   // where it is, and how high over the real ground there (a ray; none: nothing loaded, or under it)
        const Vector3 at = game::coords(g_v);
        Vector3 h{}, n{};
        const bool hit = game::rayHit(v3(at.x, at.y, at.z + 3), v3(at.x, at.y, at.z - 1500), 1, g_v, nullptr, &h, &n);
        Vector3 h2{};
        const bool above = game::rayHit(v3(at.x, at.y, at.z + 400), v3(at.x, at.y, at.z + 3), 1, g_v, nullptr, &h2, &n);
        util::log("hull: where: %.1f %.1f %.1f, %.0f m from you, over the ground %s, ground over it %s, dead %d, loaded %d, %.1f m/s", at.x, at.y, at.z, len(sub(at, game::coords(game::me()))), hit ? util::fmt("%.1f", at.z - h.z).c_str() : "none",
                  above ? util::fmt("%.1f", h2.z - at.z).c_str() : "none", int(ENTITY::IS_ENTITY_DEAD(g_v) & 0xff), int(ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY(g_v) & 0xff), len(velocity(g_v)));
        if (tag == "where") return;
    }
    const Axes a = axes(g_v);
    const Vector3 h = headIn(a), v = velocity(g_v), lv = turnIn(a, v), w = vh::invoke<Vector3>(kTurn, g_v);
    util::log("hull: %s: head x %.2f y %.2f z %.2f (pilot %d in seat %d) speed %.1f, in its axes %.1f %.1f %.1f, turning %.3f %.3f %.3f", tag.c_str(), h.x, h.y, h.z, int(game::exists(g_pilot)),
              int(VEHICLE::GET_PED_IN_VEHICLE_SEAT(g_v, -1) == g_pilot), len(v), lv.x, lv.y, lv.z, w.x, w.y, w.z);
    for (const char* b : {"seat_dside_f", "seat_pside_f", "windscreen", "window_lf", "window_rf", "engine", "engine_l", "engine_r", "door_dside_f", "door_pside_f", "exhaust", "propeller", "prop_1", "chassis", "bodyshell", "nose", "cockpit", "petroltank"}) {
        const int i = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(g_v, int(util::joaat(b)));
        if (i < 0) continue;
        const Vector3 q = in(a, ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(g_v, i));
        util::log("hull: %s: bone %s #%d at %.2f %.2f %.2f", tag.c_str(), b, i, q.x, q.y, q.z);
    }
}
// One frame's rays from the left to the centre line round the pilot's head, and three along it that show how far behind the collision is.
void rays(const std::string& tag, int flags, int options) {
    if (!there()) return;
    const Axes a = axes(g_v);
    const Vector3 h = headIn(a);
    const Vector3 lv = turnIn(a, velocity(g_v));
    static const float kUp[] = {-.9f, -.6f, -.4f, -.2f, 0, .2f}, kAlong[] = {-1.5f, -1, -.5f, 0, .5f, 1, 1.5f};
    std::string lines[6];
    int own = 0, other = 0, none = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 6; ++i) for (float y : kAlong) {
        Entity e;
        Vector3 at, n;
        const float z = h.z + kUp[i];
        const int k = rawRay(out(a, v3(-9.f, h.y + y, z)), out(a, v3(0, h.y + y, z)), flags, options, &e, &at, &n);
        k == 1 ? ++own : k == 2 ? ++other : ++none;
        if (k != 1) { lines[i] += k ? "  other" : "  -"; continue; }
        const Vector3 q = in(a, at), m = turnIn(a, n);
        lines[i] += util::fmt("  %.2f(%.2f %.2f %.2f)", q.x, m.x, m.y, m.z);
    }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    engine::Vec3 mn{}, mx{};
    hitbox::bounds(game::modelOf(g_v), &mn, &mx);
    std::string along;
    for (float z : {h.z - .4f, 0.f}) {  // from ahead and from behind, down the length of it
        for (int s : {1, -1}) {
            Entity e;
            Vector3 at, n;
            const int k = rawRay(out(a, v3(0, s * (std::max(mx.y, -mn.y) + 12.f), z)), out(a, v3(0, 0, z)), flags, options, &e, &at, &n);
            along += k == 1 ? util::fmt(" %s %.3f", s > 0 ? "nose" : "tail", in(a, at).y) : std::string(s > 0 ? " nose -" : " tail -");
        }
    }
    util::log("hull: %s: rays flags %d options %d speed %.1f: plane %d other %d none %d, 42 rays %.0f us; head %.2f %.2f %.2f;%s", tag.c_str(), flags, options, lv.y, own, other, none, us, h.x, h.y, h.z, along.c_str());
    for (int i = 0; i < 6; ++i) util::log("hull: %s: up %+.1f:%s", tag.c_str(), kUp[i], lines[i].c_str());
}
// vel: put where it is, with its speed, unfrozen, so the game itself carries you on.
// You put on its left side every frame. mode: now = where it is, ahead = where it will be next frame, attach = the game's own.
void hold(const std::string& mode, double secs, bool collide) {
    if (!there()) return;
    const Ped me = game::me();
    const Axes a0 = axes(g_v);
    const Vector3 h = headIn(a0);
    Entity e;
    Vector3 at, n;
    float side = -2.f;
    if (rawRay(out(a0, v3(-9, h.y - 1.f, h.z - .4f)), out(a0, v3(0, h.y - 1.f, h.z - .4f)), 2, 7, &e, &at, &n) == 1) side = in(a0, at).x;
    const Vector3 want = v3(side - .5f, h.y - 1.f, h.z - .4f);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(me, g_v, collide ? TRUE : FALSE);
    if (mode == "attach") ENTITY::ATTACH_ENTITY_TO_ENTITY(me, g_v, 0, want, v3(0, 0, 0), FALSE, FALSE, FALSE, FALSE, 2);
    static const int kPelvis = hero::boneTag("SKEL_Pelvis");
    const float before = len(velocity(g_v));
    float worst = 0, sum = 0, worstBody = 0, least = 1e9f, most = 0, dtMost = 0;
    int frames = 0, bad = 0;
    Vector3 first{};
    double last = util::now();
    float dt = 1 / 60.f;
    for (const double endAt = util::now() + secs; util::now() < endAt && there();) {
        superhuman::guardFor(3.0);
        const Axes a = axes(g_v);
        if (mode == "now") put(out(a, want));
        else if (mode == "vel") ENTITY::FREEZE_ENTITY_POSITION(me, FALSE), put(out(a, want)), ENTITY::SET_ENTITY_VELOCITY(me, velocity(g_v));
        else if (mode == "step") put(add(out(a, want), mul(velocity(g_v), MISC::GET_FRAME_TIME())));
        else if (mode == "ahead") put(add(out(a, want), mul(velocity(g_v), dt)));
        if (mode != "attach") ENTITY::SET_ENTITY_HEADING(me, game::heading(g_v));
        camTick();
        WAIT(0);
        dt = float(std::min(.1, util::now() - last)), last = util::now(), dtMost = std::max(dtMost, dt);
        if (!there()) break;
        const Axes b = axes(g_v);
        const Vector3 q = in(b, game::coords(me)), p = in(b, PED::GET_PED_BONE_COORDS(me, kPelvis, v3(0, 0, 0)));
        if (++frames < 4) { first = sub(p, q); continue; }
        const float off = len(sub(q, want)), body = len(sub(sub(p, q), first)), s = len(velocity(g_v));
        bad += off > .05f, worst = std::max(worst, off), sum += off, worstBody = std::max(worstBody, body), least = std::min(least, s), most = std::max(most, s);
        if (frames % 40 == 5) util::log("hull: hold %s: frame %d off %.3f (along %.3f) body against ped %.3f plane %.1f m/s, frame %.1f ms", mode.c_str(), frames, off, q.y - want.y, body, s, dt * 1000);
    }
    if (mode == "attach") ENTITY::DETACH_ENTITY(me, TRUE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    util::log("hull: hold %s collide %d: %d frames, off by %.3f on average and %.3f at worst, %d frames over 5 cm, body %.3f, plane %.1f before, %.1f..%.1f m/s, longest frame %.1f ms", mode.c_str(), int(collide), frames,
              frames > 3 ? sum / float(frames - 3) : 0.f, worst, bad, worstBody, before, least, most, dtMost * 1000);
    state("after hold", 0);
}
void boom(const std::string& how, double secs) {
    if (!there()) return;
    state(("before " + how).c_str(), 0);
    const Axes a = axes(g_v);
    engine::Vec3 mn{}, mx{};
    hitbox::bounds(game::modelOf(g_v), &mn, &mx);
    const Vector3 back = out(a, v3(0, mn.y * .5f, .5f));
    if (how == "explode") VEHICLE::EXPLODE_VEHICLE(g_v, TRUE, FALSE, Entity{});
    else if (how == "laser") VEHICLE::EXPLODE_VEHICLE(g_v, TRUE, FALSE, Entity{}), FIRE::ADD_EXPLOSION(a.o, 7, 1.f, TRUE, FALSE, .6f);
    else if (how == "engine") VEHICLE::SET_VEHICLE_ENGINE_HEALTH(g_v, -1.f);
    else if (how == "engine4000") VEHICLE::SET_VEHICLE_ENGINE_HEALTH(g_v, -4000.f);
    else if (how == "mix") {  // a harmless blast, on fire, and the engine out
        FIRE::ADD_EXPLOSION(back, 7, 0.f, TRUE, FALSE, .6f);
        FIRE::START_ENTITY_FIRE(g_v, 1.f, 0, 0);
        VEHICLE::SET_VEHICLE_ENGINE_HEALTH(g_v, -1.f);
    } else if (how == "fire") FIRE::START_ENTITY_FIRE(g_v, 1.f, 0, 0);
    else if (how == "effect") FIRE::ADD_EXPLOSION(back, 7, 0.f, TRUE, FALSE, .6f);
    else if (how == "effectproof") ENTITY::SET_ENTITY_INVINCIBLE(g_v, TRUE), FIRE::ADD_EXPLOSION(back, 7, 1.f, TRUE, FALSE, .6f);
    else return util::log("hull: boom explode|laser|engine|engine4000|fire|effect|effectproof"), void();
    const double t0 = util::now();
    for (double next = .1; util::now() - t0 < secs;) {
        step();
        if (util::now() - t0 >= next) state(how.c_str(), util::now() - t0), next += next < .6 ? .25 : 1.;
        if (!there()) break;
    }
}
// Which frame time does the plane really move by? For each frame: its way / its speed, against what a script can know beforehand.
void clock(int frames) {
    if (!there()) return;
    const uint64_t hash = 0;
    (void)hash;
    double last = util::now(), prevReal = 0;
    float prevTrue = 0;
    double e[6] = {}, w[6] = {};
    int gt = MISC::GET_GAME_TIMER();
    float gtPrev = 0;
    std::string some;
    for (int i = 0; i < frames && there(); ++i) {
        const Vector3 p0 = game::coords(g_v), v = velocity(g_v);
        const float ft = MISC::GET_FRAME_TIME();
        put(game::offset(g_v, g_side.x, g_side.y, g_side.z));
        WAIT(0);
        const double t = util::now(), real = t - last;
        last = t;
        const int g = MISC::GET_GAME_TIMER();
        const float timer = float(g - gt) / 1000.f;
        gt = g;
        const float after = MISC::GET_FRAME_TIME(), moved = len(sub(game::coords(g_v), p0)) / std::max(1.f, len(add(v, velocity(g_v))) * .5f);
        const double guess[6] = {ft, prevReal, prevTrue, (ft + prevReal) * .5, after, gtPrev};
        if (i > 3) for (int k = 0; k < 6; ++k) { const double d = std::fabs(guess[k] - moved) * 58; e[k] += d, w[k] = std::max(w[k], d); }
        if (i > 10 && i < 40) some += util::fmt(" %.1f/%.1f/%.1f/%.1f", moved * 1000, ft * 1000, prevReal * 1000, after * 1000);
        prevReal = real, prevTrue = moved, gtPrev = timer;
    }
    util::log("hull: clock: off (m at 58 m/s, average/worst): frame time before %.3f/%.3f, last real %.3f/%.3f, last true %.3f/%.3f, mean of first two %.3f/%.3f, frame time after %.3f/%.3f, last game timer %.3f/%.3f",
              e[0] / (frames - 4), w[0], e[1] / (frames - 4), w[1], e[2] / (frames - 4), w[2], e[3] / (frames - 4), w[3], e[4] / (frames - 4), w[4], e[5] / (frames - 4), w[5]);
    util::log("hull: clock true/before/last real/after ms:%s", some.c_str());
}
void traffic(double secs) {
    std::map<std::string, int> seen;
    std::vector<Entity> all(1024);
    const double t0 = util::now();
    while (util::now() - t0 < secs) {
        const int n = std::min(worldGetAll(VH_WORLD_VEHICLES, all.data(), int(all.size())), int(all.size()));
        int planes = 0;
        for (int i = 0; i < n; ++i) {
            if (all[i] == g_v || !game::exists(all[i])) continue;
            const models::Model* m = models::find(models::VEHICLES, game::modelOf(all[i]));
            if (!m || (m->category != "Planes" && m->category != "Helicopters" && m->name != "lazer" && m->name != "crake")) continue;
            const float up = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(all[i], FALSE), s = len(velocity(all[i]));
            const std::string key = m->name + (up > 15.f ? " flying" : " on the ground");
            if (!seen[key]++) util::log("hull: traffic: %s, %.0f m away, %.0f m up, %.0f m/s, driver %d", key.c_str(), len(sub(game::coords(all[i]), game::coords(game::me()))), up, s, int(VEHICLE::GET_PED_IN_VEHICLE_SEAT(all[i], -1).valid()));
            ++planes;
        }
        if (n < 0) { util::log("hull: traffic: worldGetAll isn't available"); return; }
        for (const double w = util::now() + 1.; util::now() < w;) WAIT(0);
    }
    std::string s;
    for (auto& k : seen) s += util::fmt(" %s x%d;", k.first.c_str(), k.second);
    util::log("hull: traffic: %.0f s:%s", secs, s.empty() ? " nothing that flies" : s.c_str());
}
// fx NAME...: each started looped on the plane (or you, without one) for half a second: a handle, and whether it's still running
void fx(const std::vector<std::string>& t) {
    for (int i = 0; i < 120 && !pfx::ready(); ++i) step();
    for (size_t i = 2; i < t.size(); ++i) {
        const Entity e = there() ? Entity(g_v) : Entity(game::me());
        GRAPHICS::USE_PARTICLE_FX_ASSET(int(0xC27BFEA1u));
        const int h = vh::invoke<int>(0x5841BD5608DDAE5Full, int(util::joaat(t[i].c_str())), e, v3(0, 2.f, .5f), Vector3{}, 1.f, FALSE, FALSE, FALSE, FALSE, 0);
        const bool now = h > 0 && GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(h);
        steps(.5);
        const bool later = h > 0 && GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(h);
        util::log("hull: fx %s: handle %d, there %d, after half a second %d", t[i].c_str(), h, int(now), int(later));
        if (later) GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE);
    }
}
// The plane itself carried along a path, with you and the camera put with it in the same tick.
// carry SPEED SECS [none|explode|exp7|exp8|exp9|mix [AT]] [show NAME...]: what goes off after AT s; then let go with its speed for 3 s.
void carry(float speed, double secs, const std::string& what, double at, const std::vector<std::string>& show) {
    if (!there()) return;
    const Ped me = game::me();
    const Axes a0 = axes(g_v);
    const Vector3 h = headIn(a0), turn = ENTITY::GET_ENTITY_ROTATION(g_v, 2), vel = mul(a0.f, speed), start = a0.o;
    engine::Vec3 mn{}, mx{};
    hitbox::bounds(game::modelOf(g_v), &mn, &mx);
    Entity e;
    Vector3 hit, n;
    float side = -2.f;
    if (rawRay(out(a0, v3(-9, h.y - .8f, h.z - .3f)), out(a0, v3(0, h.y - .8f, h.z - .3f)), 2, 4, &e, &hit, &n) == 1) side = in(a0, hit).x;
    const Vector3 want = v3(side - 1.f, h.y - .8f, h.z - .3f);
    labCam({}, {});
    const int cam = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
    CAM::SET_CAM_ACTIVE(cam, TRUE);
    CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(me, g_v, FALSE);
    PED::SET_PED_CAN_RAGDOLL(me, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
    static const int kBones[2] = {hero::boneTag("SKEL_Pelvis"), hero::boneTag("SKEL_Head")};
    Vector3 pos = a0.o, first[2]{}, plane0{};
    float worst[2] = {}, worstPlane = 0, worstPilot = 0;
    Vector3 pilot0{};
    int frames = 0, hidden = 0, live = 0;
    bool done = what.empty() || what == "none";
    double last = util::now(), nextShow = 1.;
    size_t shown = 0;
    std::vector<int> fx;
    int repeat = 0;
    float repeatSize = 1.f;
    double repeatTill = 0;
    const double t0 = util::now();
    double nextState = at + .1;
    while (util::now() - t0 < secs && there()) {
        superhuman::guardFor(3.0);
        const double now = util::now();
        pos = add(pos, mul(vel, float(std::min(.1, now - last)))), last = now;
        ENTITY::FREEZE_ENTITY_POSITION(g_v, TRUE);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_v, pos, FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_ROTATION(g_v, turn, 2, FALSE);
        Axes a = a0;
        a.o = pos;
        put(out(a, want));
        ENTITY::SET_ENTITY_HEADING(me, game::heading(g_v));
        const Vector3 eye = out(a, v3(want.x - 3.2f - mx.x * .15f, h.y + 2.2f, h.z + .7f)), d = sub(out(a, v3(want.x * .6f, h.y - .8f, h.z - .3f)), eye);
        CAM::SET_CAM_COORD(cam, eye, FALSE);
        CAM::SET_CAM_ROT(cam, v3(std::atan2(d.z, std::sqrt(d.x * d.x + d.y * d.y)), 0, std::atan2(-d.x, d.y)), 2, FALSE);
        CAM::SET_CAM_FOV(cam, 50.f);
        for (int f : fx) GRAPHICS::SET_PARTICLE_FX_LOOPED_OFFSETS(f, out(a, v3(want.x + .7f, h.y + 1.f, h.z)), Vector3{});
        if (!done && now - t0 >= at) {
            done = true;
            const Vector3 back = out(a, v3(0, mn.y * .45f, .3f));
            if (what == "explode") VEHICLE::EXPLODE_VEHICLE(g_v, TRUE, FALSE, Entity{});
            else if (what.substr(0, 3) == "exp") FIRE::ADD_EXPLOSION(back, atoi(what.c_str() + 3), 1.f, TRUE, FALSE, .6f);
            else if (what == "mix") FIRE::ADD_EXPLOSION(back, 7, 0.f, TRUE, FALSE, .6f), FIRE::START_ENTITY_FIRE(g_v, 1.f, 0, 0);
            util::log("hull: carry: %s now", what.c_str());
        }
        if (repeat && now < repeatTill) {  // NAME@SCALE@r: again every tick for .15 s, a frame ahead
            GRAPHICS::USE_PARTICLE_FX_ASSET(int(0xC27BFEA1u));
            vh::invoke<int>(0xAEF262DAD70A4BA1ull, repeat, add(out(a, v3(want.x + .7f, h.y + 1.f, h.z)), mul(vel, .017f)), Vector3{}, repeatSize, FALSE, FALSE, FALSE, FALSE, 0);
        }
        if (shown < show.size() && now - t0 >= nextShow && pfx::ready()) {  // each name: looped at a moving point, and once there and again half a second later
            for (int f : fx) GRAPHICS::STOP_PARTICLE_FX_LOOPED(f, FALSE), GRAPHICS::REMOVE_PARTICLE_FX(f, FALSE);
            fx.clear();
            const size_t mark = show[shown].find('@');  // NAME@SCALE
            const int name = int(util::joaat(show[shown].substr(0, mark).c_str()));
            const float size = mark == std::string::npos ? 1.f : float(atof(show[shown].c_str() + mark + 1));
            const Vector3 p = out(a, v3(want.x + .7f, h.y + 1.f, h.z));
            GRAPHICS::USE_PARTICLE_FX_ASSET(int(0xC27BFEA1u));
            const int loop = vh::invoke<int>(0x98DF1D7AC33CD18Cull, name, p, Vector3{}, size, FALSE, FALSE, FALSE, FALSE, 0);
            GRAPHICS::USE_PARTICLE_FX_ASSET(int(0xC27BFEA1u));
            const bool on = show[shown].find("@e") != std::string::npos;  // NAME@SCALE@e: on the plane itself instead of at the point
            if (shown == 0) util::log("hull: once on an entity: %s", game::nativeOk(0x0D53A3B8DA0809D2ull) ? "known" : "missing");
            const int once = on ? vh::invoke<int>(0x0D53A3B8DA0809D2ull, name, g_v, v3(want.x + .7f, h.y + 1.f, h.z), Vector3{}, size, FALSE, FALSE, FALSE)
                                : vh::invoke<int>(0xAEF262DAD70A4BA1ull, name, p, Vector3{}, size, FALSE, FALSE, FALSE, FALSE, 0);
            if (loop > 0) fx.push_back(loop);
            repeat = show[shown].find("@r") != std::string::npos ? name : 0, repeatSize = size, repeatTill = now + .15;
            util::log("hull: show %s: looped %d, once %d", show[shown].c_str(), loop, once);
            ++shown, nextShow += 1.;
        }
        WAIT(0);
        if (!there()) break;
        ++frames;
        const Axes b = axes(g_v);
        if (!ENTITY::IS_ENTITY_VISIBLE(g_v)) ++hidden;
        for (int k = 0; k < 2; ++k) {
            const Vector3 q = in(b, PED::GET_PED_BONE_COORDS(me, kBones[k], v3(0, 0, 0)));
            if (frames == 30) first[k] = q;
            if (frames > 30) worst[k] = std::max(worst[k], len(sub(q, first[k])));
        }
        if (game::exists(g_pilot) && !ENTITY::IS_ENTITY_DEAD(g_pilot)) {
            const Vector3 q = headIn(b);
            if (frames == 30) pilot0 = q;
            if (frames > 30) worstPilot = std::max(worstPilot, len(sub(q, pilot0))), ++live;
        }
        worstPlane = std::max(worstPlane, len(sub(b.o, pos)));
        if (done && what != "none" && !what.empty() && util::now() - t0 >= nextState) state(("carried, " + what).c_str(), util::now() - t0 - at), nextState += nextState < at + .6 ? .4 : 1.;
    }
    util::log("hull: carry %.0f m/s %s: %d frames, %.0f m; hips off by %.3f and head %.3f at most, pilot's head %.3f (%d frames), plane from where it was put %.3f, frames hidden %d, ragdoll %d, health %d", speed, what.c_str(), frames, len(sub(pos, start)),
              worst[0], worst[1], worstPilot, live, worstPlane, hidden, int(PED::IS_PED_RAGDOLL(me)), ENTITY::GET_ENTITY_HEALTH(me));
    for (int f : fx) GRAPHICS::STOP_PARTICLE_FX_LOOPED(f, FALSE), GRAPHICS::REMOVE_PARTICLE_FX(f, FALSE);
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0), CAM::DESTROY_CAM(cam, FALSE);
    PED::SET_PED_CAN_RAGDOLL(me, TRUE);
    if (!there()) return;
    ENTITY::FREEZE_ENTITY_POSITION(g_v, FALSE);
    ENTITY::SET_ENTITY_VELOCITY(g_v, vel);
    for (int i = 0; i < 3; ++i) steps(i ? 1. : .3), state("let go", i ? i + .3 : .3);
}
// Which of a few calls this game knows, and what they say about a model (the plane there now).
void ask() {
    if (!there()) return;
    const Hash key = ENTITY::GET_ENTITY_MODEL(g_v);
    const uint64_t kPlane = 0xA0948AB42D7BA0DEull, kHeli = 0xDCE4334788AF94EAull, kClass = 0x29439776AAA00A62ull, kSmash = 0x9E5B5E4D2CCD2259ull;
    util::log("hull: ask: is a plane: %s %d, is a heli: %s %d, class: %s %d, smash: %s, damage: %s", game::nativeOk(kPlane) ? "known" : "missing", game::nativeOk(kPlane) ? vh::invoke<BOOL>(kPlane, key) : -1,
              game::nativeOk(kHeli) ? "known" : "missing", game::nativeOk(kHeli) ? vh::invoke<BOOL>(kHeli, key) : -1, game::nativeOk(kClass) ? "known" : "missing",
              game::nativeOk(kClass) ? vh::invoke<int>(kClass, g_v) : -1, game::nativeOk(kSmash) ? "known" : "missing", game::nativeOk(0xA1DD317EA8FD4F29ull) ? "known" : "missing");
    const Axes a = axes(g_v);
    const Vector3 seat = in(a, ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(g_v, ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(g_v, int(util::joaat("seat_dside_f"))))), head = headIn(a);
    util::log("hull: ask: seat bone %.2f %.2f %.2f, pilot's head %.2f %.2f %.2f, head from seat %.2f %.2f %.2f", seat.x, seat.y, seat.z, head.x, head.y, head.z, head.x - seat.x, head.y - seat.y, head.z - seat.z);
    std::string w;
    for (int i = 0; i < 10; ++i) {
        const bool was = VEHICLE::IS_VEHICLE_WINDOW_INTACT(g_v, i);
        if (was) VEHICLE::REMOVE_VEHICLE_WINDOW(g_v, i);
        w += util::fmt(" %d:%d", i, int(was));
    }
    steps(.3);
    w += " -> after";
    for (int i = 0; i < 10; ++i) w += util::fmt(" %d:%d", i, int(VEHICLE::IS_VEHICLE_WINDOW_INTACT(g_v, i)));
    util::log("hull: ask: windows intact%s", w.c_str());
}
// The skin round the cockpit in its axes, with glass (4) and without (7): from above along the middle, and from the left at heights.
void skin(float y0, float y1, float z0, float z1) {
    if (!there()) return;
    ENTITY::FREEZE_ENTITY_POSITION(g_v, TRUE);
    WAIT(0), WAIT(0);
    const Axes a = axes(g_v);
    const auto one = [&](Vector3 from, Vector3 to, int opt) {
        Entity e;
        Vector3 hit, n;
        if (rawRay(out(a, from), out(a, to), 2, opt, &e, &hit, &n) != 1) return std::string("   -  ");
        const Vector3 q = in(a, hit);
        return util::fmt("%6.2f", from.x == to.x ? q.z : q.x) + (e == g_v ? "" : "!");
    };
    for (int opt : {4, 7}) {
        std::string s;
        for (float y = y0; y <= y1; y += .3f) s += util::fmt(" %.1f:", y) + one(v3(0, y, 6), v3(0, y, -6), opt);
        util::log("hull: skin from above, options %d:%s", opt, s.c_str());
        for (float z = z1; z >= z0; z -= .3f) {
            s.clear();
            for (float y = y0; y <= y1; y += .6f) s += util::fmt(" %.1f:", y) + one(v3(-9, y, z), v3(0, y, z), opt);
            util::log("hull: skin from the left at %.1f up, options %d:%s", z, opt, s.c_str());
        }
    }
    ENTITY::FREEZE_ENTITY_POSITION(g_v, FALSE);
}
}  // namespace
// hull spawn MODEL [SPEED] [HEIGHT] | info | rays [FLAGS] [OPTIONS] | frozen (rays with it held still) | hold now|ahead|attach [SECS] [0|1 collide]
// hull boom HOW [SECS] | traffic [SECS] | fx NAME... | side R F U | fly SECS | end
void run(const std::vector<std::string>& t) {
    const auto arg = [&](size_t i) { return i < t.size() ? t[i] : std::string(); };
    const auto num = [&](size_t i, double d) { return arg(i).empty() ? d : atof(arg(i).c_str()); };
    const std::string c = arg(1);
    if (c == "spawn") spawn(arg(2), float(num(3, 70)), float(num(4, 600)));
    else if (c == "info" || c == "where") info(c);
    else if (c == "rays") rays("moving", int(num(2, 2)), int(num(3, 7)));
    else if (c == "frozen") {
        if (!there()) return;
        const Vector3 v = velocity(g_v);
        ENTITY::FREEZE_ENTITY_POSITION(g_v, TRUE);
        steps(.4);
        rays("still", int(num(2, 2)), int(num(3, 7)));
        ENTITY::FREEZE_ENTITY_POSITION(g_v, FALSE);
        ENTITY::SET_ENTITY_VELOCITY(g_v, v);
        steps(.4);
    } else if (c == "hold") hold(arg(2), num(3, 5), arg(4) == "1");
    else if (c == "boom") boom(arg(2), num(3, 12));
    else if (c == "traffic") traffic(num(2, 60));
    else if (c == "fx") fx(t);
    else if (c == "ask") ask();
    else if (c == "take") {  // take [M]: the nearest aircraft of the game's own (M: at least that high up) is the one from here on
        end();
        std::vector<Entity> all(1024);
        const int n = std::min(worldGetAll(VH_WORLD_VEHICLES, all.data(), int(all.size())), int(all.size()));
        float best = 1e9f;
        for (int i = 0; i < n; ++i) {
            const models::Model* m = game::exists(all[i]) ? models::find(models::VEHICLES, game::modelOf(all[i])) : nullptr;
            if (!m || m->category != "Planes" || ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(all[i], FALSE) < float(num(2, 15))) continue;
            const float far_ = len(sub(game::coords(all[i]), game::coords(game::me())));
            if (far_ < best) best = far_, g_v = all[i], util::log("hull: take: %s, %.0f m away, %.0f m/s", m->name.c_str(), far_, len(velocity(all[i])));
        }
        if (best > 1e8f) util::log("hull: take: none");
    }
    else if (c == "skin") skin(float(num(2, 0)), float(num(3, 5)), float(num(4, -1)), float(num(5, 2)));
    else if (c == "chase") {  // chase BACK RIGHT UP: you behind it, facing its way, free to start flying (hero fly)
        if (!there()) return;
        const Ped me = game::me();
        put(add(game::offset(g_v, float(num(3, 0)), -float(num(2, 60)), float(num(4, 0))), mul(velocity(g_v), MISC::GET_FRAME_TIME())));
        ENTITY::SET_ENTITY_HEADING(me, game::heading(g_v));
        ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
        ENTITY::SET_ENTITY_VELOCITY(me, velocity(g_v));
    } else if (c == "look") {  // look: the flight's camera turns to it
        if (there()) rfly::labLookAt(game::coords(g_v));
    } else if (c == "watch") {  // watch R F U TOR TOF TOU: a camera fixed to the plane, until: watch
        // The flight's camera is the one before: it shows again when this one goes, so rendering stays on.
        if (g_cam >= 0) CAM::SET_CAM_ACTIVE(g_cam, FALSE), CAM::DESTROY_CAM(g_cam, FALSE), g_cam = -1;
        if (t.size() < 4) return;
        labCam(v3(float(num(2, 0)), float(num(3, 0)), float(num(4, 0))), v3(float(num(5, 0)), float(num(6, 0)), float(num(7, 0))));
        camTick();
    }
    else if (c == "win") { if (there()) VEHICLE::REMOVE_VEHICLE_WINDOW(g_v, int(num(2, 0))); }
    else if (c == "carry") carry(float(num(2, 100)), num(3, 5), arg(4), num(5, 1.5), {});
    else if (c == "show" || c == "show0") carry(c == "show" ? 60.f : 0.f, 2. + double(t.size() - 2), "none", 0, std::vector<std::string>(t.begin() + 2, t.end()));
    else if (c == "clock") clock(int(num(2, 240)));
    else if (c == "side") g_side = v3(float(num(2, -25)), float(num(3, 0)), float(num(4, 0)));
    else if (c == "fly") steps(num(2, 1));
    else if (c == "cam") {  // cam R F U TOR TOF TOU: a camera riding along with the plane; none = the game's again
        labCam(v3(float(num(2, 0)), float(num(3, 0)), float(num(4, 0))), v3(float(num(5, 0)), float(num(6, 0)), float(num(7, 0))));
    } else if (c == "health") {  // health ENGINE BODY: of the last vcreate or the plane: set, read back
        static Entity car{};  // health new: a fresh one from the last vcreate
        if (arg(2) == "new") { const auto cars = game::nearbyVehicles(30, 1); car = cars.empty() ? Entity{} : Entity(cars[0]); return; }
        const Vehicle v = there() ? g_v : Vehicle(car);
        if (!game::exists(v)) return;
        const float e0 = VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v), b0 = VEHICLE::GET_VEHICLE_BODY_HEALTH(v);
        VEHICLE::SET_VEHICLE_ENGINE_HEALTH(v, float(num(2, .5))), VEHICLE::SET_VEHICLE_BODY_HEALTH(v, float(num(3, .5)));
        const float e1 = VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v), b1 = VEHICLE::GET_VEHICLE_BODY_HEALTH(v);
        for (const double w = util::now() + 1.5; util::now() < w;) WAIT(0);
        util::log("hull: health engine %.3f -> %.3f, %.3f later; body %.3f -> %.3f, %.3f later", e0, e1, VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v), b0, b1, VEHICLE::GET_VEHICLE_BODY_HEALTH(v));
    } else if (c == "end") {
        end();
        ENTITY::FREEZE_ENTITY_POSITION(game::me(), FALSE);
    }
}
}  // namespace labhull
#endif
