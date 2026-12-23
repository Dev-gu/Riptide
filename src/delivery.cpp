// Riptide - Garage Delivery (1.19.0; 1.21.0: your garages as they are, and every car with its own paint and parts).
//
// Your story character's inventory holds each car you own as a record of its own: garage > node > storage > car > the
// paint and parts on it. garage_tree.h reads that tree, a few records a frame (when the page opens and its last reading
// is old, on Look Again, and before a ScooterBros delivery), and the page lists the garages and the cars in each.
//
// A delivered car is a copy: the car is made, put on the preset it started from (the one its record holds as an item,
// else its mod kit's standard one), then gets the paint and parts its record lists, in the game's own order (script
// 973ba46b, f_19ae15: colours first), each read back and tried again if it didn't take. Keys and the shops' "Restore ..."
// jobs aren't parts and stay off. Nothing is ever written to the inventory, and the copy isn't tied to the record, so the
// game never takes it for the real one.
//
// ScooterBros' highlighted car: the app keeps the car's record id, and the game's own lookup gives the inventory GUID
// for it, so it's that very car and not just one of its model. Its key works while the app shows a car.
//
// The delivery: the car is made on a road out of sight, a valet drives it to the road nearest you (the game's own
// drive task), parks, gets out and walks off. A car that can't get through within the time is brought the rest of the
// way. Or "Next to You": straight beside you, as the Spawner does. Either way it costs nothing.
#include "garage_tree.h"
#include "kerosene.h"
#include "persist.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace delivery {
namespace {
constexpr uint64_t kRecordCar = 0x9C2D28FB1F9C1F71ull;      // (record id, out*) -> BOOL: +0x00 GUID, +0x10 kit, +0x14 preset
constexpr uint64_t kStandardPreset = 0x07F708582FFBA237ull;  // (kit, 0, 0) -> the kit's standard preset
constexpr uint64_t kSetKit = 0x0BD67FB8D7739376ull;          // (car, kit, preset, flag): not understood, lab only

garage::Tree g_tree;
bool g_scanned = false, g_scanning = false;
double g_scanAt = 0;
int g_inv = -1;
garage::Walker g_walk;
std::vector<std::string> g_carNames, g_carDescs;  // by index in g_tree.cars
std::vector<std::function<void()>> g_afterScan;
int g_page = -1, g_garagePage = -1;
uint64_t g_pick[2] = {};  // the garage whose page is open
std::string g_pickName;
bool g_setKitTest = false;  // lab "deliver kitnative on": tries kSetKit before the preset

bool g_driven = true;   // the valet drives it to you (else: next to you)
int g_key = 'G';        // delivers the car ScooterBros shows, while it shows one
int g_pad = VK_GAMEPAD_Y;  // the same on a controller (the phone uses the d-pad, A and B)
bool g_keyWas = false;
int g_active = 0;       // deliveries on their way
std::string g_last;

const persist::Reg kPrefs([] {
    persist::addBool("delivery_driven", &g_driven);
    persist::addInt("delivery_key", &g_key, 0, 255);
    persist::addInt("delivery_pad", &g_pad, 0, 255);
});

// ---- your garages -------------------------------------------------------------------------------------------------
uint64_t modelOf(const garage::Car& c) { return c.info->model ? util::modelKey(c.info->model) : 0; }
std::string nameOf(const garage::CarItem& c) {
    if (*c.name) return c.name;  // a special version, or a car this build has no model for
    if (!c.model) return util::fmt("Vehicle %08X", c.id);
    const std::string n = models::vehicleName(util::modelKey(c.model));
    return n.empty() ? models::prettyName(c.model) : n;
}

// A log line holds 1,000 characters: a block goes out line by line.
void logBlock(const std::string& text) {
    for (const std::string& l : util::split(text, '\n'))
        if (!l.empty()) util::log("delivery: %s", l.c_str());
}

void finishScan() {
    g_tree = g_walk.finish();
    g_scanning = false;
    g_scanned = true;
    g_scanAt = util::now();
    g_carNames.clear();
    g_carDescs.clear();
    for (size_t i = 0; i < g_tree.cars.size(); ++i) {
        const garage::Car& c = g_tree.cars[i];
        const std::string base = nameOf(*c.info);
        int same = 0, before = 0;
        for (size_t j = 0; j < g_tree.cars.size(); ++j)
            if (g_tree.cars[j].place == c.place && g_tree.cars[j].item == c.item) ++same, before += j < i;
        g_carNames.push_back(same > 1 ? util::fmt("%s %d", base.c_str(), before + 1) : base);
        std::string paint;
        const std::vector<garage::Fit> plan = garage::plan(c, vshop::slotOf, nullptr);
        for (const garage::Fit& f : plan)
            if (f.rank <= 2 && !f.covered) paint += (paint.empty() ? "" : ", ") + vshop::partName(f.part);
        g_carDescs.push_back(util::fmt("Delivered to you, free, with its own paint and parts (%zu).", plan.size()) +
                             (paint.empty() ? "" : " Paint: " + paint + "."));
    }
    util::log("delivery: garages read (inventory %d): %d records%s, %zu places, %zu cars", g_inv, g_tree.records,
              g_tree.whole ? "" : " (not all could be read)", g_tree.places.size(), g_tree.cars.size());
    logBlock(g_tree.log);
    for (size_t p = 0; p < g_tree.places.size(); ++p) {
        std::string cars;
        for (size_t i = 0; i < g_tree.cars.size(); ++i)
            if (g_tree.cars[i].place == int(p))
                cars += util::fmt("%s%s (%08X, %zu entries)", cars.empty() ? "" : ", ", g_carNames[i].c_str(), g_tree.cars[i].item,
                                  g_tree.cars[i].entries.size());
        logBlock(util::fmt("%s (%08X): ", g_tree.places[p].name.c_str(), g_tree.places[p].item) + (cars.empty() ? "empty" : cars));
    }
    std::vector<std::function<void()>> then;
    then.swap(g_afterScan);
    for (auto& f : then) f();
    if (ui::isOpen() && (ui::currentMenu() == g_page || ui::currentMenu() == g_garagePage)) ui::refresh();
}

// Starts reading (tick goes on with it). `then` runs once it's done, read or not.
void scan(std::function<void()> then = {}) {
    if (then) g_afterScan.push_back(std::move(then));
    if (g_scanning) return;
    const Ped p = game::basePed();
    g_inv = game::exists(p) ? wardrobe::inventoryOf(p) : -1;
    uint64_t root[2];
    inv::PartRec r;
    garage::Rec top;
    if (g_inv != -1 && inv::rootOf(g_inv, root) && inv::recOf(g_inv, root, &r)) {
        top.item = r.item(), top.slot = r.slot(), top.kids = r.kids();
        top.guid[0] = root[0], top.guid[1] = root[1];
    } else {
        util::log("delivery: no garages to read (inventory %d): play as a story character", g_inv);
    }
    g_scanning = true;
    g_walk.start(top);
}

void scanSome() {
    if (!g_scanning) return;
    const bool done = g_walk.step([](const uint64_t guid[2], uint32_t i, garage::Rec* out) {
        inv::PartRec r;
        if (!inv::childOf(g_inv, guid, i, &r)) return false;
        out->item = r.item(), out->slot = r.slot(), out->kids = r.kids();
        memcpy(out->guid, r.b, 16);
        return true;
    }, 150);
    if (done) finishScan();
}

// ---- the car's own paint and parts --------------------------------------------------------------------------------
struct Order {
    uint64_t key = 0;
    std::string name, place = "-";
    uint32_t item = 0, kit = 0, preset = 0;  // preset: the one the game's own record names for this car (0: none found)
    garage::Car car;
    bool own = false;  // false: a car that isn't in the garages (the model's standard build)
};

// Is it on? A part: in its slot, or on the car's list. A factory paint or paint type: by what it leaves on the car, the
// primary paint (its colour, when the item is another one) or the finish. Unknown: the game doesn't say what it leaves.
enum class On { Yes, No, Unknown };
On isOn(const Vehicle& v, const garage::Fit& f, uint32_t paint, int64_t* got) {
    const uint32_t slot = garage::paintSlotOf(f.slot);
    *got = vshop::readSlot(v, slot ? slot : f.slot);
    if (!slot) return vshop::hasPart(v, f.slot, f.part) ? On::Yes : On::No;
    if (!paint || *got < 0) return On::Unknown;
    if (*got == int64_t(paint)) return On::Yes;
    uint8_t a[3] = {}, b[3] = {};
    return f.slot == garage::kFactoryPaint && *got && vmods::itemColour(paint, &a[0], &a[1], &a[2]) &&
                   vmods::itemColour(uint32_t(*got), &b[0], &b[1], &b[2]) && !memcmp(a, b, 3) ? On::Yes : On::No;
}

// Worker fiber: waits. True when everything its record lists is on it.
bool dress(const Vehicle& v, const Order& o) {
    if (!o.own || !game::exists(v)) return true;
    // Its mod component and first parts are there a few frames after it's made.
    const double t0 = util::now();
    vmods::Info in;
    std::vector<vmods::Part> on;
    while (game::exists(v) && util::now() - t0 < 4.0) {
        WAIT(0);
        if (vmods::inspect(Entity(v), &in) && vmods::parts(in, &on) && !on.empty()) break;
    }
    for (int i = 0; i < 5 && game::exists(v); ++i) WAIT(0);
    if (!game::exists(v)) return false;
    const double ready = util::now() - t0;

    // The kit, with the preset the car started from: its record only lists what differs from it.
    const uint32_t ownPreset = o.car.preset();
    const uint32_t kitWas = vpresets::kitOf(v);
    uint32_t preset = ownPreset ? ownPreset : o.preset ? o.preset :
                      o.kit && game::nativeOk(kStandardPreset) ? vh::invoke<uint32_t>(kStandardPreset, o.kit, 0, uint64_t(0)) : 0;
    const char* presetFrom = ownPreset ? "an item on its record" : o.preset ? "its record" : preset ? "the kit's standard" : "our list";
    if (!preset && o.kit != kitWas && o.car.info->model)
        for (const vshop::Kit& k : vshop::kitsOf(o.car.info->model))
            if (k.kit == o.kit && !k.presets.empty()) preset = k.presets.front();
    if (g_setKitTest && game::nativeOk(kSetKit)) {
        const BOOL r = vh::invoke<BOOL>(kSetKit, v, o.kit, preset, 1);
        for (int i = 0; i < 10 && game::exists(v); ++i) WAIT(0);
        util::log("delivery: test: 0BD67FB8D7739376(car, %08X, %08X, 1) gave %d, kit now %08X", o.kit, preset, int(r), vpresets::kitOf(v));
    }
    const std::vector<uint32_t> before = ownPreset ? vpresets::items(v) : std::vector<uint32_t>();
    bool based = !ownPreset;
    if (preset && vpresets::supported()) {
        based = vpresets::applyKeepingBody(v, preset) || based;
        WAIT(300);  // the game swaps the parts over the next frames
    }
    if (!game::exists(v)) return false;
    if (ownPreset) {
        const uint32_t kitNow = vpresets::kitOf(v);  // 0: unknown
        based = based && (!kitNow || kitNow == o.kit);
        std::vector<uint32_t> now = vpresets::items(v);
        size_t fresh = 0;
        for (uint32_t h : now) fresh += std::find(before.begin(), before.end(), h) == before.end();
        util::log("delivery: %s: base version %08X %s: %zu parts before, %zu now, %zu of them new", o.name.c_str(), ownPreset,
                  based ? "applied" : "NOT APPLIED", before.size(), now.size(), fresh);
    }
    vshop::forgetCar();

    std::vector<garage::Entry> unmatched;
    const std::vector<garage::Fit> plan = garage::plan(o.car, vshop::slotOf, &unmatched);
    std::vector<int> tries(plan.size(), 0);
    std::vector<uint32_t> paint(plan.size(), 0);
    for (size_t i = 0; i < plan.size(); ++i)
        if (garage::paintSlotOf(plan[i].slot)) paint[i] = garage::paintIn(plan[i].slot, plan[i].part, vpresets::insideOf);
    int64_t got = -1;
    int rounds = 0;
    for (; rounds < 4; ++rounds) {
        int fitted = 0;
        for (size_t i = 0; i < plan.size() && game::exists(v); ++i) {
            const garage::Fit& f = plan[i];
            // A later one takes its slot. A colour under another one stays off: two in one go can leave the car with neither.
            if (f.covered && (rounds || paint[i])) continue;
            const On on = isOn(v, f, paint[i], &got);
            if (on == On::Yes || (on == On::Unknown && rounds)) continue;  // one it can't check goes on once
            // Another paint or finish still there after the first try: that one off, then the one in this job on by itself. With
            // nothing there, the job again.
            if (tries[i] && paint[i] && got > 0) vshop::swapNow(v, garage::paintSlotOf(f.slot), paint[i]);
            else vshop::fitNow(v, f.slot, f.part);
            ++tries[i];
            if (++fitted % 6 == 0) WAIT(0);
        }
        if (!game::exists(v)) return false;
        if (!fitted) break;
        WAIT(rounds ? 700 : 400);  // a part's files stream in before it shows in its slot
        if (!game::exists(v)) return false;
        vshop::forgetCar();
    }

    int want = 0, have = 0, unknown = 0;
    std::string lines;
    for (size_t i = 0; i < plan.size(); ++i) {
        const garage::Fit& f = plan[i];
        const On on = isOn(v, f, paint[i], &got);
        if (!f.covered) on == On::Unknown ? ++unknown : (++want, have += on == On::Yes);
        const std::string as = garage::paintSlotOf(f.slot) ? util::fmt(" (as %08X in %08X)", paint[i], garage::paintSlotOf(f.slot)) : "";
        lines += util::fmt("\n    %s: %s | item %08X part %08X slot %08X%s | reads %s | %s, %d tries", vshop::slotName(f.slot).c_str(),
                           vshop::partName(f.part).c_str(), f.item, f.part, f.slot, as.c_str(),
                           got < 0 ? "?" : util::fmt("%08X", uint32_t(got)).c_str(),
                           on == On::Yes ? "on" : f.covered ? "covered by a later part for this slot" :
                           on == On::Unknown ? "fitted, can't be checked" : "NOT ON", tries[i]);
    }
    int repairs = 0;
    for (const garage::Entry& e : o.car.entries) repairs += e.kind == garage::Kind::Repair;
    for (const garage::Entry& e : unmatched)
        lines += util::fmt("\n    not matched: item %08X (inventory slot %08X, part %08X)%s", e.item, e.slot, e.part,
                           e.part ? ": the game gives no slot for it" : ": not a mod part (a key, or not in the catalog)");
    util::log("delivery: %s from %s, item %08X: ready after %.1f s, kit %08X (was %08X, now %08X), preset %08X (%s); %zu on record, "
              "%d of %d parts on after %d rounds, %d that can't be checked, %d repair entries left out, %zu not matched",
              o.name.c_str(), o.place.c_str(), o.item, ready, o.kit, kitWas, vpresets::kitOf(v), preset,
              presetFrom, o.car.entries.size(), have, want, rounds, unknown, repairs, unmatched.size());
    logBlock(lines);
    // The car's whole record, once per delivery: what the game keeps beside the parts (nothing here is written).
    inv::PartRec raw;
    if (g_inv != -1 && inv::recOf(g_inv, o.car.guid, &raw)) {
        std::string hex;
        for (int k = 0; k < 128; k += 4) hex += util::fmt("%08X ", raw.u32(k));
        util::log("delivery:     its record: %s", hex.c_str());
    }
    if (vtrackers::enabled()) vtrackers::watch(v, true, o.name);  // the standard preset may have brought one
    if (have < want) util::notify("%s: %d of %d parts went on (the log lists the rest)", o.name.c_str(), have, want);
    if (!based) util::notify("%s: its base version didn't go on, so some of it may differ", o.name.c_str());
    return have == want && based;
}

void nextToYou(const Order& o) {
    // A named version, so No Trackers keeps its look and never swaps in another preset (as Saved Vehicles does).
    vpresets::Setup s;
    s.name = o.name;
    vehicles::spawnWith(o.key, o.name, o.own ? vpresets::encode(s) : std::string(), [o](const Vehicle& v) { dress(v, o); });
}

bool roadNear(Vector3 at, Vector3* out) {
    alignas(16) float pos[8] = {};
    alignas(16) float hdg[4] = {};
    if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(at, reinterpret_cast<Any>(pos), reinterpret_cast<Any>(hdg), 1, 3.0f, FALSE))
        return false;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return false;
    *out = game::vec(pos[0], pos[1], pos[2]);
    return true;
}

