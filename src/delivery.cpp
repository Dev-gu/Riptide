// Riptide - Garage Delivery (1.19.0): the cars you own, brought to you free.
//
// The cars in your garages are items in your story character's inventory, one "vehiclespec_<model>_base_spec_item"
// for each (found in the inventory tree, 2026-12-17). The page counts each model's item (INVENTORY_GET_ITEM_COUNT, as
// the lab's "owned" does) and lists the ones you have. ScooterBros' highlighted car (the phone app, read by its card)
// can be delivered too, with its key while the app shows it.
//
// The delivery: the car is made on a road out of sight, a valet drives it to the road nearest you (the game's own
// drive task), parks, gets out and walks off. A car that can't get through within the time is brought the rest of the
// way. Or "Next to You": straight beside you, as the Spawner does. Either way it costs nothing. The car comes as the
// model's own stock build: the game keeps your car's parts and paint somewhere the inventory doesn't show.
#include "kerosene.h"
#include "persist.h"

#include <cmath>

namespace delivery {
namespace {
constexpr uint64_t kInventoryOf = 0x5C09919CEC2DCB5Dull;  // (ped) -> the inventory's id (lab "owned")
constexpr uint64_t kItemCount = 0x0368842118780FA2ull;    // INVENTORY_GET_ITEM_COUNT(inv, item, BOOL)

struct Owned { uint64_t key; std::string name; int count; };
std::vector<Owned> g_owned;
bool g_scanned = false;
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

std::string displayName(const models::Model& m) { return models::vehicleName(m); }

// The inventory's count of a model's garage item. Game thread.
void scan() {
    g_owned.clear();
    g_scanned = true;
    const Ped p = game::basePed();
    if (!game::exists(p)) return;
    const int inv = vh::invoke<int>(kInventoryOf, p);
    std::vector<std::string> seen;  // a model listed under more than one category counts once
    for (const models::Model& m : models::list(models::VEHICLES)) {
        const std::string lower = util::lower(m.name);
        if (std::find(seen.begin(), seen.end(), lower) != seen.end()) continue;
        seen.push_back(lower);
        const std::string item = "vehiclespec_" + util::lower(m.name) + "_base_spec_item";
        const int c = vh::invoke<int>(kItemCount, inv, util::joaat(item.c_str()), FALSE);
        if (c > 0) g_owned.push_back({m.key, displayName(m), c});
    }
    std::sort(g_owned.begin(), g_owned.end(), [](const Owned& a, const Owned& b) { return a.name < b.name; });
    util::log("delivery: %zu of your cars found in the garages (inventory %d)", g_owned.size(), inv);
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
void deliverJob(uint64_t key, std::string name, bool driven) {
    const Ped me = game::me();
    if (!game::exists(me)) return;
    const Vector3 here = game::coords(me);
    if (!driven) {
        vehicles::spawnKey(key, name);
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
        vehicles::spawnKey(key, name);
        g_last = name + " delivered next to you (no road near)";
        return;
    }
    const float heading = std::atan2(-(dest.x - start.x), dest.y - start.y);  // toward you, in radians as GTA VI takes it
    Vehicle car;
    if (!game::createVehicle(key, game::vec(start.x, start.y, start.z + 0.5f), heading, &car) || !game::exists(car)) {
        util::notify("Couldn't make the %s", name.c_str());
        return;
    }
    vehicles::claim(car);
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

void deliver(uint64_t key, const std::string& name) {
    if (!key) return util::notify("Nothing to deliver");
    if (g_active >= 3) return util::notify("Three cars are on their way already");
    const bool driven = g_driven;
    jobs::post("Delivering a car", [key, name, driven] { deliverJob(key, name, driven); });
}
}  // namespace

void tick() {
    // ScooterBros shows a car: its key delivers that one, free.
    const uint64_t shown = vpreview::scooterShown();
    const bool down = g_key && shown && !ui::isOpen() && !ui::textInputActive() && (builder::keyHeld(g_key) || (g_pad && builder::keyHeld(g_pad)));
    if (down && !g_keyWas) {
        const auto* m = models::find(models::VEHICLES, shown);
        deliver(shown, m ? models::vehicleName(*m) : std::string("car"));
    }
    g_keyWas = down;
}

int buildMenu() {
    const int id = ui::create("Garage Delivery", "garage_delivery");
    ui::get(id).rebuild = [](ui::Menu& m) {
        m.items.clear();
        if (!g_scanned) scan();
        m.toggle("Driven to You", &g_driven, "On: a valet drives the car to the road nearest you, parks and walks off. "
                 "Off: it appears right next to you.")
            .action("Look Again", "Reads your garages again (after buying a car).", [] { scan(); ui::refresh(); })
            .action("ScooterBros' Car", "The car the ScooterBros app shows now (open the app and pick one), delivered free. "
                    "While the app shows a car, its key does the same.", [] {
                        const uint64_t k = vpreview::scooterShown() ? vpreview::scooterShown() : vpreview::scooterLast();
                        const auto* mm = k ? models::find(models::VEHICLES, k) : nullptr;
                        if (!mm) return util::notify("Open ScooterBros on the phone and highlight a car first");
                        deliver(k, models::vehicleName(*mm));
                    })
            .val([] {
                const uint64_t k = vpreview::scooterShown() ? vpreview::scooterShown() : vpreview::scooterLast();
                const auto* mm = k ? models::find(models::VEHICLES, k) : nullptr;
                return mm ? models::vehicleName(*mm) : std::string("none yet");
            })
            .info("ScooterBros Key", "Press it while ScooterBros shows a car to have it delivered free.",
                  [] { return (g_key ? builder::keyText(g_key) : std::string("none")) + " / " + (g_pad ? builder::keyText(g_pad) : std::string("none")); })
            .info("Last", "The last delivery.", [] { return g_last.empty() ? std::string("-") : g_last; });
        m.info(g_owned.empty() ? "Your Cars: none found" : util::fmt("Your Cars (%zu)", g_owned.size()),
               "Every car in your garages and storage, from your save. Pick one to have it brought to you.");
        for (const Owned& o : g_owned) {
            const uint64_t key = o.key;
            const std::string name = o.name;
            m.action(o.count > 1 ? util::fmt("%s  x%d", o.name.c_str(), o.count) : o.name,
                     "Delivered to you, free. It comes as the model's stock build.", [key, name] { deliver(key, name); });
        }
    };
    return id;
}

void reset() { g_scanned = false; }

void labAct(const std::string& a, const std::string& b) {
    if (a.empty() || a == "scan") {
        scan();
        std::string s;
        for (const Owned& o : g_owned) s += o.name + (o.count > 1 ? util::fmt(" x%d", o.count) : "") + ", ";
        util::log("lab: delivery: %zu cars: %s", g_owned.size(), s.c_str());
        return;
    }
    const uint64_t key = util::modelKey(util::lower(a));
    const auto* m = models::find(models::VEHICLES, key);
    if (!m) return util::log("lab: delivery: no model %s", a.c_str());
    const bool keep = g_driven;
    g_driven = b != "near";
    deliver(key, models::vehicleName(*m));
    g_driven = keep;
}
}  // namespace delivery
