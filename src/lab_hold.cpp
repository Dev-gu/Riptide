// Lab only (KEROSENE_LAB): a person or a vehicle held in the air, spun, thrown. The tests for 1.23.0's flying grabs.
#ifdef KEROSENE_LAB
#include "kerosene.h"
#include "rflight.h"

#include <algorithm>
#include <cmath>

namespace features { bool burstHeadOf(const Ped& me, const Entity& e, int way = 2); }
namespace labhold {
namespace {
using rflight::V;
using rflight::kD;
Vector3 toGame(const V& v) { return game::vec(float(-v.x), float(v.z), float(v.y)); }
V toSim(Vector3 v) { return {-double(v.x), double(v.z), double(v.y)}; }
V unit(V a) { const double l = rflight::length(a); return l > 1e-9 ? a * (1 / l) : V{0, 1, 0}; }

float fromDeg(double deg) { return float(game::rotIsDegrees() ? deg : deg * kD); }

enum Mode { None, Feet, Shoulder, Car, Letting, Flying } g_mode = None, g_was = None;
Entity g_e;
Vector3 g_go{};
int g_frames = 0, g_way = 0;
double g_t = 0, g_spin = 0, g_rate = 0, g_ang = 0, g_lift = 0, g_logAt = 0, g_worst = 0;
Vector3 g_ankleWas{};
flightpose::Fit g_fit;
float g_len = 2;
rflight::Body hanging(double t, double out) {
    using namespace rflight;
    Body b;
    const double sway = 6 * std::sin(t * 2.3);
    for (int s = 0; s < 2; ++s) {
        const double m = s ? -1 : 1;  // left +X
        // Arms past the head, a little apart; out: 0 hanging, 1 flung straight out.
        const Q arm = mul(axis({1, 0, 0}, (1 - out) * -18 + sway), axis({0, 0, 1}, m * (72 + 10 * std::sin(t * 1.7 + s))));
        Side& o = b.side[s];
        o.clavicle = axis({0, 0, 1}, m * 20), o.upperArm = arm;
        const Q fore = mul(arm, axis({0, 1, 0}, -m * (14 + 6 * std::sin(t * 3.1 + s * 2))));
        o.forearm = o.straight = o.hand = fore;
        for (int k = 0; k < 3; ++k) o.fingers[k] = o.thumb[k] = fore;
        o.thigh = axis({0, 0, 1}, m * 4), o.calf = o.thigh, o.foot = mul(o.calf, axis({1, 0, 0}, 40)), o.toe = o.foot;
    }
    b.neck = axis({1, 0, 0}, -10 - sway), b.head = axis({1, 0, 0}, -22 - sway);
    return b;
}
void turnTo(const Entity& e, V up, V ahead, Vector3 at, Vector3 own) {  // own: where `at` is in its own axes (right, ahead, up)
    up = unit(up), ahead = unit(ahead + up * -rflight::dot(up, ahead));
    const V left = rflight::cross(up, ahead);
    const Vector3 r = toGame(left * -1), a = toGame(ahead), u = toGame(up);
    const Vector3 p = game::vec(at.x - r.x * own.x - a.x * own.y - u.x * own.z, at.y - r.y * own.x - a.y * own.y - u.y * own.z, at.z - r.z * own.x - a.z * own.y - u.z * own.z);
    const double pitch = std::asin(rflight::clampd(a.z, -1, 1));
    double roll = 0, turn = 0;
    if (std::fabs(a.z) < .9999998f) roll = std::atan2(-r.z, u.z), turn = std::atan2(-a.x, a.y);
    else turn = std::atan2(r.y, r.x);
    ENTITY::FREEZE_ENTITY_POSITION(e, g_mode != Letting);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, p, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(e, game::vec(fromDeg(pitch / kD), fromDeg(roll / kD), fromDeg(turn / kD)), 2, FALSE);
}
}  // namespace

void start(const std::string& how, const Entity& e, double spin) {
    if (!game::exists(e)) return util::log("lab: hold: nobody there");
    g_e = e, g_t = g_ang = g_rate = g_lift = g_worst = 0, g_spin = spin;
    g_mode = how == "veh" ? Car : how == "shoulder" ? Shoulder : Feet;
    if (g_mode == Car) {
        engine::Vec3 mn{}, mx{};
        g_len = hitbox::bounds(game::modelOf(e), &mn, &mx) ? -mn.y : 2.f;
        util::log("lab: hold: vehicle, rear %.2f m behind the middle", g_len);
    } else {
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(e, FALSE, FALSE);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
        PED::SET_PED_CAN_RAGDOLL(e, FALSE);
    }
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(e, game::me(), FALSE);
}
void spin(double s) { g_spin = s; }
void way(int w) { g_way = w; }
void letGo(double speed, double up) {
    if (g_mode == None || g_mode == Flying) return;
    const Vector3 d = game::offset(game::me(), 0, 1, 0), o = game::coords(game::me());
    const float dx = d.x - o.x, dy = d.y - o.y, l = std::max(.01f, std::hypot(dx, dy));
    const Vector3 v = game::vec(float(dx / l * speed), float(dy / l * speed), float(up));
    g_go = v, g_frames = 0;
    if (g_mode == Car || g_way == 1) {
        if (g_mode != Car) flightpose::endOther(), PED::SET_PED_CAN_RAGDOLL(g_e, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(g_e, FALSE);
        if (speed > 0) hero::throwAt(g_e, v, game::vec(0, 0, 5.f));
        g_mode = Flying, g_t = 0, g_logAt = 0;
    } else {  // limp first, out of the pose they are in, and only then ours no longer
        PED::SET_PED_CAN_RAGDOLL(g_e, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(g_e, FALSE);
        vh::invoke<void>(0xF5B6A5D706FBD80Full, g_e, 1.0f, FALSE);
        g_was = g_mode, g_mode = Letting;
    }
    util::log("lab: hold: let go at %.0f m/s, health %d", speed, ENTITY::GET_ENTITY_HEALTH(g_e));
}
void head() {
    const int was = ENTITY::GET_ENTITY_HEALTH(g_e);
    const bool ok = features::burstHeadOf(game::me(), g_e);
    util::log("lab: hold: head burst %d, health %d", ok, was);
    g_logAt = 0;
}
void end() {
    if (g_mode == None) return;
    flightpose::endOther();
    if (game::exists(g_e)) ENTITY::FREEZE_ENTITY_POSITION(g_e, FALSE);
    g_mode = None;
}
void tick(const Ped& me, float dt) {
    if (g_mode == None) return;
    if (!game::exists(g_e)) { util::log("lab: hold: they are gone"); g_mode = None; return; }
    g_t += dt;
    if (g_mode == Flying) {
        if (g_t > 8) { g_mode = None; return; }
        if (g_t < g_logAt) return;
        g_logAt = g_t + .25;
        const Vector3 p = game::coords(g_e);
        util::log("lab: hold: thrown %.2f s: %.1f m/s, z %.1f, limp %d dead %d health %d", g_t, ENTITY::GET_ENTITY_SPEED(g_e), p.z,
                  ENTITY::IS_ENTITY_A_PED(g_e) ? PED::IS_PED_RAGDOLL(g_e) & 0xff : -1, ENTITY::IS_ENTITY_DEAD(g_e) & 0xff, ENTITY::GET_ENTITY_HEALTH(g_e));
        return;
    }
    if (g_mode == Letting) {
        const bool limp = PED::IS_PED_RAGDOLL(g_e) & 0xff;
        ++g_frames;
        util::log("lab: hold: letting go, frame %d: limp %d, %.1f m/s, health %d", g_frames, limp, ENTITY::GET_ENTITY_SPEED(g_e), ENTITY::GET_ENTITY_HEALTH(g_e));
        if (limp || g_frames > 12) {
            static int pushed = 0;
            if (g_way != 2 || pushed) flightpose::endOther();
            ENTITY::SET_ENTITY_VELOCITY(g_e, g_go);
            if (++pushed >= 4) pushed = 0, g_mode = Flying, g_t = 0, g_logAt = 0;
            return;
        }
    }
    const Mode mode = g_mode == Letting ? g_was : g_mode;
    g_rate += (g_spin - g_rate) * (1 - std::exp(-1.6 * dt)), g_ang += g_rate * 360 * dt;
    const Vector3 o = game::coords(me), f = game::offset(me, 0, 1, 0);
    V ahead = toSim(game::vec(f.x - o.x, f.y - o.y, 0));
    ahead = rflight::rot(rflight::axis({0, 1, 0}, g_ang), unit(ahead));
    const double out = std::min(1., std::fabs(g_rate) * 1.4);
    if (mode == Car) {
        const V grip = toSim(o) + ahead * .75;
        turnTo(g_e, {0, 1, 0}, ahead, toGame(grip), game::vec(0, -g_len, 0));
    } else {
        rflight::Body b = mode == Feet ? hanging(g_t, out) : rflight::Body{};
        if (mode == Shoulder) for (int s = 0; s < 2; ++s) {
            const double m = s ? -1 : 1;
            rflight::Side& a = b.side[s];
            a.upperArm = rflight::axis({0, 0, 1}, -m * 70), a.forearm = a.straight = a.hand = rflight::mul(rflight::axis({1, 0, 0}, -50), a.upperArm);
            for (int k = 0; k < 3; ++k) a.fingers[k] = a.thumb[k] = a.hand;
        }
        if (!flightpose::showOther(g_e, b, 1.f, &g_fit)) {
            if (g_t > g_logAt) g_logAt = g_t + 1, util::log("lab: hold: not posed: %s", flightpose::state().c_str());
        }
        if (mode == Feet) {  // down from the ankles at rest, straight out when it spins
            const V grip = toSim(o) + ahead * .5 + V{0, -.1, 0}, way = unit(ahead * out + V{0, -(1 - out), 0} + V{0, -.12, 0});
            const V hips = grip + way * .9, face = rflight::cross(way, rflight::cross({0, 1, 0}, ahead));
            turnTo(g_e, way, face, toGame(hips), g_fit.hips);
        } else turnTo(g_e, {0, 1, 0}, ahead * -1, toGame(toSim(o) + ahead * .75), g_fit.hips);
        static const int kFoot = hero::boneTag("SKEL_L_FOOT");
        const Vector3 a = game::bone(g_e, kFoot);
        const double d = rflight::length(toSim(a) + (toSim(o) + ahead * .5 + V{0, -.1, 0}) * -1);
        if (g_t > 1) g_worst = std::max(g_worst, d);
    }
    if (g_t > g_logAt) {
        g_logAt = g_t + .5;
        util::log("lab: hold: %.1f s, %.2f turns/s, you %.0f m/s, foot %.2f m from your hands at worst, limp %d health %d", g_t, g_rate, ENTITY::GET_ENTITY_SPEED(me), g_worst,
                  mode == Car ? -1 : PED::IS_PED_RAGDOLL(g_e) & 0xff, ENTITY::GET_ENTITY_HEALTH(g_e));
        g_worst = 0;
    }
}
}  // namespace labhold
#endif
