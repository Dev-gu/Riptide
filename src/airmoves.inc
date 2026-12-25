// Riptide Motion (1.23.0): what you do to vehicles and people from the air. Included by planeride.cpp, inside its unnamed
// namespace: it carries the vehicle the same way, finds things with the same rays and lets the same falling run its course.
//
// Y on a vehicle: up behind it, hands on its end, stopped in the air; Y again and it goes round, Y once more (or X at any
// time) and it flies at what the laser eyes' lock is on, or where you look. Y on a person: the same by the feet. X on a
// person: down in front of them, up with a hand on their shoulder, and the right arm takes the head off. A: straight through
// a vehicle. Y held on a person (1.25.0): both wrists, up, a foot against them, and the arms come off. B held on a person: up by
// the shoulder, let go of at the top, and both fists drive them into the ground. B: down on it with both fists. Y held on a vehicle (1.24.0): over his head with it (rlift.h, the app's lifts.js).
//
// The body is rtoss.h, the same as in the Riptide Motion app (tosses.js, nabs.js and blows.js are what this file does there).
// Everything is worked out in a frame of the move's own (Way), and people hang from him by the app's own limp body (Rag)
// until he lets go: then the game's ragdoll has them, with the speed they had.
namespace rt = rtoss;
enum class Move { None, Tail, Ram, Hammer, Swat, Feet, Lift, Tear, Spike };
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
struct Flung { Ped who; V was; double t = 0; Entity foe; bool spiked = false; V at; bool seen = false; int rounds = 0; };  // somebody you have thrown; spiked: hammered into the ground; at: where they were the frame before
struct Splat { Ped who; double t = 0; int heads = 0, limbs = 0; bool dust = false; };  // what the ground does to whoever is spiked into it
// Let go of: shown falling by our own limp body until the game's ragdoll has them, which starts from how they lie then.
struct Loose { Ped who; rt::Rag body; Way f; V turning; int frames = 0, pushed = 0; bool head = false; };
struct TailSearch : Search { V lo, hi; Rig rig; rt::Tail tail; };
struct LiftSearch : Search { V lo, hi; Rig rig; int beside = 0; rt::LiftAt spots; };
struct KnownLift { bool ok = false; double k = 0; rt::LiftAt spots; };
struct KnownTail { bool ok = false; double k = 0; rt::Tail tail; };

