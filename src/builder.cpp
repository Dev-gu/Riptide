// Riptide - Builder Mode: a free cam placer in the spirit of the old map editors. You fly the Free Cam, a see-through
// ghost of the chosen object, vehicle or ped sits where the crosshair points, and one button puts it there. Move & Edit
// picks up what's already in the world (whatever the crosshair is on shows its hitbox) and drops it somewhere else.
//
// Input: while Builder is on and the menu is closed, the keyboard and the pad's d-pad / A / B are kept from the game
// (blockGameInput) and the player can't fire, so every key does only what Builder says. Keyboard keys and pad buttons
// are Builder's own, each one rebindable in Builder Mode > Controls. The mouse and the right stick still turn the
// camera (the Free Cam follows the gameplay camera), and the crosshair in the middle of the screen is the pointer.
#include "kerosene.h"
#include "persist.h"
#include "place.h"
#include "scenes.h"

#include <unordered_map>

namespace builder {
namespace {

enum Mode { kObjects, kVehicles, kPeds, kEdit, kModeCount };
const char* const kModeName[kModeCount] = {"OBJECTS", "VEHICLES", "PEDS", "MOVE & EDIT"};

// ---- controls -------------------------------------------------------------------------------------------------
enum Act {
    aPlace, aDelete, aMode, aNext, aPrev, aNextShelf, aPrevShelf, aTurnL, aTurnR, aRaise, aLower, aTiltF, aTiltB,
    aRollL, aRollR, aFlip, aReset, aCopy, aUndo, aSnap, aLibrary, aStar, aFreeze, aGround, aExit, aCount
};
struct Bind {
    const char* label;
    const char* ini;
    int defKey, defPad;
    const char* desc;
};
const Bind kBinds[aCount] = {
    {"Place / Pick Up / Drop", "place", VK_LBUTTON, VK_GAMEPAD_A, "Puts the ghost where it stands. In Move & Edit: picks up what the crosshair is on, and drops it again."},
    {"Delete", "delete", VK_DELETE, VK_GAMEPAD_B, "Deletes what you're holding, or what the crosshair is on (never you or your car)."},
    {"Next Mode", "mode", VK_TAB, VK_GAMEPAD_Y, "Objects, Vehicles, Peds, Move & Edit."},
    {"Next Item", "next", VK_OEM_6, VK_GAMEPAD_RIGHT_SHOULDER, "The next model on this shelf."},
    {"Previous Item", "prev", VK_OEM_4, VK_GAMEPAD_LEFT_SHOULDER, "The model before it."},
    {"Next Shelf", "next_shelf", VK_OEM_PERIOD, 0, "The next category (Super, Sports, Muscle...)."},
    {"Previous Shelf", "prev_shelf", VK_OEM_COMMA, 0, "The category before it."},
    {"Turn Left", "turn_l", 'Q', VK_GAMEPAD_DPAD_LEFT, "Hold to turn it round (hold Alt for fine turns, Shift for fast)."},
    {"Turn Right", "turn_r", 'E', VK_GAMEPAD_DPAD_RIGHT, "Hold to turn it the other way."},
    {"Raise", "raise", 'R', VK_GAMEPAD_DPAD_UP, "Lift it off the surface."},
    {"Lower", "lower", 'F', VK_GAMEPAD_DPAD_DOWN, "Sink it down."},
    {"Tilt Forward", "tilt_f", 'T', 0, "Tip it forward."},
    {"Tilt Back", "tilt_b", 'G', 0, "Tip it back."},
    {"Roll Left", "roll_l", 'Z', 0, "Roll it onto its left side."},
    {"Roll Right", "roll_r", 'X', 0, "Roll it onto its right side."},
    {"Flip Upside Down", "flip", 'V', VK_GAMEPAD_X, "Turn it over, and back again."},
    {"Reset Rotation & Height", "reset", VK_BACK, VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON, "Upright, facing north, on the surface."},
    {"Copy What You Point At", "copy", 'C', 0, "Takes the model and the turn of what the crosshair is on, ready to place more of it."},
    {"Undo", "undo", 'U', 0, "Takes back the last thing you placed or moved (while holding: puts it back where it was)."},
    {"Snap to Surfaces", "snap", 'N', 0, "On: things sit on the surface you point at. Off: they float in front of the camera."},
    {"Open Library", "library", 'B', VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON, "Every vehicle, ped, animal and object, your favorites and your scenes, without leaving Builder Mode."},
    {"Favorite This One", "star", 'H', 0, "Adds what you're holding to your favorites, or takes it off."},
    {"Freeze / Unfreeze", "freeze", 'J', 0, "Holds what the crosshair is on (else the last thing you placed) exactly where it is, or lets it go again."},
    {"Put on the Ground", "ground", 'K', 0, "Sets what the crosshair is on (else the last thing you placed) upright on what's under it."},
    {"Exit Builder Mode", "exit", 0, VK_GAMEPAD_VIEW, "Leaves Builder Mode (the Builder Mode hotkey does too)."},
};
int g_key[aCount], g_pad[aCount];
bool g_was[aCount];
int g_labPress = -1;  // lab: an action pressed by script on the next frame

// ---- options (saved) ------------------------------------------------------------------------------------------
bool g_freezeObjects = true;  // placed objects stay exactly where they're put
bool g_pedsStill = true;      // placed peds stand where they're put
bool g_snap = true;
float g_floatDist = 8.f;
int g_turnSpeed = 90;         // degrees a second

// ---- state ----------------------------------------------------------------------------------------------------
bool g_on = false;
int g_mode = kObjects;
int g_shelf[3] = {0, 0, 0}, g_item[3] = {0, 0, 0};
float g_turn = 0, g_tilt = 0, g_roll = 0, g_raise = 0;  // degrees, metres

std::vector<objects::Shelf> g_cat[3];
std::vector<std::pair<std::string, uint64_t>> g_copies[3];
double g_catAt = 0;

Entity g_ghost;
uint64_t g_ghostKey = 0, g_want = 0, g_failed = 0;
bool g_ghostJob = false;
double g_wantSince = 0;
constexpr const char* kGhostVar = "RIPTIDE_BUILDER_GHOST";

Entity g_hover;              // what the crosshair is on (not the ghost, not you)
Vector3 g_aimAt, g_aimNormal;
bool g_aimHit = false;

Entity g_held;               // Move & Edit: what you carry
Vector3 g_heldFromPos, g_heldFromRot;
bool g_heldWasFrozen = false;

struct Undo {
    Entity e;
    bool placed;             // true: delete it; false: move it back
    Vector3 pos, rot;
};
std::vector<Undo> g_undo;
int g_placedCount = 0;

// What's yours in the world: placed here, loaded from a scene, or moved with Move & Edit. A scene is this list, saved.
struct Placed {
    Entity e;
    int mode;
    uint64_t key;
    std::string name;
    bool frozen, still;
    std::string scene;       // the scene it was loaded from ("" when placed by hand)
};
std::vector<Placed> g_placed;
std::vector<std::pair<int, std::pair<std::string, uint64_t>>> g_recent;  // mode, (name, key): newest first

// The Library's pages.
int g_menu = -1, g_libM = -1, g_shelvesM = -1, g_itemsM = -1, g_libFavM = -1, g_recentM = -1, g_libSearchM = -1, g_scenesM = -1, g_sceneM = -1;
int g_libMode = kObjects;
bool g_libAnimals = false;
std::string g_libShelf, g_sceneName;
std::unordered_map<uint64_t, int> g_rowMode;  // the open page's models: which mode each belongs to
int g_ghostMode = kObjects, g_wantMode = kObjects;
int g_loading = 0, g_loadTotal = 0;   // a scene going up: pieces done, and how many
int g_loadRun = 0;                    // changes to call a load off
std::string g_flash;         // a short line under the panel ("Placed Emerus")
double g_flashUntil = 0;

bool libraryPage();
void adopt(const Entity& e);
std::string nameFor(int mode, uint64_t key);

void flash(const std::string& s) {
    g_flash = s;
    g_flashUntil = util::now() + 2.0;
}

// ---- keys -------------------------------------------------------------------------------------------------------
bool gameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
bool isMouse(int vk) { return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2; }
bool vkDown(int vk) {
    if (vk <= 0 || vk >= 256) return false;
    if (isMouse(vk)) {
        // ViceHook passes mouse buttons on with the keys (larp's mouse never reaches GetAsyncKeyState); a quick click
        // that starts and ends between two frames still counts once.
        if (ui::keyDown(vk) || ui::keyPressed(vk)) return true;
        return gameFocused() && (GetAsyncKeyState(vk) & 0x8001);
    }
    return ui::keyDown(vk);
}
bool held(int a) { return vkDown(g_key[a]) || vkDown(g_pad[a]); }

std::string keyLabel(int vk) {
    if (!vk) return "-";
    const std::string n = ui::keyName(vk);
    if (!n.empty()) return n;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
    switch (vk) {
    case VK_LBUTTON: return "Left Click";
    case VK_RBUTTON: return "Right Click";
    case VK_MBUTTON: return "Middle Click";
    case VK_XBUTTON1: return "Mouse 4";
    case VK_XBUTTON2: return "Mouse 5";
    case VK_TAB: return "Tab";
    case VK_BACK: return "Backspace";
    case VK_RETURN: return "Enter";
    case VK_SPACE: return "Space";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return "Shift";
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return "Ctrl";
    case VK_MENU: case VK_LMENU: case VK_RMENU: return "Alt";
    case VK_LEFT: return "Left";
    case VK_RIGHT: return "Right";
    case VK_UP: return "Up";
    case VK_DOWN: return "Down";
    case VK_INSERT: return "Insert";
    case VK_OEM_4: return "[";
    case VK_OEM_6: return "]";
    case VK_OEM_1: return ";";
    case VK_OEM_7: return "'";
    case VK_OEM_COMMA: return ",";
    case VK_OEM_PERIOD: return ".";
    case VK_OEM_2: return "/";
    case VK_OEM_5: return "\\";
    case VK_OEM_MINUS: return "-";
    case VK_OEM_PLUS: return "=";
    case VK_OEM_3: return "`";
    case VK_CAPITAL: return "Caps Lock";
    case VK_GAMEPAD_A: return "A";
    case VK_GAMEPAD_B: return "B";
    case VK_GAMEPAD_X: return "X";
    case VK_GAMEPAD_Y: return "Y";
    case VK_GAMEPAD_LEFT_SHOULDER: return "LB";
    case VK_GAMEPAD_RIGHT_SHOULDER: return "RB";
    case VK_GAMEPAD_LEFT_TRIGGER: return "LT";
    case VK_GAMEPAD_RIGHT_TRIGGER: return "RT";
    case VK_GAMEPAD_DPAD_UP: return "D-pad Up";
    case VK_GAMEPAD_DPAD_DOWN: return "D-pad Down";
    case VK_GAMEPAD_DPAD_LEFT: return "D-pad Left";
    case VK_GAMEPAD_DPAD_RIGHT: return "D-pad Right";
    case VK_GAMEPAD_MENU: return "Menu";
    case VK_GAMEPAD_VIEW: return "View";
    case VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON: return "L3";
    case VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON: return "R3";
    }
    return util::fmt("Key 0x%02X", vk);
}
std::string bindLabel(int a) {
    if (a == aExit && !ui::usingPad()) return ui::keyName(ui::hotkey(ui::Hotkey::Builder));
    const int k = ui::usingPad() ? g_pad[a] : g_key[a];
    return k ? keyLabel(k) : std::string();
}

// ---- catalog ----------------------------------------------------------------------------------------------------
constexpr const char* kFavShelf = "Favorites";
constexpr const char* kCopyShelf = "Copied";
constexpr const char* kAnimals = "Animals: ";

std::vector<objects::Shelf> modelShelves(models::Kind kind) {
    std::vector<objects::Shelf> out;
    const auto& list = models::list(kind);
    for (const models::Category& c : models::categories(kind)) {
        // Animals are listed by kind and habitat ("Animals/Mammals/Forest"): one shelf for each kind here.
        std::string name = c.name;
        const bool animal = kind == models::PEDS && models::isAnimalCategory(c.name);
        if (animal) {
            name = c.name.size() > 8 ? c.name.substr(8) : std::string("Other");
            name = kAnimals + name.substr(0, name.find('/'));
        }
        auto it = std::find_if(out.begin(), out.end(), [&](const objects::Shelf& s) { return s.name == name; });
        if (it == out.end()) out.push_back({name, {}}), it = out.end() - 1;
        for (int i : c.items) {
            if (i < 0 || i >= int(list.size()) || list[size_t(i)].state < 0) continue;
            const uint64_t key = list[size_t(i)].key;
            if (std::any_of(it->items.begin(), it->items.end(), [key](const auto& x) { return x.second == key; })) continue;
            it->items.push_back({models::prettyName(list[size_t(i)].name), key});
        }
        if (animal) std::sort(it->items.begin(), it->items.end());
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const objects::Shelf& s) { return s.items.empty(); }), out.end());
    return out;
}

