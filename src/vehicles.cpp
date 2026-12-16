// Kerosene - Vehicle spawner and vehicle options.
//
// Spawning goes through ViceHook's spawnVehicle (the game's async creation task, pinned until it
// completes: tried in game 2026-12-01). Model keys are 64-bit, built from model names
// (util::modelKey), and the list only shows models the game accepts (models::validateSome).
#include "kerosene.h"
#include "persist.h"
#include "place.h"

namespace vehicles {
namespace {
// ---- spawner state ----
bool g_spawnInside = true, g_despawnPrev = true, g_showRejected = false;
Vehicle g_last;
int g_catMenu = -1, g_searchMenu = -1, g_favMenu = -1;
int g_cat = 0;
std::string g_lastName;
bool g_keepYours = true;   // spawned cars are yours: kept from despawning, unlocked, not stolen, no hotwiring
bool g_noAlarm = true;     // the alarm of a car you get into is switched off

// ---- live preview ----
bool g_preview = true;
Vehicle g_prev;
uint64_t g_prevKey = 0, g_want = 0, g_prevFailed = 0;
double g_wantSince = 0, g_groundAt = 0;
bool g_prevJob = false, g_groundOk = false;
float g_groundZ = 0.f, g_viewHdg = 0.f;
std::string g_wantName;
place::Adjust g_adj;       // moved, turned, flipped from where it would go
int g_placeMenu = -1;
Vector3 g_prevAt{};        // where the preview stands (its centre), for the spawn
float g_prevHdg = 0.f;

// ---- options state ----
bool g_god = false, g_autoRepair = false;
int g_power = 0;       // index into kPower
int g_topSpeed = 0;    // percent added (MODIFY_VEHICLE_TOP_SPEED)
double g_nextSlow = 0;
const float kPower[] = {1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 10.0f, 25.0f, 50.0f};
const char* const kPowerNames[] = {"x1 (stock)", "x1.5", "x2", "x3", "x5", "x10", "x25", "x50"};

bool shown(const models::Model& m) { return m.state >= 0 || g_showRejected; }

std::string modelDesc(const models::Model& m) {
    const char* st = m.state > 0 ? "accepted by the game" : m.state < 0 ? "REJECTED by this game build" : "not checked yet";
    return util::fmt("%s  |  model \"%s\", key 0x%016llX, %s.", m.category.c_str(), m.name.c_str(),
                     (unsigned long long)m.key, st);
}

// A car you made is yours: it doesn't despawn when you drive off, opens without breaking in, isn't stolen (no
// wanted level for driving it) and starts without hotwiring.
void makeYours(const Vehicle& v) {
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(v, TRUE, TRUE);
    VEHICLE::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(v, TRUE);
    VEHICLE::SET_VEHICLE_IS_STOLEN(v, FALSE);
    VEHICLE::SET_VEHICLE_DOORS_LOCKED(v, 1);
    VEHICLE::SET_VEHICLE_ALARM(v, FALSE);
}

bool previewFor(uint64_t key) { return game::exists(g_prev) && g_prevKey == key; }
constexpr const char* kPrevVar = "RIPTIDE_VEH_PREVIEW";
void dropPreview() {
    if (game::exists(g_prev)) game::deleteEntity(g_prev);
    g_prev = Vehicle{};
    g_prevKey = 0;
    place::notePreview(kPrevVar, g_prev, 0);
}

// The preview, made real where it stands.
void promote(const std::string& label) {
    Vehicle v = g_prev;
    const uint64_t key = g_prevKey;
    g_prev = Vehicle{};
    g_prevKey = 0;
    place::notePreview(kPrevVar, g_prev, 0);
    g_want = 0;  // no new preview of the same one on top of it
    g_prevFailed = key;
    ENTITY::RESET_ENTITY_ALPHA(v);
    ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
    ENTITY::SET_ENTITY_COLLISION(v, TRUE, TRUE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(v, FALSE);
    if (!g_adj.any()) VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(v, FALSE, 0, FALSE);
    VEHICLE::SET_VEHICLE_ENGINE_ON(v, TRUE, TRUE, FALSE);
    if (g_keepYours) makeYours(v);
    Vehicle old = g_last;
    if (g_spawnInside) PED::SET_PED_INTO_VEHICLE(game::me(), v, -1);
    if (g_despawnPrev && game::exists(old) && old != v && game::vehicle() != old) game::deleteEntity(old);
    g_last = v;
    g_lastName = label;
    util::log("vehicles: %s spawned where its preview stood", label.c_str());
    util::notify("Spawned %s", label.c_str());
}

// label: what to show (the typed text for typed spawns, the pretty name for list entries).
void spawn(uint64_t key, const std::string& label, std::function<void(const Vehicle&)> then = {}) {
    if (!then && previewFor(key)) return promote(label);
    jobs::post(("Spawning " + label).c_str(), [key, label, then] {
        Ped p = game::me();
        if (!p.valid()) return;
        const bool isVehicle = game::modelIsVehicle(key), valid = game::modelValid(key);
        util::log("spawn \"%s\": key 0x%016llX, IS_MODEL_VALID %d, IS_MODEL_A_VEHICLE %d", label.c_str(),
                  (unsigned long long)key, valid, isVehicle);
        if (!valid && !isVehicle) {
            util::notify("\"%s\" isn't a model in this game build (key 0x%016llX)", label.c_str(), (unsigned long long)key);
            return;
        }
        // Stream the model in first, as ViceHook's own spawn test does (spawnlab.cpp): its in-game spawns used
        // models that were already loaded, and the SDK's spawnVehicle doesn't request one itself.
        const bool loaded = game::loadModel(key, 5000);
        util::log("spawn \"%s\": model loaded %d", label.c_str(), loaded);
        Vehicle old = g_last;
        const bool inside = g_spawnInside;
        // 5 m ahead and slightly up (ViceHook's console spawns 3 m ahead), never inside the player.
        Vector3 pos = game::offset(p, 0.f, 5.0f, 0.5f);
        float heading = game::heading(p);  // radians, as the spawn call expects
        Vehicle v;
        bool ok = game::createVehicle(key, pos, heading, &v);
        if (!ok) {
            util::log("spawn \"%s\": first attempt failed, retrying once", label.c_str());
            WAIT(250);
            game::loadModel(key, 2000);
            ok = game::createVehicle(key, pos, heading, &v);
        }
        game::releaseModel(key);
        if (!ok) {
            util::notify("Couldn't spawn %s (ViceHook.log has the reason)", label.c_str());
            return;
        }
        if (g_keepYours) makeYours(v);
        if (inside) PED::SET_PED_INTO_VEHICLE(game::me(), v, -1);
        if (g_despawnPrev && game::exists(old) && old != v) {
            // Never pull a car out from under the player: only when they're not in it any more.
            if (game::vehicle() != old) game::deleteEntity(old);
        }
        g_last = v;
        g_lastName = label;
        util::notify("Spawned %s", label.c_str());
        if (then) then(v);
    });
}

// Puts the model of the vehicle you're in at the end of vehicles.txt under "Captured", with its exact key.
void captureCurrent() {
    Vehicle v = game::vehicle();
    if (!v.valid()) return util::notify("Get in the vehicle you want to add first");
    uint64_t key = game::modelOf(v);
    const models::Model* known = models::find(models::VEHICLES, key);
    std::string name = known ? known->name : util::fmt("0x%016llX", (unsigned long long)key);
    std::string line = util::fmt("Captured|%s|0x%016llX\n", name.c_str(), (unsigned long long)key);
    std::wstring path = util::dataDir() + L"vehicles.txt";
    FILE* f = _wfopen(path.c_str(), L"ab");
    if (!f) return util::notify("Couldn't open vehicles.txt to add it");
    fwrite(line.data(), 1, line.size(), f);
    fclose(f);
    models::load();
    util::log("captured vehicle model %s (0x%016llX)", name.c_str(), (unsigned long long)key);
    util::notify("Added %s (0x%016llX) under Captured", name.c_str(), (unsigned long long)key);
    ui::refresh();
}

void addModelItems(ui::Menu& menu, const std::vector<int>& idx, const std::string& filter) {
    auto& all = models::list(models::VEHICLES);
    std::string f = util::lower(filter);
    std::vector<uint64_t> seen;
    for (int i : idx) {
        const models::Model& m = all[size_t(i)];
        if (!shown(m)) continue;
        if (!f.empty() && util::lower(m.name).find(f) == std::string::npos &&
            util::lower(models::prettyName(m.name)).find(f) == std::string::npos)
            continue;
        if (std::find(seen.begin(), seen.end(), m.key) != seen.end()) continue;
        seen.push_back(m.key);
        uint64_t key = m.key;
        std::string pretty = models::prettyName(m.name);
        menu.action(pretty, modelDesc(m), [key, pretty] { spawn(key, pretty); }).tag(key);
        favs::star(menu, favs::kVehicle, key, pretty);
        if (m.state < 0) menu.na();
    }
}

int visibleCount(const models::Category& c) {
    auto& all = models::list(models::VEHICLES);
    int n = 0;
    for (int i : c.items) n += shown(all[size_t(i)]) ? 1 : 0;
    return n;
}

void searchPrompt(int menuId) {
    ui::textInput("Search vehicles (part of a name):", ui::get(menuId).filter, [menuId](const std::string& s) {
        ui::get(menuId).filter = s;
        ui::refresh();
    });
}

// ---- options helpers ----
void repair(Vehicle v) {
    VEHICLE::SET_VEHICLE_FIXED(v);
    VEHICLE::SET_VEHICLE_ENGINE_HEALTH(v, 1000.f);
    VEHICLE::SET_VEHICLE_BODY_HEALTH(v, 1000.f);
    VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(v, 1000.f);
    VEHICLE::SET_VEHICLE_DIRT_LEVEL(v, 0.f);
}
Vehicle needVehicle() {
    Vehicle v = game::vehicle();
    if (!v.valid()) util::notify("Get in a vehicle first");
    return v;
}

// ---- live preview: the highlighted vehicle stands see-through in front of you ----------------------------
bool onSpawnList() {
    if (!g_preview || !ui::isOpen() || game::vehicle().valid()) return false;  // not while you're driving
    const int cur = ui::currentMenu();
    return cur == g_catMenu || cur == g_searchMenu || cur == g_favMenu;
}

float lengthOf(uint64_t key, float* bottom) {
    engine::Vec3 mn{}, mx{};
    if (!hitbox::bounds(key, &mn, &mx)) { *bottom = -0.5f; return 5.f; }
    *bottom = mn.z;
    return std::max(mx.y - mn.y, mx.x - mn.x);
}

// Its ground point: out along where you look, far enough that a bus or a plane clears you; it faces across your
// view so you see it side on (Turn changes that).
Vector3 spot(uint64_t key, double now, float* hdg) {
    const Entity me = game::me();
    const Vector3 at = game::coords(me);
    const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    float fx = fwd.x, fy = fwd.y;
    const float l = std::sqrt(fx * fx + fy * fy);
    if (l < 0.05f) { const float h = game::heading(me); fx = -std::sin(h); fy = std::cos(h); }
    else fx /= l, fy /= l;
    g_viewHdg = std::atan2(-fx, fy);
    float bottom = 0;
    const float d = std::max(6.f, lengthOf(key, &bottom) * 0.5f + 3.5f);
    Vector3 p = game::vec(at.x + fx * d, at.y + fy * d, at.z);
    if (now >= g_groundAt) {
        g_groundAt = now + 0.2;
        float z = 0;
        g_groundOk = game::groundZ(game::vec(p.x, p.y, at.z + 4.f), &z) && std::fabs(z - at.z) < 10.f;
        if (g_groundOk) g_groundZ = z;
    }
    p.z = g_groundOk ? g_groundZ : at.z - 1.0f;
    *hdg = g_viewHdg + 1.5707963f;  // side on
    return p;
}

// Where its centre goes and which way it faces, with the hand adjustments.
Vector3 posed(uint64_t key, double now, float* hdg) {
    float base = 0, bottom = 0;
    Vector3 g = spot(key, now, &base);
    lengthOf(key, &bottom);
    g = place::moved(g, g_viewHdg, g_adj);
    if (g_adj.right != 0.f || g_adj.fwd != 0.f) {  // moved: the ground at the new spot
        float gz = 0;
        if (game::groundZ(game::vec(g.x, g.y, g.z + 3.f), &gz) && std::fabs(gz - (g.z - g_adj.up)) < 6.f) g.z = gz + g_adj.up;
    }
    // Upside down, its roof is what rests on the ground.
    engine::Vec3 mn{}, mx{};
    const bool flipped = std::abs(g_adj.roll) > 90;
    if (hitbox::bounds(key, &mn, &mx)) g.z += flipped ? mx.z + 0.05f : -mn.z + 0.05f;
    else g.z += 0.6f;
    *hdg = base;
    return g;
}

void makePreview(uint64_t key) {
    g_prevJob = true;
    jobs::post("Vehicle preview", [key] {
        struct Done { ~Done() { g_prevJob = false; } } done;
        if (g_want != key) return;
        if (!game::loadModel(key, 5000) || !game::modelIsVehicle(key)) {
            game::releaseModel(key);
            g_prevFailed = key;
            return;
        }
        if (g_want != key || !game::exists(game::me())) { game::releaseModel(key); return; }
        float hdg = 0;
        const Vector3 at = posed(key, util::now(), &hdg);
        Vehicle v;
        const bool ok = game::createVehicle(key, game::vec(at.x, at.y, at.z + 0.3f), hdg, &v);
        game::releaseModel(key);
        if (!ok || !game::exists(v)) { g_prevFailed = key; return; }
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(v, TRUE, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(v, TRUE);
        ENTITY::SET_ENTITY_COLLISION(v, FALSE, FALSE, FALSE);
        ENTITY::SET_ENTITY_INVINCIBLE(v, TRUE);
        ENTITY::SET_ENTITY_ALPHA(v, 175, FALSE);
        VEHICLE::SET_VEHICLE_DOORS_LOCKED(v, 2);
        VEHICLE::SET_VEHICLE_ENGINE_ON(v, FALSE, TRUE, TRUE);
        if (g_want != key || game::exists(g_prev)) {
            game::deleteEntity(v);
            return;
        }
        g_prev = v;
        g_prevKey = key;
        place::notePreview(kPrevVar, g_prev, key);
    });
}

void tickPreview(double now) {
    static bool recovered = false;
    if (!recovered) { recovered = true; place::recoverPreview(kPrevVar); }
    uint64_t want = 0;
    const ui::Item* it = onSpawnList() ? ui::currentItem() : nullptr;
    if (it && it->tag) want = it->tag;
    static uint64_t picked = 0;  // the last one highlighted in a list: what Position, Turn & Flip places
    static std::string pickedName;
    if (it && it->tag) picked = it->tag, pickedName = it->label;
    if (g_preview && ui::isOpen() && ui::currentMenu() == g_placeMenu) {  // adjusting it
        want = picked, it = nullptr;
        if (want != g_want) g_wantName = pickedName;
    }
    if (want != g_want) {
        g_want = want;
        g_wantSince = now;
        if (it) g_wantName = it->label;
        if (want != g_prevFailed) g_prevFailed = 0;
    }
    if (game::exists(g_prev) && g_prevKey != g_want) dropPreview();
    if (!game::exists(g_prev)) g_prev = Vehicle{};
    if (g_want && !g_prev.valid() && !g_prevJob && g_want != g_prevFailed && now - g_wantSince > 0.25 && !jobs::busy())
        makePreview(g_want);
    if (!game::exists(g_prev)) return;
    float hdg = 0;
    g_prevAt = posed(g_prevKey, now, &hdg);
    g_prevHdg = hdg;
    place::pose(g_prev, g_prevAt, hdg, g_adj);
}
}  // namespace

bool isPreview(const Entity& e) { return game::exists(g_prev) && e == g_prev; }
bool isPreviewHandle(const engine::Handle& h) { return isPreview(toEntity(h)); }
void claim(const Vehicle& v) { if (game::exists(v)) makeYours(v); }

void reset() {
    g_want = 0;
    dropPreview();
}

void draw() {
    if (ui::hidden() || !game::exists(g_prev)) return;
    hitbox::drawEntity(toHandle(g_prev), 0x3EE0F0FF, 0, 2.f);
    engine::Vec3 mn{}, mx{};
    const bool sized = hitbox::bounds(g_prevKey, &mn, &mx);
    const Vector3 top = game::vec(g_prevAt.x, g_prevAt.y, g_prevAt.z + (sized ? std::max(mx.z, -mn.z) + 0.4f : 1.8f));
    float x, y;
    if (!hitbox::projectPoint(engine::Vec3{top.x, top.y, top.z}, &x, &y)) return;
    std::string sub = sized ? util::fmt("%.1f m long  |  select to spawn%s", mx.y - mn.y, g_spawnInside ? " and get in" : "")
                            : std::string("select to spawn");
    const std::string adj = place::describe(g_adj);
    if (!adj.empty()) sub += "  |  " + adj;
    ui::text(g_wantName, x + ui::PX(1), y + ui::PY(1), 0.016f, 0x000000C0, 1);
    ui::text(g_wantName, x, y, 0.016f, 0xFFFFFFFF, 1);
    ui::text(sub, x + ui::PX(1), y + ui::PY(19), 0.0115f, 0x000000C0, 1);
    ui::text(sub, x, y + ui::PY(18), 0.0115f, 0x9FE8F0FF, 1);
}

namespace {
// The alarm of a car you're in or getting into is switched off as soon as it sounds.
void tickAlarm(double now) {
    static double next = 0;
    if (!g_noAlarm || now < next) return;
    next = now + 0.25;
    const engine::Handle h = engine::ped::vehicleUsing(toHandle(game::me()));
    const Entity v = toEntity(h);
    if (!game::exists(v)) return;
    if (VEHICLE::IS_VEHICLE_ALARM_ACTIVATED(v)) {
        VEHICLE::SET_VEHICLE_ALARM(v, FALSE);
        util::log("vehicles: alarm switched off");
    }
}
}  // namespace

int buildSpawner() {
    int id = ui::create("Vehicle Spawner", "vehicle_spawner");
    g_catMenu = ui::create("Category", "vehicle_category");
    g_searchMenu = ui::create("Search Vehicles", "vehicle_search");

    ui::get(g_catMenu).rebuild = [](ui::Menu& m) {
        auto& cats = models::categories(models::VEHICLES);
        if (g_cat < 0 || g_cat >= int(cats.size())) return;
        m.title = cats[size_t(g_cat)].name;
        m.action("Search in " + m.title, "Filter this category by name.", [] { searchPrompt(ui::currentMenu()); });
        if (!m.filter.empty()) m.action("Clear Search", "Show the whole category again.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
        addModelItems(m, cats[size_t(g_cat)].items, m.filter);
    };
    ui::get(g_searchMenu).rebuild = [](ui::Menu& m) {
        m.action("Search...", "Type part of a model name, e.g. \"dom\" for every Dominator.", [] { searchPrompt(g_searchMenu); })
            .val([] { return ui::get(g_searchMenu).filter.empty() ? std::string("(type)") : "\"" + ui::get(g_searchMenu).filter + "\""; });
        if (ui::get(g_searchMenu).filter.empty()) return;
        std::vector<int> all(models::list(models::VEHICLES).size());
        for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
        addModelItems(m, all, m.filter);
    };

    g_favMenu = ui::create("Favorite Vehicles", "vehicle_favorites");
    ui::get(g_favMenu).rebuild = [](ui::Menu& m) {
        for (const favs::Fav f : favs::list(favs::kVehicle)) {
            const models::Model* known = models::find(models::VEHICLES, f.key);
            m.action(f.name, known ? modelDesc(*known) : std::string("Spawn it in front of you."), [f] { spawn(f.key, f.name); }).tag(f.key);
            favs::star(m, favs::kVehicle, f.key, f.name);
        }
        if (favs::list(favs::kVehicle).empty())
            m.info("No Favorites Yet", "Highlight any vehicle in a list and press F, or hold A on a controller.");
    };

    g_placeMenu = ui::create("Position, Turn & Flip", "vehicle_place");
    ui::get(g_placeMenu).rebuild = [](ui::Menu& m) {
        m.info("Placing", "The last vehicle you highlighted stays up while you adjust it here: go back to the list and select it "
               "to spawn it there.", [] { return g_wantName.empty() ? std::string("highlight one in a list first") : g_wantName; });
        place::addRows(m, &g_adj, place::kMove | place::kTurn | place::kFlip, "vehicle");
    };

    ui::get(id).rebuild = [](ui::Menu& m) {
        m.toggle("Live Preview", &g_preview, "The highlighted vehicle stands see-through in front of you, side on, with its box, "
                 "before you spawn it. Selecting the row makes it real right there.", [] { if (!g_preview) reset(); })
            .link("Position, Turn & Flip", g_placeMenu, "Move where it goes left, right, nearer, further or up, turn it, or flip "
                  "it over. The preview shows it.")
            .toggle("Spawn Inside", &g_spawnInside, "Seat you in the driver's seat as soon as it spawns.")
            .toggle("Despawn Previous", &g_despawnPrev, "Delete the last vehicle you spawned when you spawn the next one (never while you're sitting in it).")
            .action("Delete Last Spawned", "Remove the last vehicle you spawned.", [] {
                if (!game::exists(g_last)) return util::notify("Nothing to delete");
                if (game::vehicle() == g_last) TASK::CLEAR_PED_TASKS_IMMEDIATELY(game::me(), FALSE, FALSE);
                util::notify(game::deleteEntity(g_last) ? "Deleted %s" : "Couldn't delete %s", g_lastName.c_str());
            })
            .val([] { return game::exists(g_last) ? g_lastName : std::string(); })
            .link("Favorites", g_favMenu, "Your favorite vehicles. Press F on any vehicle in a list to add it, or hold A on a controller.")
            .val([] { return favs::list(favs::kVehicle).empty() ? std::string() : util::fmt("%d", int(favs::list(favs::kVehicle).size())); })
            .link("Search All Vehicles", g_searchMenu, "Find any vehicle by name.")
            .action("Spawn by Model Name...",
                    "Type an internal model name exactly as in the game files (e.g. banshee), or a 64-bit key (0x...) "
                    "from the ViceHook console's GET_ENTITY_MODEL veh.", [] {
                ui::textInput("Model name or 0x key:", "", [](const std::string& typed) {
                    std::string s = util::trim(typed);
                    if (s.empty()) return;
                    bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
                    spawn(hex ? strtoull(s.c_str() + 2, nullptr, 16) : util::modelKey(s), s);  // label: exactly as typed
                });
            })
            .action("Add Current Vehicle to List", "Sit in any vehicle (a police car, a mission car...) and press this: its exact "
                    "model key is saved to vehicles.txt under Captured, so you can spawn it any time.", [] { captureCurrent(); });
        auto& cats = models::categories(models::VEHICLES);
        for (size_t c = 0; c < cats.size(); ++c) {
            int n = visibleCount(cats[c]);
            if (n == 0) continue;
            int ci = int(c);
            m.link(cats[c].name, g_catMenu, util::fmt("%d vehicles. Select one to spawn it.", n), [ci] {
                 g_cat = ci;
                 ui::get(g_catMenu).filter.clear();
             })
                .val([n] { return util::fmt("%d", n); });
        }
        m.toggle("Show Rejected Models", &g_showRejected, "Also list names the game rejected (for research: they can't spawn).", [] { ui::refresh(); })
            .info("Models Checked", "Vehicles are checked in the background against the running game.",
                  [] { return util::fmt("%d / %zu", models::checked(models::VEHICLES), models::list(models::VEHICLES).size()); });
    };
    return id;
}

int buildOptions() {
    int id = ui::create("Vehicle Options", "vehicle_options");
    const int speedo = speedometer::buildMenu();
    std::vector<std::string> powers(std::begin(kPowerNames), std::end(kPowerNames));
    ui::get(id)
        .link("Speedometer", speedo, "Your vehicle's speed on screen: units, position, peak speed and an accuracy check.")
        .val([] { return std::string(speedometer::enabled() ? "On" : "Off"); })
        .action("Instant Repair", "Fix engine, body and fuel tank, and wash it.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) { repair(v); util::notify("Vehicle repaired"); }
        })
        .action("Fix Tyres", "Repair every tyre.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) for (int t = 0; t < 8; ++t) VEHICLE::SET_VEHICLE_TYRE_FIXED(v, t);
        })
        .toggle("Auto Repair", &g_autoRepair, "Keep the vehicle you're in fully repaired.")
        .toggle("Spawned Cars Stay Yours", &g_keepYours, "Cars you spawn don't despawn when you leave them, open without "
                "breaking a window, aren't counted as stolen and start without hotwiring.")
        .toggle("Auto Remove Car Alarms", &g_noAlarm, "A car's alarm is switched off the moment it goes off while you're getting "
                "in or driving it.")
        .toggle("Indestructible", &g_god, "Your vehicle can't be damaged and its tyres can't burst.", [] {
            Vehicle v = game::vehicle();
            if (!g_god && v.valid()) {
                ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
                VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(v, TRUE);
                VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(v, TRUE);
            }
        })
        .list("Engine Power", &g_power, powers, "Engine power multiplier, held every frame while you drive.", [] {
            Vehicle v = game::vehicle();
            if (g_power == 0 && v.valid()) VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(v, 1.0f);
        })
        .integer("Top Speed Boost", &g_topSpeed, 0, 100, 5, "+%d%%",
                 "Raises the top speed by this percentage, in every vehicle you get into (checked in game with the "
                 "Speedometer's peak speed).", [] {
            Vehicle v = game::vehicle();
            if (v.valid()) VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, float(g_topSpeed));
        })
        .action("Max Performance", "Engine x5, +40% top speed, indestructible, repaired.", [] {
            Vehicle v = needVehicle();
            if (!v.valid()) return;
            g_power = 4;
            g_topSpeed = 40;
            g_god = true;
            repair(v);
            VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, 40.f);
            util::notify("Max performance");
        })
        .action("Speed Boost", "Adds 15 m/s in the direction you're facing.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, ENTITY::GET_ENTITY_SPEED(v) + 15.f, FALSE);
        })
        .action("Stop", "Brings the vehicle to a dead stop.", [] {
            Vehicle v = needVehicle();
            if (v.valid()) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 0.f, FALSE);
        })
        .action("Flip Upright", "Puts the vehicle back on its wheels.", [] {
            Vehicle v = needVehicle();
            if (!v.valid()) return;
            Vector3 r = ENTITY::GET_ENTITY_ROTATION(v, 2);
            ENTITY::SET_ENTITY_ROTATION(v, game::vec(0, 0, r.z), 2, TRUE);
        })
        .action("Delete Current Vehicle", "Removes the vehicle you're in (you're put on foot first).", [] {
            Vehicle v = needVehicle();
            if (!v.valid()) return;
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(game::me(), FALSE, FALSE);
            util::notify(game::deleteEntity(v) ? "Vehicle deleted" : "Couldn't delete the vehicle");
        });
    return id;
}