void removeBlip(int id) {
    if (!id) return;
    alignas(16) uint64_t cell[2] = {uint64_t(uint32_t(id)), 0};
    HUD::REMOVE_BLIP(Any(reinterpret_cast<uintptr_t>(cell)));  // by pointer, as the lab's blipclear (a bare id would crash)
}

// Worker fiber: the whole delivery, start to end.
void deliverJob(const Order& o, bool driven) {
    const std::string& name = o.name;
    const uint64_t key = o.key;
    const Ped me = game::me();
    if (!game::exists(me)) return;
    const Vector3 here = game::coords(me);
    if (!driven) {
        nextToYou(o);
        g_last = name + " delivered next to you";
        return;
    }
    // Where it starts: a road 90-160 m away, behind the camera first (out of sight), then any way round.
    const Vector3 camDir = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
    const float back = std::atan2(-camDir.y, -camDir.x);
    Vector3 start{}, dest{};
    bool found = false;
    const bool road = roadNear(here, &dest) && std::hypot(dest.x - here.x, dest.y - here.y) <= 80.f;
    // A road at your road's level (a motorway above or below sent the valet the long way round, seen twice in game),
    // 50-140 m off.
    for (int i = 0; i < 16 && road && !found; ++i) {
        const float a = back + float((i + 1) / 2) * ((i & 1) ? 0.45f : -0.45f);
        const float d = 60.f + 15.f * float(i % 4);
        Vector3 n;
        if (!roadNear(game::vec(here.x + std::cos(a) * d, here.y + std::sin(a) * d, dest.z), &n)) continue;
        const float gap = std::hypot(n.x - here.x, n.y - here.y);
        if (gap > 45.f && gap < 140.f && std::fabs(n.z - dest.z) < 3.f) start = n, found = true;
    }
    if (!found || !road) {
        util::notify("No road near enough to drive it here: %s delivered next to you", name.c_str());
        nextToYou(o);
        g_last = name + " delivered next to you (no road near)";
        return;
    }
    const float heading = std::atan2(-(dest.x - start.x), dest.y - start.y);  // toward you, in radians as GTA VI takes it
    Vehicle car;
    game::loadModel(key, 5000);
    if (!game::createVehicle(key, game::vec(start.x, start.y, start.z + 0.5f), heading, &car) || !game::exists(car)) {
        util::notify("Couldn't make the %s", name.c_str());
        return;
    }
    vehicles::claim(car);
    dress(car, o);  // out of sight, before the valet sets off
    if (!game::exists(car)) return;
    Ped valet;
    bool driver = game::createPed(util::modelKey("cs_y_valet_svr"), game::offset(car, -2.5f, 0.f, 0.f), heading, &valet) ||
                  game::createPed(util::modelKey("a_m_y_aa_genpop_casual_mixed_mid_00"), game::offset(car, -2.5f, 0.f, 0.f), heading, &valet);
    if (driver && game::exists(valet)) {
        PED::SET_PED_INTO_VEHICLE(valet, car, -1);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(valet, TRUE);
        PED::SET_DRIVER_ABILITY(valet, 1.0f);
    }
    const int blip = MAP::BLIP_ADD_FOR_ENTITY(util::joaat("blip_style_personal_vehicle"), car, 0, 0, game::vec(0, 0, 0), FALSE);
    ++g_active;
    util::notify("Your %s is on its way (free)", name.c_str());
    util::log("delivery: %s from %.0f %.0f (%.0f m) to %.0f %.0f, valet %d, blip %d", name.c_str(), start.x, start.y,
              std::hypot(start.x - here.x, start.y - here.y), dest.x, dest.y, int(driver), blip);
    bool tasked = false;
    int tries = 0;
    const double t0 = util::now();
    double slowSince = t0;
    // Progress: the game's driver can take a long way round (one-way streets, a motorway loop: seen in game, 339 m
    // away after 100 s). No nearer for 20 s, and the car is brought the rest of the way.
    float best = 1e9f;
    double bestAt = t0;
    while (game::exists(car)) {
        const double now = util::now();
        const Ped p = game::me();
        const Vector3 at = game::coords(car);
        const Vector3 you = game::coords(p);
        if (game::vehicle() == car) break;  // you got in on the way
        Vector3 d2;
        const bool moved = std::hypot(dest.x - you.x, dest.y - you.y) > 30.f;
        if (driver && game::exists(valet) && (!tasked || moved || (now - bestAt > 8.0 && tries < 2))) {
            // The road nearest you (again when you've moved), driven to carefully.
            if (roadNear(you, &d2) && std::hypot(d2.x - you.x, d2.y - you.y) < 80.f) dest = d2;
            // Driven to you (the game's mission "go to" with you as the target: the plain drive-to-a-point task took the
            // valet the wrong way twice in game), at a careful pace.
            if (++tries % 2) TASK::TASK_VEHICLE_MISSION_PED_TARGET(valet, car, p, 4, 17.f, Hash(786603), 6.f, -1.f, FALSE);
            else TASK::TASK_VEHICLE_DRIVE_TO_COORD(valet, car, dest, 17.f, 1, 0, 786603, 6.f, -1.f);
            TASK::SET_DRIVE_TASK_DRIVING_STYLE(valet, Hash(786603));
            TASK::SET_DRIVE_TASK_CRUISE_SPEED(valet, 17.f);
            tasked = true;
        }
        const float left = std::hypot(at.x - dest.x, at.y - dest.y), toYou = std::hypot(at.x - you.x, at.y - you.y);
        if (left < 9.f || toYou < 10.f) break;
        if (ENTITY::GET_ENTITY_SPEED(car) > 2.f) slowSince = now;
        if (toYou < best - 4.f) best = toYou, bestAt = now;
        // Stuck for 15 s, no nearer for 20 s, no driver, or 75 s gone: brought the rest of the way, to the road beside you.
        if (!driver || !game::exists(valet) || now - slowSince > 15.0 || now - bestAt > 20.0 || now - t0 > 75.0) {
            util::log("delivery: %s brought the rest of the way (%.0f m left, %.0f s)", name.c_str(), left, now - t0);
            game::teleport(car, game::vec(dest.x, dest.y, dest.z + 0.5f));
            ENTITY::SET_ENTITY_HEADING(car, game::heading(p));
            break;
        }
        WAIT(250);
    }
    // Arrived: the valet gets out and walks off, the car stays yours.
    if (driver && game::exists(valet)) {
        if (game::exists(car)) VEHICLE::SET_VEHICLE_FORWARD_SPEED(car, 0.f, FALSE);
        TASK::TASK_LEAVE_VEHICLE(valet, car, 0, Entity(), 0, 0);
        for (int i = 0; i < 16 && PED::IS_PED_IN_ANY_VEHICLE(valet, FALSE, FALSE, FALSE); ++i) WAIT(250);
        if (PED::IS_PED_IN_ANY_VEHICLE(valet, FALSE, FALSE, FALSE)) {
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(valet, FALSE, FALSE);
            game::teleport(valet, game::offset(car, -2.2f, 0.f, 0.f));
        }
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(valet, FALSE);
        TASK::TASK_WANDER_STANDARD(valet, 10.f, 10);
        Ped v = valet;
        ENTITY::SET_PED_AS_NO_LONGER_NEEDED(Any(reinterpret_cast<uintptr_t>(&v)));
    }
    if (game::exists(car)) {
        util::notify("Your %s is here", name.c_str());
        g_last = name + " delivered";
        // The blip stays until you get in (or a minute).
        const double until = util::now() + 60.0;
        while (util::now() < until && game::exists(car) && game::vehicle() != car) WAIT(500);
    }
    removeBlip(blip);
    --g_active;
}