// Points a mode at a model: on that shelf if it's there, else on the first shelf that has it.
bool pointAt(int mode, const std::string& shelf, uint64_t key) {
    const auto& cat = g_cat[mode];
    int at = -1, item = 0;
    for (size_t a = 0; a < cat.size(); ++a) {
        if (at >= 0 && cat[a].name != shelf) continue;
        for (size_t b = 0; b < cat[a].items.size(); ++b)
            if (cat[a].items[b].second == key) { at = int(a); item = int(b); break; }
        if (at == int(a) && cat[a].name == shelf) break;
    }
    if (at < 0) return false;
    g_shelf[mode] = at;
    g_item[mode] = item;
    return true;
}

// Built again only when something in it changed: a favorite, a scan, the model check. The props alone are 15,000 names.
void refreshCatalog(double now, bool force) {
    static int seenFavs = -1, seenScan = -1, seenChecked = -1;
    if (!force && now < g_catAt) return;
    g_catAt = now + 0.5;
    const int f = favs::rev(), o = objects::catalogRev(), c = int(models::validationDone());
    if (!force && f == seenFavs && o == seenScan && c == seenChecked) return;
    seenFavs = f, seenScan = o, seenChecked = c;
    for (int m = 0; m < 3; ++m) {
        std::string shelf;
        uint64_t key = 0;
        if (!g_cat[m].empty()) {
            shelf = g_cat[m][size_t(g_shelf[m])].name;
            key = g_cat[m][size_t(g_shelf[m])].items[size_t(g_item[m])].second;
        }
        g_cat[m] = m == kObjects ? objects::catalog() : modelShelves(m == kVehicles ? models::VEHICLES : models::PEDS);
        if (!favs::list(m).empty()) {
            objects::Shelf s{kFavShelf, {}};
            for (const favs::Fav& x : favs::list(m)) s.items.push_back({x.name, x.key});
            g_cat[m].insert(g_cat[m].begin(), s);
        }
        if (!g_copies[m].empty()) g_cat[m].insert(g_cat[m].begin(), objects::Shelf{kCopyShelf, g_copies[m]});
        g_cat[m].erase(std::remove_if(g_cat[m].begin(), g_cat[m].end(), [](const objects::Shelf& s) { return s.items.empty(); }), g_cat[m].end());
        if (!key || !pointAt(m, shelf, key)) g_shelf[m] = g_item[m] = 0;
    }
}

void addCopy(int mode, const std::string& name, uint64_t key) {
    auto& c = g_copies[mode];
    c.erase(std::remove_if(c.begin(), c.end(), [&](const auto& x) { return x.second == key; }), c.end());
    c.insert(c.begin(), {name, key});
    if (c.size() > 20) c.pop_back();
}

const std::pair<std::string, uint64_t>* current() {
    if (g_mode == kEdit) return nullptr;
    const auto& cat = g_cat[g_mode];
    if (cat.empty()) return nullptr;
    const auto& items = cat[size_t(g_shelf[g_mode])].items;
    if (items.empty()) return nullptr;
    return &items[size_t(g_item[g_mode])];
}

void stepItem(int dir) {
    auto& cat = g_cat[g_mode];
    if (g_mode == kEdit || cat.empty()) return;
    const int n = int(cat[size_t(g_shelf[g_mode])].items.size());
    g_item[g_mode] = (g_item[g_mode] + dir + n) % n;
}
void stepShelf(int dir) {
    auto& cat = g_cat[g_mode];
    if (g_mode == kEdit || cat.empty()) return;
    const int n = int(cat.size());
    g_shelf[g_mode] = (g_shelf[g_mode] + dir + n) % n;
    g_item[g_mode] = 0;
}

// ---- camera and aim ---------------------------------------------------------------------------------------------
void camRay(Vector3* from, Vector3* dir) {
    *from = CAM::GET_FINAL_RENDERED_CAM_COORD();
    *dir = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
}

bool pickable(const Entity& e) {
    if (!e.valid() || !game::exists(e)) return false;
    if (e == game::me() || e == g_ghost) return false;
    const Vehicle mine = game::vehicle();
    if (mine.valid() && e == mine) return false;
    return true;
}

void aim() {
    Vector3 from, dir;
    camRay(&from, &dir);
    const Vector3 to = game::vec(from.x + dir.x * 300.f, from.y + dir.y * 300.f, from.z + dir.z * 300.f);
    Entity hit;
    Vector3 at, n;
    g_aimHit = game::rayHit(from, to, 1 | 2 | 4 | 16, game::me(), &hit, &at, &n);
    g_aimAt = at;
    g_aimNormal = n;
    g_hover = (g_aimHit && pickable(hit) && hit != g_held) ? hit : Entity{};
}

// Where something with these bounds goes: on the surface under the crosshair, or floating in front of the camera.
Vector3 target(uint64_t key) {
    Vector3 from, dir;
    camRay(&from, &dir);
    Vector3 p;
    const bool flipped = std::fabs(g_roll) > 90.f && std::fabs(g_roll) < 270.f;
    if (g_snap && g_aimHit) {
        p = g_aimAt;
        engine::Vec3 mn{}, mx{};
        if (hitbox::bounds(key, &mn, &mx)) p.z += flipped ? mx.z : -mn.z;
        else p.z += 0.5f;
    } else {
        const float d = g_aimHit ? std::min(g_floatDist, game::dist(from, g_aimAt)) : g_floatDist;
        p = game::vec(from.x + dir.x * d, from.y + dir.y * d, from.z + dir.z * d);
    }
    p.z += g_raise;
    return p;
}

place::Adjust adjust() {
    place::Adjust a;
    a.turn = int(std::lround(g_turn));
    a.tilt = int(std::lround(g_tilt));
    a.roll = int(std::lround(g_roll));
    return a;
}

float wrapDeg(float a) {
    while (a > 180.f) a -= 360.f;
    while (a <= -180.f) a += 360.f;
    return a;
}

void readRotation(const Entity& e) {
    const Vector3 r = ENTITY::GET_ENTITY_ROTATION(e, 2);
    const float k = game::rotIsDegrees() ? 1.f : 57.2957795f;
    g_tilt = wrapDeg(r.x * k);
    g_roll = wrapDeg(r.y * k);
    g_turn = wrapDeg(r.z * k);
    g_raise = 0;
}

