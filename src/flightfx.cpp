// Riptide Flight's ground effects: the dust that rolls out when you take off and land, and the cracks a hard landing
// leaves, after the Riptide Flight app's (main.js, "landing").
//
// Everything here is in the game's world (1.20.1; 1.20.0 drew them over the picture). Dust: the game's own dust particles,
// from a ring of sources sent rolling out over the ground, so what they shed hangs, drifts and is lit like any dust there.
// Cracks: the app's eleven arms and their branches laid on the ground as the game's own marks (decals), one after another
// so they shoot out from under you, and broken pieces of ground pushed up along them. Both are gone after 12 seconds.
#include "kerosene.h"

#include <cmath>
#include <vector>

namespace flightfx {
namespace {
constexpr float kPi = 3.14159265f;
Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float len(Vector3 a) { return std::sqrt(dot(a, a)); }
float clampf(float v, float a, float b) { return std::max(a, std::min(b, v)); }
// The app's own random numbers, so every arm and piece lands where it does there.
double hash(double a, double b, double c) {
    const double s = std::sin(a * 127.1 + b * 311.7 + c * 74.7) * 43758.5453;
    return s - std::floor(s);
}

Settings g_set;
}  // namespace
float g_markTint = 1.f;  // how bright the marks are: 1 as drawn, 0 black (white types like the plain bar E7E5BA92 take any grey)
namespace {
// The lab's own choices; -1 and 0: what's below. crackMode 0: a mark for every stretch of every crack; 1: one mark, the whole picture; 2: the game's trails.
Look g_look{-1, 0u, 1.f, 0u, 0u, 1.f, false};
Ring g_ring;
struct Hit { double at = -1e9; float k = 0; bool push = false, ring = false, soft = false; Vector3 p{}, right{}, ahead{}, up{}; };
Hit g_dust, g_crack;  // the newest dust; the newest cracks (a take-off's dust leaves them lying there)
Vector3 onGround(const Hit& h, float x, float y, float z) { return add(h.p, add(add(mul(h.right, x), mul(h.ahead, y)), mul(h.up, z))); }

// ---- dust ----
constexpr uint32_t kCore = 0xC27BFEA1u;  // joaat("core"), always loaded
constexpr uint64_t kLoopedAt = 0x98DF1D7AC33CD18Cull;
constexpr uint64_t kOnceAt = 0xAEF262DAD70A4BA1ull;
struct Source { int h; float a, reach, high; double until; };
std::vector<Source> g_sources;
bool dustReady() {
    if (!game::nativeOk(kLoopedAt)) return false;
    if (STREAMING::HAS_NAMED_PTFX_ASSET_LOADED(kCore)) return true;
    STREAMING::REQUEST_NAMED_PTFX_ASSET(kCore);
    return false;
}
void letGo(Source& s) {  // stops shedding; what's in the air stays and thins out by itself
    if (s.h > 0) GRAPHICS::STOP_PARTICLE_FX_LOOPED(s.h, FALSE);
    s.h = 0;
}
Vector3 sourceAt(const Source& s, double now) {
    const Hit& h = g_dust;
    const float u = clampf(float(now - h.at) / 1.9f, 0.f, 1.f), e = 1.f - (1.f - u) * (1.f - u) * (1.f - u);  // the app's: fast out, then slowing
    const float drag = h.push ? s.high * s.high : 0.f;                                                    // a take-off drags some of it up after you
    const float r = e * 4.6f * s.reach * (.25f + h.k) * (1.f - drag * .6f);
    return onGround(h, std::cos(s.a) * r, std::sin(s.a) * r, .12f + e * (h.push ? drag * 7.f : s.high * 1.4f * h.k));
}
// A smash or a clap: the app's ring, rolling out over the ground and slowing as it thins. The game's burst of dust stays
// where it goes off, so the ring is made of waves of them, each further out, wider and fainter than the one before.
int g_wave = 99;
void tickRing(double now) {
    const Ring& w = g_ring;
    if (g_wave >= w.waves || !dustReady()) return;
    const Hit& h = g_dust;
    const float at = w.first + (w.last - w.first) * std::pow(float(g_wave) / std::max(1, w.waves - 1), 1.4f);  // closer together while it's quick
    if (now - h.at < at) return;
    static const uint32_t kBurst = util::joaat("exp_grd_air_tank");
    const float u = clampf((at + w.lead) / 1.9f, 0.f, 1.f), e = 1.f - (1.f - u) * (1.f - u) * (1.f - u);
    const float size = (.6f + e * 2.3f) * (.35f + h.k) * w.size * std::sqrt(g_set.dustAmount), alpha = clampf(std::pow(1.f - u, 1.4f) * w.alpha, 0.f, 1.f);
    const int n = std::max(3, int(w.puffs * std::sqrt(g_set.dustAmount) + .5f));
    for (int i = 0; i < n; ++i) {
        const int c = i + g_wave * 17;
        const float a = float((i + .5 * (g_wave & 1)) / n * 6.283 + hash(c, 1, 2) * .4), r = e * 4.6f * float(.55 + hash(c, 2, 2) * .8) * (.25f + h.k);
        GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
        GRAPHICS::SET_PARTICLE_FX_NON_LOOPED_COLOUR(w.r, w.g, w.b);
        GRAPHICS::SET_PARTICLE_FX_NON_LOOPED_ALPHA(alpha);
        vh::invoke<int>(kOnceAt, int(w.type ? w.type : kBurst), onGround(h, std::cos(a) * r, std::sin(a) * r, .12f + e * float(hash(c, 3, 2)) * 1.4f * h.k), Vector3{}, size, FALSE, FALSE, FALSE, FALSE, 0);
    }
    ++g_wave;
    if (g_wave == w.waves) util::log("flight effects: ring of dust, %d waves of %d", g_wave, n);
}
void startDust(double now) {
    for (Source& s : g_sources) letGo(s);
    g_sources.clear();
    g_wave = 99;
    if (!g_set.dust || g_dust.k < .02f || !dustReady()) return;
    if (g_dust.ring) { g_wave = 0; return tickRing(now); }
    // Picked from pictures of the game's own effects (1.20.2): a burst of tan and grey dust along the ground, bits of concrete
    // thrown up by a hard landing, and the thin dust wheels raise, dragged along by a take-off or a soft landing.
    static const uint32_t kBurst = util::joaat("exp_grd_air_tank"), kBits = util::joaat("ent_dst_concrete"), kThin = util::joaat("wheel_disp_dirt_dry");
    const bool hard = !g_dust.push && g_dust.k > .4f;
    const uint32_t kRoll = g_look.roll ? g_look.roll : kBurst, kDirt = g_look.dirt ? g_look.dirt : hard ? kBits : kThin;
    if (g_dust.soft) {  // (the burst starts with a flash and goes up)
        for (int i = 0; i < 6; ++i) {
            Source s{0, float(i / 6. * 6.283 + hash(i, 1, 2) * .5), float(.5 + hash(i, 2, 2) * .5), float(.12 * hash(i, 3, 2)), now + .22 + .12 * hash(i, 4, 2)};
            GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
            s.h = vh::invoke<int>(kLoopedAt, int(kThin), sourceAt(s, now), Vector3{}, (.35f + g_dust.k) * std::sqrt(g_set.dustAmount), FALSE, FALSE, FALSE, FALSE, 0);
            g_sources.push_back(s);
        }
        return;
    }
    const int n = std::max(3, int((5 + 9 * g_dust.k) * std::sqrt(g_set.dustAmount) + .5f));
    int made = 0;
    for (int i = 0; i <= n; ++i) {  // the first in the middle, the others round it
        Source s{0, float(i / double(n) * 6.283 + hash(i, 1, 2) * .4), i ? float(.55 + hash(i, 2, 2) * .8) : 0.f, i ? float(hash(i, 3, 2)) : 0.f,
                 now + .35 + .5 * g_dust.k + .25 * hash(i, 4, 2)};
        const float size = (.35f + g_dust.k) * (i ? .8f : 1.1f) * std::sqrt(g_set.dustAmount) * (g_look.roll ? g_look.dustSize : i % 3 == 0 && !hard ? 1.f : g_dust.push ? .35f : .45f);
        GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
        if (g_look.roll ? g_look.dustOnce : hard || i % 3) {  // a puff that ends by itself
            vh::invoke<int>(kOnceAt, int(i % 3 == 0 ? kDirt : kRoll), sourceAt(s, now + .25), Vector3{}, size, FALSE, FALSE, FALSE, FALSE, 0);
            ++made;
            continue;
        }
        s.h = vh::invoke<int>(kLoopedAt, int(i % 3 == 0 ? kDirt : kRoll), sourceAt(s, now), Vector3{}, size, FALSE, FALSE, FALSE, FALSE, 0);
        made += s.h > 0;
        g_sources.push_back(s);
    }
    util::log("flight effects: dust, %d of %d sources", made, n + 1);
}
void tickDust(double now) {
    for (Source& s : g_sources) {
        if (s.h <= 0) continue;
        if (now >= s.until) letGo(s);
        else GRAPHICS::SET_PARTICLE_FX_LOOPED_OFFSETS(s.h, sourceAt(s, now), Vector3{});
    }
}

// ---- low over water: the air you push along tears spray off it, as a jet's does ----
// Every few metres a pair of puffs goes off on the water where you are, and goes off again further out a moment later, so
// the two rows open into a V that stays behind and settles; very low there is a plume in the middle as well.
struct Wash { Vector3 at, side; float k, wide; double next; int stage, n; float plume, big; };  // plume: how much of one, 0 to 1
std::vector<Wash> g_wash;
Vector3 g_washAt{};
float g_washLeft = 0;       // metres until the next pair
bool g_washOn = false;
int g_washN = 0;
uint32_t g_plume = 0;       // the plume's particle, once it has been looked for
// The spray itself is the game's own from 1.24.0 on: what it plays under a jet low over the water. It follows you, and what
// it has thrown up stays behind. The puffs below are only for a game that doesn't have it.
// Its foam and mist take about a fifth of a second to show, and the camera is only a few metres behind you: so it starts as far
// ahead as you get in that time and a little more. Fast, there are several in a row, each filling in a part of a frame's way.
constexpr int kJets = 8;  // in pairs: it makes the foam of one side only, so the game's jets play it twice, and so do you
int g_jet[kJets] = {};
bool g_noJet = false;
float g_jetSpeed = 0, g_jetNear = 0;
void jetOff(int from = 0) { for (int i = from; i < kJets; ++i) pfx::release(g_jet[i]); }
void evolve(int h, uint32_t what, float v) { GRAPHICS::SET_PARTICLE_FX_LOOPED_EVOLUTION(h, int(what), clampf(v, 0.f, 1.f), FALSE); }
void jetSpray(Vector3 at, Vector3 vel, float speed, float near_, float size, float dt) {  // speed, near_: 0 to 1
    // Seen in the game: distance 1 is right over the water (white foam), 0 high up (hardly any); speed 0 is next to nothing.
    // At size 1 it is a metre wide, a jet's is about five.
    static const uint32_t kJet = util::joaat("veh_grd_disturb_water_plane_jet"), kLod = util::joaat("LOD"), kSpeed = util::joaat("speed"), kEffect = util::joaat("effectspeed"),
                          kDistance = util::joaat("distance"), kAngle = util::joaat("angle");
    const float unit = game::rotIsDegrees() ? 180.f / kPi : 1.f, turn = std::atan2(-vel.x, vel.y), v = std::max(1.f, std::sqrt(vel.x * vel.x + vel.y * vel.y));
    const Vector3 way = v3(vel.x / v, vel.y / v, 0.f);
    const float ahead = 12.f + v * .2f, step = v * clampf(dt, .004f, .05f);
    const int n = std::min(kJets / 2, 1 + int(step / 2.5f));
    if (g_jet[0] <= 0) g_jetSpeed = speed, g_jetNear = 0.f;
    g_jetSpeed += (speed - g_jetSpeed) * .15f, g_jetNear += (near_ - g_jetNear) * .2f;
    jetOff(n * 2);
    for (int i = 0; i < n * 2; ++i) {
        const Vector3 spot = add(at, mul(way, ahead - step * float(i / 2) / float(n))), rot = v3(0, 0, (turn + (i & 1 ? kPi : 0.f)) * unit);  // right, left
        if (g_jet[i] <= 0) g_jet[i] = pfx::start(kJet, spot, size, rot);
        if (g_jet[i] <= 0) {
            if (!i) g_noJet = true, util::log("flight effects: no jet spray in this game: puffs instead");
            return;
        }
        const int h = g_jet[i];
        GRAPHICS::SET_PARTICLE_FX_LOOPED_OFFSETS(h, spot, rot);
        evolve(h, kLod, 0.f), evolve(h, kSpeed, g_jetSpeed), evolve(h, kEffect, g_jetSpeed), evolve(h, kDistance, g_jetNear), evolve(h, kAngle, 0.f);
        GRAPHICS::SET_PARTICLE_FX_LOOPED_SCALE(h, size);
    }
}
void sprayPuff(uint32_t what, Vector3 at, float size, float alpha) {
    GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
    GRAPHICS::SET_PARTICLE_FX_NON_LOOPED_COLOUR(.84f, .93f, 1.f);
    GRAPHICS::SET_PARTICLE_FX_NON_LOOPED_ALPHA(clampf(alpha, 0.f, 1.f));
    vh::invoke<int>(kOnceAt, int(what), at, Vector3{}, size, FALSE, FALSE, FALSE, FALSE, 0);
}
void tickWash(double now) {
    static const uint32_t kPuff = util::joaat("exp_grd_air_tank");
    static const double kAge[4] = {0, .28, .7, 1e9};
    static const float kOut[3] = {0.f, 1.7f, 3.9f};
    int left = 6;
    for (size_t i = 0; i < g_wash.size() && left > 0;) {
        Wash& w = g_wash[i];
        if (now < w.next) { ++i; continue; }
        const float far_ = w.wide + kOut[w.stage] * (.5f + .7f * w.k), size = (.22f + .42f * w.k) * (1.f + .45f * w.stage) * w.big, alpha = (.10f + .30f * w.k) * (1.f - .3f * w.stage);
        for (int s = 0; s < 2; ++s) {
            if (w.stage && ((w.n + s + w.stage) & 1)) continue;  // further out every other one will do
            const float jitter = float(hash(w.n, s, w.stage) - .5) * .8f;
            sprayPuff(kPuff, add(w.at, add(mul(w.side, (s ? -1.f : 1.f) * (far_ + jitter)), v3(0, 0, .08f + .25f * w.k * float(hash(w.n, s, 7))))), size, alpha), --left;
        }
        if (!w.stage && w.plume > .05f) sprayPuff(g_plume, add(w.at, v3(0, 0, .2f + .9f * w.k * float(hash(w.n, 3, 3)))), (.4f + .6f * w.k) * w.big, (.14f + .34f * w.k) * w.plume), --left;
        const double at = w.next - kAge[w.stage];
        if (++w.stage < 3) w.next = at + kAge[w.stage], ++i;
        else g_wash.erase(g_wash.begin() + long(i));
    }
    if (g_wash.size() > 160) g_wash.erase(g_wash.begin(), g_wash.begin() + long(g_wash.size() - 160));
}

// ---- the cracks: the app's picture of them, laid down as trails ----
struct Dot { float x, y, w; };  // metres on the ground, and how wide the crack is there
std::vector<std::vector<Dot>> g_arms;
size_t g_laid = 0;  // how many of them are down
bool g_marked = false;
void crackArm(double x, double y, double a, double l, double w, bool branch) {
    constexpr double m = 4.6 / 512;  // the picture is 512 dots for 4.6 m
    const size_t me = g_arms.size();
    g_arms.push_back({{float((x - 256) * m), float((y - 256) * m), float((w + .6) * m)}});
    struct Side { double x, y, a, l, w; };
    std::vector<Side> sides;
    for (int i = 0; i < l; ++i) {
        const double n = std::sin(i * 7.3 + a * 91) * .55;
        x += std::cos(a + n) * 13, y += std::sin(a + n) * 13;
        g_arms[me].push_back({float((x - 256) * m), float((y - 256) * m), float((w * std::max(0., 1 - (i + 1) / l) + .6) * m)});
        if (branch && i % 4 == 2) sides.push_back({x, y, a + (i % 8 < 4 ? .8 : -.8), l * .4, w * .5});
    }
    for (const Side& s : sides) crackArm(s.x, s.y, s.a, s.l, s.w, false);
}
void makeArms() {
    if (!g_arms.empty()) return;
    for (int i = 0; i < 11; ++i) crackArm(256, 256, i / 11. * 6.283 + hash(i, 4, 4) * .4, 9 + hash(i, 5, 4) * 9, 6, true);
}
std::vector<int> g_marks;  // the marks that are down
bool trailsReady() { return game::nativeOk(0xAFB0FFCEB90DB929ull) && game::nativeOk(0x2FC2D1758CCAB049ull) && game::nativeOk(0x6CC0C4A9F1ED9551ull); }
// The game has no mark that is a whole web of cracks, so every crack is a chain of soft dark marks, long enough to run into
// each other (the dark part of one is about two fifths of it), with the game's black shards where the ground broke.
constexpr uint32_t kSmudge = 0x22C8711Du, kBar = 0xE7E5BA92u, kShards = 0x29EEE4C6u;
void layShards() {
    const float k = .7f + .5f * g_crack.k;
    auto one = [&](float x, float y, float turn, float size) {
        const Vector3 along = add(mul(g_crack.right, std::cos(turn)), mul(g_crack.ahead, std::sin(turn)));
        if (const int id = mark(kShards, onGround(g_crack, x, y, 0.f), g_crack.up, along, size, size, 12.5f, 1.f)) g_marks.push_back(id);
    };
    one(0, 0, float(hash(1, 12, 4)) * 6.283f, 1.7f * k);
    for (int i = 0; i < 6; ++i) {
        const float a = float(i / 6. * 6.283 + hash(i, 13, 4) * .7), r = float(.6 + hash(i, 14, 4) * .7) * k;
        one(std::cos(a) * r, std::sin(a) * r, a + float(hash(i, 15, 4)) * 2.f, float(.6 + hash(i, 16, 4) * .5) * k);
    }
}
void layCracks() {  // a few arms a frame
    if (g_laid >= g_arms.size()) return;
    const int mode = g_look.crackMode >= 0 ? g_look.crackMode : 0;
    const uint32_t type = g_look.crackType ? g_look.crackType : g_set.crackLook == 1 ? kBar : kSmudge;
    const float across = g_look.crackType ? g_look.crackWide : g_set.crackLook == 1 ? .9f : 2.4f, over = type == kSmudge ? 2.7f : 1.15f;
    if (g_look.crackMode < 0 && g_laid == 0) {
        g_markTint = 0.f;
        layShards();
        util::log("flight effects: %d shards", int(g_marks.size()));
        if (g_set.crackLook == 2) { g_laid = g_arms.size(); return; }
    }
    if (mode == 1) {
        if (g_laid) { g_laid = g_arms.size(); return; }
        const float size = 4.6f * g_look.crackWide;
        g_marks.push_back(mark(g_look.crackType, g_crack.p, g_crack.up, g_crack.ahead, size, size, 14.f, 1.f));
        util::log("flight effects: cracks, one mark %d", g_marks.back());
        g_laid = g_arms.size();
        return;
    }
    if (mode == 0) {
        int made = 0, tried = 0;
        for (int n = 0; n < 4 && g_laid < g_arms.size(); ++n, ++g_laid) {
            const auto& arm = g_arms[g_laid];
            for (size_t i = 0; i + 1 < arm.size(); i += 2) {  // every other corner: the pieces overlap a little
                const Dot &a = arm[i], &b = arm[std::min(i + 2, arm.size() - 1)];
                const Vector3 p = onGround(g_crack, a.x, a.y, 0.f), q = onGround(g_crack, b.x, b.y, 0.f), d = sub(q, p);
                const float l = len(d);
                if (l < .02f) continue;
                const int id = mark(type, mul(add(p, q), .5f), g_crack.up, mul(d, 1.f / l), std::max(.03f, (a.w + b.w) * .8f) * across, l * over, 12.5f, 1.f);
                ++tried;
                if (id) g_marks.push_back(id), ++made;
            }
        }
        if (g_laid <= 4 || g_laid >= g_arms.size()) util::log("flight effects: cracks, %d of %d marks this frame, %d down", made, tried, int(g_marks.size()));
        return;
    }
    if (!trailsReady()) { g_laid = g_arms.size(); return; }
    for (int n = 0; n < 4 && g_laid < g_arms.size(); ++n, ++g_laid) {
        const auto& arm = g_arms[g_laid];
        GRAPHICS::START_PETROL_TRAIL_DECALS(int(g_look.crackType), arm[0].w * 1.6f);
        for (const Dot& d : arm) GRAPHICS::ADD_PETROL_TRAIL_DECAL_INFO(onGround(g_crack, d.x, d.y, .02f), d.w * 1.6f);
        GRAPHICS::END_PETROL_TRAIL_DECALS();
    }
    g_marked = true;
}
void wipeCracks() {
    for (int id : g_marks) if (id) GRAPHICS::REMOVE_DECAL(id);
    g_marks.clear();
    if (g_marked) GRAPHICS::REMOVE_DECALS_IN_RANGE(g_crack.p, 2.6f);
    g_marked = false, g_laid = g_arms.size();
}

// ---- broken ground: pieces made once at the first take-off, kept out of sight under you, and put in place by a landing ----
constexpr int kPieces = 14;
struct Piece { Object o; uint64_t model = 0; float low = 0, high = 0, wide = 0; };
std::vector<Piece> g_pieces;
bool g_asked = false, g_out = false;
int g_turn = 0;  // a job from before clear() removes what it makes
constexpr const char* kLeft = "RIPTIDE_FLIGHT_PIECES";  // for the next copy of Riptide after a reload, which removes them
void note() {
    std::string v;
    for (const Piece& p : g_pieces) v += util::fmt("%llx:%llx,", (unsigned long long)p.o.a, (unsigned long long)p.o.b);
    SetEnvironmentVariableA(kLeft, v.empty() ? nullptr : v.c_str());
}
void place(const Piece& p, Vector3 at, Vector3 deg) {
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p.o, at, FALSE, FALSE, FALSE, 0.f);
    const float k = game::rotIsDegrees() ? 1.f : kPi / 180.f;
    ENTITY::SET_ENTITY_ROTATION(p.o, v3(deg.x * k, deg.y * k, deg.z * k), 2, FALSE);
}
void hidePieces() {
    if (!g_out) return;
    for (const Piece& p : g_pieces)
        if (game::exists(p.o)) place(p, add(g_crack.p, v3(0, 0, -25)), v3(0, 0, 0));
    g_out = false;
}
// Up through the ground in a tenth of a second, tilted away from the middle; sinking back at the end.
void tickPieces(double now) {
    const double age = now - g_crack.at;
    if (!g_set.rubble || g_crack.k <= .4f || age >= 12.) return hidePieces();
    if (age > .3 && age < 10. && g_out) return;  // lying still
    const float up = clampf(float(age / .12), 0.f, 1.f) * (1.f - clampf(float(age - 10.) / 2.f, 0.f, 1.f));
    int i = 0;
    for (const Piece& p : g_pieces) {
        const int n = i++;
        if (!game::exists(p.o)) continue;
        const float a = float(n / double(kPieces) * 6.283 + hash(n, 6, 4) * .4), r = float(.75 + hash(n, 7, 4) * 1.35) * (.6f + .5f * g_crack.k);
        const float tall = p.high - p.low, show = std::min(float(.03 + hash(n, 8, 4) * .06) * (.5f + g_crack.k), tall * .7f);
        Vector3 at = onGround(g_crack, std::cos(a) * r, std::sin(a) * r, 0.f);
        at.z += show * up - tall * (1.f - up) * .4f - p.high;
        place(p, at, v3(float(hash(n, 9, 4) - .5) * 34.f, float(hash(n, 10, 4) - .5) * 34.f, float(hash(n, 11, 4)) * 360.f));
    }
    g_out = true;
}
void makePieces(Vector3 near_) {
    if (g_asked || !g_set.rubble || !g_set.cracks) return;
    const int turn = g_turn;
    g_asked = jobs::post("Flight rubble", [near_, turn] {
        // Concrete rubble by name; the stones Fun uses (by key) where the game doesn't have one.
        static const char* const kNames[] = {"prop_am_rub_rubble_01a", "prop_am_rub_rubble_02a", "prop_am_rub_rubble_03a", "prop_am_rub_rubble_04a", "prop_am_rub_rubble_05a"};
        static const uint64_t kStones[] = {0xEFC63DB957C4D5C7ull, 0x23D3738CA6ED9CB5ull, 0x02CEB89E5349CCC3ull, 0x6D422F8D6D8527EDull, 0xB3EB7717B33790D7ull};
        std::vector<Piece> kinds;
        auto look = [&kinds](uint64_t model, const char* name) {
            Piece k;
            k.model = model;
            engine::Vec3 lo{}, hi{};
            if (!game::loadModel(model, 1500) || !hitbox::bounds(model, &lo, &hi)) return;
            k.low = lo.z, k.high = hi.z, k.wide = std::max(hi.x - lo.x, hi.y - lo.y);
            util::log("flight effects: rubble %s: %.2f m wide, %.2f high", name, k.wide, k.high - k.low);
            if (k.wide > .12f && k.wide < .75f) kinds.push_back(k);  // a piece, not a heap
        };
        for (const char* n : kNames) look(util::modelKey(n), n);
        if (kinds.size() < 3) for (uint64_t s : kStones) look(s, "stone");
        int made = 0;
        for (int i = 0; i < kPieces && !kinds.empty() && turn == g_turn; ++i) {
            Piece p = kinds[size_t(i) % kinds.size()];
            if (!game::createObject(p.model, add(near_, v3(0, 0, -25)), &p.o) || !game::exists(p.o)) continue;
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p.o, TRUE, TRUE);
            ENTITY::FREEZE_ENTITY_POSITION(p.o, TRUE);
            ENTITY::SET_ENTITY_COLLISION(p.o, FALSE, FALSE, FALSE);
            if (turn != g_turn) { game::deleteEntity(p.o); break; }
            g_pieces.push_back(p), ++made;
            note();
            WAIT(0);  // one a frame
        }
        util::log("flight effects: %d pieces of rubble ready", made);
    });
}
}  // namespace