void deliver(const Order& o) {
    if (!o.key) return util::notify("Nothing to deliver");
    if (g_active >= 3) return util::notify("Three cars are on their way already");
    const bool driven = g_driven;
    jobs::post("Delivering a car", [o, driven] { deliverJob(o, driven); });
}

// ---- the game's own records of your cars --------------------------------------------------------------------------
// The game's own list of records that go by another id (script 08d17348, f_106fb7).
constexpr struct { int from, to; } kRecordIds[] = {
    {-350763598, 808148477}, {-590612681, 808148477}, {-1007413791, -1487582487}, {1842441425, 762130242},
    {1965411002, -1259026650}, {-773877394, -1715434972}, {1357804896, 1177830952}, {1804391610, -1227178863},
    {-490972014, 883066424}, {-2029592395, 1217893970}, {-1230798690, -91782309}, {-672986000, 1669092329},
    {604143386, -1855293534}, {-1600150401, -1254746382}, {1188201151, -60727578}, {-855336554, -1468115567},
    {-645215153, 2108198300}, {-28843357, 1014939929}, {903829757, 1604355029}, {43218784, -879570483},
    {160495275, 479293240}, {-897449857, 1179734223}, {350370620, 1663986427}, {-1125882932, -1540645279},
    {2001301955, -1176846041}, {-1245704512, 593039487}, {-449105836, -1943353881},
};