// ---- the ghost --------------------------------------------------------------------------------------------------
void dropGhost() {
    if (game::exists(g_ghost)) game::deleteEntity(g_ghost);
    g_ghost = Entity{};
    g_ghostKey = 0;
    place::notePreview(kGhostVar, g_ghost, 0);
}

// Waits for a model as long as it's still the one wanted (big ones take several seconds the first time).
bool waitModel(uint64_t key, double secs, const std::function<bool()>& wanted) {
    const double until = util::now() + secs;
    while (wanted()) {
        if (game::loadModel(key, 250)) return true;
        if (util::now() > until) return false;
    }
    return false;
}

void makeGhost(uint64_t key, int mode) {
    g_ghostJob = true;
    jobs::post("Builder ghost", [key, mode] {
        struct Done { ~Done() { g_ghostJob = false; } } done;
        if (g_want != key || !g_on) return;
        if (!waitModel(key, 9.0, [key] { return g_want == key && g_on; })) {
            if (g_want == key && g_on) g_failed = key;
            game::releaseModel(key);
            return;
        }
        if (g_want != key || !g_on) { game::releaseModel(key); return; }
        const Vector3 at = target(key);
        Entity e;
        bool ok = false;
        if (mode == kVehicles) {
            Vehicle v;
            ok = game::modelIsVehicle(key) && game::createVehicle(key, at, 0.f, &v);
            e = v;
        } else if (mode == kPeds) {
            Ped p;
            ok = game::modelIsPed(key) && game::createPed(key, at, 0.f, &p);
            e = p;
        } else {
            Object o;
            ok = spawnObject(key, at, &o) && game::exists(o);
            e = o;
        }
        game::releaseModel(key);
        if (!ok || !game::exists(e)) { g_failed = key; return; }
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
        ENTITY::SET_ENTITY_COLLISION(e, FALSE, FALSE, FALSE);
        ENTITY::SET_ENTITY_INVINCIBLE(e, TRUE);
        ENTITY::SET_ENTITY_ALPHA(e, 170, FALSE);
        if (mode == kVehicles) {
            VEHICLE::SET_VEHICLE_DOORS_LOCKED(e, 2);
            VEHICLE::SET_VEHICLE_ENGINE_ON(e, FALSE, TRUE, TRUE);
        } else if (mode == kPeds) {
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
            PED::SET_PED_CAN_RAGDOLL(e, FALSE);
        }
        if (g_want != key || !g_on || game::exists(g_ghost)) { game::deleteEntity(e); return; }
        g_ghost = e;
        g_ghostKey = key;
        g_ghostMode = mode;
        place::notePreview(kGhostVar, g_ghost, key);
    });
}

bool libraryPage() {
    const int cur = ui::currentMenu();
    return cur == g_itemsM || cur == g_libFavM || cur == g_recentM || cur == g_libSearchM;
}

void tickGhost(double now) {
    const auto* it = current();
    uint64_t want = (it && !g_held.valid()) ? it->second : 0;
    int mode = g_mode;
    // In the Library, the highlighted row stands at the crosshair before you pick it.
    if (ui::isOpen() && !g_held.valid() && libraryPage()) {
        const ui::Item* row = ui::currentItem();
        const auto m = row && row->tag ? g_rowMode.find(row->tag) : g_rowMode.end();
        if (m != g_rowMode.end()) want = row->tag, mode = m->second;
    }
    if (want != g_want) {
        g_want = want;
        g_wantMode = mode;
        g_wantSince = now;
        if (want != g_failed) g_failed = 0;
    }
    if (game::exists(g_ghost) && g_ghostKey != g_want) dropGhost();
    if (!game::exists(g_ghost)) g_ghost = Entity{};
    if (g_want && !g_ghost.valid() && !g_ghostJob && g_want != g_failed && now - g_wantSince > 0.2 && !jobs::busy())
        makeGhost(g_want, g_wantMode);
    if (game::exists(g_ghost)) place::pose(g_ghost, target(g_ghostKey), 0.f, adjust());
}

// ---- actions ----------------------------------------------------------------------------------------------------
void placeGhost() {
    if (!game::exists(g_ghost)) {
        if (g_want && g_want == g_failed) flash("The game wouldn't make that one: pick another");
        else if (g_want) flash("Still loading: press it again in a moment");
        return;
    }
    Entity e = g_ghost;
    const uint64_t key = g_ghostKey;
    const int mode = g_ghostMode;
    g_ghost = Entity{};
    g_ghostKey = 0;
    place::notePreview(kGhostVar, g_ghost, 0);
    ENTITY::RESET_ENTITY_ALPHA(e);
    ENTITY::SET_ENTITY_COLLISION(e, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(e, FALSE);
    if (mode == kObjects) {
        ENTITY::FREEZE_ENTITY_POSITION(e, g_freezeObjects ? TRUE : FALSE);
    } else if (mode == kVehicles) {
        ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
        VEHICLE::SET_VEHICLE_DOORS_LOCKED(e, 1);
        vehicles::claim(e);
        if (!g_tilt && !g_roll && !g_raise) VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(e, FALSE, 0, FALSE);
    } else {
        PED::SET_PED_CAN_RAGDOLL(e, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
        if (g_pedsStill) {
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
            TASK::TASK_STAND_STILL(e, -1);
        } else {
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, FALSE);
        }
    }
    g_undo.push_back({e, true, {}, {}});
    ++g_placedCount;
    const auto* it = current();
    const std::string name = it && it->second == key ? it->first : nameFor(mode, key);
    g_placed.push_back({e, mode, key, name, mode == kObjects && g_freezeObjects, mode == kPeds && g_pedsStill, ""});
    g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [&](const auto& x) { return x.second.second == key; }), g_recent.end());
    g_recent.insert(g_recent.begin(), {mode, {name, key}});
    if (g_recent.size() > 30) g_recent.pop_back();
    flash("Placed " + name);
    util::log("builder: placed %s at (%.1f, %.1f, %.1f) turn %.0f tilt %.0f roll %.0f", name.c_str(),
              game::coords(e).x, game::coords(e).y, game::coords(e).z, g_turn, g_tilt, g_roll);
}

void pickUp(const Entity& e) {
    g_held = e;
    g_heldFromPos = game::coords(e);
    g_heldFromRot = ENTITY::GET_ENTITY_ROTATION(e, 2);
    g_heldWasFrozen = !ENTITY::IS_ENTITY_A_PED(e) && !ENTITY::IS_ENTITY_A_VEHICLE(e);  // objects stay where dropped
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
    ENTITY::SET_ENTITY_COLLISION(e, FALSE, FALSE, FALSE);
    ENTITY::SET_ENTITY_ALPHA(e, 200, FALSE);
    readRotation(e);
    flash("Picked up: press " + bindLabel(aPlace) + " to drop it, " + bindLabel(aUndo) + " to put it back");
    util::log("builder: picked up %016llX", (unsigned long long)game::modelOf(e));
}

std::string nameFor(int mode, uint64_t key) {
    if (mode == kPeds || mode == kVehicles) {
        const models::Model* m = models::find(mode == kPeds ? models::PEDS : models::VEHICLES, key);
        if (m) return models::prettyName(m->name);
    } else {
        for (const objects::Shelf& s : g_cat[kObjects])
            for (const auto& i : s.items) if (i.second == key) return i.first;
    }
    return util::fmt("0x%016llX", (unsigned long long)key);
}

// Something moved by hand joins what you built: any car or ped, and objects you spawned. The map's own objects
// don't: they come back by themselves, so a scene would put a second one next to them.
void adopt(const Entity& e) {
    for (const Placed& p : g_placed) if (p.e == e) return;
    const int mode = ENTITY::IS_ENTITY_A_PED(e) ? kPeds : ENTITY::IS_ENTITY_A_VEHICLE(e) ? kVehicles : kObjects;
    if (mode == kObjects && !objects::made(toHandle(e))) return;
    if (mode == kPeds && bodyguards::isBodyguard(toHandle(e))) return;
    const uint64_t key = game::modelOf(e);
    if (key) g_placed.push_back({e, mode, key, nameFor(mode, key), mode == kObjects && g_freezeObjects, false, ""});
}