Settings& settings() { return g_set; }
Look& look() { return g_look; }
Ring& ring() { return g_ring; }

int mark(uint32_t type, Vector3 at, Vector3 up, Vector3 along, float width, float height, float secs, float alpha) {
    constexpr uint64_t kAdd = 0xDB107A3FA834D989ull;  // ADD_DECAL: type, where, which way it's thrown, its side, size along that side, size across it, ? (1), red, green, blue, alpha, how long (seen in game 2026-12-22)
    if (!type || !game::nativeOk(kAdd)) return 0;
    return vh::invoke<int>(kAdd, int(type), at, mul(up, -1.f), along, height, width, 1.f, g_markTint, g_markTint, g_markTint, alpha, secs, FALSE, FALSE, FALSE, FALSE, FALSE);
}

void scorch(Vector3 at, Vector3 normal, Vector3 along, float size, float secs) {
    const float was = g_markTint;
    g_markTint = 0.f;
    mark(kSmudge, at, normal, along, size, size, secs, .9f);
    g_markTint = was;
}

void ready(Vector3 at) {
    dustReady();
    makePieces(at);
}

bool g_soft = false;
void softly(Vector3 at, Vector3 normal, float k, double now) { g_soft = true, hit(at, normal, k, true, now, -1.f), g_soft = false; }
void hit(Vector3 at, Vector3 normal, float k, bool landing, double now, float crack) {
    Hit h;
    h.soft = g_soft;
    h.at = now, h.k = k, h.push = !landing, h.ring = crack >= 0, h.p = at;
    const float l = len(normal);
    h.up = l > .5f && normal.z > .4f ? mul(normal, 1.f / l) : v3(0, 0, 1);
    // The app's sideways and forward axes (its x runs the other way from the game's), laid onto the slope.
    const Vector3 r = v3(-1, 0, 0);
    h.right = sub(r, mul(h.up, dot(r, h.up)));
    h.right = mul(h.right, 1.f / std::max(len(h.right), 1e-3f));
    const Vector3 a = v3(0, 1, 0);
    h.ahead = sub(sub(a, mul(h.up, dot(a, h.up))), mul(h.right, dot(a, h.right)));
    h.ahead = mul(h.ahead, 1.f / std::max(len(h.ahead), 1e-3f));
    g_dust = h;
    if (crack < 0) crack = k > .4f ? k : 0;  // the app's ground smash breaks more ground than it raises dust
    if (landing && crack > 0 && g_set.cracks) {
        wipeCracks();
        g_crack = h, g_crack.k = crack;
        makeArms();
        g_laid = 0, g_out = false;
    }
    startDust(now);
}

