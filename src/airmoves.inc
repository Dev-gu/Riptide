// Riptide Motion (1.23.0): what you do to vehicles and people from the air. Included by planeride.cpp, inside its unnamed
// namespace: it carries the vehicle the same way, finds things with the same rays and lets the same falling run its course.
//
// Y on a vehicle: up behind it, hands on its end, stopped in the air; Y again and it goes round, Y once more (or X at any
// time) and it flies at what the laser eyes' lock is on, or where you look. Y on a person: the same by the feet. X on a
// person: down in front of them, up with a hand on their shoulder, and the right arm takes the head off. A: straight through
// a vehicle. B: down on it with both fists.
//
// The body is rtoss.h, the same as in the Riptide Motion app (tosses.js, nabs.js and blows.js are what this file does there).
// Everything is worked out in a frame of the move's own (Way), and people hang from him by the app's own limp body (Rag)
// until he lets go: then the game's ragdoll has them, with the speed they had.
namespace rt = rtoss;
enum class Move { None, Tail, Ram, Hammer, Swat, Feet };
enum class Doing { Off, Come, Act, Out };  // flying up to it, at it, over into flying again

struct Way {  // where a move happens: its own frame in the world, turned about the upright only
    V o;
    double yaw = 0;
    Q q() const { return rt::turnY(yaw); }
    V dir(const V& v) const { return rot(q(), v); }
    V out(const V& v) const { return o + dir(v); }
    V dirIn(const V& v) const { return rot(conj(q()), v); }
    V in(const V& v) const { return dirIn(sub(v, o)); }
    Q turnIn(const Q& t) const { return rflight::mul(conj(q()), t); }
};
struct Flung { Ped who; V was; double t = 0; Entity foe; };  // somebody you have thrown
// Let go of: shown falling by our own limp body until the game's ragdoll has them, which starts from how they lie then.
struct Loose { Ped who; rt::Rag body; Way f; V turning; int frames = 0, pushed = 0; bool head = false; };
struct TailSearch : Search { V lo, hi; Rig rig; rt::Tail tail; };
struct KnownTail { bool ok = false; double k = 0; rt::Tail tail; };

struct AirMove {
    bool felt = false;  // the spot on it has been felt for and found
    double late = 0;  // how much longer the way there took than planned
    double searchAt = 0;  // not looking for its end before
    bool turn = false;  // the camera is to turn by itself again
    Move move = Move::None;
    Doing at = Doing::Off;
    Way f;
    double t = 0, left = 0, after = 0, k = 1, k2 = 1;   // left: s until he is there
    bool behind = false, go = false, hit = false, low = false, blocked = false, soon = false;
    rt::Act act;
    // a vehicle by its end
    rt::Tow tow;
    rt::Tail tail;
    bool known = false, checked = false;
    int wrong = 0;
    double waited = 0, round = 0;
    std::shared_ptr<TailSearch> search;
    double side = 1;
    // somebody
    rt::Nab nab;
    Ped who;
    Rig theirs;
    rt::Rag::Points joints;
    bool man = false, owned = false, limp = false;       // man: they are his to move
    double shown = 0;                                    // how much of their body is ours yet
    int rounds = 0;                                      // sent into the head
    double toFace = 0;
    V aside, foot;                                       // from under an awning or a tree: how far out before he goes up, and where the frame was
    double off = -1, risen = 0, rise0 = 0;               // s since he took off with them, how far up the act has him since
    // through it, or down on it
    V spot, av, lastHips;
    // what is thrown at
    Entity foe;
    V goAt;
    double aimYaw = 0, aimUp = 0, reach = 1;
    // over into flying again
    rflight::Body last;
    Q lastTurn;
    V lastPos;
};
AirMove g_air;
std::vector<Flung> g_flung;
std::map<uint64_t, KnownTail> g_tails;
bool g_people = true, g_moves = true;
Loose g_loose;
V g_lookFrom, g_lookTo{0, 0, 1}, g_drive;

// How long a move is still his after its blow, before he flies again (s): the app plays each to its end, 1.5 to 2.5 s in all,
// and in the game that was a wait between one attack and the next.
constexpr double kAfterThrow = .32, kAfterBlow = .34, kAfterSwat = 1.64, kOver = .28;  // kAfterSwat: by the move's own clock, it hits at 1.5
bool airBusy() { return g_air.at != Doing::Off; }
bool byVehicle(Move m) { return m == Move::Tail || m == Move::Ram || m == Move::Hammer; }
V velocityOf(const Entity& e) {
    const V v = toSim(vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE));
    return length(v) < 400 ? v : V{};
}