void letGo(bool keepThere) {
    if (!game::exists(g_held)) { g_held = Entity{}; return; }
    Entity e = g_held;
    g_held = Entity{};
    if (!keepThere) {
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, g_heldFromPos, FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_ROTATION(e, g_heldFromRot, 2, FALSE);
    } else {
        g_undo.push_back({e, false, g_heldFromPos, g_heldFromRot});
        adopt(e);
    }
    ENTITY::RESET_ENTITY_ALPHA(e);
    ENTITY::SET_ENTITY_COLLISION(e, TRUE, TRUE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(e, (g_heldWasFrozen && g_freezeObjects) ? TRUE : FALSE);
    flash(keepThere ? "Dropped" : "Put back");
}

void deleteTarget() {
    Entity e = game::exists(g_held) ? g_held : g_hover;
    if (!pickable(e)) return flash("Point at something to delete it");
    if (e == g_held) g_held = Entity{};
    for (auto it = g_undo.begin(); it != g_undo.end();) it = it->e == e ? g_undo.erase(it) : it + 1;
    game::deleteEntity(e);
    flash("Deleted");
}

std::string pieces(int n) { return util::fmt(n == 1 ? "%d piece" : "%d pieces", n); }

void prunePlaced() {
    g_placed.erase(std::remove_if(g_placed.begin(), g_placed.end(), [](const Placed& p) { return !game::exists(p.e); }), g_placed.end());
}

// Takes down what you built, all of it or one scene's pieces. Never the car you're in.
int clearPlaced(const std::string& scene) {
    ++g_loadRun;  // a scene still going up stops
    if (game::exists(g_held)) letGo(true);
    const Vehicle mine = game::vehicle();
    std::vector<Placed> keep, gone;
    for (const Placed& p : g_placed) {
        if (!game::exists(p.e)) continue;
        if ((!scene.empty() && p.scene != scene) || (mine.valid() && p.e == mine)) keep.push_back(p);
        else gone.push_back(p);
    }
    g_placed = keep;
    for (const Placed& p : gone) {
        Entity e = p.e;
        g_undo.erase(std::remove_if(g_undo.begin(), g_undo.end(), [&](const Undo& u) { return u.e == p.e; }), g_undo.end());
        game::deleteEntity(e);
    }
    if (!gone.empty())
        jobs::post("Taking it down", [gone] {  // the game takes some away a little later: any that stayed are tried again
            WAIT(700);
            for (const Placed& p : gone) {
                Entity e = p.e;
                if (game::exists(e) && !game::deleteEntity(e)) util::log("builder: %s was slow to go", p.name.c_str());
            }
        });
    return int(gone.size());
}

// ---- scenes -----------------------------------------------------------------------------------------------------
float lowest(uint64_t key) {  // from a model's middle to its bottom
    engine::Vec3 mn{}, mx{};
    return hitbox::bounds(key, &mn, &mx) ? -mn.z : 0.5f;
}

bool capture(scenes::Scene* s) {
    if (game::exists(g_held)) letGo(true);
    prunePlaced();
    if (g_placed.empty()) return false;
    const float k = game::rotIsDegrees() ? 1.f : 57.2957795f;
    s->pieces.clear();
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, z0 = 1e9f;
    for (const Placed& p : g_placed) {
        scenes::Piece q;
        q.mode = p.mode;
        q.key = p.key;
        q.name = p.name;
        q.frozen = p.frozen;
        q.still = p.still;
        q.pos = game::coords(p.e);
        const Vector3 t = ENTITY::GET_ENTITY_ROTATION(p.e, 2);
        q.rot = game::vec(t.x * k, t.y * k, t.z * k);
        x0 = std::min(x0, q.pos.x), x1 = std::max(x1, q.pos.x), y0 = std::min(y0, q.pos.y), y1 = std::max(y1, q.pos.y);
        z0 = std::min(z0, q.pos.z - lowest(q.key));
        s->pieces.push_back(q);
    }
    s->base = game::vec((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, z0);
    s->radius = 0.f;
    for (const scenes::Piece& q : s->pieces) {
        const float dx = q.pos.x - s->base.x, dy = q.pos.y - s->base.y;
        s->radius = std::max(s->radius, std::sqrt(dx * dx + dy * dy));
    }
    return true;
}

// Worker fiber: one piece into the world, held still until the whole scene is up.
bool putUp(const scenes::Piece& p, Vector3 at, int run, Entity* out) {
    if (!waitModel(p.key, 9.0, [run] { return run == g_loadRun; })) {
        game::releaseModel(p.key);
        return false;
    }
    Entity e;
    bool ok = false;
    if (p.mode == kVehicles) {
        Vehicle v;
        ok = game::modelIsVehicle(p.key) && game::createVehicle(p.key, at, 0.f, &v);
        e = v;
    } else if (p.mode == kPeds) {
        Ped d;
        ok = game::modelIsPed(p.key) && game::createPed(p.key, at, 0.f, &d);
        e = d;
    } else {
        Object o;
        ok = spawnObject(p.key, at, &o) && game::exists(o);
        e = o;
    }
    game::releaseModel(p.key);
    if (!ok || !game::exists(e)) return false;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
    const float k = game::rotIsDegrees() ? 1.f : 0.01745329252f;
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, at, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_ROTATION(e, game::vec(p.rot.x * k, p.rot.y * k, p.rot.z * k), 2, FALSE);
    *out = e;
    return true;
}

// Puts a scene up: where it was built (going there first when it's far), or with its middle at `here`.
void loadScene(const scenes::Scene& s, bool atHere, Vector3 here) {
    if (g_loadTotal) return util::notify("A scene is still going up");
    g_loadTotal = int(s.pieces.size());
    g_loading = 0;
    const int run = g_loadRun;
    const bool posted = jobs::post(("Loading " + s.name).c_str(), [s, atHere, here, run] {
        struct Done { ~Done() { g_loading = g_loadTotal = 0; } } done;
        if (!atHere && game::dist(game::coords(game::me()), s.base) > 200.f) {
            const bool again = g_on;
            if (g_on) setActive(false);
            WAIT(300);  // the Free Cam lets go of you first
            game::teleportToGround(game::mover(), s.base.x + s.radius + 4.f, s.base.y, s.base.z + 1.f);
            if (again) setActive(true);
        }
        const Vector3 d = atHere ? game::vec(here.x - s.base.x, here.y - s.base.y, here.z - s.base.z) : game::vec(0, 0, 0);
        std::vector<scenes::Piece> order = s.pieces;  // objects first, so cars and people have their ramps and floors
        std::stable_sort(order.begin(), order.end(), [](const scenes::Piece& a, const scenes::Piece& b) { return a.mode < b.mode; });
        std::vector<Placed> up;
        for (const scenes::Piece& p : order) {
            if (run != g_loadRun) break;
            Entity e;
            if (putUp(p, game::vec(p.pos.x + d.x, p.pos.y + d.y, p.pos.z + d.z), run, &e)) {
                up.push_back({e, p.mode, p.key, p.name, p.frozen, p.still, s.name});
                g_placed.push_back(up.back());
            } else if (run == g_loadRun) {
                util::log("scenes: %s (0x%016llX) wouldn't load", p.name.c_str(), (unsigned long long)p.key);
            }
            ++g_loading;
            WAIT(0);
        }
        if (run != g_loadRun) {
            for (const Placed& p : up) { Entity e = p.e; game::deleteEntity(e); }
            prunePlaced();
            return util::notify("%s: loading stopped", s.name.c_str());
        }
        for (const Placed& p : up) {
            if (!game::exists(p.e)) continue;
            if (p.mode == kVehicles) vehicles::claim(p.e);
            if (p.mode == kPeds) {
                PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p.e, p.still ? TRUE : FALSE);
                if (p.still) TASK::TASK_STAND_STILL(p.e, -1);
            }
            ENTITY::FREEZE_ENTITY_POSITION(p.e, p.frozen ? TRUE : FALSE);
        }
        util::log("scenes: \"%s\" up, %d of %d pieces", s.name.c_str(), int(up.size()), int(s.pieces.size()));
        if (up.size() == s.pieces.size()) util::notify("%s is up: %s", s.name.c_str(), pieces(int(up.size())).c_str());
        else util::notify("%s is up: %d of %d pieces (the game wouldn't make the rest)", s.name.c_str(), int(up.size()), int(s.pieces.size()));
        if (ui::isOpen()) ui::refresh();
    });
    if (!posted) g_loadTotal = 0;
}

// Where a scene goes with Load Here: where the crosshair points in Builder Mode, else in front of you.
Vector3 hereFor(const scenes::Scene& s) {
    if (g_on && g_aimHit) return g_aimAt;
    const Vector3 me = game::coords(game::me()), fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    const float l = std::max(0.05f, std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y)), d = s.radius + 5.f;
    Vector3 p = game::vec(me.x + fwd.x / l * d, me.y + fwd.y / l * d, me.z - 1.f);
    float z = 0;
    if (game::groundZ(game::vec(p.x, p.y, me.z + 4.f), &z) && std::fabs(z - me.z) < 15.f) p.z = z;
    return p;
}

// The same press twice within 4 seconds, for what can't be taken back.
bool sure(const std::string& what) {
    static std::string asked;
    static double until = 0;
    if (asked == what && util::now() < until) { asked.clear(); return true; }
    asked = what;
    until = util::now() + 4.0;
    util::notify("Press it again to %s", what.c_str());
    return false;
}

void undo() {
    if (game::exists(g_held)) return letGo(false);
    while (!g_undo.empty()) {
        Undo u = g_undo.back();
        g_undo.pop_back();
        if (!game::exists(u.e)) continue;
        if (u.placed) {
            game::deleteEntity(u.e);
            flash("Undone: removed the last one placed");
        } else {
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(u.e, u.pos, FALSE, FALSE, FALSE, 0.f);
            ENTITY::SET_ENTITY_ROTATION(u.e, u.rot, 2, FALSE);
            flash("Undone: moved it back");
        }
        return;
    }
    flash("Nothing to undo");
}

void copyHover() {
    if (!pickable(g_hover)) return flash("Point at something to copy it");
    const uint64_t key = game::modelOf(g_hover);
    const bool ped = ENTITY::IS_ENTITY_A_PED(g_hover), veh = ENTITY::IS_ENTITY_A_VEHICLE(g_hover);
    const int mode = ped ? kPeds : veh ? kVehicles : kObjects;
    std::string name;
    if (ped) name = peds::nameOf(key);
    else if (veh) {
        const models::Model* m = models::find(models::VEHICLES, key);
        name = m ? models::prettyName(m->name) : util::fmt("0x%016llX", (unsigned long long)key);
    } else {
        name = util::fmt("0x%016llX", (unsigned long long)key);
    }
    addCopy(mode, name, key);
    readRotation(g_hover);
    g_mode = mode;
    refreshCatalog(util::now(), true);
    pointAt(mode, kCopyShelf, key);
    flash("Copied " + name);
}

