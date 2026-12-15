// Object Spawner: any object model in the game, in front of you. GTA VI's object models have no names the game
// gives out, only 64-bit keys, so they're found three ways: whatever you aim at (its model is remembered), a scan of
// the objects around you (rays from the camera, like the lab's objscan), or a key typed in (0x... or a model name).
// Spawning is spawnObject on the worker fiber after the model loads; the object can be frozen where it lands or left
// to physics, set on the ground, turned, and saved to a favourites list (Riptide\objects.txt).
#include "kerosene.h"
#include "persist.h"
#include "place.h"

#include <cmath>
#include <map>

namespace objects {
namespace {

struct Found {
    uint64_t key;
    int hits;
    float dist;
};
struct Fav {
    uint64_t key;
    std::string name;
};
struct Prop { std::string category, name; uint64_t key = 0; };

// Options (saved).
int g_dist = 5;            // metres in front of you
bool g_frozen = true;      // stays exactly where it's put
bool g_ground = true;      // its bottom on the ground under that spot
bool g_collision = true;
int g_heading = 0;         // degrees, added to the way you face
int g_placeMenu = -1;
place::Adjust g_adj;       // moved, tilted, rolled, flipped from where it would go (the Turn row is g_heading)
float g_viewHdg = 0.f;     // the way you look (radians): the frame g_adj moves in
bool g_despawnPrev = false;
bool g_highlight = true;   // the last one gets its hitbox drawn for a few seconds
bool g_preview = true;     // the highlighted object stands see-through where it will go

// Live preview: a see-through, frozen, non-solid copy of the highlighted row's object, standing exactly where
// selecting the row puts it (selecting it turns the preview itself into the real object).
Object g_prev;
uint64_t g_prevKey = 0, g_want = 0, g_prevFailed = 0;
bool g_prevJob = false;
double g_wantSince = 0, g_groundAt = 0;
float g_groundZ = 0;
bool g_groundOk = false;
Vector3 g_holdAt{};          // just placed here: no new preview until the spot moves away
bool g_hold = false;
std::string g_wantName;
int g_mainMenu = -1, g_presetMenu = -1;
int g_propMenu = -1;
std::vector<int> g_propCategoryMenus;
std::vector<Prop> g_props;
std::vector<std::string> g_propCategories;
constexpr const char* kPrevVar = "RIPTIDE_OBJ_PREVIEW";

std::vector<Object> g_spawned;
Object g_last;
uint64_t g_lastKey = 0;
double g_lastAt = 0;

uint64_t g_aimKey = 0;     // the last object model you aimed at
double g_aimSeen = 0, g_nextAimProbe = 0;

std::vector<Found> g_found;
bool g_scanning = false;
std::vector<Fav> g_favs;
int g_foundMenu = -1, g_favMenu = -1, g_removeMenu = -1;

constexpr float kDeg = 0.0174533f;

struct Preset { const char* name; uint64_t key; };
const Preset kPresets[] = {
    {"Grey Boulder (3.4 m)", 0xF06F52240DD65668ull},
    {"Rock (1.9 m)", 0x67C2B2AEF843637Aull},
    {"Small Rock (1.7 m)", 0xC7B89D52D6468238ull},
    {"Flat Rock (2.2 m)", 0x7B353D7B208D714Bull},
    {"Stone A", 0xEFC63DB957C4D5C7ull},
    {"Stone B", 0x23D3738CA6ED9CB5ull},
    {"Stone C", 0x02CEB89E5349CCC3ull},
};

std::string keyText(uint64_t k) { return util::fmt("0x%016llX", (unsigned long long)k); }

std::string sizeText(uint64_t k) {
    engine::Vec3 mn{}, mx{};
    if (!hitbox::bounds(k, &mn, &mx)) return "size unknown";
    return util::fmt("%.1f x %.1f x %.1f m", mx.x - mn.x, mx.y - mn.y, mx.z - mn.z);
}

std::wstring favPath() { return util::dataDir() + L"objects.txt"; }

void loadPropCatalog() {
    g_props.clear();
    g_propCategories.clear();
    for (const std::string& raw : util::readLines(util::dataDir() + L"props.txt")) {
        const std::string line = util::trim(raw);
        if (line.empty() || line[0] == '#') continue;
        const size_t first = line.find('|');
        const size_t second = first == std::string::npos ? first : line.find('|', first + 1);
        if (first == std::string::npos) continue;
        const std::string category = util::trim(line.substr(0, first));
        const std::string name = util::trim(line.substr(first + 1, second == std::string::npos ? second : second - first - 1));
        if (category.empty() || name.empty()) continue;
        if (std::find(g_propCategories.begin(), g_propCategories.end(), category) == g_propCategories.end())
            g_propCategories.push_back(category);
        g_props.push_back({category, name, util::modelKey(name)});
    }
    std::sort(g_propCategories.begin(), g_propCategories.end());
    util::log("objects: loaded %d IMZ prop models in %d categories", int(g_props.size()), int(g_propCategories.size()));
}

void saveFavs() {
    std::string out = "# Riptide saved objects: KEY name\n";
    for (const Fav& f : g_favs) out += keyText(f.key) + " " + f.name + "\n";
    if (!util::writeFile(favPath(), out)) util::notify("Couldn't save objects.txt");
}

void loadFavs() {
    g_favs.clear();
    for (const std::string& raw : util::readLines(favPath())) {
        const std::string s = util::trim(raw);
        if (s.empty() || s[0] == '#') continue;
        const size_t sp = s.find(' ');
        const std::string k = s.substr(0, sp);
        const uint64_t key = strtoull(k.c_str() + (k.size() > 2 && k[1] == 'x' ? 2 : 0), nullptr, 16);
        if (!key) continue;
        g_favs.push_back({key, sp == std::string::npos ? keyText(key) : util::trim(s.substr(sp + 1))});
    }
}

bool isFav(uint64_t key) {
    for (const Fav& f : g_favs) if (f.key == key) return true;
    return false;
}

void addFav(uint64_t key, const std::string& name) {
    if (!key) return util::notify("No object to save yet");
    if (isFav(key)) return util::notify("%s is already saved", name.c_str());
    g_favs.push_back({key, name});
    saveFavs();
    util::notify("Saved %s to Saved Objects", name.c_str());
}

void prune() {
    g_spawned.erase(std::remove_if(g_spawned.begin(), g_spawned.end(), [](const Object& o) { return !game::exists(o); }), g_spawned.end());
    if (!game::exists(g_last)) g_last = Object{};
}

// "0x..." or bare hex (16 digits) is a key; anything else is hashed as a model name.
bool parseKey(const std::string& typed, uint64_t* out) {
    std::string s = util::trim(typed);
    if (s.empty()) return false;
    bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    if (hex) s = s.substr(2);
    if (!hex && s.size() == 16 && s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) hex = true;
    if (hex) {
        if (s.empty() || s.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
        *out = strtoull(s.c_str(), nullptr, 16);
    } else {
        *out = util::modelKey(s);
    }
    return *out != 0;
}

float radiusOf(uint64_t key) {
    engine::Vec3 mn{}, mx{};
    if (!hitbox::bounds(key, &mn, &mx)) return 0.5f;
    return 0.5f * std::sqrt((mx.x - mn.x) * (mx.x - mn.x) + (mx.y - mn.y) * (mx.y - mn.y));
}

// Where the next one goes: Distance out along the camera's flat forward from you (further for a big object, so it
// never lands on you), on the ground there. Heading in radians (GTA VI): facing you, plus Turn.
Vector3 spot(uint64_t key, float* headingRad, double now) {
    const Entity me = game::me();
    const Vector3 at = game::coords(me);
    const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    float fx = fwd.x, fy = fwd.y;
    const float l = std::sqrt(fx * fx + fy * fy);
    if (l < 0.05f) { const float h = game::heading(me); fx = -std::sin(h); fy = std::cos(h); }
    else fx /= l, fy /= l;
    const float d = std::max(float(g_dist), radiusOf(key) + 1.5f);
    Vector3 p = game::vec(at.x + fx * d, at.y + fy * d, at.z);
    if (now >= g_groundAt) {  // the ground there, 5 times a second
        g_groundAt = now + 0.2;
        float z = 0;
        g_groundOk = game::groundZ(game::vec(p.x, p.y, at.z + 4.f), &z) && std::fabs(z - at.z) < 10.f;
        if (g_groundOk) g_groundZ = z;
    }
    p.z = g_groundOk ? g_groundZ : at.z - 1.0f;
    *headingRad = std::atan2(fx, -fy) + float(g_heading) * kDeg;  // its front towards you
    g_viewHdg = std::atan2(-fx, fy);
    return p;
}

// Its centre for that ground point: the bottom of its box on the ground (half a metre up when loose and not set down).
Vector3 restOn(uint64_t key, Vector3 g) {
    engine::Vec3 mn{}, mx{};
    g.z += hitbox::bounds(key, &mn, &mx) ? -mn.z + 0.02f : 0.5f;
    if (!g_ground && !g_frozen) g.z += 0.5f;
    return g;
}

void notePreview() {
    if (!game::exists(g_prev)) { SetEnvironmentVariableA(kPrevVar, nullptr); return; }
    SetEnvironmentVariableA(kPrevVar, util::fmt("%llx:%llx:%llx", (unsigned long long)g_prev.a, (unsigned long long)g_prev.b,
                                                (unsigned long long)g_prevKey).c_str());
}

void dropPreview() {
    if (game::exists(g_prev)) game::deleteEntity(g_prev);
    g_prev = Object{};
    g_prevKey = 0;
    notePreview();
}

// Made real where it stands: solid, frozen or loose as the options say, not see-through.
void finish(Object& o, uint64_t key, const std::string& name, bool fromPreview) {
    const bool frozen = g_frozen, ground = g_ground, coll = g_collision;
    if (fromPreview) ENTITY::RESET_ENTITY_ALPHA(o);
    if (ground && !g_adj.any()) OBJECT::PLACE_OBJECT_ON_GROUND_PROPERLY(o, FALSE, FALSE);  // moved or tipped by hand: left so
    ENTITY::SET_ENTITY_COLLISION(o, coll ? TRUE : FALSE, coll ? TRUE : FALSE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(o, frozen ? TRUE : FALSE);
    ENTITY::SET_ENTITY_LOD_DIST(o, 500);
    if (g_despawnPrev && game::exists(g_last)) game::deleteEntity(g_last);
    prune();
    g_spawned.push_back(o);
    g_last = o;
    g_lastKey = key;
    g_lastAt = util::now();
    const Vector3 got = game::coords(o);
    util::log("objects: spawned %s (%s) at (%.1f, %.1f, %.1f)%s", name.c_str(), keyText(key).c_str(), got.x, got.y, got.z,
              fromPreview ? " where its preview stood" : "");
    util::notify("Spawned %s", name.c_str());
}

void spawn(uint64_t key, const std::string& name) {
    if (!key) return util::notify("No object model to spawn");
    if (!game::exists(game::me())) return;
    if (game::exists(g_prev) && g_prevKey == key) {  // the preview becomes the object, exactly where it stands
        Object o = g_prev;
        g_prev = Object{};
        g_prevKey = 0;
        notePreview();
        g_holdAt = game::coords(o);
        g_hold = true;
        finish(o, key, name, true);
        return;
    }
    float hdg = 0;
    const Vector3 p = spot(key, &hdg, 0);
    const float view = g_viewHdg;
    place::Adjust adj = g_adj;
    adj.turn = 0;  // the Turn row is already in hdg
    jobs::post(("Spawning " + name).c_str(), [key, name, p, hdg, view, adj] {
        if (!game::loadModel(key, 4000)) {
            util::log("objects: model %s didn't load", keyText(key).c_str());
            return util::notify("%s didn't load: not an object model this game can make", name.c_str());
        }
        const Vector3 at = restOn(key, p);
        Object o;
        const bool ok = spawnObject(key, at, &o) && game::exists(o);
        game::releaseModel(key);
        if (!ok) {
            util::log("objects: spawnObject %s failed", keyText(key).c_str());
            return util::notify("The game wouldn't make %s", name.c_str());
        }
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(o, TRUE, TRUE);
        place::pose(o, place::moved(at, view, adj), hdg, adj);
        finish(o, key, name, false);
    });
}

void makePreview(uint64_t key) {
    g_prevJob = true;
    jobs::post("Object preview", [key] {
        struct Done { ~Done() { g_prevJob = false; } } done;
        if (g_want != key) return;
        if (!game::loadModel(key, 4000)) { g_prevFailed = key; return; }
        if (g_want != key || !game::exists(game::me())) { game::releaseModel(key); return; }
        float hdg = 0;
        const Vector3 at = restOn(key, spot(key, &hdg, util::now()));
        Object o;
        const bool ok = spawnObject(key, at, &o) && game::exists(o);
        game::releaseModel(key);
        if (!ok) { g_prevFailed = key; return; }
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(o, TRUE, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(o, TRUE);
        ENTITY::SET_ENTITY_COLLISION(o, FALSE, FALSE, FALSE);
        ENTITY::SET_ENTITY_ALPHA(o, 185, FALSE);
        ENTITY::SET_ENTITY_HEADING(o, hdg);  // posed properly on the next frame
        if (g_want != key || game::exists(g_prev)) {  // the highlight moved on while it was made
            game::deleteEntity(o);
            return;
        }
        g_prev = o;
        g_prevKey = key;
        notePreview();
    });
}

bool onSpawnList() {
    if (!g_preview || !ui::isOpen()) return false;
    const int cur = ui::currentMenu();
    return cur == g_mainMenu || cur == g_foundMenu || cur == g_favMenu || cur == g_presetMenu ||
           std::find(g_propCategoryMenus.begin(), g_propCategoryMenus.end(), cur) != g_propCategoryMenus.end();
}

void tickPreview(double now) {
    uint64_t want = 0;
    const ui::Item* it = onSpawnList() ? ui::currentItem() : nullptr;
    if (it && it->tag) want = it->tag;
    const bool placing = g_preview && ui::isOpen() && ui::currentMenu() == g_placeMenu;
    static uint64_t picked = 0;  // the last one highlighted in a list: what Position & Rotation places
    static std::string pickedName;
    if (it && it->tag) picked = it->tag, pickedName = it->label;
    if (placing) want = picked, it = nullptr;  // adjusting it: the one you had highlighted stays up
    if (want != g_want) {
        g_want = want;
        g_wantSince = now;
        g_wantName = it ? it->label : placing ? pickedName : std::string();
        g_hold = false;
    }
    if (game::exists(g_prev) && g_prevKey != g_want) dropPreview();
    if (!game::exists(g_prev)) g_prev = Object{};
    float hdg = 0;
    const Vector3 g = spot(g_want ? g_want : g_prevKey, &hdg, now);
    if (g_hold && game::dist(g, g_holdAt) > radiusOf(g_want) + 1.0f) g_hold = false;  // looked away from the one just placed
    if (g_want && !g_hold && !g_prev.valid() && !g_prevJob && g_want != g_prevFailed && now - g_wantSince > 0.22 && !jobs::busy())
        makePreview(g_want);
    if (!game::exists(g_prev)) return;
    place::Adjust adj = g_adj;
    adj.turn = 0;
    place::pose(g_prev, place::moved(restOn(g_prevKey, g), g_viewHdg, adj), hdg, adj);
}

// A copy of Riptide unloaded by Insert left its preview standing: removed.
void recoverPreview() {
    static bool done = false;
    if (done) return;
    done = true;
    char buf[96] = {};
    if (!GetEnvironmentVariableA(kPrevVar, buf, sizeof buf)) return;
    unsigned long long a = 0, b = 0, k = 0;
    SetEnvironmentVariableA(kPrevVar, nullptr);
    if (sscanf(buf, "%llx:%llx:%llx", &a, &b, &k) != 3) return;
    Entity e;
    e.a = a;
    e.b = b;
    if (game::exists(e) && ENTITY::IS_ENTITY_AN_OBJECT(e) && game::modelOf(e) == k) {
        game::deleteEntity(e);
        util::log("objects: removed the preview a reloaded copy left");
    }
}

// One synchronous ray from the camera; the object it hit.
bool rayObject(Vector3 from, Vector3 to, Entity* out, float* hitDist) {
    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, game::me(), 7);
    alignas(16) uint64_t hit[2] = {}, endc[2] = {}, norm[2] = {}, ent[2] = {};
    const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, endc, norm, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    Entity e;
    e.a = ent[0];
    e.b = ent[1];
    if (!e.valid() || !game::exists(e) || !ENTITY::IS_ENTITY_AN_OBJECT(e)) return false;
    *out = e;
    if (hitDist) {
        Vector3 at;
        memcpy(&at, endc, sizeof(Vector3));
        *hitDist = game::dist(at, from);
    }
    return true;
}

void scan() {
    if (g_scanning) return util::notify("Already scanning");
    g_scanning = true;
    jobs::post("Scanning objects", [] {
        const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
        const float range = 80.f;
        std::map<uint64_t, Found> seen;
        int rays = 0;
        for (int el = -45; el <= 15; el += 4)
            for (int az = 0; az < 360; az += 4) {
                const float e = float(el) * kDeg, z = float(az) * kDeg;
                const Vector3 to = game::vec(c.x + std::cos(z) * std::cos(e) * range, c.y + std::sin(z) * std::cos(e) * range,
                                             c.z + std::sin(e) * range);
                if (++rays % 40 == 0) WAIT(0);
                Entity en;
                float d = 0;
                if (!rayObject(c, to, &en, &d) || en == g_prev) continue;
                const uint64_t m = game::modelOf(en);
                if (!m) continue;
                auto it = seen.find(m);
                if (it == seen.end()) seen[m] = {m, 1, d};
                else { ++it->second.hits; it->second.dist = std::min(it->second.dist, d); }
            }
        std::vector<Found> v;
        for (auto& [k, f] : seen) v.push_back(f);
        std::sort(v.begin(), v.end(), [](const Found& a, const Found& b) { return a.dist < b.dist; });
        g_found = v;
        g_scanning = false;
        util::log("objects: scan %d rays, %d object models", rays, int(v.size()));
        util::notify(v.empty() ? "No objects found around you" : "Found %d object models: Nearby Objects lists them", int(v.size()));
        if (ui::currentMenu() == g_foundMenu) ui::refresh();
    });
}

void addFoundRows(ui::Menu& m) {
    for (const Found& f : g_found) {
        const uint64_t k = f.key;
        const std::string nm = "Object " + keyText(k).substr(2, 8);
        m.action(nm, util::fmt("Spawn this object in front of you. Key %s, %s, nearest %.0f m away.", keyText(k).c_str(),
                               sizeText(k).c_str(), f.dist),
                 [k, nm] { spawn(k, nm); })
            .val([f] { return util::fmt("%.0f m", f.dist); })
            .tag(k);
    }
}

// While you aim: the object model in the middle of the screen is remembered (10 probes a second).
void trackAim(double now) {
    if (now < g_nextAimProbe) return;
    g_nextAimProbe = now + 0.1;
    const bool aiming = PLAYER::IS_PLAYER_FREE_AIMING(game::player()) || CAM::IS_AIM_CAM_ACTIVE() || freecam::active();
    if (!aiming) return;
    Entity e = game::aimedEntity();
    if (!(e.valid() && game::exists(e) && ENTITY::IS_ENTITY_AN_OBJECT(e))) {
        const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
        const Vector3 dir = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        if (!rayObject(c, game::vec(c.x + dir.x * 250.f, c.y + dir.y * 250.f, c.z + dir.z * 250.f), &e, nullptr)) return;
    }
    if (e == g_prev) return;
    const uint64_t k = game::modelOf(e);
    if (!k) return;
    if (k != g_aimKey) util::log("objects: aimed at object %s", keyText(k).c_str());
    g_aimKey = k;
    g_aimSeen = now;
}

}  // namespace

void tick(double now) {
    if (!game::exists(game::me())) return;
    recoverPreview();
    trackAim(now);
    tickPreview(now);
}

void draw() {
    if (ui::hidden()) return;
    if (g_highlight && game::exists(g_last) && util::now() - g_lastAt < 4.0) hitbox::drawEntity(toHandle(g_last), 0xF0C040FF, 0, 2.f);
    if (!game::exists(g_prev)) return;
    hitbox::drawEntity(toHandle(g_prev), 0x3EE0F0FF, 0, 2.f);
    // Its footprint on the ground, and name and size over it.
    engine::Vec3 mn{}, mx{};
    const bool sized = hitbox::bounds(g_prevKey, &mn, &mx);
    if (!sized) { mn = engine::Vec3{-0.5f, -0.5f, -0.5f}; mx = engine::Vec3{0.5f, 0.5f, 0.5f}; }
    const float pad = 0.25f;
    const float xs[4] = {mn.x - pad, mx.x + pad, mx.x + pad, mn.x - pad}, ys[4] = {mn.y - pad, mn.y - pad, mx.y + pad, mx.y + pad};
    Vector3 c[4];
    for (int i = 0; i < 4; ++i) c[i] = game::offset(g_prev, xs[i], ys[i], mn.z + 0.05f);
    for (int i = 0; i < 4; ++i) {
        const Vector3 a = c[i], b = c[(i + 1) % 4];
        hitbox::drawLine3(engine::Vec3{a.x, a.y, a.z}, engine::Vec3{b.x, b.y, b.z}, 0x3EE0F0B0, 2.f);
    }
    const Vector3 top = game::offset(g_prev, 0.f, 0.f, mx.z + 0.3f);
    float x, y;
    if (!hitbox::projectPoint(engine::Vec3{top.x, top.y, top.z}, &x, &y)) return;
    const std::string name = g_wantName.empty() ? "Object " + keyText(g_prevKey).substr(2, 8) : g_wantName;
    const std::string sub = (sized ? sizeText(g_prevKey) + "  |  " : std::string()) + (g_frozen ? "select to place it here" : "select to drop it here");
    ui::text(name, x + ui::PX(1), y + ui::PY(1), 0.016f, 0x000000C0, 1);
    ui::text(name, x, y, 0.016f, 0xFFFFFFFF, 1);
    ui::text(sub, x + ui::PX(1), y + ui::PY(19), 0.0115f, 0x000000C0, 1);
    ui::text(sub, x, y + ui::PY(18), 0.0115f, 0x9FE8F0FF, 1);
}

void reset() {
    g_want = 0;
    g_hold = false;
    dropPreview();
    g_found.clear();
}

void labState() {
    prune();
    if (game::exists(g_prev)) {
        const Vector3 p = game::coords(g_prev);
        util::log("lab: objects preview %s at (%.1f, %.1f, %.1f), %.1f m from you", keyText(g_prevKey).c_str(), p.x, p.y, p.z,
                  game::dist(p, game::coords(game::me())));
    } else {
        util::log("lab: objects no preview (want %s, job %d, failed %s)", g_want ? keyText(g_want).c_str() : "none", int(g_prevJob),
                  g_prevFailed ? keyText(g_prevFailed).c_str() : "none");
    }
    util::log("lab: objects spawned %d, last %s, aimed %s, found %d, favs %d", int(g_spawned.size()),
              game::exists(g_last) ? keyText(g_lastKey).c_str() : "none", g_aimKey ? keyText(g_aimKey).c_str() : "none",
              int(g_found.size()), int(g_favs.size()));
}

void labSpawn(uint64_t key) { spawn(key, "Object " + keyText(key).substr(2, 8)); }
void labScan() { scan(); }

int buildMenu() {
    loadFavs();
    loadPropCatalog();
    const int id = ui::create("Object Spawner", "object_spawner");
    g_mainMenu = id;
    g_foundMenu = ui::create("Nearby Objects", "object_nearby");
    g_favMenu = ui::create("Saved Objects", "object_saved");
    g_removeMenu = ui::create("Remove Saved Objects", "object_saved_remove");
    const int presetM = ui::create("Rocks & Stones", "object_presets");
    g_presetMenu = presetM;
    g_propMenu = ui::create("Prop Library", "object_prop_library");
    g_propCategoryMenus.clear();
    for (const std::string& category : g_propCategories) g_propCategoryMenus.push_back(ui::create(category.c_str(), "object_prop_category"));
    const int optsM = ui::create("Object Options", "object_options");
    g_placeMenu = ui::create("Position & Rotation", "object_place");
    ui::get(g_placeMenu).rebuild = [](ui::Menu& m) {
        m.info("Placing", "The last object you highlighted stays up while you adjust it here: go back to the list and select it to "
               "put it there.", [] { return g_wantName.empty() ? std::string("highlight one in a list first") : g_wantName; });
        place::addRows(m, &g_adj, place::kMove | place::kTilt | place::kFlip, "object");
    };

    ui::get(optsM)
        .toggle("Live Preview", &g_preview, "The highlighted object stands see-through where it will go, with its box and "
                "footprint; look around to move it. Selecting the row puts the real one there.", [] { if (!g_preview) dropPreview(); })
        .integer("Distance", &g_dist, 2, 30, 1, "%d m", "How far out where you look objects are put (big ones go further, so "
                 "they never land on you).")
        .toggle("Frozen", &g_frozen, "On: it stays exactly where it's put, even when hit. Off: it's a real loose object that "
                "falls, rolls and can be pushed or shot about.")
        .toggle("On The Ground", &g_ground, "Its bottom set on the ground under that spot (off: it starts half a metre up).")
        .toggle("Solid", &g_collision, "Off: you and cars pass through it.")
        .integer("Turn", &g_heading, 0, 345, 15, "%d deg", "Turned this far from facing you (the preview shows it). Also turns the last one you spawned.", [] {
            if (!game::exists(g_last)) return;
            const Vector3 me = game::coords(game::me()), o = game::coords(g_last);
            ENTITY::SET_ENTITY_HEADING(g_last, std::atan2(o.x - me.x, -(o.y - me.y)) + float(g_heading) * kDeg);
        })
        .link("Position & Rotation", g_placeMenu, "Move it left, right, up, down, nearer or further, tilt, roll or flip it over. "
              "The preview shows it.")
        .toggle("Despawn Previous", &g_despawnPrev, "The last object this spawner made is removed when you spawn the next one.")
        .toggle("Show Its Hitbox", &g_highlight, "The new object's box is drawn for 4 seconds so you can find it.");

    ui::get(id).rebuild = [optsM, presetM](ui::Menu& m) {
        m.action("Spawn Last Aimed Object", "Aim at any object in the world (a gun, the aim button, or the Free Cam), then come here: "
                 "a copy of it is put in front of you.", [] {
             if (!g_aimKey) return util::notify("Aim at an object first (it's remembered)");
             spawn(g_aimKey, "Object " + keyText(g_aimKey).substr(2, 8));
         })
            .val([] { return g_aimKey ? keyText(g_aimKey).substr(2, 8) : std::string("(aim at one)"); });
        if (g_aimKey) m.tag(g_aimKey);
        m.link("Nearby Objects", g_foundMenu, "Every object model around you: scan, then spawn any of them.")
            .val([] { return g_scanning ? std::string("scanning") : g_found.empty() ? std::string() : util::fmt("%d", int(g_found.size())); });
        m.link("Saved Objects", g_favMenu, "Objects you saved, with your names for them.")
            .val([] { return g_favs.empty() ? std::string() : util::fmt("%d", int(g_favs.size())); });
        m.link("Rocks & Stones", presetM, "The boulders and stones the meteor showers use.");
        m.link("Prop Library", g_propMenu, "Browse the IMZ Map Editor catalogue of 15,000+ props by category; each entry spawns through Riptide's safe object spawner.")
            .val([] { return g_props.empty() ? std::string("props.txt not installed") : util::fmt("%d models", int(g_props.size())); });
        m.action("Spawn by Key or Name...", "Type a 64-bit model key (0x... as the Aim Inspector shows it) or a model name.", [] {
            ui::textInput("Object key (0x...) or model name:", "", [](const std::string& typed) {
                uint64_t k = 0;
                if (!parseKey(typed, &k)) return util::notify("Not a key or name: \"%s\"", typed.c_str());
                spawn(k, util::trim(typed));
            });
        });
        m.link("Object Options", optsM, "Distance, frozen or loose, on the ground, solid, turn, despawn previous.")
            .val([] { return util::fmt("%d m, %s", g_dist, g_frozen ? "frozen" : "loose"); });
        m.action("Save Last Spawned...", "Add the last object you spawned to Saved Objects, with a name you type.", [] {
            prune();
            if (!g_lastKey) return util::notify("Spawn an object first");
            const uint64_t k = g_lastKey;
            if (isFav(k)) return util::notify("It's already in Saved Objects");
            ui::textInput("Name for this object:", "Object " + keyText(k).substr(2, 8), [k](const std::string& typed) {
                const std::string nm = util::trim(typed);
                addFav(k, nm.empty() ? keyText(k) : nm);
            });
        });
        m.action("Delete Last Spawned", "Remove the last object this spawner made.", [] {
             prune();
             if (!game::exists(g_last)) return util::notify("Nothing to delete");
             Object o = g_last;
             g_spawned.erase(std::remove(g_spawned.begin(), g_spawned.end(), o), g_spawned.end());
             game::deleteEntity(o);
             g_last = g_spawned.empty() ? Object{} : g_spawned.back();
             util::notify("Deleted the last object");
         })
            .action("Delete All Spawned", "Remove every object this spawner made that is still in the world.", [] {
                prune();
                const int n = int(g_spawned.size());
                for (Object o : g_spawned) game::deleteEntity(o);
                g_spawned.clear();
                g_last = Object{};
                if (n == 1) util::notify("Deleted 1 object");
                else util::notify(n ? "Deleted %d objects" : "No spawned objects to delete", n);
            })
            .val([] { return g_spawned.empty() ? std::string() : util::fmt("%d", int(g_spawned.size())); });
    };

    ui::get(g_propMenu).rebuild = [](ui::Menu& m) {
        if (g_propCategories.empty()) {
            m.info("Prop catalogue unavailable", "Install the supplied IMZ props.txt as mods\\Riptide\\props.txt.");
            return;
        }
        m.info("IMZ Map Editor models", "Search categories below. Models are loaded only when selected, so the menu doesn't pre-stream all props.",
               [] { return util::fmt("%d props", int(g_props.size())); });
        for (size_t i = 0; i < g_propCategories.size(); ++i) {
            const std::string category = g_propCategories[i];
            int count = int(std::count_if(g_props.begin(), g_props.end(), [&](const Prop& p) { return p.category == category; }));
            m.link(category, g_propCategoryMenus[i], "Browse this prop category.").val([count] { return util::fmt("%d", count); });
        }
    };
    for (size_t ci = 0; ci < g_propCategories.size(); ++ci) {
        const std::string category = g_propCategories[ci];
        const int menuId = g_propCategoryMenus[ci];
        ui::get(menuId).rebuild = [category, menuId](ui::Menu& m) {
            const std::string filter = util::lower(m.filter);
            m.action("Search in " + category, "Filter this category by prop name.", [menuId] {
                ui::textInput("Search props:", ui::get(menuId).filter, [menuId](const std::string& s) {
                    ui::get(menuId).filter = s;
                    ui::refresh();
                });
            });
            if (!m.filter.empty()) m.action("Clear Search", "Show the whole category.", [menuId] { ui::get(menuId).filter.clear(); ui::refresh(); });
            for (const Prop& p : g_props) {
                if (p.category != category || (!filter.empty() && util::lower(p.name).find(filter) == std::string::npos)) continue;
                const std::string name = models::prettyName(p.name);
                const uint64_t key = p.key;
                m.action(name, util::fmt("Spawn prop model %s (0x%016llX). The game will validate it when selected.", p.name.c_str(),
                                         (unsigned long long)key), [key, name] { spawn(key, name); }).tag(key);
            }
        };
    }

    ui::get(g_foundMenu).rebuild = [](ui::Menu& m) {
        m.action("Scan Around Me", "Rays all round the camera, up to 80 m: every object model they hit is listed, nearest first.", [] { scan(); })
            .val([] { return g_scanning ? std::string("scanning...") : std::string(); });
        if (g_found.empty()) {
            m.info("Nothing Scanned Yet", "Press Scan Around Me where there are objects (props, rocks, signs, furniture...).");
            return;
        }
        addFoundRows(m);
    };

    ui::get(g_favMenu).rebuild = [](ui::Menu& m) {
        for (const Fav& f : g_favs) {
            const Fav c = f;
            m.action(c.name, util::fmt("Spawn it in front of you. Key %s, %s.", keyText(c.key).c_str(), sizeText(c.key).c_str()),
                     [c] { spawn(c.key, c.name); })
                .tag(c.key);
        }
        if (g_favs.empty()) m.info("None Saved Yet", "Spawn an object, then Save Last Spawned on the Object Spawner page.");
        else m.link("Remove Saved Objects", g_removeMenu, "Take objects off this list.");
    };
    ui::get(g_removeMenu).rebuild = [](ui::Menu& m) {
        for (size_t i = 0; i < g_favs.size(); ++i) {
            const uint64_t k = g_favs[i].key;
            m.action("Remove " + g_favs[i].name, "Take it off Saved Objects (spawned copies stay).", [k] {
                g_favs.erase(std::remove_if(g_favs.begin(), g_favs.end(), [k](const Fav& f) { return f.key == k; }), g_favs.end());
                saveFavs();
                util::notify("Removed");
                ui::refresh();
            });
        }
        if (g_favs.empty()) m.info("None Saved", "Nothing to remove.");
    };

    for (const Preset& p : kPresets) {
        const Preset c = p;
        ui::get(presetM).action(c.name, util::fmt("Spawn it in front of you. Key %s.", keyText(c.key).c_str()), [c] { spawn(c.key, c.name); }).tag(c.key);
    }
    return id;
}

const persist::Reg kPrefs([] {
    persist::addInt("obj_dist", &g_dist, 2, 30);
    persist::addBool("obj_frozen", &g_frozen);
    persist::addBool("obj_ground", &g_ground);
    persist::addBool("obj_solid", &g_collision);
    persist::addInt("obj_turn", &g_heading, 0, 345);
    persist::addBool("obj_despawn_prev", &g_despawnPrev);
    persist::addBool("obj_highlight", &g_highlight);
    persist::addBool("obj_preview", &g_preview);
});

std::vector<Shelf> catalog() {
    // Saved objects first (Builder opens on them), then the rocks, then the last scan.
    std::vector<Shelf> out;
    if (!g_favs.empty()) {
        Shelf fav{"Saved Objects", {}};
        for (const Fav& f : g_favs) fav.items.push_back({f.name, f.key});
        out.push_back(fav);
    }
    Shelf pre{"Rocks & Stones", {}};
    for (const Preset& p : kPresets) pre.items.push_back({p.name, p.key});
    out.push_back(pre);
    if (!g_found.empty()) {
        Shelf scan{"Nearby Objects (from the last scan)", {}};
        for (const Found& f : g_found) scan.items.push_back({util::fmt("%s  (%.0f m)", keyText(f.key).c_str(), f.dist), f.key});
        out.push_back(scan);
    }
    return out;
}

}  // namespace objects