// A record id's car (a read-only lookup): its place in g_tree.cars (-1 none), and the kit and preset the game names for it.
struct RecordCar { int at = -1; uint32_t kit = 0, preset = 0; };
RecordCar carOfRecord(int record, bool say) {
    RecordCar rc;
    if (!record || !game::nativeOk(kRecordCar)) return rc;
    alignas(16) uint64_t out[16] = {};
    const BOOL ok = vh::invoke<BOOL>(kRecordCar, record, reinterpret_cast<Any>(out));
    if (ok && (out[0] | out[1]))
        for (size_t i = 0; i < g_tree.cars.size(); ++i)
            if (g_tree.cars[i].guid[0] == out[0] && g_tree.cars[i].guid[1] == out[1]) rc.at = int(i);
    rc.kit = uint32_t(out[2]), rc.preset = uint32_t(out[2] >> 32);
    if (say || rc.at >= 0)
        util::log("delivery: record %08X: lookup %d, GUID %016llX%016llX, kit %08X, preset %08X: %s", uint32_t(record), int(ok),
                  (unsigned long long)out[1], (unsigned long long)out[0], rc.kit, rc.preset,
                  rc.at >= 0 ? g_carNames[size_t(rc.at)].c_str() : "not a car in the garages");
    return rc;
}
// The preset a car started from (its colour when the record lists none): from whichever known record leads to it.
uint32_t presetOf(size_t car) {
    std::vector<int> ids{int(vpreview::scooterCar().record)};
    for (const auto& k : kRecordIds) ids.push_back(k.to), ids.push_back(k.from);
    for (int id : ids) {
        const RecordCar rc = carOfRecord(id, false);
        if (rc.at == int(car) && rc.preset && rc.kit == g_tree.cars[car].info->kit) return rc.preset;
    }
    return 0;
}