// What Freeze and Put on the Ground work on: what you point at, else the last thing you placed.
Entity target() {
    if (pickable(g_hover)) return g_hover;
    return !g_undo.empty() && game::exists(g_undo.back().e) ? g_undo.back().e : Entity{};
}
std::vector<std::pair<Entity, bool>> g_frozen;  // set by hand this session
void freezeTarget() {
    if (game::exists(g_held)) return flash("Drop it first");
    const Entity e = target();
    if (!e.valid()) return flash("Point at something to freeze it");
    bool now = false;
    for (const Placed& p : g_placed) if (p.e == e) now = p.frozen;
    auto it = std::find_if(g_frozen.begin(), g_frozen.end(), [&](const auto& x) { return x.first == e; });
    if (it != g_frozen.end()) now = it->second;
    else it = g_frozen.insert(g_frozen.end(), {e, now});
    it->second = !now;
    for (Placed& p : g_placed) if (p.e == e) p.frozen = !now;
    ENTITY::FREEZE_ENTITY_POSITION(e, now ? FALSE : TRUE);
    flash(now ? "Unfrozen" : "Frozen where it is");
}
void groundTarget() {
    if (game::exists(g_held)) return flash("Drop it first");
    const Entity e = target();
    if (!e.valid()) return flash("Point at something to put it on the ground");
    g_undo.push_back({e, false, game::coords(e), ENTITY::GET_ENTITY_ROTATION(e, 2)});
    spooner::settle(e);
    flash("On the ground");
}

void openLibrary() {
    if (ui::inPath(g_libM)) ui::open();  // back where you were in it
    else ui::openAt({0, g_menu, g_libM});
}

void starCurrent() {
    const auto* it = current();
    if (!it) return flash("Pick a vehicle, ped or object first");
    const std::string name = it->first;
    const uint64_t key = it->second;
    const bool was = favs::has(g_mode, key);
    if (was) favs::remove(g_mode, key);
    else favs::add(g_mode, key, name);
    flash(name + (was ? " is off your favorites" : " is a favorite now"));
}

bool pressed(int a) {
    const bool d = held(a) || g_labPress == a;
    const bool p = d && !g_was[a];
    g_was[a] = d;
    return p;
}

void input(float dt) {
    const bool fine = ui::keyDown(VK_MENU), fast = ui::keyDown(VK_SHIFT);
    const float spin = float(g_turnSpeed) * (fine ? 0.2f : fast ? 2.f : 1.f) * dt;
    const float lift = (fine ? 0.25f : fast ? 4.f : 1.f) * dt;

    if (pressed(aMode)) {
        if (game::exists(g_held)) letGo(true);
        g_mode = (g_mode + 1) % kModeCount;
        flash(std::string("Mode: ") + kModeName[g_mode]);
    }
    if (pressed(aNext)) stepItem(+1);
    if (pressed(aPrev)) stepItem(-1);
    if (pressed(aNextShelf)) stepShelf(+1);
    if (pressed(aPrevShelf)) stepShelf(-1);
    if (held(aTurnL) || g_labPress == aTurnL) g_turn = wrapDeg(g_turn + spin);
    if (held(aTurnR) || g_labPress == aTurnR) g_turn = wrapDeg(g_turn - spin);
    if (held(aTiltF) || g_labPress == aTiltF) g_tilt = wrapDeg(g_tilt + spin);
    if (held(aTiltB) || g_labPress == aTiltB) g_tilt = wrapDeg(g_tilt - spin);
    if (held(aRollL) || g_labPress == aRollL) g_roll = wrapDeg(g_roll - spin);
    if (held(aRollR) || g_labPress == aRollR) g_roll = wrapDeg(g_roll + spin);
    if (held(aRaise) || g_labPress == aRaise) g_raise = std::min(50.f, g_raise + lift);
    if (held(aLower) || g_labPress == aLower) g_raise = std::max(-10.f, g_raise - lift);
    for (int a : {aTurnL, aTurnR, aTiltF, aTiltB, aRollL, aRollR, aRaise, aLower}) pressed(a);  // keep edge state
    if (pressed(aFlip)) g_roll = wrapDeg(g_roll + 180.f);
    if (pressed(aReset)) g_turn = g_tilt = g_roll = g_raise = 0;
    if (pressed(aSnap)) {
        g_snap = !g_snap;
        flash(g_snap ? "Snap to surfaces on" : "Snap off: things float in front of the camera");
    }
    if (pressed(aCopy)) copyHover();
    if (pressed(aUndo)) undo();
    if (pressed(aDelete)) deleteTarget();
    if (pressed(aStar)) starCurrent();
    if (pressed(aFreeze)) freezeTarget();
    if (pressed(aGround)) groundTarget();
    if (const int notches = spooner::wheel()) {  // the wheel: through the shelf; Ctrl: turns it; floating or carrying: nearer, farther
        if (ui::keyDown(VK_CONTROL)) g_turn = wrapDeg(g_turn + 15.f * float(notches));
        else if (game::exists(g_held) || (g_mode != kEdit && !g_snap)) g_floatDist = std::clamp(g_floatDist + float(notches), 2.f, 40.f);
        else for (int i = 0; i < std::abs(notches); ++i) stepItem(notches > 0 ? -1 : 1);
    }
    if (pressed(aLibrary)) return openLibrary();
    if (pressed(aPlace)) {
        if (g_mode == kEdit) {
            if (game::exists(g_held)) letGo(true);
            else if (pickable(g_hover)) pickUp(g_hover);
            else flash("Point the crosshair at something to pick it up");
        } else {
            placeGhost();
        }
    }
    if (pressed(aExit)) setActive(false);
}

void stop() {
    if (game::exists(g_held)) letGo(true);
    g_held = Entity{};
    dropGhost();
    g_want = 0;
    g_hover = Entity{};
    freecam::builderInput(false);
    freecam::setActive(false);
}

// ---- drawing ----------------------------------------------------------------------------------------------------
float textW(const std::string& s, float size) { return float(util::utf8Len(s)) * size * 0.56f / ui::winAspect(); }

void drawCrosshair() {
    const uint32_t c = pickable(g_hover) && (g_mode == kEdit || !g_held.valid()) ? ui::accent() : 0xFFFFFFE6;
    const float gx = ui::PX(4), gy = ui::PY(4), lx = ui::PX(9), ly = ui::PY(9), t = ui::PX(2), ty = ui::PY(2);
    ui::rect(0.5f - gx - lx, 0.5f - ty * 0.5f, lx, ty, c);
    ui::rect(0.5f + gx, 0.5f - ty * 0.5f, lx, ty, c);
    ui::rect(0.5f - t * 0.5f, 0.5f - gy - ly, t, ly, c);
    ui::rect(0.5f - t * 0.5f, 0.5f + gy, t, ly, c);
}

void drawPanel() {
    // Sized for a 1080p window and kept in step with bigger ones.
    const float k1 = std::max(1.f, 1.f / (1080.f * ui::PY(1)));
    auto X = [k1](float px) { return ui::PX(px * k1); };
    auto Y = [k1](float px) { return ui::PY(px * k1); };
    const float w = X(1060), x = 0.5f - w * 0.5f, h = Y(122), y = 0.972f - h;
    ui::box(x, y, w, h, 10.f, 0x0B0E1AFF);
    ui::rect(x + X(10), y, w - X(20), Y(2), ui::accent());
    // Mode tabs
    const float tabW = w / kModeCount;
    for (int m = 0; m < kModeCount; ++m) {
        const bool on = m == g_mode;
        const float tx = x + tabW * float(m);
        if (on) ui::box(tx + X(10), y + Y(7), tabW - X(20), Y(23), 7.f, (ui::accent() & 0xFFFFFF00) | 0x50);
        ui::text(kModeName[m], tx + tabW * 0.5f, y + Y(18.5f), 0.0135f, on ? 0xFFFFFFFF : 0x9AA4BAFF, 1);
    }
    // What's chosen
    std::string shelf, item;
    if (g_mode == kEdit) {
        shelf = "MOVE & EDIT";
        item = game::exists(g_held) ? "Carrying it: " + bindLabel(aPlace) + " drops it, " + bindLabel(aUndo) + " puts it back"
               : pickable(g_hover) ? "Press " + bindLabel(aPlace) + " to pick this up"
                                   : "Point the crosshair at a car, ped or object";
    } else if (const auto* it = current()) {
        const auto& cat = g_cat[g_mode][size_t(g_shelf[g_mode])];
        shelf = util::fmt("%s   %d / %d", util::upper(cat.name).c_str(), g_item[g_mode] + 1, int(cat.items.size()));
        item = std::string("\xE2\x80\xB9  ") + (favs::has(g_mode, it->second) ? "\xE2\x98\x85 " : "") + it->first + "  \xE2\x80\xBA";
        if (g_want && g_want == g_failed) item += "   (the game won't make this one)";
        else if (!game::exists(g_ghost)) item += "   loading...";
    } else {
        shelf = "NOTHING ON THIS SHELF";
        item = "Press " + bindLabel(aLibrary) + " for the Library";
    }
    // One line: the shelf on the left, the model in the middle, how it stands on the right.
    std::string pose;
    auto add = [&pose](const std::string& t) { pose += (pose.empty() ? "" : "   ") + t; };
    if (std::lround(g_turn)) add(util::fmt("Turn %+.0f\xC2\xB0", g_turn));
    if (std::lround(g_tilt)) add(util::fmt("Tilt %+.0f\xC2\xB0", g_tilt));
    if (std::lround(g_roll)) add(util::fmt("Roll %+.0f\xC2\xB0", g_roll));
    if (std::fabs(g_raise) > 0.05f) add(util::fmt("Height %+.1f m", g_raise));
    if (!g_snap) add(util::fmt("Floating %.0f m", g_floatDist));
    add(util::fmt("Placed %d", int(g_placed.size())));
    const float side = w * 0.29f, cy = y + Y(49);
    ui::text(ui::fitText(shelf, side, 0.0130f), x + X(16), cy, 0.0130f, 0x9FB4D6FF, 0);
    ui::text(ui::fitText(item, w * 0.38f, 0.0185f), 0.5f, cy, 0.0185f, 0xFFFFFFFF, 1);
    ui::text(ui::fitText(pose, side, 0.0130f), x + w - X(16), cy, 0.0130f, 0xC8D2E6FF, 2);
    auto k = [](int a) { return bindLabel(a); };
    auto two = [&k](int a, int b) { return k(a).empty() || k(b).empty() ? k(a) + k(b) : k(a) + " " + k(b); };
    auto dpad = [&](int a, int b, const char* both) { return ui::usingPad() && g_pad[a] == kBinds[a].defPad && g_pad[b] == kBinds[b].defPad ? std::string(both) : two(a, b); };
    const bool wheel = !ui::usingPad();
    ui::keyHints({{k(aPlace), g_mode == kEdit ? "Pick up, drop" : "Place"}, {k(aLibrary), "Library"},
                  {wheel ? std::string("Wheel") : two(aPrev, aNext), g_snap && g_mode != kEdit ? "Item" : wheel ? "Distance" : "Item"},
                  {g_mode == kEdit ? std::string() : two(aPrevShelf, aNextShelf), "Category"},
                  {dpad(aTurnL, aTurnR, "D-pad \xE2\x86\x90 \xE2\x86\x92"), "Turn"}, {dpad(aRaise, aLower, "D-pad \xE2\x86\x91 \xE2\x86\x93"), "Height"},
                  {two(aTiltF, aTiltB), "Tilt"}, {two(aRollL, aRollR), "Roll"}, {k(aFlip), "Flip"}, {k(aReset), "Reset"}}, x, w, y + Y(78));
    ui::keyHints({{k(aMode), "Mode"}, {k(aCopy), "Copy"}, {k(aFreeze), "Freeze"}, {k(aGround), "Ground"}, {k(aSnap), "Snap"},
                  {k(aStar), "Favorite"}, {k(aUndo), "Undo"}, {k(aDelete), "Delete"}, {k(aExit), "Exit"}}, x, w, y + Y(103));
    if (g_loadTotal) {
        g_flash = util::fmt("Loading the scene: %d of %d", g_loading, g_loadTotal);
        g_flashUntil = util::now() + 0.2;
    }
    if (util::now() < g_flashUntil && !g_flash.empty()) {
        const float fw = textW(g_flash, 0.016f) + X(40), fy = y - Y(46);
        ui::box(0.5f - fw * 0.5f, fy, fw, Y(34), 10.f, 0x0B0E1AFF);
        ui::text(g_flash, 0.5f, fy + Y(17), 0.016f, 0xFFFFFFFF, 1);
    }
}