struct AirMove {
    bool felt = false;  // the spot on it has been felt for and found
    double late = 0;  // how much longer the way there took than planned
    double searchAt = 0;  // not looking for its end before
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
    // over his head
    rt::Lift lift;
    rt::LiftAt spots;
    rt::Lift::How how = rt::Lift::How::Air;
    std::shared_ptr<LiftSearch> feel;
    bool spotted = false, wet = false, held = true, gently = false, upWas = true;  // held: Y hasn't been let go of since; gently: put down, not thrown
    int beside = 0;                                      // which side of it he stands at, 0: under it, along its nose
    double floorY = 0, out = 0, upAt = -1;               // out: how far from its middle he has to stay until he is low enough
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
std::vector<Splat> g_splats;
std::map<uint64_t, KnownTail> g_tails;
std::map<std::pair<uint64_t, int>, KnownLift> g_lifts;
bool g_people = true, g_moves = true;
Loose g_loose;
V g_lookFrom, g_lookTo{0, 0, 1}, g_drive;

// How long a move is still his after its blow, before he flies again (s): the app plays each to its end, 1.5 to 2.5 s in all,
// and in the game that was a wait between one attack and the next.
constexpr double kAfterThrow = .32, kAfterBlow = .34, kAfterSwat = 1.64, kAfterTear = 1.98, kAfterSpike = 2.02, kOver = .28;  // kAfterSwat: by the move's own clock, it hits at 1.5, and the other two at 1.56 and 1.6
constexpr double kTap = .28;  // s: a button held longer than this is held
bool airBusy() { return g_air.at != Doing::Off; }
rt::Nab::How nabOf(Move m) { using H = rt::Nab::How; return m == Move::Feet ? H::Feet : m == Move::Tear ? H::Tear : m == Move::Spike ? H::Spike : H::Swat; }
bool byVehicle(Move m) { return m == Move::Tail || m == Move::Ram || m == Move::Hammer || m == Move::Lift; }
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

// ---- over his head ----
void thinkLift(std::shared_ptr<LiftSearch> s) {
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
    s->ok = rt::liftOf(ray, s->lo, s->hi, s->beside, s->rig, &s->spots);
    s->state.store(3, std::memory_order_release);
}
bool groundOf(const Entity& but, const V& at, double* y);
// How it is to be lifted, once it is known where his hands go: by its side, from right under it, or out of the air.
void chooseLift() {
    AirMove& a = g_air;
    const Axes ax = g_plane.axes();
    const double under = ax.out({a.spots.o.x, a.spots.under, a.spots.o.z}).y;
    if (!a.low) { a.how = rt::Lift::How::Air; return; }
    double y;
    if (a.wet && waterAt(g_plane.pos, &y)) a.floorY = y + .1;
    else if (groundOf(g_plane.e, {ax.o.x, under + .3, ax.o.z}, &y)) a.floorY = y, a.wet = false;
    else a.floorY = g_plane.pos.y + g_plane.low.y;
    a.how = a.beside && under - a.floorY < g_k ? rt::Lift::How::Car : rt::Lift::How::Under;
}
void findLift(const Ped& me) {
    AirMove& a = g_air;
    if (a.spotted) return;
    const auto key = std::pair{g_model, a.beside};
    const auto done = [&](const KnownLift& l) { a.spots = l.spots, a.spotted = true, chooseLift(); };
    if (!a.feel) {
        if (const auto it = g_lifts.find(key); it != g_lifts.end() && std::fabs(it->second.k - g_k) < .005) return done(it->second);
        if (length(sub(g_pos, g_plane.pos)) > 45 + g_plane.len) return;  // the game has only a rough shape for it yet
        a.feel = std::make_shared<LiftSearch>();
        a.feel->lo = g_plane.low, a.feel->hi = g_plane.high, a.feel->rig = g_rig, a.feel->plain = true, a.feel->beside = a.beside;
        std::thread(thinkLift, a.feel).detach();
    }
    if (!serve(*a.feel, g_plane.e, me, 6)) return;
    const KnownLift l{a.feel->ok, g_k, a.feel->spots};
    util::log("air moves: under model %llx, hands %.2f m from its middle, %.2f m up in its box, after %d rays (%d met it)%s", static_cast<unsigned long long>(g_model), l.spots.o.z, l.spots.under - g_plane.low.y, a.feel->rays, a.feel->met, l.ok ? "" : ": nothing flat, so its box");
    if (a.feel->met) g_lifts[key] = l;
    a.feel.reset();
    done(l);
}
// Y is still down: not by its end after all, but over his head.
void overHead(const Ped& me) {
    AirMove& a = g_air;
    if (a.search) a.search->dropped = true, a.search.reset();
    a.move = Move::Lift, a.behind = false, a.waited = 0;
    double w;
    a.wet = a.low && g_plane.kind == Kind::Boat && waterAt(g_plane.pos, &w) && std::fabs(g_plane.pos.y - w) < 4;
    if (g_plane.kind == Kind::Boat && !a.wet && waterAt(g_plane.pos, &w) && std::fabs(g_plane.pos.y - w) < 4) a.low = a.wet = true;  // nothing solid under a boat
    const Axes ax = g_plane.axes();
    a.beside = 0;
    if (a.low && lying(g_plane.kind)) {  // from the side he is at, unless there is no room there
        a.beside = rflight::dot(sub(g_pos, ax.o), ax.x) >= 0 ? 1 : -1;
        const auto room = [&](int s) { V p, n; return !worldHit(g_plane.e, g_plane.pos + V{0, .5, 0}, g_plane.pos + V{0, .5, 0} + ax.x * (s * (g_plane.high.x + 1.5)), &p, &n); };
        if (!room(a.beside) && room(-a.beside)) a.beside = -a.beside;
    }
    a.how = !a.low ? rt::Lift::How::Air : a.beside ? rt::Lift::How::Car : rt::Lift::How::Under;
    a.left = std::max(a.left, .5);
    findLift(me);
    util::log("air moves: Y held: over his head%s", !a.low ? ", in the air" : a.wet ? ", out of the water" : a.beside ? ", from its side" : ", from under it");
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
    // The game's own list of who is near is short: everybody there is, where ViceHook can say so. For the ring an older list will do.
    constexpr float kSpot = 160;
    std::vector<Ped> found;
    for (const Entity& e : game::everyone(true, g_again ? 8 : 3)) if (length(sub(toSim(game::coords(e)), at)) < kSpot) found.push_back(Ped(e));
    for (const Ped& p : found) {
        const V c = toSim(game::coords(p)), d = sub(c, eye);  // (where they are first: it leaves few to ask more about)
        const double far_ = length(sub(c, at)), off = std::acos(clampd(rflight::dot(d, a) / std::max(length(d), .1), -1, 1)) / kD;
#ifdef KEROSENE_LAB
        if (!g_labHit)
#endif
        if (off > 20 + 8 * clampd(g_further / 300, 0, 1) + 40 * clampd((14 - far_) / 11, 0, 1)) continue;
        if (!standing(p)) continue;
        list.push_back({p, softer(p, far_ * .3 + off * 4)});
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
        // Under a roof or a bridge the way out takes up to two hundred rays: for the ring what was found holds for a while.
        struct Known { Ped p; V at, aside; bool ok; double till; };
        static std::vector<Known> known;
        known.erase(std::remove_if(known.begin(), known.end(), [](const Known& k) { return g_now > k.till || g_now < k.till - 5; }), known.end());
        const auto k = std::find_if(known.begin(), known.end(), [&](const Known& o) { return o.p == list[i].p && length(sub(o.at, c)) < 1.5; });
        bool ok;
        if (g_again && k != known.end()) ok = k->ok, *aside = k->aside;
        else {
            ok = wayUp(list[i].p, c, at, aside);
            known.push_back({list[i].p, c, *aside, ok, g_now + 1.5});
        }
        if (!ok) { ++roof; continue; }  // a roof, a bridge
        return *score = list[i].score, list[i].p;
    }
    if (!list.empty() && !g_again) util::log("air moves: nobody to take of %d in view: %d behind something, %d off the ground, %d with no way up", int(list.size()), wall, ground, roof);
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
    now.joints = &a.joints, now.shoulder = p[R::Rsh], now.ankle[0] = p[R::Lan], now.ankle[1] = p[R::Ran], now.wrist[0] = p[R::Rwr], now.wrist[1] = p[R::Lwr], now.hips = hips;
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
bool homing(const Entity& e, const Entity& foe, V* v, double size, double dt, double sent) {  // sent: how fast it was thrown, and so it stays
    if (!foe.a || !game::exists(foe)) return false;
    const V at = toSim(game::coords(e)), to = toSim(game::coords(foe));
    engine::Vec3 mn, mx;
    const double big = hitbox::bounds(game::modelOf(foe), &mn, &mx) ? std::min(9.f, std::max(mx.y - mn.y, mx.x - mn.x) * .4f) : .6;
    const V d = sub(to, at);
    const double l = length(d), speed = std::max(sent, 20.);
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
// ---- what is thrown runs into other vehicles ----
// A parked car is asleep, or held where it stands: whatever ran into it stopped as at a wall, and it got no dent (Dev-gu,
// 2026-12-24). So every vehicle in the way is woken and let loose before the thrown one gets there, and at the blow it gets its
// share of the speed, by the size of both, and is damaged where it was hit.
struct Struck { Entity e; double till; float engine; };
std::vector<Struck> g_struck;  // for a second a struck vehicle doesn't blow up from the dent itself
void tickStruck() {
    for (size_t i = 0; i < g_struck.size();) {
        const Struck& s = g_struck[i];
        const bool there = game::exists(s.e);
        if (there && !ENTITY::IS_ENTITY_DEAD(s.e) && VEHICLE::GET_VEHICLE_ENGINE_HEALTH(s.e) < s.engine) VEHICLE::SET_VEHICLE_ENGINE_HEALTH(s.e, s.engine);
        if (there && g_now < s.till) { ++i; continue; }
        if (there) VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_DAMAGE(s.e, FALSE), VEHICLE::SET_VEHICLE_EXPLODES_ON_HIGH_EXPLOSION_DAMAGE(s.e, TRUE);
        g_struck.erase(g_struck.begin() + i);
    }
}
void strikeOthers(Carried& p, const V& had, double dt) {
    const Axes a = axesOf(p.e);
    V v = velocityOf(p.e);
    if (length(had) > length(v)) v = had;  // the game may have stopped it at the other one already
    const double speed = length(v);
    if (speed < 5) return;
    if (g_now > p.lookedAt + .12) {
        p.lookedAt = g_now, p.near_.clear();
        const std::vector<Entity> found = game::everyone(false, 2);
        for (const Entity& o : found) {
            if (o == p.e || o == g_plane.e || o == g_double.e || !game::exists(o)) continue;
            if (length(sub(toSim(game::coords(o)), a.o)) > p.len * .5 + 16 + speed * .4 || (!(o == p.foe) && !fun::fairTarget(o))) continue;
            if (std::find(p.struck.begin(), p.struck.end(), o) != p.struck.end()) continue;
            ENTITY::FREEZE_ENTITY_POSITION(o, FALSE), ENTITY::SET_ENTITY_DYNAMIC(o, TRUE), PHYSICS::ACTIVATE_PHYSICS(o);
            p.near_.push_back(o);
        }
    }
    const V size = sub(p.high, p.low), mid = (p.high + p.low) * .5;
    const double thick = std::min(size.x, size.y) * .5;
    for (size_t i = 0; i < p.near_.size(); ++i) {
        const Entity o = p.near_[i];
        engine::Vec3 mn, mx;
        if (!game::exists(o) || !hitbox::bounds(game::modelOf(o), &mn, &mx)) continue;
        const Axes b = axesOf(o);
        const V its = velocityOf(o), rel = sub(v, its), lo{-mx.x, mn.z, mn.y}, hi{-mn.x, mx.z, mx.y};
        const double hard = length(rel);
        if (hard < 5 || rflight::dot(rel, sub(b.o, a.o)) <= 0) continue;
        // Five spots along the thrown one, from where it is to where it will be in a frame or two, against the other one's box.
        const V ahead = rel * clampd(dt * 1.5, .016, .06);
        bool met = false;
        V at;
        for (int k = 0; k < 5 && !met; ++k) for (int s = 0; s < 4 && !met; ++s) {
            const V q = b.in(sub(a.out({mid.x, mid.y, p.low.z + size.z * (.08 + .21 * k)}) + ahead * (s / 3.), b.o));
            const V on{clampd(q.x, lo.x, hi.x), clampd(q.y, lo.y, hi.y), clampd(q.z, lo.z, hi.z)};
            if (length(sub(q, on)) < thick + .15) met = true, at = b.out(on);
        }
        if (!met && ENTITY::IS_ENTITY_TOUCHING_ENTITY(p.e, o)) {  // by a corner or a wing
            const V q = b.in(sub(a.o, b.o));
            met = true, at = b.out({clampd(q.x, lo.x, hi.x), clampd(q.y, lo.y, hi.y), clampd(q.z, lo.z, hi.z)});
        }
        if (!met) continue;
        p.struck.push_back(o), p.near_.erase(p.near_.begin() + i), --i;
        const double mine = size.x * size.y * size.z, other = std::max(1., double(hi.x - lo.x) * (hi.y - lo.y) * (hi.z - lo.z));
        V more = rel * clampd(1.25 * mine / (mine + other), .05, 1.1);
        if (const double l = length(more); l > 45) more = more * (45 / l);
        more.y = std::max(more.y, 0.) + std::min(length(more) * .12, 3.5);  // it lifts off its wheels a little
        ENTITY::FREEZE_ENTITY_POSITION(o, FALSE), ENTITY::SET_ENTITY_DYNAMIC(o, TRUE), PHYSICS::ACTIVATE_PHYSICS(o);
        ENTITY::SET_ENTITY_VELOCITY(o, toGame(its + more));
        const Vector3 r = toGame(sub(at, b.o)), d = toGame(more);  // hit off its middle it turns, in the game's own axes
        const float turn = float(1 / std::max(3., (hi.z - lo.z) * (hi.z - lo.z) * .35));
        Vector3 w = v3((r.y * d.z - r.z * d.y) * turn, (r.z * d.x - r.x * d.z) * turn, (r.x * d.y - r.y * d.x) * turn);
        w.x = float(clampd(w.x, -3, 3)), w.y = float(clampd(w.y, -3, 3)), w.z = float(clampd(w.z, -4, 4));
        ENTITY::SET_ENTITY_ANGULAR_VELOCITY(o, w);
        // The dent: like a punch's, a small blast nobody sees or hears.
        const float force = float(clampd(hard / 45, .25, 1));
        if (!ENTITY::IS_ENTITY_DEAD(o)) {
            VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(o, TRUE);
            VEHICLE::SET_VEHICLE_EXPLODES_ON_HIGH_EXPLOSION_DAMAGE(o, FALSE), VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_DAMAGE(o, TRUE);
            g_struck.push_back({o, g_now + 1.2, std::min(VEHICLE::GET_VEHICLE_ENGINE_HEALTH(o), .9f)});
            const float body = VEHICLE::GET_VEHICLE_BODY_HEALTH(o);
            if (body > .1f) VEHICLE::SET_VEHICLE_BODY_HEALTH(o, std::max(.1f, body - .75f * force));  // 0 to 1 in this build
            const V l = b.in(sub(at, b.o));
            breakWindow(o, l.x > 0, false);
            if (force > .5f) breakWindow(o, false, true);
        }
        FIRE::ADD_EXPLOSION(toGame(at), 0, .3f + .55f * force, FALSE, TRUE, 0.f);
        flightsound::playAt(flightsound::Car, toGame(at), force), flightsound::playAt(flightsound::Crash, toGame(at), force);
        util::log("air moves: what was thrown runs into a vehicle at %.0f m/s: that one leaves at %.0f m/s", hard, length(its + more));
    }
}
void hitFoe(const Entity& foe) {
    if (!game::exists(foe)) return;
    if (ENTITY::IS_ENTITY_A_VEHICLE(foe)) ENTITY::SET_ENTITY_DYNAMIC(foe, TRUE), PHYSICS::ACTIVATE_PHYSICS(foe);  // what comes flying does the rest
    else if (ENTITY::IS_ENTITY_A_PED(foe)) {
        ENTITY::SET_ENTITY_HEALTH(foe, 0, game::me(), FALSE, FALSE);
        hero::throwAt(foe, v3(0, 0, 9), v3(4, 2, 0));
    }
}
// Only a rocket's round takes an arm or a leg off, and its fire and smoke hid what it did: what burns there is put out at once.
struct Quiet { V at; double till; };
std::vector<Quiet> g_quiet;
void noFire(const V& at) { g_quiet.push_back({at, g_now + .7}); }
void tickQuiet() {
    for (size_t i = 0; i < g_quiet.size();) {
        if (g_now > g_quiet[i].till || g_now < g_quiet[i].till - 5) { g_quiet.erase(g_quiet.begin() + i); continue; }
        GRAPHICS::REMOVE_PARTICLE_FX_IN_RANGE(toGame(g_quiet[i].at), 7.f), ++i;
    }
}
// Into the ground at 50 m/s, and apart as they hit it: the round for the head is on its way before that (early()), as it has to be
// what kills them, and arms and legs go the moment they are dead.
void tickSplats(const Ped& me, double dt) {
    static const int kPart[] = {3, 6, 2, 7};
    for (size_t i = 0; i < g_splats.size();) {
        Splat& s = g_splats[i];
        const bool there = game::exists(s.who), dead = there && (ENTITY::IS_ENTITY_DEAD(s.who) & 0xff);
        if (there) {
            if (!dead && s.heads < 2 && s.t >= .04 * s.heads) features::burstHeadOf(me, s.who, s.heads), ++s.heads;
            if (dead || s.t > .09) for (int k = 0; k < 2 && s.limbs < 4; ++k) hero::burstLimbOf(s.who, kPart[s.limbs++]), noFire(toSim(game::coords(s.who)));
            if (!s.dust && s.t > 1) s.dust = true, flightfx::softly(game::coords(s.who), v3(0, 0, 1), .4f, g_now);  // the dust that settles, once the fire is out
        }
        s.t += dt;
        if (there && s.t < 1.1) { ++i; continue; }
        if (there && !dead) ENTITY::SET_ENTITY_HEALTH(s.who, 0, me, FALSE, FALSE);
        g_splats.erase(g_splats.begin() + i);
    }
}
// A round takes about a tenth of a second to show: it is sent while they still fall, straight down along their way, so it meets the
// head wherever on it they are by then.
void early(Flung& f, const V& at) {
    if (f.rounds > 1 || f.t < .1) return;
    V on, n;
    if (!worldHit(f.who, at, at + V{0, -52 * (f.rounds ? .07 : .11) - .7, 0}, &on, &n)) return;
    static const int kHead = hero::boneTag("SKEL_Head");
    const V head = toSim(game::bone(f.who, kHead));
    if (length(sub(head, at)) < 2.5) MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(toGame(head + V{0, .5, 0}), toGame(head + V{0, -3, 0}), 1000, TRUE, 0xF6F083A9u, game::me(), FALSE, 300.f, TRUE);
    ++f.rounds;
}
// True: they are down, and what happens then has begun.
bool spikedDown(Flung& f, double dt) {
    const V at = toSim(game::coords(f.who)), v{0, -52, 0};
    const V from = (f.seen ? f.at : at) + V{0, 1, 0}, to = at + V{0, -.7, 0} + v * (dt * 1.5);  // a frame ahead: the round for the head takes one
    f.at = at, f.seen = true;
    V on, n;
    if (!worldHit(f.who, from, to, &on, &n)) return early(f, at), f.t > 3;
    const Vector3 g = toGame(on);
    const bool wet = g_wet;
    g_wet = false;
    if (wet) { ENTITY::SET_ENTITY_HEALTH(f.who, 0, game::me(), FALSE, FALSE); for (const float side : {0.f, 2.f}) pfx::once(fx::kSplash, toGame(on + V{side, 0, 0}), 2.f); }
    else {
        if (at.y < on.y + .2) ENTITY::SET_ENTITY_COORDS_NO_OFFSET(f.who, toGame(on + V{0, .4, 0}), FALSE, FALSE, FALSE, 0.f);  // not through it
        g_splats.push_back({f.who});
        flightfx::hit(g, toGame(n), .75f, true, g_now);
    }
    flightsound::playAt(flightsound::Punch, g, 1.f, .6f), flightsound::playAt(flightsound::Wall, g, 1.f, .8f), flightsound::playAt(flightsound::Crash, g, .5f, .7f);
    g_shake = std::max(g_shake, .4), rumble(.7, 200);
    util::log("air moves: driven into the %s, %.2f s after the blow", wet ? "water" : "ground", f.t);
    return true;
}
void flung(const Ped& me, double dt) {
    tickLoose(dt), tickStruck(), tickQuiet();
    for (size_t i = 0; i < g_flung.size();) {
        Flung& f = g_flung[i];
        f.t += dt;
        bool done = !game::exists(f.who) || f.t > 9;
        if (!done && f.spiked) done = spikedDown(f, dt);
        else if (!done && f.t > .1) {
            V v = velocityOf(f.who);
            const double had = length(f.was), has = length(v);
            const bool there = homing(f.who, f.foe, &v, .5, dt, 64);
            if (there || (f.t > .2 && had > 14 && has < had * .6) || (had > 14 && ENTITY::HAS_ENTITY_COLLIDED_WITH_ANYTHING(f.who) && has < had - 6)) {
                const Vector3 at = game::coords(f.who);
                ENTITY::SET_ENTITY_HEALTH(f.who, 0, me, FALSE, FALSE);
                flightsound::playAt(flightsound::Punch, at, 1.f, .8f), flightsound::playAt(flightsound::Wall, at, .7f, 1.1f);
                if (there) hitFoe(f.foe);
                util::log("air moves: they hit %s at %.0f m/s", there ? "what they were thrown at" : "something", had);
                done = true;
            }
            f.was = has > had ? v : f.was + sub(v, f.was) * (1 - std::exp(-12 * dt));
        }
        if (!done) { ++i; continue; }
        g_flung.erase(g_flung.begin() + i);
    }
    tickSplats(me, dt);  // after them: whoever has just hit the ground bursts in this very frame
}
// Thrown and whole: it goes by the game's physics and nothing of ours blows it up. It hits, bounces, rolls and slides until it
// lies still. True: it is done with.
template <class Fall> bool tumble(Carried& p, double dt, bool there, Fall hits, V* at, V* n) {
    const double had = length(p.was);
    const auto sound = [&](double hard) {
        const float k = float(clampd(hard / 45, .15, 1)), low = float(clampd(1.1 - p.len * .02, .6, 1.05));
        flightsound::playAt(flightsound::Crash, toGame(p.pos), k, low);
        if (hard > 12) flightsound::playAt(flightsound::Wall, toGame(p.pos), k * .8f, low * .9f);
    };
    if (!p.met) {
        g_wet = false, *n = {0, 1, 0}, *at = p.pos;
        if (!there && !hits()) return p.left > 40;
        p.met = true, p.metAt = p.left;
        if (there) hitFoe(p.foe);
        sound(std::max(had, 14.));
        if (g_wet) for (const float side : {0.f, 3.f, -3.f}) pfx::once(fx::kSplash, toGame(*at + V{side, 0, side * .5}), 3.f);
        else if (!there && n->y > .6 && had > 10) flightfx::hit(toGame(*at), toGame(*n), float(clampd(had / 70, .2, .9)), true, g_now);
        util::log("air moves: what was thrown hits %s at %.0f m/s, and goes on by itself", there ? "what it was thrown at" : g_wet ? "the water" : n->y > .6 ? "the ground" : "something", had);
        read(p, p.e), p.was = p.vel;
        return false;
    }
    read(p, p.e);
    const double has = length(p.vel);
    if (had - has > 5 && p.left - p.metAt > .3 && ENTITY::HAS_ENTITY_COLLIDED_WITH_ANYTHING(p.e)) sound(had - has), p.metAt = p.left;
    p.was = p.vel, p.slow = has < 1.5 ? p.slow + dt : 0;
    return p.slow > .8 || p.left > 25;
}
// The vehicle is the game's from here on, at that speed: thrown, let go of, hammered or burst through (Dev-gu, 2026-12-24: the
// game's physics for all of it, and no blast of ours, but for what is burst through and the cars he hammers). broken: glass and metal come off it where
// it was hit. boom: it blows up there and then, and falls burning.
void sendOff(const V& speed, const V& turning, bool broken, const V& spot, const Entity& foe, bool boom = false) {
    Carried p = g_plane;
    g_plane = Carried{};
    if (!p.mine || !game::exists(p.e)) return;
    p.loose = p.letGo = p.doubled = false, p.falling = p.air = true, p.has0 = false, p.looks = 0;
    p.vel = p.was = p.sent = speed, p.v = length(speed), p.turning = turning, p.dead = p.t, p.whole = p.thrown = !boom, p.foe = foe, p.left = 0;
    // With somebody at the stick a plane or helicopter may catch itself again.
    const bool flown = (p.kind == Kind::Plane || p.kind == Kind::Heli) && !broken && !VEHICLE::IS_VEHICLE_SEAT_FREE(p.e, -1);
    VEHICLE::SET_VEHICLE_ENGINE_ON(p.e, flown, TRUE, !flown);
    if (boom) {
        VEHICLE::EXPLODE_VEHICLE(p.e, TRUE, FALSE, Entity{});
        FIRE::ADD_EXPLOSION(toGame(p.axes().out(spot)), 7, 1.f, TRUE, FALSE, 0.f);
        light(p, spot);
        flightsound::playAt(flightsound::Blast, toGame(p.pos), 1.f);
    } else tough(p.e, true);
    if (broken) for (const uint32_t what : {fx::kTorn, fx::kGlass, fx::kMetal, fx::kShards}) burst(p, what, spot, 3.f);
    setFree(p.e, speed, turning);
    g_wrecks.push_back(p);
}

// ---- where it goes ----
void aimAt(const Ped& me, const V& from) {
    AirMove& a = g_air;
    // What was swung round first goes a good deal faster than what he throws from standing: the lock reaches far.
    const bool swung = a.move == Move::Feet || a.move == Move::Tail;
    const double speed = a.move == Move::Feet ? 64 : (g_plane.len > 24 ? 105 : 74) * (swung ? 1.25 : 1);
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
        V to = g_lookFrom + g_lookTo * (swung ? 360 : 260);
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
void stopSearch() {
    if (g_air.search) g_air.search->dropped = true, g_air.search.reset();
    if (g_air.feel) g_air.feel->dropped = true, g_air.feel.reset();
}
void dropAll(const V& speed) {  // whatever he has is let go of, as it is
    AirMove& a = g_air;
    stopSearch();
    if (a.man) letManGo(speed, {}, false);
    if (g_plane.mine) {
        if (a.move == Move::Tail && a.tow.has) sendOff(speed, a.tow.spun, false, a.tail.o, Entity{});
        else if (a.move == Move::Lift && a.at == Doing::Act && a.lift.phase != rt::Lift::Phase::Air) sendOff(speed, {}, false, a.spots.o, Entity{});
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

// Round its middle, from wherever you look (Dev-gu, 2026-12-25). What of it is in the ground is drawn all the same (laser_hlsl.h), so
// it needn't be lifted; how high the ground there is only has to be looked up now and then.
void ringOn(const Entity& e, const V& mid, double r) {
    static Entity of;
    static double at = -9;
    static float ground = -1e5f;
    if (!(of == e) || g_now - at > .25 || g_now < at) {
        Vector3 h, n;
        ground = game::rayHit(toGame(mid + V{0, .3, 0}), toGame(mid + V{0, -r - 1.2, 0}), 1 | 16, e, nullptr, &h, &n) ? h.z : -1e5f;
        of = e, at = g_now;
    }
    laser::ring(toGame(mid), float(r), 0.f, ground);
}
// The ring in the world round what X, Y, A and B would take now. One of the two kinds is looked for at a time, as it takes a few rays.
void seekAir(const Ped& me, Vector3 from, Vector3 aim, bool shown) {
    Soft& s = g_soft;
    if (g_now < s.at || g_now - s.at > 1) s = Soft{};
    s.at = g_now;
    if (g_now >= s.next || g_now < s.next - 1) {
        const perflog::Lap lap(s.turn ? "  look for vehicles" : "  look for people");
        s.next = g_now + .12, s.turn ^= 1;
        const bool was = g_again;
        g_again = true;  // nothing for the log
        s.best[s.turn] = {}, s.score[s.turn] = 1e9;
        V aside;
        if (s.turn ? g_people : g_moves || g_on) s.best[s.turn] = s.turn ? Entity(pickPerson(me, from, aim, &s.score[1], &aside)) : pick(me, from, aim, &s.score[0]);
        g_again = was;
        const int k = s.best[1].valid() && s.score[1] <= s.score[0] ? 1 : 0;
#ifdef KEROSENE_LAB
        if (!(s.best[k] == s.e)) util::log("lab: ring: %s %llx, %.0f m off, scores %.1f vehicle %.1f person", s.best[k].valid() ? k ? "person" : "vehicle" : "nothing", (unsigned long long)s.best[k].a, s.best[k].valid() ? length(sub(toSim(game::coords(s.best[k])), toSim(from))) : 0., s.score[0], s.score[1]);
#endif
        s.e = s.best[k], s.person = k == 1;
    }
    if (!shown || !g_ring || !s.e.valid() || !game::exists(s.e)) return;
    if (s.person) return ringOn(s.e, toSim(game::coords(s.e)), 1);
    engine::Vec3 mn, mx;
    if (!hitbox::bounds(game::modelOf(s.e), &mn, &mx)) return;
    const V box{mx.x - mn.x, mx.z - mn.z, mx.y - mn.y};
    ringOn(s.e, toSim(game::offset(s.e, (mn.x + mx.x) / 2, (mn.y + mx.y) / 2, (mn.z + mx.z) / 2)), clampd(length({box.x, box.y, box.z * .5}) * .5, 1, 9));
}

bool startAir(Button b, const Ped& me, Vector3 from, Vector3 aim, rflight::Sim& sim, double hips) {
    if (airBusy() || g_stage != Stage::Off || sim.ground) return false;
    double far1 = 1e9, far2 = 1e9;
    V aside;
    Ped who;
    Entity e;
    if (g_people && (b == Button::X || b == Button::Y || b == Button::HoldB)) who = pickPerson(me, from, aim, &far1, &aside);
    if (b == Button::HoldB ? false : b == Button::X ? g_on && who.valid() : g_moves) e = pick(me, from, aim, &far2);
    const bool person = who.valid() && far1 <= far2;
    if (!person && (b == Button::X || !e.valid())) {
        if (b != Button::HoldB && g_moves && !e.valid() && !g_again) {  // why nothing was taken, for whoever asks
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
    a.k = g_k, a.move = person ? (b == Button::X ? Move::Swat : b == Button::HoldB ? Move::Spike : Move::Feet) : b == Button::Y ? Move::Tail : b == Button::A ? Move::Ram : Move::Hammer;
    a.at = Doing::Come, a.f.yaw = sim.yaw;
    g_pos = sim.pos + V{0, hips, 0}, g_vel = sim.vel, g_fast = sim.acc, g_t = 0, g_shake = 0;
    if (person) {
        takeMan(who), a.aside = aside;
        if (!flightpose::rigOther(who, &a.theirs)) a.theirs = kStandIn;
        a.k2 = a.theirs.h / .95;
        a.reach = rt::kAct[rt::Nab::actOf(nabOf(a.move))].reach * g_k;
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
    static const char* const kName[] = {"", "grab its end", "straight through", "hammer it down", "shoulder grab and swat", "grab their feet", "lift", "pull them apart", "into the ground"};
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
    if (a.move == Move::Lift) {
        const double k = g_k;
        using H = rt::Lift::How;
        if (a.how == H::Air) {
            a.f.yaw = std::atan2(ax.z.x, ax.z.z);
            const V o = a.spotted ? a.spots.o : V{0, g_plane.low.y, 0};
            a.f.o = ax.out(o);
            *to = V{0, -2.1, -1.1} * k, *speed = {0, 3.4, 3};
            const V r = a.f.in(g_pos);
            const double belly = g_plane.low.y - o.y;
            if (!a.behind && r.y > belly - .9) {  // from above, or beside it: down round its tail, and in from below
                *to = {a.side * .8, belly - 2.4, std::max(g_plane.low.z - o.z - 1.5, -11.)}, *speed = {0, -2, 9};
                if (r.z > to->z + 1) *to = {a.side * (std::min(g_plane.high.x, 4.) + 1.6), belly - 1.6, std::min(r.z, 0.)}, *speed = {0, -7, 0};
                return false;
            }
            if (!a.behind) a.behind = true, a.left = std::max(a.left, clampd(length(sub(r, *to)) / 34 + .3, .4, 2.2));
            return a.spotted;
        }
        const V in = a.beside ? ax.x * -a.beside : ax.z, mid = ax.out({a.spots.o.x, 0, a.spots.o.z});
        a.f.yaw = std::atan2(in.x, in.z), a.f.o = {mid.x, a.floorY, mid.z};
        if (a.how == H::Car) return *to = V{0, 1.25 * k, -(a.spots.wide + .95 * k)}, *speed = {0, -4.6, 3.4}, a.spotted;
        const double base = ax.out({a.spots.o.x, a.spots.under, a.spots.o.z}).y - a.floorY, edge = -(a.beside ? a.spots.wide : a.spots.o.z - g_plane.low.z) - 1.3;
        *to = {0, std::max(.7 * k, base - .75 * k), -1.5 * k}, *speed = {0, -1, 7};
        const V r = a.f.in(g_pos);
        if (!a.behind && (r.z > edge + .8 || r.y > base + .6)) return *to = {0, .9 * k, edge}, *speed = {0, -4, 8}, r.z > edge - 1.5 && r.y < 2.2 && r.z < edge + 1 ? a.behind = true, false : false;
        if (!a.behind) a.behind = true, a.left = std::max(a.left, clampd(length(sub(r, *to)) / 24 + .2, .35, 2.));
        return a.spotted;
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

// Flying on with it, or walking under it: up along the way he looks, never into something.
V liftDrive(const Ped& me, const V& at) {
    const double ahead = rflight::dot(unit({g_lookTo.x, 0, g_lookTo.z}), {g_drive.x, 0, g_drive.z});
    V v = g_drive * 42.;
    if (std::fabs(g_lookTo.y) > .2 || g_air.lift.on < .5) v.y += ahead * clampd(g_lookTo.y, -.9, .9) * 42;
    if (const double l = length(v); l > 42) v = v * (42 / l);
    V p, n;
    const double room = clampd(g_plane.len * .45, 2.5, 9);
    for (int i = 0; i < 2; ++i) {  // along a wall, not through it
        const double l = length(v);
        if (l < .5 || !worldHit(g_plane.e, at, at + v * (1.1 + room / l), &p, &n)) break;
        const double near_ = clampd((length(sub(p, at)) - room) / (l * 1.1), 0, 1);
        v = v + n * (-std::min(0., rflight::dot(v, n)) * (1 - near_ * .8));
    }
    (void)me;
    return v;
}
void liftStep(const Ped& me, double dt) {
    AirMove& a = g_air;
    rt::Lift& w = a.lift;
    using P = rt::Lift::Phase;
    const P was = w.phase;
    rt::Lift::World e;
    if (was == P::Air) e.at = a.f.in(g_plane.pos), e.turn = a.f.turnIn(g_plane.q), e.speed = a.f.dirIn(g_plane.vel);
    if (w.held()) {
        const V at = a.f.out(w.C), drive = liftDrive(me, at);
        aimAt(me, at);
        if (a.gently) a.foe = Entity{}, a.aimYaw = a.f.yaw + w.th, a.aimUp = 0, a.goAt = V{std::sin(a.aimYaw), 0, std::cos(a.aimYaw)} * 4.5 + V{0, 1.2, 0};
        w.aim(a.aimYaw - a.f.yaw, a.aimUp);
        e.drive = a.f.dirIn(drive);
        if (std::hypot(drive.x, drive.z) > 1) e.faces = true, e.face = std::atan2(drive.x, drive.z) - a.f.yaw;
    }
    if (was != P::Air) {  // the ground he would stand on
        const V c = a.f.out(w.hips);
        V p, n;
        if (!a.wet || !w.taking()) e.ground = worldHit(g_plane.e, c + V{0, .5, 0}, c + V{0, -4, 0}, &p, &n) && !g_wet && n.y > .5;
        if (e.ground) e.floor = p.y - a.f.o.y;
        if (w.taking()) e.ground = true, e.floor = 0;
    }
    w.step(dt, e);
    const int ev = w.events;
    w.build(dt, e.floor);
    if (w.phase != P::Air && w.phase != P::Gone) {
        const V p0 = g_plane.pos;
        g_plane.pos = a.f.out(w.p), g_plane.q = rflight::mul(a.f.q(), w.q), g_plane.vel = w.held() ? a.f.dir(w.Cv) : sub(g_plane.pos, p0) * (1 / std::max(dt, 1e-3)), g_plane.v = length(g_plane.vel);
        const V z = rot(g_plane.q, {0, 0, 1});
        g_plane.yaw = std::atan2(z.x, z.z) / kD, g_plane.t += dt, g_plane.air = true;
    }
    const V feet = a.f.out({w.hips.x, e.floor, w.hips.z});
    const auto dust = [&](float k) { if (e.ground && !a.wet) flightfx::softly(toGame(feet), v3(0, 0, 1), k, g_now); };
    if (ev & rt::l_land) dust(.3f), flightsound::play(flightsound::Land, .5f, 1.1f), rumble(.5, 140), g_shake = std::max(g_shake, .3);
    if (ev & rt::l_grab) flightsound::play(flightsound::Car, .45f, 1.1f), rumble(.4, 120);
    if (ev & rt::l_heave) flightsound::play(flightsound::Whoosh, .9f, .75f), flightsound::play(flightsound::Car, .5f, .75f), rumble(.8, 260), dust(.45f);
    if (ev & rt::l_caught) {  // all of its weight on both hands
        const float heavy = float(clampd(.55 + .35 * w.big, .5, 1));
        flightsound::play(flightsound::Car, .9f, .8f), flightsound::play(flightsound::Wall, .6f * heavy, .7f), rumble(1, 260), g_shake = std::max(g_shake, .45 + .3 * w.big);
        if (e.ground && !a.wet) flightfx::hit(toGame(feet), v3(0, 0, 1), .22f + .16f * heavy, true, g_now);
        if (g_plane.kind == Kind::Plane || g_plane.kind == Kind::Heli) VEHICLE::SET_VEHICLE_ENGINE_ON(g_plane.e, FALSE, TRUE, TRUE);
    }
    if (w.trod && w.held() && w.A > .3) {  // every step with all that weight on it
        const float heavy = float(clampd(.4 + .4 * w.big, .4, 1));
        flightsound::play(flightsound::Step, .35f + .45f * heavy, 1.05f - .35f * heavy), rumble(.12 + .3 * heavy, 60);
        if (w.big > .25) g_shake = std::max(g_shake, .05 + .12 * heavy), flightfx::softly(toGame(feet), v3(0, 0, 1), .1f + .12f * heavy, g_now);
    }
    if (ev & rt::l_held) util::log("air moves: over his head after %.2f s, hands %.3f m short, %.1f m up%s", g_t, w.gap, w.C.y, e.ground ? ", standing" : "");
    if (ev & rt::l_hurl) flightsound::play(flightsound::Whoosh, 1.f, .7f), rumble(.6, 120);
    if (ev & rt::l_thrown) {
        const V spin = a.f.dir(V{1.1, .1, .25} * w.B);
        if (a.gently) {  // put down in front of him
            Carried p = g_plane;
            g_plane = Carried{};
            setFree(p.e, a.goAt, spin * .1), p.vel = a.goAt, letFly(p);
            g_last = "put a vehicle down";
        } else {
            flightsound::play(flightsound::TakeOff, .7f, .8f), rumble(1, 260), g_shake = std::max(g_shake, .5);
            util::log("air moves: thrown from overhead at %.0f m/s%s", length(a.goAt), a.foe.a ? ", at what the ring is on" : "");
            sendOff(a.goAt, spin, false, a.spots.o, a.foe);
            g_last = "threw a vehicle from over his head";
        }
    }
}

// One step of what he is doing. Returns what happened in it.
void actStep(const Ped& me, double dt, const Buttons& in, rflight::Sim& sim) {
    AirMove& a = g_air;
    if (a.move == Move::Ram || a.move == Move::Hammer) {
        if (!a.hit) a.f.o = g_plane.axes().out(a.spot), a.av = g_plane.vel;
        else a.av = a.av * std::exp(-2.2 * dt), a.f.o = a.f.o + a.av * dt;
        a.act.step(dt);
        if (a.act.events & rt::e_hit) {
            a.hit = true;
            const V at = a.spot, there = g_plane.axes().out(at);
            const double heavy = clampd(g_plane.len / 9, .8, 3);
            g_shake = std::max(g_shake, 1.), rumble(1, 420);
            for (int i = 0; i < 4; ++i) breakWindow(g_plane.e, i & 1, i & 2);
            flightsound::playAt(flightsound::Car, toGame(there), 1.f, .85f), flightsound::playAt(flightsound::Crash, toGame(there), 1.f, .9f);
            if (a.move == Move::Ram) {
                flightsound::playAt(flightsound::Glass, toGame(there), 1.f);
                sendOff(g_plane.vel * .6 + a.f.dir({0, a.low ? 5. : 3., 16 / heavy}), a.f.dir({.9, .7, 2.2}) * (1 / heavy), true, at, Entity{}, true);
                g_last = "burst through a vehicle";
            } else {
                double y;
                const bool down = a.low && groundOf(g_plane.e, g_plane.pos + V{0, g_plane.low.y + .6, 0}, &y);
                if (down) flightfx::hit(toGame({there.x, y, there.z}), v3(0, 0, 1), .8f, true, g_now);
                const bool flies = !down && (g_plane.kind == Kind::Plane || g_plane.kind == Kind::Heli);  // these take a far harder blow to bring down
                const Entity e = g_plane.e;
                sendOff(down ? V{g_plane.vel.x * .2, -14, g_plane.vel.z * .2} : flies ? V{g_plane.vel.x * .6, -105, g_plane.vel.z * .6} : V{g_plane.vel.x, -64, g_plane.vel.z * .8}, a.f.dir({flies ? .9 : .5, .25, -.3}) * (1 / heavy), true, at, Entity{}, g_plane.kind == Kind::Road);  // a car or a truck blows up
                if (flies && !g_wrecks.empty() && g_wrecks.back().e == e) g_wrecks.back().slam = 115;
                g_last = "hammered a vehicle down";
            }
        }
        return;
    }
    if (a.move == Move::Lift) return liftStep(me, dt);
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
    // The arms the same: one after the other, the first of them as he pulls.
    if (a.move == Move::Tear && a.man && a.limp && a.rounds < 2 && n.act.t > 1.47 + .04 * a.rounds) {
        ENTITY::SET_ENTITY_COLLISION(a.who, TRUE, TRUE, FALSE);
        hero::burstLimbOf(a.who, a.rounds ? 2 : 3), noFire(toSim(game::coords(a.who))), ++a.rounds;
    }
    if (ev & rt::e_toss) flightsound::play(flightsound::Whoosh, .8f, .9f), rumble(.3, 100);
    if ((ev & rt::e_hit) && a.move == Move::Tear) {
        flightsound::play(flightsound::Punch, 1.f, .7f), flightsound::play(flightsound::Whoosh, .9f, 1.1f), rumble(1, 260), g_shake = std::max(g_shake, .5);
        letManGo(a.f.dir(n.man.v[rt::Rag::mid]), a.f.dir({-3, 0, 0}), false);
        g_last = "pulled somebody apart";
    } else if ((ev & rt::e_hit) && a.move == Move::Spike) {
        flightsound::play(flightsound::Punch, 1.f, .7f), flightsound::play(flightsound::Clap, .6f, .8f), flightsound::play(flightsound::Whoosh, 1.f, .8f), rumble(1, 300), g_shake = std::max(g_shake, .7);
        const bool had = a.man;
        letManGo(a.f.dir(n.man.v[rt::Rag::mid]), a.f.dir({4, 0, 0}), false);
        if (had && !g_flung.empty() && g_flung.back().who == a.who) g_flung.back().spiked = true;
        g_last = "drove somebody into the ground";
    } else if (ev & rt::e_hit) {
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
    a.held &= in.hold;
    if (a.upAt >= 0 && now - a.upAt < kTap) g_drive.y = 0;
    if (a.at == Doing::Come && a.move == Move::Tail && a.held && a.t >= kTap) overHead(me);
    if (a.at == Doing::Come && a.move == Move::Feet && a.held && a.t >= kTap) {  // Y is still down: not by the feet after all
        a.move = Move::Tear, a.reach = rt::kAct[rt::a_tear].reach * g_k, a.left = std::max(a.left, .35);
        util::log("air moves: Y held: pull them apart");
    }
    if (a.at == Doing::Act && a.move == Move::Lift && a.lift.held()) {
        // Space is both Up and Let Go: tapped it lets go, held he goes up.
        bool letGo = in.jump && !(in.up && !a.upWas);
        if (in.jump && !letGo) a.upAt = now;
        if (a.upAt >= 0 && !in.up) letGo |= now - a.upAt < kTap, a.upAt = -1;
        if (letGo && a.lift.phase == rt::Lift::Phase::Hold) {
            if (a.lift.on > .5) a.gently = true, a.lift.toss(a.lift.th, 0), util::log("air moves: puts it down");
            else {
                const V v = g_plane.vel;
                rt::Lift& w = a.lift;
                util::log("air moves: let go of it");
                showPose(w.bones, w.root, w.hips, show);
                const V at = a.f.out(w.hips);
                a.last = show->body, a.lastTurn = show->turn, a.lastPos = at;
                flyOff(sim, w.x, w.v, at, v, a.f.yaw + w.th, w.lean.x);
                dropAll(v);
                a.at = Doing::Out;
            }
        } else if ((in.y || in.x) && a.lift.phase == rt::Lift::Phase::Hold) aimAt(me, a.f.out(a.lift.C)), a.lift.toss(a.aimYaw - a.f.yaw, a.aimUp);
    }
    a.upWas = in.up;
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
    if (a.at == Doing::Come && a.move == Move::Tail) findTail(me);
    if (a.at == Doing::Come && a.move == Move::Lift) findLift(me);
    if (g_plane.mine && g_plane.loose) {
        const double yaw = g_plane.yaw;
        read(g_plane, g_plane.e), g_plane.turned = std::remainder(g_plane.yaw - yaw, 360.) * kD;
    }
    const bool carried = a.at == Doing::Act && a.move == Move::Tail && a.tow.has;
    for (double rest = dt_; rest > 1e-6;) {
        const double dt = std::min(rest, 1. / 60);
        rest -= dt, g_t += dt, a.t += dt;
        if (g_plane.mine && !(a.at == Doing::Act && ((a.move == Move::Tail && a.tow.has) || (a.move == Move::Lift && a.lift.phase != rt::Lift::Phase::Air)))) drift(g_plane, dt);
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
            if (a.move == Move::Lift && !clear && a.behind && (a.waited += dt) > 3) {  // nothing found in time: its box
                stopSearch();
                rt::liftOf([](const V&, const V&, Hit*) { return false; }, g_plane.low, g_plane.high, a.beside, g_rig, &a.spots), a.spotted = true, chooseLift();
                util::log("air moves: no place for his hands found in time: the bottom of its box");
            }
            if (vehicle && a.move != Move::Tail && a.move != Move::Lift && !a.felt && a.left <= .3 && a.left > .08) a.felt = feelSpot(me);
            // The blow comes when he is there, not when the time is up: out of a boost he may still be far off, or much too fast.
            if (const double off = length(sub(r, to)), over = length(sub(v, speed)); a.left <= .5 / 60 && a.late < 3 && (off > 5 || over > 45)) {
                if (a.late == 0) util::log("air moves: not there yet: %.0f m off, %.0f m/s too fast", off, over);
                const double more = clampd(off / 55 + over / 300 + .1, .2, .9);
                a.left = more, a.late += more;
            }
            if (a.left <= .5 / 60) {
                double x[kJoints];
                const double w = a.move == Move::Tail || (a.move == Move::Lift && a.how == rt::Lift::How::Air) ? 1 : byVehicle(a.move) ? 0 : .8;
                rt::armedFor(sim.fl.x, w, vehicle ? rt::kReaching : rt::kComing, vehicle, x);
                rt::From from{x, sim.fl.v, a.f.turnIn(heading(sim.yaw, sim.fl.tilt, sim.fl.bank)), r, v};
                a.at = Doing::Act;
                if (a.move == Move::Lift) {
                    if (g_plane.loose) g_plane.loose = false, g_plane.t = 0;
                    if (a.how == rt::Lift::How::Air) a.f.o = g_plane.pos, from.hips = a.f.in(g_pos);
                    else VEHICLE::SET_VEHICLE_ENGINE_ON(g_plane.e, FALSE, TRUE, TRUE);
                    const double base_ = a.how == rt::Lift::How::Air ? 0 : g_plane.axes().out({a.spots.o.x, a.spots.under, a.spots.o.z}).y - a.floorY;
                    a.lift.of(g_rig), a.lift.take(a.how, a.spots, base_, a.f.in(g_plane.pos), a.f.turnIn(g_plane.q), from, a.wet);
                    util::log("air moves: hands to it: %s, its underside %.2f m up, %.1f m long, from %.2f %.2f %.2f at %.1f m/s", a.how == rt::Lift::How::Car ? "by its side" : a.how == rt::Lift::How::Under ? "from under it" : "in the air", base_, a.spots.long_, r.x, r.y, r.z, length(v));
                } else if (a.move == Move::Tail) {
                    if (g_plane.loose) g_plane.loose = false, g_plane.t = 0, sit(g_plane);
                    a.f.o = g_plane.pos;
                    a.tow.begin(g_rig, a.tail, from), a.tow.sw.flat = a.low ? 1 : 0;
                    a.tow.step(0, a.f.in(g_plane.pos), a.f.turnIn(g_plane.q), a.f.dirIn(g_plane.vel), false, 0, 0, {});
                } else if (vehicle) {
                    a.act.of(g_rig), a.act.begin(a.move == Move::Ram ? rt::a_ram : rt::a_hammer, from), a.av = g_plane.vel;
                } else {
                    if (!readJoints(a.who)) { dropAll({}), endAir(); return false; }
                    a.nab.begin(g_rig, a.theirs, nabOf(a.move), from);
                    for (int s = 0; s < 2; ++s) {
                        const rt::ActFoot& f = rt::kAct[rt::Nab::actOf(nabOf(a.move))].feet[s];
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
            } else if (a.move == Move::Lift) {
                showPose(a.lift.bones, a.lift.root, a.lift.hips, show);
            } else if (a.move == Move::Tail) {
                showPose(a.tow.sw.bones, a.tow.sw.root, a.tow.sw.hips, show);
            } else {
                const bool swing = a.nab.phase == rt::Nab::Phase::Swing;
                if (a.nab.phase != rt::Nab::Phase::End) showPose(*a.nab.bones, swing ? a.nab.sw.root : a.nab.act.root, a.nab.hips, show);
                if (a.nab.phase == rt::Nab::Phase::End || (a.move != Move::Feet && a.nab.headless && a.nab.act.t > (a.move == Move::Tear ? kAfterTear : a.move == Move::Spike ? kAfterSpike : kAfterSwat))) {
                    showPose(*a.nab.bones, a.nab.act.root, a.nab.hips, show);
                    a.last = show->body, a.lastTurn = show->turn, a.lastPos = show->hips;
                    flyOff(sim, a.nab.act.x, a.nab.act.v, show->hips, a.f.dir(a.nab.act.hv), a.f.yaw, a.nab.act.tilt(0));
                    a.at = Doing::Out;
                }
            }
            if (a.move == Move::Lift && a.lift.phase == rt::Lift::Phase::Gone && a.lift.t > (a.lift.on > .5 ? .5 : kAfterThrow)) flyOff(sim, a.lift.x, a.lift.v, show->hips, a.f.dir(a.lift.slip), a.f.yaw + a.lift.th, a.lift.lean.x);
            if (sw && sw->phase == P::Gone && sw->t > kAfterThrow) flyOff(sim, sw->x, sw->v, show->hips, a.f.dir(sw->slip), a.f.yaw + sw->th, sw->lean.x);
        }
    }
    // --- what he has goes with him
    if (g_plane.mine) {
        if (a.at == Doing::Act && a.move == Move::Tail && a.tow.has) {
            if (!carried) g_plane.air = true;
            place(g_plane), burnOn(g_plane);
        } else if (a.at == Doing::Act && a.move == Move::Lift && a.lift.phase != rt::Lift::Phase::Air) {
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
        const bool reach = a.move == Move::Tail || (a.move == Move::Lift && a.how == rt::Lift::How::Air);
        const double w = reach ? (a.behind ? rfight::ease(1 - (a.left - .05) / .45) : 0) : vehicle ? 0 : .8 * rt::soft3(1 - (a.left - .02) / .3);
        rt::armedFor(sim.fl.x, clampd(w, 0, 1), reach ? rt::kReaching : rt::kComing, reach, x);
        rflight::solve(x, show->body);
        show->turn = heading(sim.yaw, sim.fl.tilt, sim.fl.bank), show->hips = g_pos + V{0, sim.fl.bob, 0};
        const V box = sub(g_plane.high, g_plane.low);
        ringOn(held, vehicle ? g_plane.axes().out((g_plane.high + g_plane.low) * .5) : toSim(game::coords(a.who)), vehicle ? clampd(length({box.x, box.y, box.z * .5}) * .5, 1, 9) : 1);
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
    using P = rt::Swing::Phase;
    double back = 5;  // only how far back: where it looks stays yours
    if (a.at == Doing::Come && a.move == Move::Hammer && !a.low) back = 10 + 3 * big;  // he and the whole of its roof
    else if (a.move == Move::Lift) back = (a.at == Doing::Come || a.lift.phase != rt::Lift::Phase::Gone ? 6.2 : 7) + clampd(L * .34, 1, 12);  // far enough by the time it is over him
    else if (a.at == Doing::Come) back = 5;
    else if (a.move == Move::Tail) {
        const bool round = a.tow.sw.phase == P::Wind || a.tow.sw.phase == P::Round;
        back = a.tow.sw.phase == P::Gone ? 7 + 4 * big : round ? 5.5 + L * .95 : 6 + L * .28;
    } else if (a.move == Move::Feet) back = a.nab.phase == rt::Nab::Phase::Swing ? 7 : 5.2;
    else if (a.move == Move::Swat || a.move == Move::Tear) back = 5.2;
    else if (a.move == Move::Spike) back = a.at == Doing::Come || a.nab.act.t < .8 ? 5.2 : 7;
    else if (a.move == Move::Ram) back = a.hit ? 10 : 8.5;
    else back = a.low ? 6.8 : (a.hit ? 8.5 : 10) + 3 * big;
    if (a.at == Doing::Act && g_plane.mine && (a.move == Move::Lift || a.move == Move::Tail)) {  // never from inside what he holds
        const Axes h = g_plane.axes();
        const auto inside = [&](double d) {
            const V q = h.in(sub(show->hips + g_lookTo * -d, h.o));
            return q.x > g_plane.low.x - .6 && q.x < g_plane.high.x + .6 && q.y > g_plane.low.y - .6 && q.y < g_plane.high.y + .6 && q.z > g_plane.low.z - .6 && q.z < g_plane.high.z + .6;
        };
        for (double d = back; d < back + 40; d += 1) if (inside(d)) back = d + 1.5;
    }
    view->back = back;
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
    return a.at == Doing::Out || (a.at == Doing::Act && (a.hit || a.nab.headless || (a.move == Move::Tail && a.tow.sw.phase == P::Gone) || (a.move == Move::Lift && a.lift.phase == rt::Lift::Phase::Gone) || (a.move == Move::Feet && a.nab.phase == rt::Nab::Phase::Swing && a.nab.sw.phase == P::Gone)));
}
void resetAir() {
    if (airBusy()) dropAll({});
    flightpose::endOther();
    g_loose = Loose{};
    g_air = AirMove{};
    g_flung.clear(), g_splats.clear(), g_quiet.clear();
}
bool airHolds(Entity* what) {  // something in his hands that can be thrown
    const AirMove& a = g_air;
    if (a.at != Doing::Act) return false;
    if (a.move == Move::Tail && a.tow.has && g_plane.mine) return *what = g_plane.e, true;
    if (a.move == Move::Lift && a.lift.held() && g_plane.mine) return *what = g_plane.e, true;
    if (a.move == Move::Feet && a.man && a.nab.phase == rt::Nab::Phase::Swing) return *what = a.who, true;
    return false;
}