void overWater(const Vector3& me, const Vector3& vel, float water, double now, float dt) {
    const float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y), high = me.z - water;
    const float reach = clampf(16.f + speed * .16f, 22.f, 60.f);  // how high up it still starts: the faster, the higher
    const bool on = g_set.spray && g_set.dustAmount > 0.f && water > -1e4f && speed > 24.f && high < reach && high > -1.f && dustReady();
    const Vector3 was = g_washAt;
    g_washAt = me;
    if (!on) { g_washOn = false, jetOff(); return; }
    if (!g_plume) {  // the mist of a burst hydrant, where the game has it: a particle that is there can be started
        const uint32_t mist = util::joaat("exp_grd_fire_hydrant_jet_mist");
        GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
        const int h = vh::invoke<int>(kLoopedAt, int(mist), v3(me.x, me.y, water - 30.f), Vector3{}, .1f, FALSE, FALSE, FALSE, FALSE, 0);
        if (h > 0) GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE), GRAPHICS::REMOVE_PARTICLE_FX(h, FALSE);
        g_plume = h > 0 ? mist : util::joaat("exp_grd_air_tank");
        util::log("flight effects: spray: the plume is %s", h > 0 ? "a hydrant's mist" : "the dust's burst, tinted");
    }
    if (!g_washOn) g_washOn = true, g_washLeft = 0.f, util::log("flight effects: spray over water, %.0f m/s, %.1f m up", speed, high);
    const auto fade = [](float a, float b, float x) { const float u = clampf((x - a) / (b - a), 0.f, 1.f); return 1.f - u * u * (3.f - 2.f * u); };  // 1 up to a, 0 from b
    const float up = std::max(high, 0.f), k = clampf((speed - 18.f) / 62.f, 0.f, 1.f) * fade(reach / 3.f, reach, up) * std::sqrt(std::max(.25f, g_set.dustAmount));
    if (!g_noJet) {
        const float size = (2.4f + 1.8f * clampf(speed / 200.f, 0.f, 1.f)) * std::sqrt(std::max(.25f, g_set.dustAmount));
        jetSpray(v3(me.x, me.y, water), vel, clampf((speed - 18.f) / 82.f, 0.f, 1.f), fade(reach * .2f, reach, up), size, dt);
        if (g_jet[0] > 0) return;
    }
    if (k < .01f) return;
    const float plume = fade(reach * .15f, reach * .35f, up), big = 1.f + .6f * up / reach;
    const Vector3 step = sub(me, was);
    const float went = std::sqrt(step.x * step.x + step.y * step.y);
    if (went < .01f || went > 150.f) return;
    const Vector3 side = v3(vel.y / speed, -vel.x / speed, 0.f);
    const float apart = std::max({3.f, speed / 25.f, went * .5f});  // two pairs a frame at most
    for (; g_washLeft <= went; g_washLeft += apart) {
        const Vector3 at = add(was, mul(step, g_washLeft / went));
        g_wash.push_back({v3(at.x, at.y, water), side, std::min(k, 1.f), std::min(1.f + .35f * up, 7.f), now, 0, ++g_washN, plume, big});
    }
    g_washLeft -= went;
}