void drawBoxes() {
    const float thick = 2.f;
    if (game::exists(g_held)) hitbox::drawEntity(toHandle(g_held), 0xFFC14AFF, 0, thick);
    else if (game::exists(g_ghost)) hitbox::drawEntity(toHandle(g_ghost), 0x4CE6FFFF, 0, thick);
    if (pickable(g_hover)) hitbox::drawEntity(toHandle(g_hover), g_mode == kEdit ? 0xFFFFFFFF : 0xFFFFFF80, 0, g_mode == kEdit ? thick : 1.f);
}

// ---- Controls pages ---------------------------------------------------------------------------------------------
int g_waiting = -1;  // which row waits for a key: action, +100 for the pad
void bindRows(ui::Menu& m, bool pad) {
    for (int a = 0; a < aCount; ++a) {
        if (a == aExit && !pad) {
            m.info("Exit Builder Mode", "On the keyboard, the Builder Mode hotkey leaves it: change that one in Settings > Hotkeys.",
                   [] { return ui::keyName(ui::hotkey(ui::Hotkey::Builder)); });
            continue;
        }
        const int slot = a + (pad ? 100 : 0);
        m.action(kBinds[a].label, std::string(kBinds[a].desc) + (pad ? " Press this, then the controller button you want (Esc cancels)."
                                                                       : " Press this, then the key or mouse button you want (Esc cancels)."),
                 [a, pad, slot] {
                     g_waiting = slot;
                     ui::refresh();
                     ui::captureRawKey([a, pad](int vk) {
                         g_waiting = -1;
                         if (!vk) return ui::refresh();
                         const bool isPad = vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT;
                         if (isPad != pad) {
                             util::notify(pad ? "That's a keyboard key: press a controller button" : "That's a controller button: use the Controller page");
                             return ui::refresh();
                         }
                         int* slots = pad ? g_pad : g_key;
                         for (int j = 0; j < aCount; ++j)
                             if (j != a && slots[j] == vk) {
                                 slots[j] = 0;
                                 util::notify("%s was on %s: it has no %s now", keyLabel(vk).c_str(), kBinds[j].label, pad ? "button" : "key");
                             }
                         slots[a] = vk;
                         util::notify("%s: %s", kBinds[a].label, keyLabel(vk).c_str());
                         ui::refresh();
                     });
                 })
            .val([a, pad, slot] {
                if (g_waiting == slot && ui::capturingKey()) return std::string(pad ? "Press a button..." : "Press a key...");
                const int k = pad ? g_pad[a] : g_key[a];
                return k ? keyLabel(k) : std::string("none");
            });
    }
    m.action(pad ? "Reset Controller Buttons" : "Reset Keys", "Every one back to its default.", [pad] {
        for (int a = 0; a < aCount; ++a) (pad ? g_pad : g_key)[a] = pad ? kBinds[a].defPad : kBinds[a].defKey;
        util::notify(pad ? "Builder controller buttons reset" : "Builder keys reset");
        ui::refresh();
    });
}

// ---- the Library ------------------------------------------------------------------------------------------------
// Takes a model in hand: Builder Mode starts if it's off, and the menu closes.
void choose(int mode, const std::string& shelf, const std::string& name, uint64_t key) {
    refreshCatalog(util::now(), false);
    if (!pointAt(mode, shelf, key)) {
        addCopy(mode, name, key);
        refreshCatalog(util::now(), true);
        pointAt(mode, kCopyShelf, key);
    }
    if (game::exists(g_held)) letGo(true);
    g_mode = mode;
    if (key == g_failed) g_failed = 0;  // picked by hand: tried again
    g_tilt = g_roll = g_raise = 0;  // upright again; the turn stays, for rows of things
    if (!g_on) setActive(true);
    if (!g_on) return;
    ui::close();
    flash("Holding " + name + ": " + bindLabel(aPlace) + " places it");
}

void modelRow(ui::Menu& m, int mode, const std::string& shelf, const std::string& name, uint64_t key) {
    static const char* const kWhat[] = {"Object", "Vehicle", "Ped"};
    g_rowMode[key] = mode;
    m.action(name, util::fmt("%s, from %s. Select it, then place as many as you like.", kWhat[mode], shelf.c_str()),
             [mode, shelf, name, key] { choose(mode, shelf, name, key); })
        .tag(key);
    favs::star(m, mode, key, name);
}

void askFilter(int menu, const char* prompt) {
    ui::textInput(prompt, ui::get(menu).filter, [menu](const std::string& s) {
        ui::get(menu).filter = s;
        ui::refresh();
    });
}

bool matches(const std::string& name, const std::string& filter) {
    return filter.empty() || util::lower(name).find(filter) != std::string::npos;
}

std::string countText(size_t n) { return n ? util::fmt("%d", int(n)) : std::string(); }

void libraryRows(ui::Menu& m) {
    refreshCatalog(util::now(), false);
    size_t total[4] = {};  // objects, vehicles, peds, animals
    for (int k = 0; k < 3; ++k)
        for (const objects::Shelf& s : g_cat[k]) {
            if (s.name == kFavShelf || s.name == kCopyShelf) continue;
            total[s.name.rfind(kAnimals, 0) == 0 ? 3 : k] += s.items.size();
        }
    auto shelves = [&m](const char* title, int mode, bool animals, size_t n, const char* what) {
        m.link(title, g_shelvesM, what, [mode, animals] { g_libMode = mode; g_libAnimals = animals; }).val([n] { return countText(n); });
    };
    size_t starred = 0;
    for (int k = 0; k < 3; ++k) starred += favs::list(k).size();
    m.link("Search Everything", g_libSearchM, "Any vehicle, ped, animal or object by part of its name.")
        .link("Favorites", g_libFavM, "Everything you marked. Press F on any row to mark it, or hold A on a controller.")
        .val([starred] { return countText(starred); })
        .link("Scenes", g_scenesM, "Save what you've built and load it again any time.");
    if (!g_recent.empty())
        m.link("Recently Placed", g_recentM, "What you placed this session, newest first.").val([] { return countText(g_recent.size()); });
    shelves("Vehicles", kVehicles, false, total[1], "Cars, bikes, boats, planes and the rest, by category.");
    shelves("Peds", kPeds, false, total[2], "People: story characters, police, gangs, workers and more.");
    shelves("Animals", kPeds, true, total[3], "Pets, wildlife, birds and fish.");
    shelves("Objects", kObjects, false, total[0], "Every prop in the game by category: furniture, ramps, signs, lights, plants and more.");
    m.action("Type a Model Name or Key...", "For something that isn't in any list: an internal model name, or a 64-bit key (0x...).", [] {
        ui::textInput("Model name or 0x key:", "", [](const std::string& typed) {
            uint64_t key = 0;
            if (!objects::parseKey(typed, &key)) return util::notify("Not a key or name: \"%s\"", typed.c_str());
            choose(game::modelIsVehicle(key) ? kVehicles : game::modelIsPed(key) ? kPeds : kObjects, "", util::trim(typed), key);
        });
    });
}