Order orderFor(size_t i) {
    const garage::Car& c = g_tree.cars[i];
    Order o;
    o.key = modelOf(c), o.name = g_carNames[i], o.place = g_tree.places[size_t(c.place)].name;
    o.item = c.item, o.kit = c.info->kit, o.car = c, o.own = true, o.preset = presetOf(i);
    return o;
}
void deliverCar(size_t i) {
    if (i >= g_tree.cars.size()) return;
    const Order o = orderFor(i);
    if (!o.key) return util::notify("This game build has no model for the %s", o.name.c_str());
    deliver(o);
}

// ---- ScooterBros' car ---------------------------------------------------------------------------------------------
void deliverPhone(const vpreview::ScooterCar& c) {
    if (!c.model) return util::notify("Open ScooterBros on the phone and highlight a car first");
    scan([c] {  // read again first: the car may have been bought or painted since
        const std::string model = models::vehicleName(c.model);
        int at = carOfRecord(int(c.record), true).at;
        for (const auto& k : kRecordIds)
            if (at < 0 && k.from == int(c.record)) at = carOfRecord(k.to, true).at;
        const char* how = "its own record";
        if (at < 0) {  // the record leads nowhere: the only car of its model is still certain
            std::vector<size_t> same;
            for (size_t i = 0; i < g_tree.cars.size(); ++i) if (modelOf(g_tree.cars[i]) == c.model) same.push_back(i);
            if (same.size() > 1) {
                util::log("delivery: ScooterBros' %s: %zu of them in the garages, and its record doesn't say which", model.c_str(), same.size());
                return util::notify("You have %zu of the %s: pick the one you want in Garage Delivery", same.size(), model.c_str());
            }
            if (!same.empty()) at = int(same.front()), how = "the only one of its model";
        }
        util::log("delivery: ScooterBros' car: model %016llX, record %08X, variant %08X, save key %08X: %s", (unsigned long long)c.model,
                  c.record, c.variant, c.saveKey, at >= 0 ? how : "not found in the garages");
        if (at >= 0) return deliverCar(size_t(at));
        Order o;
        o.key = c.model, o.name = model.empty() ? std::string("car") : model;
        util::notify("The %s isn't in your garages: it comes as its standard build", o.name.c_str());
        deliver(o);
    });
}

