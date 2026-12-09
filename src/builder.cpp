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

namespace builder {
namespace {

enum Mode { kObjects, kVehicles, kPeds, kEdit, kModeCount };
const char* const kModeName[kModeCount] = {"OBJECTS", "VEHICLES", "PEDS", "MOVE & EDIT"};

// ---- controls -------------------------------------------------------------------------------------------------
enum Act {
    aPlace, aDelete, aMode, aNext, aPrev, aNextShelf, aPrevShelf, aTurnL, aTurnR, aRaise, aLower, aTiltF, aTiltB,
    aRollL, aRollR, aFlip, aReset, aCopy, aUndo, aSnap, aExit, aCount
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
    {"Next Shelf", "next_shelf", VK_OEM_PERIOD, VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON, "The next category (Super, Sports, Muscle...)."},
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
std::string g_flash;         // a short line under the panel ("Placed Emerus")
double g_flashUntil = 0;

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
std::vector<objects::Shelf> modelShelves(models::Kind kind) {
    std::vector<objects::Shelf> out;
    const auto& list = models::list(kind);
    for (const models::Category& c : models::categories(kind)) {
        objects::Shelf s{c.name, {}};
        for (int i : c.items) {
            if (i < 0 || i >= int(list.size()) || list[size_t(i)].state < 0) continue;
            s.items.push_back({models::prettyName(list[size_t(i)].name), list[size_t(i)].key});
        }
        if (!s.items.empty()) out.push_back(std::move(s));
    }
    return out;
}

void refreshCatalog(double now, bool force) {
    if (!force && now < g_catAt) return;
    g_catAt = now + 3.0;
    g_cat[kObjects] = objects::catalog();
    if (g_cat[kVehicles].empty() || force) g_cat[kVehicles] = modelShelves(models::VEHICLES);
    if (g_cat[kPeds].empty() || force) g_cat[kPeds] = modelShelves(models::PEDS);
    for (int m = 0; m < 3; ++m) {
        if (!g_copies[m].empty()) {
            objects::Shelf s{"Copied", g_copies[m]};
            g_cat[m].insert(g_cat[m].begin(), s);
        }
        if (g_cat[m].empty()) { g_shelf[m] = g_item[m] = 0; continue; }
        g_shelf[m] = std::clamp(g_shelf[m], 0, int(g_cat[m].size()) - 1);
        g_item[m] = std::clamp(g_item[m], 0, int(g_cat[m][size_t(g_shelf[m])].items.size()) - 1);
    }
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

void makeGhost(uint64_t key, int mode) {
    g_ghostJob = true;
    jobs::post("Builder ghost", [key, mode] {
        struct Done { ~Done() { g_ghostJob = false; } } done;
        if (g_want != key || !g_on) return;
        if (!game::loadModel(key, 5000)) { g_failed = key; return; }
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
        place::notePreview(kGhostVar, g_ghost, key);
    });
}

void tickGhost(double now) {
    const auto* it = current();
    const uint64_t want = (it && !g_held.valid()) ? it->second : 0;
    if (want != g_want) {
        g_want = want;
        g_wantSince = now;
        if (want != g_failed) g_failed = 0;
    }
    if (game::exists(g_ghost) && g_ghostKey != g_want) dropGhost();
    if (!game::exists(g_ghost)) g_ghost = Entity{};
    if (g_want && !g_ghost.valid() && !g_ghostJob && g_want != g_failed && now - g_wantSince > 0.2 && !jobs::busy())
        makeGhost(g_want, g_mode);
    if (game::exists(g_ghost)) place::pose(g_ghost, target(g_ghostKey), 0.f, adjust());
}

// ---- actions ----------------------------------------------------------------------------------------------------
void placeGhost() {
    if (!game::exists(g_ghost)) {
        if (g_want && g_want == g_failed) flash("The game wouldn't make that one: pick another");
        return;
    }
    Entity e = g_ghost;
    g_ghost = Entity{};
    g_ghostKey = 0;
    place::notePreview(kGhostVar, g_ghost, 0);
    ENTITY::RESET_ENTITY_ALPHA(e);
    ENTITY::SET_ENTITY_COLLISION(e, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(e, FALSE);
    if (g_mode == kObjects) {
        ENTITY::FREEZE_ENTITY_POSITION(e, g_freezeObjects ? TRUE : FALSE);
    } else if (g_mode == kVehicles) {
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
    flash("Placed " + (it ? it->first : std::string("it")));
    util::log("builder: placed %s at (%.1f, %.1f, %.1f) turn %.0f tilt %.0f roll %.0f", it ? it->first.c_str() : "?",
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

void letGo(bool keepThere) {
    if (!game::exists(g_held)) { g_held = Entity{}; return; }
    Entity e = g_held;
    g_held = Entity{};
    if (!keepThere) {
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, g_heldFromPos, FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_ROTATION(e, g_heldFromRot, 2, FALSE);
    } else {
        g_undo.push_back({e, false, g_heldFromPos, g_heldFromRot});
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
    auto& c = g_copies[mode];
    c.erase(std::remove_if(c.begin(), c.end(), [&](const auto& x) { return x.second == key; }), c.end());
    c.insert(c.begin(), {name, key});
    if (c.size() > 20) c.pop_back();
    readRotation(g_hover);
    g_mode = mode;
    refreshCatalog(util::now(), true);
    g_shelf[mode] = 0;
    g_item[mode] = 0;
    flash("Copied " + name);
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
    const float w = 0.44f, x = 0.5f - w * 0.5f, y = 0.80f, h = ui::PY(118);
    ui::rect(x, y, w, h, 0x0A0D18E0);
    ui::rect(x, y, w, ui::PY(3), ui::accent());
    ui::rect(x, y + h - ui::PY(2), w, ui::PY(2), ui::accent2());
    // Mode tabs
    const float tabW = w / kModeCount;
    for (int m = 0; m < kModeCount; ++m) {
        const bool on = m == g_mode;
        const float tx = x + tabW * float(m);
        if (on) ui::rect(tx + ui::PX(8), y + ui::PY(27), tabW - ui::PX(16), ui::PY(2), ui::accent());
        ui::text(kModeName[m], tx + tabW * 0.5f, y + ui::PY(16), 0.0115f, on ? 0xFFFFFFFF : 0x8A93A8FF, 1);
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
        if (g_cat[g_mode].size() > 1)
            shelf = bindLabel(aPrevShelf) + " \xE2\x80\xB9   " + shelf + util::fmt("   (shelf %d of %d)", g_shelf[g_mode] + 1, int(g_cat[g_mode].size())) +
                    "   \xE2\x80\xBA " + bindLabel(aNextShelf);
        item = "\xE2\x80\xB9  " + it->first + "  \xE2\x80\xBA";
        if (g_want && g_want == g_failed) item += "   (the game won't make this one)";
        else if (!game::exists(g_ghost)) item += "   loading...";
    } else {
        shelf = "NOTHING ON THIS SHELF";
        item = g_mode == kObjects ? "Scan around you or save objects in the Object Spawner first" : "No models loaded yet";
    }
    ui::text(shelf, 0.5f, y + ui::PY(42), 0.0105f, 0x9FB4D6FF, 1);
    ui::text(item, 0.5f, y + ui::PY(62), 0.0145f, 0xFFFFFFFF, 1);
    ui::text(util::fmt("Turn %+.0f\xC2\xB0   Tilt %+.0f\xC2\xB0   Roll %+.0f\xC2\xB0   Height %+.1f m   %s   Placed %d", g_turn, g_tilt,
                       g_roll, g_raise, g_snap ? "On surfaces" : "Floating", g_placedCount),
             0.5f, y + ui::PY(82), 0.0105f, 0xC8D2E6FF, 1);
    auto k = [](int a) { return bindLabel(a); };
    std::string hints = k(aPlace) + (g_mode == kEdit ? " Pick/Drop   " : " Place   ") + k(aTurnL) + "/" + k(aTurnR) + " Turn   " +
                        k(aRaise) + "/" + k(aLower) + " Height   ";
    if (!ui::usingPad()) hints += k(aTiltF) + "/" + k(aTiltB) + " Tilt   " + k(aRollL) + "/" + k(aRollR) + " Roll   ";
    hints += k(aFlip) + " Flip   " + k(aPrev) + "/" + k(aNext) + " Item   " + k(aPrevShelf) + "/" + k(aNextShelf) + " Shelf   " + k(aMode) + " Mode   " + k(aDelete) + " Delete   " +
             k(aExit) + " Exit";
    ui::text(hints, 0.5f, y + ui::PY(102), 0.0095f, 0x8A93A8FF, 1);
    if (util::now() < g_flashUntil && !g_flash.empty()) {
        const float fw = textW(g_flash, 0.012f) + ui::PX(24);
        ui::rect(0.5f - fw * 0.5f, y - ui::PY(34), fw, ui::PY(24), 0x0A0D18D0);
        ui::rect(0.5f - fw * 0.5f, y - ui::PY(34), ui::PX(3), ui::PY(24), ui::accent());
        ui::text(g_flash, 0.5f, y - ui::PY(22), 0.012f, 0xFFFFFFFF, 1);
    }
}

void drawBoxes() {
    const float thick = 2.f;
    if (game::exists(g_held)) hitbox::drawEntity(toHandle(g_held), 0xFFC14AFF, 1, thick);
    else if (game::exists(g_ghost)) hitbox::drawEntity(toHandle(g_ghost), 0x4CE6FFFF, 1, thick);
    if (pickable(g_hover)) hitbox::drawEntity(toHandle(g_hover), g_mode == kEdit ? 0xFFFFFFFF : 0xFFFFFF80, 1, g_mode == kEdit ? thick : 1.f);
}

// ---- Controls pages ---------------------------------------------------------------------------------------------
int g_waiting = -1;  // which row waits for a key: action, +100 for the pad
void bindRows(ui::Menu& m, bool pad) {
    for (int a = 0; a < aCount; ++a) {
        if (a == aExit && !pad) {
            m.info("Exit Builder Mode", "On the keyboard, the Builder Mode hotkey leaves it: change that one in Menu Settings > Hotkeys.",
                   [] { return ui::keyName(ui::hotkey(ui::Hotkey::Builder)); });
            continue;
        }
        const int slot = a + (pad ? 100 : 0);
        m.action(kBinds[a].label, std::string(kBinds[a].desc) + (pad ? " Press this, then the controller button you want (Esc cancels)."
                                                                       : " Press this, then the key or mouse button you want (Esc cancels)."),
                 [a, pad, slot] {
                     g_waiting = slot;
                     ui::refresh();
                     ui::captureAnyKey([a, pad](int vk) {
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
    if (g_on) {
        g_on = false;
        stop();
    }
    dropGhost();
}

void tick(double now, float dt) {
    static bool recovered = false;
    if (!recovered) { recovered = true; place::recoverPreview(kGhostVar); }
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
    if (!ui::isOpen() && !typing) {
        blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
        PLAYER::DISABLE_PLAYER_FIRING(game::player(), TRUE);
        aim();
        input(dt);
    } else {
        for (bool& w : g_was) w = true;  // what was pressed for the menu does nothing here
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
    util::log("lab: builder %s mode %s item %s ghost %s held %s hover %s aim %s (%.1f, %.1f, %.1f) turn %.0f tilt %.0f roll %.0f raise %.1f placed %d undo %d",
              g_on ? "on" : "off", kModeName[g_mode], it ? it->first.c_str() : "-", game::exists(g_ghost) ? "yes" : "no",
              game::exists(g_held) ? "yes" : "no", pickable(g_hover) ? util::fmt("%016llX", (unsigned long long)game::modelOf(g_hover)).c_str() : "-",
              g_aimHit ? "hit" : "miss", g_aimAt.x, g_aimAt.y, g_aimAt.z, g_turn, g_tilt, g_roll, g_raise, g_placedCount, int(g_undo.size()));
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
    const int pickM = ui::create("Choose an Object", "builder_pick");
    ui::get(pickM).rebuild = [](ui::Menu& m) {
        // Every object Builder can place, saved ones first: pick one and Builder starts with it in hand.
        const auto cat = objects::catalog();
        for (size_t sh = 0; sh < cat.size(); ++sh) {
            for (size_t i = 0; i < cat[sh].items.size(); ++i) {
                const uint64_t key = cat[sh].items[i].second;
                m.action(cat[sh].items[i].first, cat[sh].name + ": start Builder Mode holding this one.", [key] {
                    g_mode = kObjects;
                    refreshCatalog(util::now(), true);
                    for (size_t a = 0; a < g_cat[kObjects].size(); ++a)
                        for (size_t b = 0; b < g_cat[kObjects][a].items.size(); ++b)
                            if (g_cat[kObjects][a].items[b].second == key) { g_shelf[kObjects] = int(a); g_item[kObjects] = int(b); }
                    if (!g_on) setActive(true);
                    ui::close();
                });
            }
        }
        if (cat.empty()) m.info("Nothing Yet", "Save objects on the Object Spawner page, or scan around you there.");
    };
    ui::get(id)
        .action("Start Builder Mode", "Fly the Free Cam and build: a ghost of the chosen object, vehicle or ped sits where the crosshair "
                "points and one press puts it there. Move & Edit picks up what's already there. Closes the menu.", [] {
                    setActive(!g_on);
                    if (g_on) ui::close();
                })
        .val([] { return g_on ? std::string("on") : ui::keyName(ui::hotkey(ui::Hotkey::Builder)); })
        .link("Choose an Object", pickM, "Your saved objects, the rocks and the last scan: pick one and Builder starts holding it. "
              "In Builder, , and . change the shelf, [ and ] the item.")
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