void shelfRows(ui::Menu& m) {
    static const char* const kTitle[] = {"Objects", "Vehicles", "Peds"};
    m.title = g_libAnimals ? "Animals" : kTitle[g_libMode];
    refreshCatalog(util::now(), false);
    if (g_libMode == kObjects)
        m.action("Scan Around Me", "Finds the objects around the camera, up to 80 m, and lists them under Nearby Objects.", [] { objects::scanAround(); });
    for (const objects::Shelf& s : g_cat[g_libMode]) {
        if (s.name == kFavShelf) continue;  // Favorites has its own page
        const bool animal = s.name.rfind(kAnimals, 0) == 0;
        if (g_libMode == kPeds && animal != g_libAnimals) continue;
        const std::string name = s.name;
        const size_t n = s.items.size();
        m.link(animal ? name.substr(strlen(kAnimals)) : name, g_itemsM, util::fmt("%d to pick from.", int(n)), [name] {
             g_libShelf = name;
             ui::get(g_itemsM).filter.clear();
         })
            .val([n] { return countText(n); });
    }
}

void itemRows(ui::Menu& m) {
    refreshCatalog(util::now(), false);
    g_rowMode.clear();
    const std::string shelf = g_libShelf;
    m.title = shelf.rfind(kAnimals, 0) == 0 ? shelf.substr(strlen(kAnimals)) : shelf;
    m.action("Search in " + m.title, "Filter this list by name.", [] { askFilter(g_itemsM, "Part of a name:"); });
    if (!m.filter.empty()) m.action("Clear Search", "Show the whole list.", [] { ui::get(g_itemsM).filter.clear(); ui::refresh(); });
    const std::string f = util::lower(m.filter);
    for (const objects::Shelf& s : g_cat[g_libMode]) {
        if (s.name != shelf) continue;
        for (const auto& i : s.items)
            if (matches(i.first, f)) modelRow(m, g_libMode, shelf, i.first, i.second);
    }
}

void favoriteRows(ui::Menu& m) {
    g_rowMode.clear();
    for (int mode : {kVehicles, kPeds, kObjects})
        for (const favs::Fav& f : favs::list(mode)) modelRow(m, mode, kFavShelf, f.name, f.key);
    if (m.items.empty())
        m.info("No Favorites Yet", "Highlight anything in the Library and press F, or hold A on a controller. While you build, H marks what you're holding.");
}

void recentRows(ui::Menu& m) {
    g_rowMode.clear();
    for (const auto& x : g_recent) modelRow(m, x.first, "Recently Placed", x.second.first, x.second.second);
    if (m.items.empty()) m.info("Nothing Yet", "What you place shows up here.");
}

void searchRows(ui::Menu& m) {
    constexpr int kMost = 300;
    refreshCatalog(util::now(), false);
    g_rowMode.clear();
    m.action("Search...", "Part of a name, e.g. \"ramp\", \"dog\" or \"police\".", [] { askFilter(g_libSearchM, "Search everything:"); }).val([] {
        const std::string& f = ui::get(g_libSearchM).filter;
        return f.empty() ? std::string("(type)") : "\"" + f + "\"";
    });
    const std::string f = util::lower(m.filter);
    if (f.empty()) return;
    // Where a word of the name starts with it first ("dog": Carolina Dog before Assdog).
    auto wordStart = [&f](const std::string& name) {
        const std::string l = util::lower(name);
        for (size_t at = l.find(f); at != std::string::npos; at = l.find(f, at + 1))
            if (at == 0 || !isalnum((unsigned char)l[at - 1])) return true;
        return false;
    };
    int n = 0;
    std::unordered_map<uint64_t, bool> seen;
    for (bool first : {true, false})
        for (int group = 0; group < 4; ++group) {  // vehicles, animals, people, objects
            const int mode = group == 0 ? kVehicles : group == 3 ? kObjects : kPeds;
            for (const objects::Shelf& s : g_cat[mode]) {
                if (s.name == kFavShelf || s.name == kCopyShelf) continue;
                if (mode == kPeds && (s.name.rfind(kAnimals, 0) == 0) != (group == 1)) continue;
                for (const auto& i : s.items) {
                    if (!matches(i.first, f) || wordStart(i.first) != first || seen.count(i.second)) continue;
                    seen[i.second] = true;
                    if (++n <= kMost) modelRow(m, mode, s.name, i.first, i.second);
                }
            }
        }
    if (n > kMost) m.info(util::fmt("%d more", n - kMost), "Type a little more of the name to narrow it down.");
}

// ---- scene pages ------------------------------------------------------------------------------------------------
void sceneListRows(ui::Menu& m) {
    prunePlaced();
    m.action("Save This Scene...", "Keeps everything you've placed or moved, where it stands now, under a name you type.", [] {
         prunePlaced();
         if (g_placed.empty()) return util::notify("Nothing to save yet: place something first");
         ui::textInput("Name for this scene:", "", [](const std::string& typed) {
             scenes::Scene s, other;
             s.name = util::trim(typed);
             if (s.name.empty()) return;
             if (scenes::find(s.name, &other)) return util::notify("You already have %s: open it and choose Save Over It", other.name.c_str());
             if (!capture(&s)) return util::notify("Nothing to save yet: place something first");
             if (scenes::save(s)) util::notify("Saved %s: %s", s.name.c_str(), pieces(int(s.pieces.size())).c_str());
             else util::notify("Couldn't save the scene file");
             ui::refresh();
         });
     })
        .val([] { return g_placed.empty() ? std::string("nothing placed") : util::fmt("%d placed", int(g_placed.size())); })
        .action("Clear What I Built", "Takes down everything you placed, moved or loaded. Saved scenes stay saved.", [] {
            prunePlaced();
            if (g_placed.empty() && !g_loadTotal) return util::notify("Nothing to take down");
            if (!sure("take down everything you built")) return;
            util::notify("Took down %s", pieces(clearPlaced("")).c_str());
            ui::refresh();
        });
    std::vector<scenes::Scene> v = scenes::all();
    std::stable_partition(v.begin(), v.end(), [](const scenes::Scene& s) { return favs::has(favs::kScene, scenes::favKey(s.name)); });
    for (const scenes::Scene& s : v) {
        const std::string name = s.name;
        const int n = int(s.pieces.size());
        m.link(name, g_sceneM, util::fmt("%s, %.0f m away. Open it to load, change or delete it.", pieces(n).c_str(), game::dist(game::coords(game::me()), s.base)),
               [name] { g_sceneName = name; })
            .val([n] { return util::fmt("%d", n); });
        favs::star(m, favs::kScene, scenes::favKey(name), name);
    }
    if (v.empty()) m.info("No Scenes Yet", "Build something, then Save This Scene.");
}

void sceneRows(ui::Menu& m) {
    scenes::Scene s;
    if (!scenes::find(g_sceneName, &s)) {
        m.info("It's Gone", "This scene's file isn't there any more.");
        return;
    }
    m.title = s.name;
    const std::string name = s.name;
    const int up = int(std::count_if(g_placed.begin(), g_placed.end(), [&](const Placed& p) { return p.scene == name && game::exists(p.e); }));
    m.action("Load Where It Was Built", "Puts every piece back exactly where you had it. If that's far away, you go there first.", [s] { loadScene(s, false, {}); })
        .val([s] { return util::fmt("%.0f m away", game::dist(game::coords(game::me()), s.base)); })
        .action("Load Here", "Puts it up where the crosshair points in Builder Mode, or in front of you.", [s] { loadScene(s, true, hereFor(s)); })
        .action("Take It Down", "Removes this scene's pieces from the world. The saved scene stays.", [name] {
            util::notify("Took down %s", pieces(clearPlaced(name)).c_str());
            ui::refresh();
        })
        .val([up] { return up ? util::fmt("%d up", up) : std::string(); })
        .action("Save Over It", "Replaces this scene with everything you've built that's up right now.", [s] {
            prunePlaced();
            if (g_placed.empty()) return util::notify("Nothing is up to save");
            if (!sure(util::fmt("replace %s with what's up now (%s)", s.name.c_str(), pieces(int(g_placed.size())).c_str()))) return;
            scenes::Scene t = s;
            if (capture(&t) && scenes::save(t)) util::notify("Saved %s: %s", t.name.c_str(), pieces(int(t.pieces.size())).c_str());
            else util::notify("Couldn't save the scene file");
            ui::refresh();
        })
        .action("Rename...", "Gives it another name.", [s] {
            ui::textInput("New name:", s.name, [s](const std::string& typed) {
                scenes::Scene t = s, other;
                const std::string to = util::trim(typed);
                if (to.empty() || to == s.name) return;
                if (util::lower(to) != util::lower(s.name) && scenes::find(to, &other)) return util::notify("You already have %s", other.name.c_str());
                if (!scenes::rename(t, to)) return util::notify("Couldn't rename it");
                for (Placed& p : g_placed) if (p.scene == s.name) p.scene = t.name;
                g_sceneName = t.name;
                ui::refresh();
            });
        })
        .action("Delete This Scene", "Deletes the saved scene for good. What's up in the world stays up.", [s] {
            if (!sure("delete " + s.name + " for good")) return;
            util::notify(scenes::erase(s) ? "Deleted %s" : "Couldn't delete %s", s.name.c_str());
            ui::pop();
        });
}

bool g_defaultsSet = [] {
    for (int a = 0; a < aCount; ++a) g_key[a] = kBinds[a].defKey, g_pad[a] = kBinds[a].defPad;
    return true;
}();

}  // namespace

bool active() { return g_on; }
std::string keyText(int vk) { return keyLabel(vk); }
bool keyHeld(int vk) { return vkDown(vk); }