// ---- the pages ----------------------------------------------------------------------------------------------------
std::string carCount(int n) { return n == 1 ? std::string("1 car") : util::fmt("%d cars", n); }

void buildGarage(ui::Menu& m) {
    m.items.clear();
    m.title = g_pickName;
    for (size_t p = 0; p < g_tree.places.size(); ++p) {
        if (g_tree.places[p].guid[0] != g_pick[0] || g_tree.places[p].guid[1] != g_pick[1]) continue;
        m.title = g_tree.places[p].name;
        for (size_t i = 0; i < g_tree.cars.size(); ++i) {
            const garage::Car& c = g_tree.cars[i];
            if (c.place != int(p)) continue;
            if (!modelOf(c)) {
                m.info(g_carNames[i], "This game build has no model for it, so it can't be delivered.", [] { return std::string("-"); });
                continue;
            }
            // By its own record, not its place in the list: a new reading may have moved it.
            const uint64_t g0 = c.guid[0], g1 = c.guid[1];
            m.action(g_carNames[i], g_carDescs[i], [g0, g1] {
                for (size_t k = 0; k < g_tree.cars.size(); ++k)
                    if (g_tree.cars[k].guid[0] == g0 && g_tree.cars[k].guid[1] == g1) return deliverCar(k);
                util::notify("That car isn't in your garages any more");
            });
        }
    }
    if (m.items.empty()) m.info("No Cars Here", "This garage is empty.");
}