// ---- finding its end ----
bool plainRay(const Entity& e, const Ped& me, const Axes& ax, const V& from, const V& to, Hit* h) {
    V p, n;
    if (!lineHit(e, me, ax.out(from), ax.out(to), &p, &n)) return false;
    return h->p = ax.in(sub(p, ax.o)), h->n = unit(ax.in(n)), h->room = 9, true;
}
void thinkTail(std::shared_ptr<TailSearch> s) {
    const Ray ray = [&](const V& from, const V& to, Hit* h) {
        if (s->dropped) return false;
        s->from = from, s->to = to, s->state.store(1, std::memory_order_release);
        for (int i = 0; s->state.load(std::memory_order_acquire) != 2; ++i) {
            if (s->dropped) return false;
            if (i < 4000) std::this_thread::yield();
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        s->state.store(0, std::memory_order_release);
        if (s->got) *h = s->hit;
        return s->got;
    };
    s->ok = rt::tailOf(ray, s->lo, s->hi, s->rig, &s->tail);
    s->state.store(3, std::memory_order_release);
}
// Nothing on it to hold that the rays could find: the lower edge of its box.
rt::Tail boxTail(const Carried& p) {
    rt::Tail t;
    const double y = p.low.y + .32 * (p.high.y - p.low.y), z = p.low.z + .03;
    for (int s = 0; s < 2; ++s) {
        const double m = s ? -1 : 1;
        t.hand[s] = rt::flatHand({m * .27 * g_k, y, z}, {0, -1, 0}, {m * -.12, 0, 1}, m, g_rig.fist, g_k);
        rt::fingersOf(t.hand[s], 28, 62, 44, 30, 8, 0, -20);
    }
    t.o = (t.hand[0].p + t.hand[1].p) * .5, t.apart = .54 * g_k, t.under = true, t.long_ = p.len;
    return t;
}
// Seen again from close by: the hull has to be where the hands will be.
bool tailFits(const Entity& e, const Ped& me, const rt::Tail& t) {
    const Axes ax = axesOf(e);
    int fine = 0;
    for (const rt::Grip& g : t.hand) {
        const V n = rot(g.q, {0, 1, 0}), d = rot(g.q, {&g == &t.hand[0] ? 1. : -1., 0, 0});  // out of the hull; the way the fingers point
        double off = 9;  // at the palm: the wrist can be past the edge
        for (const double on : {.75, 1.2}) {
            const V palm = g.p + d * (on * g_rig.fist);
            Hit h;
            if (!plainRay(e, me, ax, palm + n * .5, palm + n * -.35, &h)) continue;
            if (const double o = rflight::dot(sub(h.p, palm), n); std::fabs(o) < std::fabs(off)) off = o;
        }
        if (std::fabs(off) < .16) ++fine;
        else util::log("air moves: hand at %.2f %.2f %.2f, facing %.2f %.2f %.2f: hull %.2f m off", g.p.x, g.p.y, g.p.z, n.x, n.y, n.z, off);
    }
    return fine > 0;
}
void findTail(const Ped& me) {
    AirMove& a = g_air;
    const double way = length(sub(g_pos, g_plane.axes().out({(g_plane.low.x + g_plane.high.x) / 2, 0, g_plane.low.z})));
    if (a.known && !a.checked && way < 10) {
        a.checked = true;
        if (!tailFits(g_plane.e, me, a.tail)) {
            util::log("air moves: the end of it isn't where it was thought to be, looking again");
            g_tails.erase(g_model);
            if (++a.wrong > 1) a.tail = boxTail(g_plane);
            else a.known = a.checked = false;
        }
    }
    if (a.known) return;
    if (!a.search) {
        if (const auto it = g_tails.find(g_model); it != g_tails.end() && std::fabs(it->second.k - g_k) < .005) {
            a.tail = it->second.ok ? it->second.tail : boxTail(g_plane), a.known = true, a.checked |= !it->second.ok;
            return;
        }
        if (g_now < a.searchAt || way > 45) return;  // the game has only a rough shape for it yet
        a.search = std::make_shared<TailSearch>();
        a.search->lo = g_plane.low, a.search->hi = g_plane.high, a.search->rig = g_rig, a.search->plain = true;
        std::thread(thinkTail, a.search).detach();
    }
    if (!serve(*a.search, g_plane.e, me, way < 14 ? 7 : 4)) return;
    const bool ok = a.search->ok;
    if (ok || a.search->met) util::log("air moves: the end of model %llx %s after %d rays (%d met it), seen from %.0f m%s", static_cast<unsigned long long>(g_model), ok ? "found" : "not found", a.search->rays, a.search->met, way,
              !ok ? "" : a.search->tail.under ? ", from below" : ", a hand on either side");
    if (!ok && way > 9) { a.search.reset(), a.searchAt = g_now + .08; return; }  // closer by
    g_tails[g_model] = {ok, g_k, a.search->tail};
    a.search.reset();
}

// ---- who ----
bool standing(const Ped& p) {
    return game::exists(p) && fun::fairTarget(p) && !ENTITY::IS_ENTITY_DEAD(p) && PED::IS_PED_HUMAN(p) && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && ENTITY::DOES_ENTITY_HAVE_DRAWABLE(p);
}
bool groundOf(const Entity& but, const V& at, double* y) {
    Vector3 h, n;
    if (!game::rayHit(toGame(at + V{0, .4, 0}), toGame(at + V{0, -2.4, 0}), 1 | 16, but, nullptr, &h, &n) || n.z < .5f) return false;
    return *y = h.z, true;
}
// The way up from where they stand: straight up, or a few steps out from under what is above them first.
bool wayUp(const Ped& who, const V& c, const V& at, V* aside) {
    Vector3 h, n;
    const auto free = [&](const V& a, const V& b) { return !game::rayHit(toGame(a), toGame(b), 1, who, nullptr, &h, &n); };
    *aside = {};
    if (free(c + V{0, 1.2, 0}, c + V{0, 21, 0})) return true;
    const double to = std::atan2(at.x - c.x, at.z - c.z);  // rather towards him: he comes in on that side
    for (const double l : {2.2, 3.6, 5., 6.5})
        for (const double turn : {0., 25., -25., 50., -50., 80., -80., 110., -110., 145., -145., 180.}) {
            const V d{std::sin(to + turn * kD), 0, std::cos(to + turn * kD)};
            const V out = c + d * l, more = c + d * (l + 1.3);
            if (free(c + V{0, .7, 0}, more + V{0, .7, 0}) && free(c + V{0, -.3, 0}, more + V{0, -.3, 0}) && free(out + V{0, .7, 0}, out + V{0, 21, 0}) && free(more + V{0, .7, 0}, more + V{0, 21, 0})) return *aside = d * l, true;
        }
    return false;
}
#ifdef KEROSENE_LAB
Ped g_labWant;  // whoever labWho found under something with a way out
#endif
Ped pickPerson(const Ped& me, Vector3 from, Vector3 aim, double* score, V* aside) {
    struct One { Ped p; double score; };
    std::vector<One> list;
    const V a = unit(toSim(aim)), eye = toSim(from), at = toSim(game::coords(me));
    for (const Ped& p : game::nearbyPeds(110, 96)) {
        if (!standing(p)) continue;
        const V c = toSim(game::coords(p)), d = sub(c, eye);
        const double far_ = length(sub(c, at)), off = std::acos(clampd(rflight::dot(d, a) / std::max(length(d), .1), -1, 1)) / kD;
#ifdef KEROSENE_LAB
        if (!g_labHit)
#endif
        if (off > 13 + 40 * clampd((14 - far_) / 11, 0, 1)) continue;
        list.push_back({p, far_ * .3 + off * 4});
    }
    std::sort(list.begin(), list.end(), [](const One& x, const One& y) { return x.score < y.score; });
#ifdef KEROSENE_LAB
    if (g_labWant.a && standing(g_labWant)) list.insert(list.begin(), {g_labWant, 0});
    g_labWant = {};
#endif
    int wall = 0, ground = 0, roof = 0;
    for (size_t i = 0; i < list.size() && i < 6; ++i) {
        const V c = toSim(game::coords(list[i].p));
        Vector3 h, n;
        double y;
        if (game::rayHit(toGame(at + V{0, .4, 0}), toGame(c + V{0, .5, 0}), 1, me, nullptr, &h, &n)) { ++wall; continue; }
        if (!groundOf(list[i].p, c, &y)) { ++ground; continue; }
        if (!wayUp(list[i].p, c, at, aside)) { ++roof; continue; }  // a roof, a bridge
        return *score = list[i].score, list[i].p;
    }
    if (!list.empty()) util::log("air moves: nobody to take of %d in view: %d behind something, %d off the ground, %d with no way up", int(list.size()), wall, ground, roof);
    return {};
}
#ifdef KEROSENE_LAB
void labWho(const Ped& me) {  // everybody within 45 m on foot: who could be taken, and what is in the way of the others
    const V at = toSim(game::coords(me));
    int n = 0, wall = 0, ground = 0, roof = 0, ok = 0;
    std::string tops;
    V aside;
    for (const Ped& p : game::nearbyPeds(45, 96)) {
        if (!standing(p)) continue;
        ++n;
        const V c = toSim(game::coords(p));
        Vector3 h, m;
        double y;
        if (game::rayHit(toGame(at + V{0, .4, 0}), toGame(c + V{0, .5, 0}), 1, me, nullptr, &h, &m)) ++wall;
        else if (!groundOf(p, c, &y)) ++ground;
        else if (aside = {}; !wayUp(p, c, at, &aside)) ++roof, game::rayHit(toGame(c + V{0, 1.2, 0}), toGame(c + V{0, 21, 0}), 1, p, nullptr, &h, &m), tops += util::fmt(" %.1f", toSim(h).y - y);
        else if (++ok; length(aside) > .1) g_labWant = p, tops += util::fmt(" out %.1f", length(aside));
    }
    util::log("lab: who: %d on foot, %d can be taken, %d behind something, %d no ground, %d under something at%s m", n, ok, wall, ground, roof, tops.c_str());
}
// labWho, and a walker is put under the nearest thing low enough with a way out from under it, and that is who the next press takes.
void labUnder(const Ped& me, float most) {
    const V at = toSim(game::coords(me));
    int n = 0;
    for (const Ped& p : game::nearbyPeds(60, 96)) {
        if (!standing(p) || ++n > 6) continue;
        const V c = toSim(game::coords(p));
        for (double l = 0; l < 26; l += 1.5)
            for (int i = 0; i < 24; ++i) {
                V q = c + V{std::sin(i * kPi / 12) * l, 0, std::cos(i * kPi / 12) * l}, aside;
                Vector3 h, m;
                double y;
                if (!groundOf(p, q, &y)) continue;
                q.y = y + 1;
                if (!game::rayHit(toGame(q + V{0, 1.2, 0}), toGame(q + V{0, most, 0}), 1, p, nullptr, &h, &m)) continue;
                const double top = toSim(h).y - y;
                if (game::rayHit(toGame(at + V{0, .4, 0}), toGame(q + V{0, .5, 0}), 1, me, nullptr, &h, &m) || !wayUp(p, q, at, &aside) || length(aside) < .1) continue;
                TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, toGame(q), FALSE, FALSE, FALSE, 0.f);
                g_labWant = p;
                util::log("lab: under: something %.1f m up, %.0f m away, way out %.1f m", top, length(sub(q, at)), length(aside));
                return;
            }
    }
    util::log("lab: under: nothing");
}
#endif
// Where the game has their joints, in the move's frame: the limp body starts from there.
bool readJoints(const Ped& who) {
    using R = rt::Rag;
    AirMove& a = g_air;
    static const int kTag[] = {hero::boneTag("SKEL_L_Thigh"), hero::boneTag("SKEL_R_Thigh"), 0, hero::boneTag("SKEL_L_UpperArm"), hero::boneTag("SKEL_R_UpperArm"), hero::boneTag("SKEL_Head"), hero::boneTag("SKEL_L_Calf"), hero::boneTag("SKEL_R_Calf"),
                               hero::boneTag("SKEL_L_Foot"), hero::boneTag("SKEL_R_Foot"), hero::boneTag("SKEL_L_Forearm"), hero::boneTag("SKEL_R_Forearm"), hero::boneTag("SKEL_L_Hand"), hero::boneTag("SKEL_R_Hand")};
    const V c = toSim(game::coords(who));
    R::Points p;
    for (int i = 0; i < R::kPts; ++i) {
        if (i == R::mid) continue;
        const V b = toSim(game::bone(who, kTag[i]));
        if (length(sub(b, c)) > 2.6) return false;
        p[i] = a.f.in(b);
    }
    const V hips = (p[R::Lhip] + p[R::Rhip]) * .5, top = (p[R::Lsh] + p[R::Rsh]) * .5;
    p[R::mid] = hips + sub(top, hips) * .42;
    p[R::head] = p[R::head] + unit(sub(p[R::head], top)) * .1;
    a.joints = p;
    auto& now = a.nab.now;
    now.joints = &a.joints, now.shoulder = p[R::Rsh], now.ankle[0] = p[R::Lan], now.ankle[1] = p[R::Ran], now.hips = hips;
    return true;
}
void holdStill(const Ped& who) {  // their feet stay where they are, and nothing else moves them
    ENTITY::SET_ENTITY_VELOCITY(who, Vector3{});
    ENTITY::FREEZE_ENTITY_POSITION(who, TRUE);
}
void takeMan(const Ped& who) {
    AirMove& a = g_air;
    a.who = who, a.man = true, a.limp = false, a.shown = 0, a.owned = ENTITY::IS_ENTITY_A_MISSION_ENTITY(who);
    if (!a.owned) ENTITY::SET_ENTITY_AS_MISSION_ENTITY(who, TRUE, TRUE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(who, TRUE);
    if (g_loose.who.a) {  // whoever fell from your hands last: the game's from here on, at the speed they have
        flightpose::endOther();
        if (game::exists(g_loose.who) && !(g_loose.who == who)) ENTITY::SET_ENTITY_VELOCITY(g_loose.who, toGame(g_loose.f.dir(g_loose.body.v[rt::Rag::mid])));
        g_loose = Loose{};
    }
    TASK::CLEAR_PED_TASKS(who, FALSE, FALSE);
    TASK::TASK_TURN_PED_TO_FACE_ENTITY(who, game::me(), 2500, 0.f, 0.f, 0.f);
}
void showLimp(const Ped& who, const rt::Rag& r, const Way& f, double much, bool freeze) {  // our own limp body on their bones
    const Q whole = rflight::mul(f.q(), r.bones.pelvis);
    rflight::Body b = r.bones;
    Fighter::turnBody(b, conj(r.bones.pelvis));
    flightpose::Fit fit;
    if (!flightpose::showOther(who, b, float(much), &fit)) return;
    const Vector3 right = toGame(rot(whole, {-1, 0, 0})), ahead = toGame(rot(whole, {0, 0, 1})), up = toGame(rot(whole, {0, 1, 0})), h = fit.hips;
    const V at = sub(f.out(r.hips), toSim(right) * h.x + toSim(ahead) * h.y + toSim(up) * h.z);
    Vector3 turn;
    turnTo(&turn, whole);
    if (freeze) ENTITY::FREEZE_ENTITY_POSITION(who, TRUE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(who, toGame(at), FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(who, turn, 2, FALSE);
}
void showMan(float dt) {
    AirMove& a = g_air;
    if (!a.man || !game::exists(a.who)) return;
    a.shown = std::min(1., a.shown + dt / .1);
    showLimp(a.who, a.nab.man, a.f, a.shown, true);
}
double floorUnder(const Ped& who, const Way& f, const rt::Rag& r) {  // in the move's frame
    const V c = f.out(r.hips);
    Vector3 h, m;
    return game::rayHit(toGame(c + V{0, .3, 0}), toGame(c + V{0, -6, 0}), 1 | 16, who, nullptr, &h, &m) ? h.z - f.o.y : -1e4;
}
void tickLoose(double dt) {
    Loose& l = g_loose;
    if (!l.who.a) return;
    if (!game::exists(l.who)) return flightpose::endOther(), (void)(l = Loose{});
    const bool dead = ENTITY::IS_ENTITY_DEAD(l.who) & 0xff, limp = PED::IS_PED_RAGDOLL(l.who) & 0xff;
    if (l.head && l.frames < 12 && l.frames % 4 == 1) { if (dead) l.head = false; else features::burstHeadOf(game::me(), l.who, l.frames / 4); }  // the swat's round went by them
    const V speed = l.f.dir(l.body.v[rt::Rag::mid]);
    if (l.pushed == 0 && !limp && ++l.frames < (dead ? 180 : 14)) {  // (someone dead takes long, or never does by himself: he falls by ours till he lies)
        l.body.floor = floorUnder(l.who, l.f, l.body);
        l.body.step(dt);
        if (l.frames % 5 == 0) PED::SET_PED_CAN_RAGDOLL(l.who, TRUE), vh::invoke<void>(0xF5B6A5D706FBD80Full, l.who, 1.f, FALSE);  // asked again: someone dead doesn't always listen the first time
        const bool lies = l.body.p[rt::Rag::mid].y < l.body.floor + .5;
        if (!(dead && lies && l.frames > 20 && length(speed) < 1)) return showLimp(l.who, l.body, l.f, 1, false);
    }
    if (l.pushed == 0) flightpose::endOther(), util::log("air moves: the game has them after %d frames%s, %.0f m/s", l.frames, limp ? "" : ", not limp", length(speed));
    ENTITY::SET_ENTITY_VELOCITY(l.who, toGame(speed));
    if (length(l.turning) > .1) ENTITY::SET_ENTITY_ANGULAR_VELOCITY(l.who, toGame(l.turning));
    if (++l.pushed >= 4) l = Loose{};
}
// The game's ragdoll has them from here on. thrown: at what (nothing: they're only dropped).
void letManGo(const V& speed, const V& turning, bool thrown) {
    AirMove& a = g_air;
    if (!a.man) return;
    a.man = false;
    if (!game::exists(a.who)) return flightpose::endOther();
    const Ped who = a.who;
    leftovers::note(who);
    ENTITY::FREEZE_ENTITY_POSITION(who, FALSE);
    ENTITY::SET_ENTITY_COLLISION(who, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(who, game::me(), FALSE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(who, FALSE);
    if (a.limp) {
        PED::SET_PED_CAN_RAGDOLL(who, TRUE);
        vh::invoke<void>(0xF5B6A5D706FBD80Full, who, 1.f, FALSE);  // limp from here: their tasks aren't cleared, or they'd stand up for a frame
        g_loose = Loose{who, a.nab.man, a.f, turning, 0, 0};
        g_loose.body.unpin(), g_loose.body.flow.on = false;  // out of his hands: he falls
        if (!thrown) { const V had = g_loose.body.v[rt::Rag::mid], more = sub(a.f.dirIn(speed), had); for (V& v : g_loose.body.v) v = v + more; }
        g_flung.push_back({who, speed, 0, thrown ? a.foe : Entity{}});
    } else flightpose::endOther();
    if (a.owned) return;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(who, FALSE, TRUE);
}

// ---- what is thrown, on its way ----
// Bent a little towards what it was meant for, which may be moving. True: it is there.
bool homing(const Entity& e, const Entity& foe, V* v, double size, double dt) {
    if (!foe.a || !game::exists(foe)) return false;
    const V at = toSim(game::coords(e)), to = toSim(game::coords(foe));
    engine::Vec3 mn, mx;
    const double big = hitbox::bounds(game::modelOf(foe), &mn, &mx) ? std::min(9.f, std::max(mx.y - mn.y, mx.x - mn.x) * .4f) : .6;
    const V d = sub(to, at);
    const double l = length(d), speed = std::max(length(*v), 20.);
    if (l < big + size + speed * dt) return true;
    if (rflight::dot(d, *v) <= 0) return false;  // past it
    const double T = l / speed;
    V more = sub(d * (1 / T) + velocityOf(foe) + V{0, 4.9 * T, 0}, *v);
    const double c = length(more), most = 70 * dt;
    if (c > most) more = more * (most / c);
    *v = *v + more;
    ENTITY::SET_ENTITY_VELOCITY(e, toGame(*v));
    return false;
}
void blowFoe(const Entity& foe) {
    if (!game::exists(foe)) return;
    leftovers::note(foe);
    if (ENTITY::IS_ENTITY_A_VEHICLE(foe)) {
        VEHICLE::EXPLODE_VEHICLE(foe, TRUE, FALSE, Entity{});
        FIRE::ADD_EXPLOSION(game::coords(foe), 7, 1.f, TRUE, FALSE, .4f);
        flightsound::playAt(flightsound::Blast, game::coords(foe), 1.f);
    } else if (ENTITY::IS_ENTITY_A_PED(foe)) {
        ENTITY::SET_ENTITY_HEALTH(foe, 0, game::me(), FALSE, FALSE);
        hero::throwAt(foe, v3(0, 0, 9), v3(4, 2, 0));
    }
}
void flung(const Ped& me, double dt) {
    tickLoose(dt);
    for (size_t i = 0; i < g_flung.size();) {
        Flung& f = g_flung[i];
        f.t += dt;
        bool done = !game::exists(f.who) || f.t > 9;
        if (!done && f.t > .1) {
            V v = velocityOf(f.who);
            const double had = length(f.was), has = length(v);
            const bool there = homing(f.who, f.foe, &v, .5, dt);
            if (there || (f.t > .2 && had > 14 && has < had * .6) || (had > 14 && ENTITY::HAS_ENTITY_COLLIDED_WITH_ANYTHING(f.who) && has < had - 6)) {
                const Vector3 at = game::coords(f.who);
                leftovers::note(f.who);
                ENTITY::SET_ENTITY_HEALTH(f.who, 0, me, FALSE, FALSE);
                flightsound::playAt(flightsound::Punch, at, 1.f, .8f), flightsound::playAt(flightsound::Wall, at, .7f, 1.1f);
                if (there) blowFoe(f.foe);
                util::log("air moves: they hit %s at %.0f m/s", there ? "what they were thrown at" : "something", had);
                done = true;
            }
            f.was = has > had ? v : f.was + sub(v, f.was) * (1 - std::exp(-12 * dt));
        }
        if (!done) { ++i; continue; }
        g_flung.erase(g_flung.begin() + i);
    }
}
// The vehicle is the game's from here on, at that speed. boom: it burns already; else it blows up on what it hits.
void sendOff(const V& speed, const V& turning, bool boom, const V& spot, const Entity& foe) {
    Carried p = g_plane;
    g_plane = Carried{};
    if (!p.mine || !game::exists(p.e)) return;
    leftovers::note(p.e);
    p.loose = p.letGo = p.doubled = false, p.falling = p.air = true, p.has0 = false, p.looks = 0;
    p.vel = p.was = speed, p.v = length(speed), p.turning = turning, p.dead = p.t, p.whole = !boom, p.foe = foe, p.left = 0;
    VEHICLE::SET_VEHICLE_ENGINE_ON(p.e, FALSE, TRUE, TRUE);
    if (boom) {
        VEHICLE::EXPLODE_VEHICLE(p.e, TRUE, FALSE, Entity{});
        FIRE::ADD_EXPLOSION(toGame(p.axes().out(spot)), 7, 1.f, TRUE, FALSE, 0.f);
        light(p, spot);
        flightsound::playAt(flightsound::Blast, toGame(p.pos), 1.f);
    }
    for (const uint32_t what : {fx::kTorn, fx::kGlass, fx::kMetal, fx::kShards}) burst(p, what, spot, 3.f);
    if (g_air.move == Move::Hammer && !boom) {  // broken where the fists went in: it burns on the way down
        const double big = clampd(p.len / 9, .8, 3);
        start(p, fx::kSmoke, spot, float(2.4 * big)), start(p, fx::kFire, spot, float(.7 * big));
    }
    setFree(p.e, speed, turning);
    g_wrecks.push_back(p);
}

// ---- where it goes ----
void aimAt(const Ped& me, const V& from) {
    AirMove& a = g_air;
    const double speed = a.move == Move::Feet ? 52 : g_plane.len > 24 ? 105 : 74;
    const Entity mine = a.move == Move::Feet ? Entity(a.who) : Entity(g_plane.e);
    Entity e;
    Vector3 at;
    V d;
    double T;
    if (hero::lockedOn(&e, &at) && !(e == mine)) {
        a.foe = e;
        const V v = velocityOf(e), it = toSim(at);
        T = 1;
        for (int i = 0; i < 4; ++i) T = length(sub(it + v * T, from)) / speed;
        d = sub(it + v * T, from);
    } else {
        a.foe = Entity{};
        Vector3 h, n;
        V to = g_lookFrom + g_lookTo * 260;
        const V start = g_lookFrom + g_lookTo * std::max(2., rflight::dot(sub(from, g_lookFrom), g_lookTo));
        if (game::rayHit(toGame(start), toGame(to), 1, me, nullptr, &h, &n)) to = toSim(h);
        d = sub(to, from), T = length(d) / speed;
        if (length(d) < 3) d = g_lookTo * 60, T = 60 / speed;
    }
    T = clampd(T, .05, 9);
    a.goAt = d * (1 / T) + V{0, 4.9 * T, 0}, a.aimYaw = std::atan2(d.x, d.z), a.aimUp = std::atan2(d.y, std::hypot(d.x, d.z));
}
V driveOf(const Ped& me, const V& at, double room) {  // flying on with it, never into something, and up out of the street
    V v = g_drive * (room > 8 ? 11. : 17.);
    Vector3 h, n;
    if (const double l = length(v); l > .5 && game::rayHit(toGame(at), toGame(at + v * (.6 + (room + 2) / l)), 1, me, nullptr, &h, &n)) v = {};
    if (game::rayHit(toGame(at), toGame(at + V{0, -room, 0}), 1 | 16, me, nullptr, &h, &n)) v.y = std::max(v.y, 5 + 6 * (1 - length(sub(toSim(h), at)) / room));
    return v;
}

// ---- beginning, and being done ----
void stopSearch() { if (g_air.search) g_air.search->dropped = true, g_air.search.reset(); }
void dropAll(const V& speed) {  // whatever he has is let go of, as it is
    AirMove& a = g_air;
    stopSearch();
    if (a.man) letManGo(speed, {}, false);
    if (g_plane.mine) {
        if (a.move == Move::Tail && a.tow.has) sendOff(speed, a.tow.spun, false, a.tail.o, Entity{});
        else leave();
    }
    g_plane = Carried{};
}
void endAir() {
    g_air = AirMove{};
}
// He goes over into flying: from this body, here, at this speed.
void flyOff(rflight::Sim& sim, const double* x, const double* v, const V& hips, const V& speed, double yaw, double tilt) {
    AirMove& a = g_air;
    if (a.after > 0) return;
    a.after = 1e-6;
    const rflight::Tune tune = sim.fl.tune;
    sim.fl = rflight::Flyer(), sim.fl.tune = tune;
    for (int i = 0; i < kJoints; ++i) sim.fl.x[i] = x[i], sim.fl.v[i] = v[i];
    sim.fl.tilt = tilt, sim.yaw = yaw, sim.turn = 0;
    g_pos = hips, g_vel = speed, g_fast = {};
}

// About the top of the hull, as long as nothing was met: a plane's box goes up to the tip of its fin, metres over that.
double topOf(const Carried& p) { return p.kind == Kind::Plane ? p.low.y + .6 * (p.high.y - p.low.y) : p.high.y; }

bool startAir(Button b, const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips) {
    if (airBusy() || g_stage != Stage::Off || sim.ground) return false;
    double far1 = 1e9, far2 = 1e9;
    V aside;
    Ped who;
    Entity e;
    if (g_people && (b == Button::X || b == Button::Y)) who = pickPerson(me, from, aim, &far1, &aside);
    if (b == Button::X ? g_on && who.valid() : g_moves) e = pick(me, from, aim, &far2);
    const bool person = who.valid() && far1 <= far2;
    if (!person && (b == Button::X || !e.valid())) {
        if (g_moves && !e.valid()) {  // why nothing was taken, for whoever asks
            double least = 999, far_ = 0;
            Vehicle one;
            for (const Vehicle& v : game::nearbyVehicles(110, 64)) {
                const V d = sub(toSim(game::coords(v)), toSim(from));
                const double off = std::acos(clampd(rflight::dot(d, unit(toSim(aim))) / std::max(length(d), .1), -1, 1)) / kD;
                if (off < least) least = off, far_ = length(d), one = v;
            }
            if (least < 60) {
                const uint64_t m = game::modelOf(one);
                const Kind kind = kindOf(m);
                Vector3 h, n;
                util::log("air moves: no vehicle to take: %s, %.0f degrees off, %.0f m away%s%s%s%s%s", models::find(models::VEHICLES, m) ? models::find(models::VEHICLES, m)->name.c_str() : "a vehicle", least, far_, kind == Kind::None ? ", not a kind for this" : "",
                          fun::fairTarget(one) ? "" : ", not to be touched", ENTITY::IS_ENTITY_DEAD(one) & 0xff ? ", a wreck" : "", axesOf(one).y.y < .4 ? ", on its side" : "",
                          game::rayHit(from, game::offset(one, 0, 0, .8f), 1, one, nullptr, &h, &n) ? ", something in between" : "");
            }
        }
        return false;
    }
    if (!flightpose::rig(me, &g_rig)) g_rig = kStandIn;
    g_k = g_rig.h / .95;
    endAir();
    AirMove& a = g_air;
    a.k = g_k, a.move = person ? (b == Button::X ? Move::Swat : Move::Feet) : b == Button::Y ? Move::Tail : b == Button::A ? Move::Ram : Move::Hammer;
    a.at = Doing::Come, a.f.yaw = sim.yaw;
    g_pos = sim.pos + V{0, hips, 0}, g_vel = sim.vel, g_fast = sim.acc, g_t = 0, g_shake = 0;
    if (person) {
        takeMan(who), a.aside = aside;
        if (!flightpose::rigOther(who, &a.theirs)) a.theirs = kStandIn;
        a.k2 = a.theirs.h / .95;
        a.reach = rt::kAct[a.move == Move::Swat ? rt::a_swat : rt::a_feet].reach * g_k;
        a.left = clampd(length(sub(g_pos, toSim(game::coords(who)))) / 34 + .3, .6, 2);
    } else {
        g_model = game::modelOf(e), g_way = 1, g_side = 1;
        take(g_plane, e, 1);
        const Axes ax = axesOf(e);
        const V r = ax.in(sub(g_pos, ax.o)), mid = (g_plane.low + g_plane.high) * .5;
        a.side = r.x >= mid.x ? 1 : -1;
        a.spot = {mid.x, mid.y, mid.z};
        if (a.move == Move::Hammer) a.spot.y = topOf(g_plane);
        const V d = sub(ax.out(a.spot), g_pos);
        if (std::hypot(d.x, d.z) > 1.5) a.f.yaw = std::atan2(d.x, d.z);
        a.reach = clampd(length(d) * .7, 13, 34);
        a.left = clampd(length(d) / 42 + .4, .7, a.move == Move::Tail ? 2.6 : 2.2);
        V p, n;
        a.low = worldHit(e, g_plane.pos, g_plane.pos + V{0, g_plane.low.y - 1.6, 0}, &p, &n);  // it stands on something
        if (a.move == Move::Tail) findTail(me);
    }
    flightsound::play(flightsound::Whoosh, 1.f, .95f), rumble(.4, 120);
    static const char* const kName[] = {"", "grab its end", "straight through", "hammer it down", "shoulder grab and swat", "grab their feet"};
    util::log("air moves: %s: %s, %.0f m away, %.0f m/s%s", kName[int(a.move)], person ? "somebody" : models::find(models::VEHICLES, g_model) ? models::find(models::VEHICLES, g_model)->name.c_str() : "a vehicle",
              length(sub(g_pos, person ? toSim(game::coords(who)) : g_plane.pos)), person ? 0. : g_plane.v, a.low && !person ? ", on the ground" : length(a.aside) > .1 ? ", out from under something" : "");
    return true;
}

// ---- on the way there ----
// Where he has to be and how fast, in the move's frame, and what that frame rides on. True: nothing in the way of the last leg.
bool target(const Ped& me, V* to, V* speed, V* base) {
    AirMove& a = g_air;
    *base = {};
    if (!byVehicle(a.move)) {
        const V c = toSim(game::coords(a.who));
        double y = c.y - 1;
        if (a.left > .22) {  // they turn to him, and he comes down right in front of them
            const V d = sub(g_pos, c);
            if (std::hypot(d.x, d.z) > .6 || a.t < .02) a.toFace = std::atan2(d.x, d.z);
            if (length(a.aside) > .1) a.toFace = std::atan2(a.aside.x, a.aside.z);
            const double h = game::heading(a.who), off = std::remainder(a.toFace - h, 2 * kPi);
            if (a.left < .4) ENTITY::SET_ENTITY_HEADING(a.who, turnOf(h + off * .25));
            groundOf(a.who, c, &y);
            a.f.yaw = a.toFace + kPi;
            const V feet{c.x, y, c.z}, stand = feet + V{std::sin(a.toFace), 0, std::cos(a.toFace)} * a.reach;
            a.f.o = stand;
            if (double own; groundOf(a.who, stand, &own) && std::fabs(own - y) < .6) a.f.o.y = own;
        } else holdStill(a.who);
        *to = V{0, 4.6, -2.9} * g_k, *speed = {0, -14, 9};
        return true;
    }
    *base = g_plane.vel;
    const Axes ax = g_plane.axes();
    if (a.move == Move::Tail) {
        a.f.yaw = std::atan2(ax.z.x, ax.z.z);
        const V o = a.known ? a.tail.o : V{(g_plane.low.x + g_plane.high.x) / 2, g_plane.low.y + .4 * (g_plane.high.y - g_plane.low.y), g_plane.low.z};
        a.f.o = ax.out(o);
        *to = (a.low ? V{0, .3, -2} : V{0, .1, -1.42}) * g_k, *speed = {0, -.2, 4.6};
        const V r = a.f.in(g_pos);
        if (!a.behind && r.z > -1.1) {  // from ahead of its end: round it first
            const bool past = g_plane.kind == Kind::Plane;
            const double wide = std::min(std::max(g_plane.high.x, -g_plane.low.x), 3.2) + 1.8, over = g_plane.high.y - o.y + 1.6, below = g_plane.low.y - o.y - 2;
            *to = past ? V{a.side * .6, r.y < 0 && !a.low ? below : over, -3.4} : V{a.side * wide, .9, -3};
            *speed = {-a.side * 3., past ? (r.y < 0 && !a.low ? 5. : -5.) : -1, -7};
            return false;
        }
        if (!a.behind) a.behind = true, a.left = std::max(a.left, clampd(length(sub(r, *to)) / 40 + .35, .4, 2.2));
        return a.known;
    }
    a.f.o = ax.out(a.spot);
    if (a.left > .25) {
        const V d = sub(a.f.o, g_pos);
        if (std::hypot(d.x, d.z) > 3) a.f.yaw = std::atan2(d.x, d.z);
    }
    if (a.move == Move::Ram) *to = {0, a.low ? 0. : -.8, -a.reach}, *speed = {0, a.low ? 0. : 1., 62 * a.reach / 34};
    else *to = V{0, 1.7, -2.6} * g_k, *speed = {0, 3.4, 5};
    return true;
}
bool feelSpot(const Ped& me) {  // where on it he goes through, or comes down
    AirMove& a = g_air;
    const V mid = (g_plane.low + g_plane.high) * .5;
    const Axes ax = g_plane.axes();
    Hit h;
    double top = topOf(g_plane);
    bool met = false;
    for (const double z : {mid.z, mid.z + g_plane.len * .12, mid.z - g_plane.len * .12})
        if (!met && plainRay(g_plane.e, me, ax, {mid.x, g_plane.high.y + 1, z}, {mid.x, g_plane.low.y, z}, &h)) met = true, top = h.p.y, a.spot.z = z;
    a.spot.y = a.move == Move::Hammer ? top : g_plane.low.y + (top - g_plane.low.y) * .55;
    return met;
}

void showPose(const rflight::Body& bones, const Q& root, const V& hips, Show* show) {  // of a move, into the world
    const Q F = g_air.f.q();
    show->body = bones;
    Fighter::turnBody(show->body, conj(root));
    show->turn = rflight::mul(F, root), show->hips = g_air.f.out(hips);
}

// One step of what he is doing. Returns what happened in it.
void actStep(const Ped& me, double dt, const Buttons& in, rflight::Sim& sim) {
    AirMove& a = g_air;
    if (a.move == Move::Ram || a.move == Move::Hammer) {
        if (!a.hit) a.f.o = g_plane.axes().out(a.spot), a.av = g_plane.vel;
        else a.av = a.av * std::exp(-2.2 * dt), a.f.o = a.f.o + a.av * dt;
        a.act.step(dt);
        if (a.act.events & rt::e_hit) {
            a.hit = a.turn = true;
            const V at = a.spot, there = g_plane.axes().out(at);
            const double heavy = clampd(g_plane.len / 9, .8, 3);
            g_shake = std::max(g_shake, 1.), rumble(1, 420);
            for (int i = 0; i < 4; ++i) breakWindow(g_plane.e, i & 1, i & 2);
            flightsound::playAt(flightsound::Car, toGame(there), 1.f, .85f), flightsound::playAt(flightsound::Crash, toGame(there), 1.f, .9f);
            if (a.move == Move::Ram) {
                flightsound::playAt(flightsound::Glass, toGame(there), 1.f);
                sendOff(g_plane.vel * .6 + a.f.dir({0, a.low ? 5. : 3., 16 / heavy}), a.f.dir({.9, .7, 2.2}) * (1 / heavy), true, at, Entity{});
                g_last = "burst through a vehicle";
            } else {
                double y;
                const bool down = a.low && groundOf(g_plane.e, g_plane.pos + V{0, g_plane.low.y + .6, 0}, &y);
                if (down) flightfx::hit(toGame({there.x, y, there.z}), v3(0, 0, 1), .8f, true, g_now);
                sendOff(down ? V{g_plane.vel.x * .2, -4, g_plane.vel.z * .2} : V{g_plane.vel.x, -64, g_plane.vel.z * .8}, a.f.dir({.5, .25, -.3}) * (1 / heavy), down, at, Entity{});
                g_last = "hammered a vehicle down";
            }
        }
        return;
    }
    if (a.move == Move::Tail) {
        rt::Tow& w = a.tow;
        using P = rt::Swing::Phase;
        const bool hold = w.has && w.sw.phase != P::Gone;
        V drive;
        if (hold) {
            const V at = a.f.out(w.C);
            aimAt(me, at);
            drive = a.f.dirIn(driveOf(me, at, 2.5 + g_plane.len * (w.sw.phase == P::Hold || w.sw.phase == P::Dig ? .35 : .22)));
        }
        if (w.has) w.sw.flat = std::max(0., w.sw.flat - dt / .7);
        const P was = w.sw.phase;
        w.go = a.go;
        w.step(dt, a.f.in(g_plane.pos), a.f.turnIn(g_plane.q), a.f.dirIn(g_plane.vel), hold && was != P::Dig, a.aimYaw - a.f.yaw, a.aimUp, a.f.dirIn(a.goAt), drive);
        const int ev = w.events;
        if (w.has && !(ev & rt::e_thrown) && w.sw.phase != P::Gone) {
            g_plane.pos = a.f.out(w.pos), g_plane.q = rflight::mul(a.f.q(), w.q), g_plane.vel = a.f.dir(w.vel), g_plane.v = length(g_plane.vel);
            const V z = rot(g_plane.q, {0, 0, 1});
            g_plane.yaw = std::atan2(z.x, z.z) / kD, g_plane.t += dt;
        }
        if (ev & rt::e_caught) {
            g_plane.kick = 1, g_shake = std::max(g_shake, .4), rumble(.7, 200);
            flightsound::play(flightsound::Car, .8f, .85f);
            if (g_plane.kind == Kind::Plane) VEHICLE::SET_VEHICLE_ENGINE_ON(g_plane.e, FALSE, TRUE, TRUE);  // his face is where a jet's flame comes out
            util::log("air moves: has it by the end after %.2f s, hands %.3f m short", g_t, w.sw.gap);
        }
        if (ev & rt::e_swing) flightsound::play(flightsound::Whoosh, .8f, .7f), rumble(.4, 200);
        if (w.sw.phase == P::Round) {  // every time round can be heard
            a.round += std::fabs(w.sw.om) * dt;
            if (a.round > 2 * kPi) a.round -= 2 * kPi, flightsound::play(flightsound::Whoosh, .7f, float(clampd(.55 + w.sw.om * .05, .5, 1))), rumble(.3, 90);
        }
        if (ev & rt::e_thrown) {
            flightsound::play(flightsound::Whoosh, 1.f, .8f), flightsound::play(flightsound::TakeOff, .7f, .8f), rumble(1, 260), g_shake = std::max(g_shake, .5);
            util::log("air moves: thrown at %.0f m/s%s", length(a.goAt), a.foe.a ? ", at what the lock is on" : "");
            sendOff(a.goAt, a.f.dir(w.spun), false, a.tail.o, a.foe);
            g_last = "threw a vehicle";
        }
        return;
    }
    // --- somebody
    rt::Nab& n = a.nab;
    using P = rt::Nab::Phase;
    const bool have = game::exists(a.who);
    if (!n.limp && have) readJoints(a.who);
    const bool swings = n.phase == P::Swing && n.sw.phase != rt::Swing::Phase::Gone;
    if (swings) {
        const V at = a.f.out(n.C);
        aimAt(me, at);
        n.C = n.C + a.f.dirIn(driveOf(me, at, 3.4)) * dt;
    }
    n.go = a.go;
    if (n.limp) {
        n.floor = floorUnder(a.who, a.f, n.man);
    }
    n.step(dt, swings, a.aimYaw - a.f.yaw, a.aimUp, a.f.dirIn(a.goAt));
    const int ev = n.events;
    if (length(a.aside) > .1) {  // out from under it first, then up
        if (ev & rt::e_off) a.off = 0, a.rise0 = n.act.hips.y, a.foot = a.f.o;
        if (a.off >= 0 && a.off < 1) {
            a.off = std::min(1., a.off + dt);
            if (n.phase == P::Act) a.risen = std::max(0., n.act.hips.y - a.rise0);
            a.f.o = a.foot + a.aside * rt::soft3(a.off / .42) + V{0, -a.risen * (1 - rt::soft3((a.off - .26) / .6)), 0};
        }
    }
    if (n.limp && !a.limp && a.man) {
        a.limp = true;
        PED::SET_PED_CAN_RAGDOLL(a.who, FALSE);
        ENTITY::SET_ENTITY_COLLISION(a.who, FALSE, FALSE, FALSE);
    }
    if (ev & rt::e_land) {
        const Vector3 g = toGame(a.f.o);
        flightfx::softly(g, v3(0, 0, 1), .3f, g_now);
        flightsound::play(flightsound::Land, .5f, 1.15f), rumble(.5, 140), g_shake = std::max(g_shake, .35);
    }
    if (ev & rt::e_grab) flightsound::play(flightsound::Punch, .45f, 1.15f);
    if (ev & rt::e_off) flightsound::play(flightsound::TakeOff, .9f), flightsound::play(flightsound::Whoosh, .8f, 1.1f), rumble(.6, 160);
    // The round for the head is sent while he still holds them: it is seen a tenth of a second after, as the hand gets there.
    if (a.move == Move::Swat && a.man && a.limp && n.act.t > 1.39 && a.rounds < 3 && n.act.t > 1.39 + .05 * a.rounds && (a.rounds < 2 || !(ENTITY::IS_ENTITY_DEAD(a.who) & 0xff))) {
        ENTITY::SET_ENTITY_COLLISION(a.who, TRUE, TRUE, FALSE);
        features::burstHeadOf(me, a.who, a.rounds), ++a.rounds;
    }
    if (ev & rt::e_hit) {
        flightsound::play(flightsound::Whoosh, .7f, 1.4f), flightsound::play(flightsound::Punch, 1.f, .85f), rumble(.9, 160), g_shake = std::max(g_shake, .35);
        const V v = a.f.dir(n.man.v[rt::Rag::mid]);
        letManGo(v, a.f.dir({0, 0, -5}), false);
        g_loose.head = true;
        g_last = "swatted a head off";
    }
    if (n.phase == P::Swing && n.sw.phase == rt::Swing::Phase::Round) {
        a.round += std::fabs(n.sw.om) * dt;
        if (a.round > 2 * kPi) a.round -= 2 * kPi, flightsound::play(flightsound::Whoosh, .55f, float(clampd(.75 + n.sw.om * .05, .7, 1.2)));
    }
    if (ev & rt::e_thrown) {
        flightsound::play(flightsound::Whoosh, 1.f, 1.f), rumble(.7, 180), g_shake = std::max(g_shake, .25);
        const Q q = n.sw.P;
        const V spin = rot(q, {0, 1, 0}) * (n.sw.om * .4);
        util::log("air moves: thrown at %.0f m/s%s", length(a.goAt), a.foe.a ? ", at what the lock is on" : "");
        letManGo(a.goAt, a.f.dir(spin), true);
        g_last = "threw somebody";
    }
    (void)in, (void)sim;
}

bool tickAir(const Ped& me, double now, float dt_, const Buttons& in, rflight::Sim& sim, double hips, Show* show, View* view) {
    AirMove& a = g_air;
    g_now = now;
    superhuman::guardFor(1.5);
    g_plane.turned = 0;
    const bool vehicle = byVehicle(a.move);
    const Entity held = vehicle ? Entity(g_plane.e) : Entity(a.who);
    const bool has = vehicle ? g_plane.mine : a.man;
    if (has && !game::exists(held)) {  // the game took it away
        if (vehicle) g_plane.mine = false;
        else a.man = false, flightpose::endOther();
        if (a.at == Doing::Come) { stopSearch(), g_plane = Carried{}, endAir(); return false; }
    }
    if (has && game::exists(held)) ENTITY::SET_ENTITY_NO_COLLISION_ENTITY(me, held, FALSE);
    // --- buttons
    using P = rt::Swing::Phase;
    if (a.soon && a.tow.sw.phase == P::Hold) a.soon = false, a.tow.sw.spin();
    rt::Swing* sw = a.move == Move::Tail ? &a.tow.sw : a.move == Move::Feet && a.nab.phase == rt::Nab::Phase::Swing ? &a.nab.sw : nullptr;
    if (a.at == Doing::Come && in.jump) {  // thought better of it
        dropAll({}), endAir();
        return false;
    }
    if (a.at == Doing::Act && sw && sw->phase != P::Gone && sw->phase != P::Catch) {
        if (in.jump) {  // just let go
            const V v = a.move == Move::Tail ? g_plane.vel : V{};
            util::log("air moves: let go of it");
            showPose(sw->bones, sw->root, sw->hips, show);
            const V at = a.f.out(sw->hips);
            const double yaw = a.f.yaw + sw->th;
            a.last = show->body, a.lastTurn = show->turn, a.lastPos = at;
            flyOff(sim, sw->x, sw->v, at, v, yaw, sw->lean.x);
            dropAll(v);
            a.at = Doing::Out;
        } else if (in.y && sw->phase == P::Dig) a.soon = true;  // pressed before it has come to a stop
        else if (in.y && sw->phase == P::Hold && !a.go) sw->spin();
        else if ((in.y && sw->phase == P::Round) || in.x) a.go = true;
    }
    if (a.at == Doing::Come && vehicle && a.move == Move::Tail) findTail(me);
    if (g_plane.mine && g_plane.loose) {
        const double yaw = g_plane.yaw;
        read(g_plane, g_plane.e), g_plane.turned = std::remainder(g_plane.yaw - yaw, 360.) * kD;
    }
    const bool carried = a.at == Doing::Act && a.move == Move::Tail && a.tow.has;
    for (double rest = dt_; rest > 1e-6;) {
        const double dt = std::min(rest, 1. / 60);
        rest -= dt, g_t += dt, a.t += dt;
        if (g_plane.mine && !(a.at == Doing::Act && a.move == Move::Tail && a.tow.has)) drift(g_plane, dt);
        if (a.at == Doing::Come) {
            g_pos = g_pos + g_vel * dt;
            g_pos.y = std::max(g_pos.y, sim.floor + .7);
            V to, speed, base;
            const bool clear = target(me, &to, &speed, &base);
            const V r = a.f.in(g_pos), v = a.f.dirIn(sub(g_vel, base));
            a.left -= dt;
            if (!clear) {
                a.left = std::max(a.left, .3);
                if (a.move == Move::Tail && a.behind && (a.waited += dt) > 4) util::log("air moves: no end found in time, after %d rays: the edge of its box", a.search ? a.search->rays : 0), a.tail = boxTail(g_plane), a.known = a.checked = true, stopSearch();
            }
            if (vehicle && a.move != Move::Tail && !a.felt && a.left <= .3 && a.left > .08) a.felt = feelSpot(me);
            // The blow comes when he is there, not when the time is up: out of a boost he may still be far off, or much too fast.
            if (const double off = length(sub(r, to)), over = length(sub(v, speed)); a.left <= .5 / 60 && a.late < 3 && (off > 5 || over > 45)) {
                if (a.late == 0) util::log("air moves: not there yet: %.0f m off, %.0f m/s too fast", off, over);
                const double more = clampd(off / 55 + over / 300 + .1, .2, .9);
                a.left = more, a.late += more;
            }
            if (a.left <= .5 / 60) {
                double x[kJoints];
                const double w = a.move == Move::Tail ? 1 : byVehicle(a.move) ? 0 : .8;
                rt::armedFor(sim.fl.x, w, a.move == Move::Tail ? rt::kReaching : rt::kComing, a.move == Move::Tail, x);
                const rt::From from{x, sim.fl.v, a.f.turnIn(heading(sim.yaw, sim.fl.tilt, sim.fl.bank)), r, v};
                a.at = Doing::Act;
                if (a.move == Move::Tail) {
                    if (g_plane.loose) g_plane.loose = false, g_plane.t = 0, sit(g_plane);
                    a.f.o = g_plane.pos;
                    a.tow.begin(g_rig, a.tail, from), a.tow.sw.flat = a.low ? 1 : 0;
                    a.tow.step(0, a.f.in(g_plane.pos), a.f.turnIn(g_plane.q), a.f.dirIn(g_plane.vel), false, 0, 0, {});
                } else if (vehicle) {
                    a.act.of(g_rig), a.act.begin(a.move == Move::Ram ? rt::a_ram : rt::a_hammer, from), a.av = g_plane.vel;
                } else {
                    if (!readJoints(a.who)) { dropAll({}), endAir(); return false; }
                    a.nab.begin(g_rig, a.theirs, a.move == Move::Feet, from);
                    for (int s = 0; s < 2; ++s) {
                        const rt::ActFoot& f = rt::kAct[a.move == Move::Feet ? rt::a_feet : rt::a_swat].feet[s];
                        double y;
                        a.nab.ground[s] = groundOf(a.who, a.f.out({f.x * g_k, 0, f.z * g_k}), &y) ? clampd(y - a.f.o.y, -.25, .25) : 0;
                    }
                }
                rest = std::max(rest, .001);  // always one step of it in this frame: or there'd be no pose to show, and he'd be drawn at 0,0,0
                continue;
            }
            g_vel = base + a.f.dir(braked(v, length(r), dt));
            const V F = steer(r, a.f.dirIn(sub(g_vel, base)), to, speed, a.left);
            g_fast = a.f.dir(F);
            const double c = length(g_fast), most = vehicle ? 420 : 300;
            if (c > most) g_fast = g_fast * (most / c);
            g_vel = g_vel + g_fast * dt;
            const V go = a.move == Move::Ram ? sub(g_vel, base * .5) : g_vel;
            const double want = std::hypot(go.x, go.z) > 3 && a.left > .14 ? std::atan2(go.x, go.z) : a.f.yaw, was = sim.yaw;
            sim.yaw += std::remainder(want - sim.yaw, 2 * kPi) * (1 - std::exp(-(a.left < .3 ? 12 : 7) * dt));
            sim.turn += ((sim.yaw - was) / dt / kD - sim.turn) * (1 - std::exp(-9 * dt));
            sim.vel = g_vel, sim.acc = g_fast, sim.ground = sim.light = false, sim.nearing = 0;
            sim.fl.step(dt, sim.sense(vehicle ? 2 : 1));
            continue;
        }
        if (a.at == Doing::Act) actStep(me, dt, in, sim);
        if (a.after > 0) {
            a.after += dt;
            g_fast = g_vel * -1.5 + g_drive * 34., g_vel = g_vel + g_fast * dt;  // the stick counts again
            V at, n;  // still quick out of a burst: not into a wall
            if (length(g_vel) > 2 && worldHit(g_apart, g_pos, g_pos + g_vel * dt + unit(g_vel) * .6, &at, &n)) g_vel = g_vel + n * -std::min(0., rflight::dot(g_vel, n));
            g_pos = g_pos + g_vel * dt;
            g_pos.y = std::max(g_pos.y, sim.floor + 1);
            sim.vel = g_vel, sim.acc = g_fast, sim.ground = false;
            sim.fl.step(dt, sim.sense(0));
        }
        // --- how he is now, in the move's own frame
        if (a.at == Doing::Act && !a.blocked) {
            if (a.move == Move::Ram || a.move == Move::Hammer) {
                rt::Grip fists[2];
                a.act.fists(fists), a.act.build(fists, dt);
                showPose(a.act.bones, a.act.root, a.act.hips, show);
                // through the vehicle, not through what stands behind it
                if (a.hit && length(a.lastHips) > 0) {
                    const V d = sub(show->hips, a.lastHips);
                    V at, n;
                    if (length(d) > .02 && worldHit(g_apart, a.lastHips, show->hips + unit(d) * .6, &at, &n)) {
                        a.blocked = true, show->hips = a.lastHips;
                        flightsound::play(flightsound::Wall, .8f), g_shake = std::max(g_shake, .6);
                        a.last = show->body, a.lastTurn = show->turn, a.lastPos = show->hips;
                        flyOff(sim, a.act.x, a.act.v, show->hips, n * 3., a.f.yaw + a.act.yaw, a.act.tilt(0));
                        a.at = Doing::Out;
                    }
                }
                show->hips.y = std::max(show->hips.y, sim.floor + (a.move == Move::Ram ? .55 : .8));
                a.lastHips = show->hips;
                if ((a.act.done || (a.hit && a.act.t > kAfterBlow)) && !a.blocked) {
                    a.last = show->body, a.lastTurn = show->turn, a.lastPos = show->hips;
                    flyOff(sim, a.act.x, a.act.v, show->hips, a.av + a.f.dir(a.act.hv), a.f.yaw + a.act.yaw, a.act.tilt(0));
                    a.at = Doing::Out;
                }
            } else if (a.move == Move::Tail) {
                showPose(a.tow.sw.bones, a.tow.sw.root, a.tow.sw.hips, show);
            } else {
                const bool swing = a.nab.phase == rt::Nab::Phase::Swing;
                if (a.nab.phase != rt::Nab::Phase::End) showPose(*a.nab.bones, swing ? a.nab.sw.root : a.nab.act.root, a.nab.hips, show);
                if (a.nab.phase == rt::Nab::Phase::End || (a.move == Move::Swat && a.nab.headless && a.nab.act.t > kAfterSwat)) {
                    showPose(*a.nab.bones, a.nab.act.root, a.nab.hips, show);
                    a.last = show->body, a.lastTurn = show->turn, a.lastPos = show->hips;
                    flyOff(sim, a.nab.act.x, a.nab.act.v, show->hips, a.f.dir(a.nab.act.hv), a.f.yaw, a.nab.act.tilt(0));
                    a.at = Doing::Out;
                }
            }
            if (sw && sw->phase == P::Gone && sw->t > kAfterThrow) flyOff(sim, sw->x, sw->v, show->hips, a.f.dir(sw->slip), a.f.yaw + sw->th, sw->lean.x);
        }
    }
    // --- what he has goes with him
    if (g_plane.mine) {
        if (a.at == Doing::Act && a.move == Move::Tail && a.tow.has) {
            if (!carried) g_plane.air = true;
            place(g_plane), burnOn(g_plane);
        } else if (g_plane.air && a.at == Doing::Come && !lookOut(g_plane, dt_, true)) {
            dropAll({}), endAir();
            return false;
        } else place(g_plane), burnOn(g_plane);
    }
    if (a.man && a.limp) showMan(dt_);

    // --- how that looks from here
    if (a.at == Doing::Come) {
        double x[kJoints];
        const double w = a.move == Move::Tail ? (a.behind ? rfight::ease(1 - (a.left - .05) / .45) : 0) : vehicle ? 0 : .8 * rt::soft3(1 - (a.left - .02) / .3);
        rt::armedFor(sim.fl.x, clampd(w, 0, 1), a.move == Move::Tail ? rt::kReaching : rt::kComing, a.move == Move::Tail, x);
        rflight::solve(x, show->body);
        show->turn = heading(sim.yaw, sim.fl.tilt, sim.fl.bank), show->hips = g_pos + V{0, sim.fl.bob, 0};
        const Vector3 at = vehicle ? toGame(g_plane.axes().out((g_plane.high + g_plane.low) * .5)) : game::coords(a.who);
        const V box = sub(g_plane.high, g_plane.low);
        laser::ring(at, vehicle ? float(clampd(length({box.x, box.y, box.z * .5}) * .5, 1, 9)) : 1.f, 0.f);
    } else {
        if (a.at == Doing::Out) show->body = a.last, show->turn = a.lastTurn, show->hips = a.lastPos;
        const double yaw = std::atan2(rot(show->turn, {0, 0, 1}).x, rot(show->turn, {0, 0, 1}).z);
        if (a.after > 0) {
            const double k = rfight::ease(a.after / (kOver - .02));
            rflight::Body b;
            rflight::solve(sim.fl.x, b);
            const Q to = heading(sim.yaw, sim.fl.tilt, sim.fl.bank), was = show->turn;
            show->turn = rfight::nlerp(was, to, k);
            Fighter::turnBody(show->body, rflight::mul(conj(show->turn), was)), Fighter::turnBody(b, rflight::mul(conj(show->turn), to));
            blend(show->body, b, k);
            show->hips = show->hips + sub(g_pos + V{0, sim.fl.bob, 0}, show->hips) * k;
        } else {
            if (dt_ > 1e-4) sim.vel = sub(show->hips, g_pos) * (1 / dt_);
            if (const double l = length(sim.vel); l > 120) sim.vel = sim.vel * (120 / l);
            g_pos = show->hips, sim.yaw = yaw;
        }
    }
    sim.pos = g_pos + V{0, -hips, 0};
    // --- the camera
    const double L = g_plane.mine ? g_plane.len : 4, big = clampd((L - 6) / 30, 0, 1);
    view->tumbling = false, view->clear = true, view->plane = Entity{}, view->yawAlong = 0, view->shake = g_shake, g_shake = 0;
    view->middle = toGame(show->hips);
    double az = -60, el = 8, back = 5;
    view->quick = 1;
    if (a.at == Doing::Come && a.move == Move::Hammer && !a.low) az = 40, el = 30, back = 10 + 3 * big;  // he and the whole of its roof
    else if (a.at == Doing::Come) az = byVehicle(a.move) ? 24 : -34, el = 11, back = 5;
    else if (a.move == Move::Tail) {
        const bool round = a.tow.sw.phase == P::Wind || a.tow.sw.phase == P::Round;
        az = -56, el = 10, back = a.tow.sw.phase == P::Gone ? 7 + 4 * big : round ? 5.5 + L * .95 : 6 + L * .28;
    } else if (a.move == Move::Feet) az = -62, el = 9, back = a.nab.phase == rt::Nab::Phase::Swing ? 7 : 5.2;
    else if (a.move == Move::Swat) az = -70, el = 5, back = a.nab.act.t > 1 ? 3.7 : 5.2;
    else if (a.move == Move::Ram) {  // once he is through: along his way, he flies on at once
        if (!a.hit) az = 50, el = 9, back = 8.5;
        else az = 30, el = 9, back = 10;
    } else if (a.hit && !a.low) az = 72, el = a.at == Doing::Act ? 52 : 26, back = 8.5 + 3 * big;  // after it, down
    else if (!a.low) az = 60, el = 30, back = 10 + 3 * big;
    else az = 72, el = 8, back = 6.8;
    view->again = a.turn, a.turn = false;
    view->yaw = a.f.yaw + az * kD, view->pitch = -el * kD, view->back = back;
    if (a.after > kOver) {
        dropAll({});
        sim.vel = g_vel, sim.acc = g_fast, sim.ground = false, sim.lift = 0, sim.boostWas = 0;
        endAir();
        util::log("air moves: flying again");
    }
    return true;
}
bool airEnding() {  // its blow is done: a press from here on is for the next one
    const AirMove& a = g_air;
    using P = rt::Swing::Phase;
    return a.at == Doing::Out || (a.at == Doing::Act && (a.hit || a.nab.headless || (a.move == Move::Tail && a.tow.sw.phase == P::Gone) || (a.move == Move::Feet && a.nab.phase == rt::Nab::Phase::Swing && a.nab.sw.phase == P::Gone)));
}
void resetAir() {
    if (airBusy()) dropAll({});
    flightpose::endOther();
    g_loose = Loose{};
    g_air = AirMove{};
    g_flung.clear();
}
bool airHolds(Entity* what) {  // something in his hands that can be thrown
    const AirMove& a = g_air;
    if (a.at != Doing::Act) return false;
    if (a.move == Move::Tail && a.tow.has && g_plane.mine) return *what = g_plane.e, true;
    if (a.move == Move::Feet && a.man && a.nab.phase == rt::Nab::Phase::Swing) return *what = a.who, true;
    return false;
}