void spawnKey(uint64_t key, const std::string& label) { spawn(key, label); }
void spawnWith(uint64_t key, const std::string& label, std::function<void(const Vehicle&)> then) { spawn(key, label, std::move(then)); }

void tick(double now) {
    tickPreview(now);
    tickAlarm(now);
    Vehicle v = game::vehicle();
    if (!v.valid()) return;
    if (g_power > 0) VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(v, kPower[g_power]);
    if (now < g_nextSlow) return;
    g_nextSlow = now + 0.5;
    if (g_god) {
        ENTITY::SET_ENTITY_INVINCIBLE(v, TRUE);
        VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(v, FALSE);
        VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(v, FALSE);
    }
    if (g_autoRepair) repair(v);
    static Vehicle s_topApplied;
    if (g_topSpeed > 0 && s_topApplied != v) {
        VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, float(g_topSpeed));  // once per vehicle you get into
        s_topApplied = v;
    }
}

// Saved and loaded by themselves (persist.h): the options, not the momentary effects.
const persist::Reg kPrefs([] {
    persist::addBool("vehicle_spawn_inside", &g_spawnInside);
    persist::addBool("vehicle_despawn_previous", &g_despawnPrev);
    persist::addBool("vehicle_auto_repair", &g_autoRepair);
    persist::addBool("vehicle_preview", &g_preview);
    persist::addBool("vehicle_keep_yours", &g_keepYours);
    persist::addBool("vehicle_no_alarm", &g_noAlarm);
    persist::addBool("vehicle_indestructible", &g_god);
    persist::addInt("vehicle_engine_power", &g_power, 0, int(sizeof(kPower) / sizeof(kPower[0])) - 1);
    persist::addInt("vehicle_top_speed_boost", &g_topSpeed, 0, 100);
});

}  // namespace vehicles