void buildRoot(ui::Menu& m) {
    m.items.clear();
    if (!g_scanning && (!g_scanned || util::now() - g_scanAt > 30.0)) scan();
    m.toggle("Driven to You", &g_driven, "On: a valet drives the car to the road nearest you, parks and walks off. "
             "Off: it appears right next to you.")
        .action("Look Again", "Reads your garages again (after buying or changing a car).", [] { scan(); ui::refresh(); })
        .action("ScooterBros' Car", "The car the ScooterBros app shows now (open the app and pick one), delivered free with "
                "its own paint and parts. While the app shows a car, its key does the same.", [] { deliverPhone(vpreview::scooterCar()); })
        .val([] {
            const uint64_t k = vpreview::scooterCar().model;
            const auto* mm = k ? models::find(models::VEHICLES, k) : nullptr;
            return mm ? models::vehicleName(*mm) : std::string("none yet");
        })
        .info("ScooterBros Key", "Press it while ScooterBros shows a car to have it delivered free.",
              [] { return (g_key ? builder::keyText(g_key) : std::string("none")) + " / " + (g_pad ? builder::keyText(g_pad) : std::string("none")); })
        .info("Last", "The last delivery.", [] { return g_last.empty() ? std::string("-") : g_last; });
    if (!g_scanned) {
        m.info("Your Cars", "Reading your garages.", [] { return std::string("..."); });
        return;
    }
    const size_t cars = g_tree.cars.size();
    m.info(!cars ? "Your Cars: none found" : util::fmt("Your Cars (%zu)", cars),
           "Every car in your garages and storage, from your save. Open a garage and pick one to have it brought to you.");
    for (const garage::Place& p : g_tree.places) {
        const uint64_t g0 = p.guid[0], g1 = p.guid[1];
        const std::string name = p.name;
        const int n = p.cars;
        m.link(name, g_garagePage, "The cars in here, each with its own paint and parts.", [g0, g1, name] {
             g_pick[0] = g0, g_pick[1] = g1;
             g_pickName = name;
         }).val([n] { return n ? carCount(n) : std::string("empty"); });
    }
}
}  // namespace