void tick(double now) {
    if (!g_wash.empty()) tickWash(now);
    if (!g_sources.empty()) tickDust(now);
    if (g_dust.ring) tickRing(now);
    if (g_crack.k <= 0.f) return;
    layCracks();
    tickPieces(now);
    if (now - g_crack.at >= 13.) wipeCracks(), g_crack = Hit{};
}

void clear() {
    for (Source& s : g_sources) letGo(s);
    g_sources.clear();
    g_wave = 99;
    g_wash.clear(), g_washOn = false, g_noJet = false;
    for (int& h : g_jet) pfx::stop(h);
    wipeCracks();
    g_dust = g_crack = Hit{};
    ++g_turn, g_asked = g_out = false;
    for (Piece& p : g_pieces)
        if (game::exists(p.o)) game::deleteEntity(p.o);
    g_pieces.clear();
    note();
}

void recoverAfterReload() {
    char was[4096];
    const DWORD n = GetEnvironmentVariableA(kLeft, was, sizeof was);
    SetEnvironmentVariableA(kLeft, nullptr);
    if (!n || n >= sizeof was) return;
    for (const char* p = was; *p;) {
        unsigned long long a = 0, b = 0;
        if (sscanf(p, "%llx:%llx", &a, &b) != 2) break;
        Object o;
        o.a = a, o.b = b;
        if (game::exists(o)) game::deleteEntity(o);
        p = strchr(p, ',');
        if (!p) break;
        ++p;
    }
}
}  // namespace flightfx