void setActive(bool on) {
    if (on == g_on) return;
    if (on) {
        if (!game::exists(game::me())) return;
        if (noclip::active()) noclip::off();
        g_on = true;
        spooner::wheel();  // notches from before don't count
        freecam::builderInput(true);
        freecam::setActive(true);
        refreshCatalog(util::now(), true);
        for (bool& w : g_was) w = true;  // a key still held from starting it does nothing yet
        flash("Builder Mode: " + bindLabel(aPlace) + " places, " + bindLabel(aMode) + " changes mode");
        util::log("builder: on");
    } else {
        g_on = false;
        stop();
        util::notify("Builder Mode off: %d placed", g_placedCount);
        util::log("builder: off");
    }
}

void reset() {
    ++g_loadRun;
    if (g_on) {
        g_on = false;
        stop();
    }
    dropGhost();
}

void tick(double now, float dt) {
    static bool recovered = false;
    if (!recovered) { recovered = true; place::recoverPreview(kGhostVar); }
    static bool bindsChecked = false;
    if (!bindsChecked) {  // keys saved before the Library existed: a shelf key gives its button up, anything else keeps it
        bindsChecked = true;
        for (int* slots : {g_pad, g_key})
            for (int a : {int(aLibrary), int(aStar)})
                for (int j = 0; j < aCount; ++j)
                    if (j != a && slots[a] && slots[j] == slots[a]) slots[j == aNextShelf || j == aPrevShelf ? j : a] = 0;
    }
    const bool typing = ui::textInputActive() || ui::capturingKey();
    // A mouse button pressed while a Builder control waits for its key.
    if (ui::capturingKey() && g_waiting >= 0 && g_waiting < 100) {
        for (int vk : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2}) {
            static bool was[8] = {};
            const bool d = vkDown(vk);
            if (d && !was[vk]) ui::finishCapture(vk);
            was[vk] = d;
        }
    }
    if (!typing && !ui::isOpen() && ui::keyPressed(ui::hotkey(ui::Hotkey::Builder))) setActive(!g_on);
    if (!g_on) return;
    if (!game::exists(game::me())) return setActive(false);
    {
        // The Free Cam went off by itself (its key, a reload): Builder goes with it (it takes a frame or two to start).
        static double offSince = 0;
        if (freecam::active()) offSince = 0;
        else if (!offSince) offSince = now;
        else if (now - offSince > 1.0) { offSince = 0; setActive(false); return; }
    }
    refreshCatalog(now, false);
    if (ui::isOpen() && !typing) {
        aim();  // the highlighted row's ghost follows the crosshair
        if (g_key[aLibrary] && ui::inPath(g_libM) && ui::keyPressed(g_key[aLibrary])) ui::close();
    }
    if (!ui::isOpen() && !typing) {
        blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
        PLAYER::DISABLE_PLAYER_FIRING(game::player(), TRUE);
        aim();
        input(dt);
    } else {
        for (bool& w : g_was) w = true;  // what was pressed for the menu does nothing here
        spooner::wheel();
    }
    g_labPress = -1;
    if (!g_on) return;
    if (game::exists(g_held)) place::pose(g_held, target(game::modelOf(g_held)), 0.f, adjust());
    else if (g_held.valid()) g_held = Entity{};
    tickGhost(now);
}

void draw() {
    if (!g_on || ui::hidden()) return;
    drawBoxes();
    if (ui::isOpen()) return;
    drawCrosshair();
    drawPanel();
}

void labState() {
    const auto* it = current();
    DWORD fgPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
    util::log("lab: builder input: foreground pid %lu (game %lu), LMB state %04X, menu open %d, typing %d", fgPid, GetCurrentProcessId(),
              unsigned(GetAsyncKeyState(VK_LBUTTON)) & 0xFFFF, int(ui::isOpen()), int(ui::textInputActive() || ui::capturingKey()));
    util::Pad pad{};
    const bool havePad = util::padState(&pad);
    int down = 0;
    for (int k = 1; k < 256; ++k) if (ui::keyDown(k)) down = k;
    util::log("lab: builder pad %d buttons %04X LT %d RT %d; a key ui sees down: 0x%02X", int(havePad), pad.buttons, pad.leftTrigger, pad.rightTrigger, down);
    util::log("lab: builder %s mode %s item %s ghost %s held %s hover %s aim %s (%.1f, %.1f, %.1f) turn %.0f tilt %.0f roll %.0f raise %.1f placed %d undo %d up %d recent %d",
              g_on ? "on" : "off", kModeName[g_mode], it ? it->first.c_str() : "-", game::exists(g_ghost) ? "yes" : "no",
              game::exists(g_held) ? "yes" : "no", pickable(g_hover) ? util::fmt("%016llX", (unsigned long long)game::modelOf(g_hover)).c_str() : "-",
              g_aimHit ? "hit" : "miss", g_aimAt.x, g_aimAt.y, g_aimAt.z, g_turn, g_tilt, g_roll, g_raise, g_placedCount, int(g_undo.size()), int(g_placed.size()), int(g_recent.size()));
    for (const Placed& p : g_placed) {
        if (!game::exists(p.e)) { util::log("lab: builder   %s is gone", p.name.c_str()); continue; }
        const Vector3 at = game::coords(p.e), t = ENTITY::GET_ENTITY_ROTATION(p.e, 2);
        util::log("lab: builder   %d %s at (%.2f, %.2f, %.2f) rot (%.2f, %.2f, %.2f) scene \"%s\"", p.mode, p.name.c_str(), at.x, at.y, at.z,
                  t.x, t.y, t.z, p.scene.c_str());
    }
}

void labAct(const std::string& name) {
    for (int a = 0; a < aCount; ++a)
        if (name == kBinds[a].ini) { g_labPress = a; return; }
    util::log("lab: builder action %s unknown", name.c_str());
}

int buildMenu() {
    const int id = ui::create("Builder Mode", "builder");
    const int keysM = ui::create("Keyboard & Mouse", "builder_keys");
    const int padM = ui::create("Controller", "builder_pad");
    ui::get(keysM).rebuild = [](ui::Menu& m) { bindRows(m, false); };
    ui::get(padM).rebuild = [](ui::Menu& m) { bindRows(m, true); };
    g_menu = id;
    g_libM = ui::create("Library", "builder_library");
    g_shelvesM = ui::create("Category", "builder_shelves");
    g_itemsM = ui::create("Items", "builder_items");
    g_libFavM = ui::create("Favorites", "builder_favorites");
    g_recentM = ui::create("Recently Placed", "builder_recent");
    g_libSearchM = ui::create("Search Everything", "builder_search");
    g_scenesM = ui::create("Scenes", "builder_scenes");
    g_sceneM = ui::create("Scene", "builder_scene");
    ui::get(g_libM).rebuild = libraryRows;
    ui::get(g_shelvesM).rebuild = shelfRows;
    ui::get(g_itemsM).rebuild = itemRows;
    ui::get(g_libFavM).rebuild = favoriteRows;
    ui::get(g_recentM).rebuild = recentRows;
    ui::get(g_libSearchM).rebuild = searchRows;
    ui::get(g_scenesM).rebuild = sceneListRows;
    ui::get(g_sceneM).rebuild = sceneRows;
    ui::get(id)
        .action("Start Builder Mode", "Fly the Free Cam and build: a ghost of the chosen object, vehicle or ped sits where the crosshair "
                "points and one press puts it there. Move & Edit picks up what's already there. Closes the menu.", [] {
                    setActive(!g_on);
                    if (g_on) ui::close();
                })
        .val([] { return g_on ? std::string("on") : ui::keyName(ui::hotkey(ui::Hotkey::Builder)); })
        .link("Library", g_libM, "Every vehicle, ped, animal and object, with search and favorites: pick one and Builder starts holding it. "
              "While you build, B opens it (L3 on a controller).")
        .link("Scenes", g_scenesM, "Save what you've built, and load it again any time: where it was, or where you are.")
        .toggle("Snap to Surfaces", &g_snap, "On: things sit on whatever the crosshair is on. Off: they float in front of the camera.")
        .real("Float Distance", &g_floatDist, 2.f, 40.f, 1.f, "%.0f m", "How far in front of the camera things float when Snap is off.")
        .integer("Turn Speed", &g_turnSpeed, 15, 360, 15, "%d\xC2\xB0/s", "How fast held turn, tilt and roll keys turn things (Alt: a fifth, Shift: double).")
        .toggle("Freeze Placed Objects", &g_freezeObjects, "Objects stay exactly where you put them, even in the air. Off: they fall and can be knocked over.")
        .toggle("Placed Peds Stand Still", &g_pedsStill, "Peds you place stay where they are and ignore what goes on. Off: they go about their day.")
        .link("Keyboard & Mouse", keysM, "Every Builder key, each one changeable.")
        .link("Controller", padM, "Every Builder button, each one changeable. Left stick flies, right stick looks, triggers go down and up.")
        .action("Undo Last", "Takes back the last thing you placed or moved.", [] { undo(); })
        .info("Placed This Session", "How many things Builder has placed since the game started.", [] { return util::fmt("%d", g_placedCount); });
    return id;
}

const persist::Reg kPrefs([] {
    persist::addBool("builder_snap", &g_snap);
    persist::addBool("builder_freeze_objects", &g_freezeObjects);
    persist::addBool("builder_peds_still", &g_pedsStill);
    persist::addFloat("builder_float_distance", &g_floatDist, 2.f, 40.f);
    persist::addInt("builder_turn_speed", &g_turnSpeed, 15, 360);
    static std::string names[aCount * 2];  // persist keeps the pointers
    for (int a = 0; a < aCount; ++a) {
        names[a * 2] = std::string("builder_key_") + kBinds[a].ini;
        names[a * 2 + 1] = std::string("builder_pad_") + kBinds[a].ini;
        persist::addInt(names[a * 2].c_str(), &g_key[a], 0, 255);
        persist::addInt(names[a * 2 + 1].c_str(), &g_pad[a], 0, 255);
    }
});

}  // namespace builder