void tick() {
    scanSome();
    // ScooterBros shows a car: its key delivers that one, free.
    const uint64_t shown = vpreview::scooterShown();
    const bool down = g_key && shown && !ui::isOpen() && !ui::textInputActive() && (builder::keyHeld(g_key) || (g_pad && builder::keyHeld(g_pad)));
    if (down && !g_keyWas) deliverPhone(vpreview::scooterCar());
    g_keyWas = down;
}

int buildMenu() {
    if (g_page >= 0) return g_page;
    g_page = ui::create("Garage Delivery", "garage_delivery");
    g_garagePage = ui::create("Garage", "garage_delivery");
    ui::get(g_garagePage).remember = false;
    ui::get(g_garagePage).noSearch = true;
    ui::get(g_page).rebuild = buildRoot;
    ui::get(g_garagePage).rebuild = buildGarage;
    return g_page;
}

void reset() { g_scanned = false; }

// Lab: deliver [scan] | deliver N [near] (N as the log lists them, from 1) | deliver phone | deliver kitnative on/off |
// deliver MODEL [near] (its standard build)
void labAct(const std::string& a, const std::string& b) {
    const std::string cmd = util::lower(a);
    if (cmd.empty() || cmd == "scan") return scan();
    if (cmd == "phone") return deliverPhone(vpreview::scooterCar());
    if (cmd == "kitnative") {
        g_setKitTest = util::lower(b) == "on";
        return util::log("lab: delivery: the kit native test is %s", g_setKitTest ? "on" : "off");
    }
    const bool keep = g_driven;
    g_driven = b != "near";
    if (const int n = atoi(a.c_str())) {  // deliver 3 [near]: the third car of the last reading
        if (n < 1 || size_t(n) > g_tree.cars.size()) util::log("lab: delivery: no car %d (%zu read: deliver scan first)", n, g_tree.cars.size());
        else deliverCar(size_t(n - 1));
        g_driven = keep;
        return;
    }
    const uint64_t key = util::modelKey(cmd);
    const auto* m = models::find(models::VEHICLES, key);
    if (m) {
        Order o;
        o.key = key, o.name = models::vehicleName(*m);
        deliver(o);
    } else {
        util::log("lab: delivery: no model %s", a.c_str());
    }
    g_driven = keep;
}
}  // namespace delivery
