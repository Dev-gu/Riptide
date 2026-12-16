// Riptide - Free Cam (detached freecam), Ghost Observer, and the Free Cam key (F10 / Shift / Ctrl).
//
// Script camera mode (EXP): CREATE_CAMERA + RENDER_SCRIPT_CAMS. The camera-type hash GTA VI scripts pass
// is not public, so Kerosene tries a few (DEFAULT_SCRIPTED_CAMERA first, as in GTA V) and checks that the
// camera really renders (IS_CAM_RENDERING, or the rendered camera sitting where we put it). The hash that
// works is saved in settings.ini (freecam_cam_hash); you can also set one you captured with the ViceHook
// console ("trace CREATE_CAMERA" during a cutscene).
// Fallback mode: when no script camera renders, the freecam flies an invisible, frozen, collision-free
// player (ViceMenu's no-clip natives, tested in game) and puts you back where you started on exit.
// Mouse look: the keyboard is blocked from the game while flying but the mouse isn't, so the gameplay
// camera keeps turning with the mouse; the freecam follows its rotation changes. Pad sticks and triggers
// are read through util::padState. 0.12.0: the game gets none of the pad while flying (pads::keepCameraPad), so your
// frozen character no longer walks on the spot with the left stick, and the right stick turns the freecam itself.
#include "kerosene.h"
#include "persist.h"

namespace freecam {
namespace {
enum Mode { OFF, SCRIPTCAM, NOCLIP };
Mode g_mode = OFF;
bool g_wantOn = false, g_ghost = false, g_verified = false;
int g_cam = -1;
size_t g_candidate = 0;
std::vector<uint32_t> g_hashes;
double g_verifyAt = 0;
Vector3 g_pos, g_start;
float g_yaw = 0, g_pitch = 0;  // degrees
float g_speed = 1.0f, g_fov = 60.f;
Vector3 g_lastGpRot;
bool g_haveGpRot = false;
player::State g_preGhost;
bool g_builder = false;  // Builder Mode drives: its own keys replace the arrows, Q/E and Z/X
const wchar_t* kStateFile = L"state.ini";

float stick(SHORT v) {
    float f = float(v) / 32767.f;
    return std::fabs(f) < 0.18f ? 0.f : f;
}
// A look stick (0.12.0): past the dead zone, rescaled to 0..1 and curved, so small moves aim finely.
float lookStick(SHORT v) {
    const float f = std::clamp(float(v) / 32767.f, -1.f, 1.f), a = std::fabs(f);
    if (a < 0.15f) return 0.f;
    const float k = (a - 0.15f) / 0.85f;
    return std::copysign(k * (0.35f + 0.65f * k * k), f);
}
bool g_ownRightStick = false;  // the right stick is the freecam's (the game doesn't get it: pads::keepCameraPad)

void saveState(bool on) {
    util::Ini ini;
    ini.load(util::dataDir() + kStateFile);
    ini.seti("freecam_active", on ? 1 : 0);
    ini.seti("freecam_mode", int(g_mode));
    ini.save(util::dataDir() + kStateFile, "# Riptide runtime state (used to recover after a hot reload)\n");
}

float toGame(float deg) { return game::rotIsDegrees() ? deg : deg * 0.01745329252f; }
float toDeg(float v) { return game::rotIsDegrees() ? v : v * 57.2957795f; }
float wrap180(float a) {
    while (a > 180.f) a -= 360.f;
    while (a < -180.f) a += 360.f;
    return a;
}

void applyCam() {
    if (g_mode != SCRIPTCAM || g_cam < 0) return;
    CAM::SET_CAM_COORD(g_cam, g_pos, FALSE);
    CAM::SET_CAM_ROT(g_cam, game::vec(toGame(g_pitch), 0.f, toGame(g_yaw)), 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, g_fov);
}

void destroyCam() {
    if (g_cam >= 0) {
        CAM::SET_CAM_ACTIVE(g_cam, FALSE);
        CAM::DESTROY_CAM(g_cam, FALSE);
    }
    g_cam = -1;
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
}

bool tryCandidate() {
    while (g_candidate < g_hashes.size()) {
        uint32_t h = g_hashes[g_candidate++];
        int cam = CAM::CREATE_CAMERA(h, FALSE);
        if (cam < 0) continue;
        g_cam = cam;
        CAM::SET_CAM_ACTIVE(g_cam, TRUE);
        applyCam();
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        g_verifyAt = util::now() + 0.4;
        g_verified = false;
        util::log("freecam: trying camera type 0x%08X (handle %d)", h, cam);
        return true;
    }
    return false;
}

void enterNoclip() {
    g_mode = NOCLIP;
    Ped p = game::me();
    g_pos = game::coords(p);
    ENTITY::SET_ENTITY_COLLISION(p, FALSE, FALSE, FALSE);
    util::notify("Freecam: using no-clip mode (the script camera didn't render). Your character returns on exit.");
}

void start() {
    Ped p = game::me();
    if (!p.valid()) return;
    g_start = game::coords(p);
    Vector3 gp = CAM::GET_GAMEPLAY_CAM_COORD(), gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
    g_pos = gp;
    g_yaw = toDeg(gr.z);
    g_pitch = toDeg(gr.x);
    g_haveGpRot = false;
    g_hashes.clear();
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    uint32_t saved = uint32_t(strtoul(ini.get("freecam_cam_hash", "0").c_str(), nullptr, 0));
    if (saved) g_hashes.push_back(saved);
    for (const char* n : {"DEFAULT_SCRIPTED_CAMERA", "DEFAULT_SCRIPTED_FLY_CAMERA"}) {
        uint32_t h = util::joaat(n);
        if (std::find(g_hashes.begin(), g_hashes.end(), h) == g_hashes.end()) g_hashes.push_back(h);
    }
    g_candidate = 0;
    g_mode = SCRIPTCAM;
    if (!ui::settings.experimental || !game::nativeOk(0x15B993B9A8320786ull) || !tryCandidate()) enterNoclip();
    saveState(true);
}

void stop() {
    Ped p = game::me();
    if (g_mode == SCRIPTCAM) {
        destroyCam();
        STREAMING::CLEAR_FOCUS();
    } else if (g_mode == NOCLIP && p.valid()) {
        ENTITY::SET_ENTITY_COLLISION(p, TRUE, TRUE, FALSE);
        game::teleport(p, g_start);
    }
    if (p.valid()) {
        if (!player::state().freeze) ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
        if (!player::state().invisible) ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    }
    g_mode = OFF;
    saveState(false);
}

// After Move Player to Camera: kept from harm (and from ragdolling) until on the ground, for up to 8 s.
Ped g_landPed;
double g_landUntil = 0;
void guardLanding(const Ped& p, double now) {
    g_landPed = p;
    g_landUntil = now + 8.0;
    ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
    PED::SET_PED_CAN_RAGDOLL(p, FALSE);
}
void tickLanding(double now) {
    if (!g_landUntil) return;
    const bool alive = game::exists(g_landPed);
    if (alive && now < g_landUntil && (ENTITY::IS_ENTITY_IN_AIR(g_landPed) || now < g_landUntil - 7.5)) return;
    if (alive && !player::state().god) ENTITY::SET_ENTITY_INVINCIBLE(g_landPed, FALSE);  // God Mode keeps its own on
    if (alive && !player::state().noRagdoll) PED::SET_PED_CAN_RAGDOLL(g_landPed, TRUE);
    g_landPed = Ped{};
    g_landUntil = 0;
}

void move(float dt) {
    // Look: follow the gameplay camera's rotation changes (mouse / right stick), plus arrow keys.
    Vector3 gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
    if (g_haveGpRot) {
        g_yaw += wrap180(toDeg(gr.z) - toDeg(g_lastGpRot.z));
        g_pitch += toDeg(gr.x) - toDeg(g_lastGpRot.x);
    }
    g_lastGpRot = gr;
    g_haveGpRot = true;
    if (!ui::isOpen() && !g_builder) {
        float turn = 90.f * dt;
        if (ui::keyDown(VK_LEFT)) g_yaw += turn;
        if (ui::keyDown(VK_RIGHT)) g_yaw -= turn;
        if (ui::keyDown(VK_UP)) g_pitch += turn;
        if (ui::keyDown(VK_DOWN)) g_pitch -= turn;
    }
    g_yaw = wrap180(g_yaw);
    g_pitch = std::max(-89.f, std::min(89.f, g_pitch));

    // Move
    float fwd = 0, side = 0, up = 0;
    bool typing = ui::textInputActive();
    if (!typing) {
        fwd += (ui::keyDown('W') ? 1.f : 0.f) - (ui::keyDown('S') ? 1.f : 0.f);
        side += (ui::keyDown('D') ? 1.f : 0.f) - (ui::keyDown('A') ? 1.f : 0.f);
        if (g_builder) {
            up += (ui::keyDown(VK_SPACE) ? 1.f : 0.f) - (ui::keyDown(VK_CONTROL) ? 1.f : 0.f);
        } else {
            up += ((ui::keyDown(VK_SPACE) || ui::keyDown('E')) ? 1.f : 0.f) - ((ui::keyDown(VK_CONTROL) || ui::keyDown('Q')) ? 1.f : 0.f);
            if (ui::keyDown('Z')) g_fov = std::max(10.f, g_fov - 40.f * dt);
            if (ui::keyDown('X')) g_fov = std::min(120.f, g_fov + 40.f * dt);
        }
    }
    util::Pad pad;
    if (util::padState(&pad)) {
        fwd += stick(pad.ly);
        side += stick(pad.lx);
        up += float(pad.rightTrigger) / 255.f - float(pad.leftTrigger) / 255.f;
        if (g_ownRightStick) {  // turn faster the wider the view
            const float k = g_fov / 60.f;
            g_yaw = wrap180(g_yaw - lookStick(pad.rx) * 150.f * k * dt);
            g_pitch = std::max(-89.f, std::min(89.f, g_pitch + lookStick(pad.ry) * 100.f * k * dt));
        }
    }
    fwd = std::max(-1.f, std::min(1.f, fwd));
    side = std::max(-1.f, std::min(1.f, side));
    up = std::max(-1.f, std::min(1.f, up));
    float mult = (ui::keyDown(VK_SHIFT) ? 4.f : 1.f) * (ui::keyDown(VK_MENU) ? 0.25f : 1.f);
    float v = 10.f * g_speed * mult * dt;
    const float k = 0.01745329252f;
    Vector3 f = game::vec(-std::sin(g_yaw * k) * std::cos(g_pitch * k), std::cos(g_yaw * k) * std::cos(g_pitch * k), std::sin(g_pitch * k));
    Vector3 r = game::vec(std::cos(g_yaw * k), std::sin(g_yaw * k), 0.f);
    g_pos.x += (f.x * fwd + r.x * side) * v;
    g_pos.y += (f.y * fwd + r.y * side) * v;
    g_pos.z += (f.z * fwd + up) * v;
}
}  // namespace

bool active() { return g_mode != OFF; }
bool ghostOn() { return g_ghost; }
bool position(Vector3* out) {
    if (g_mode == OFF) return false;
    *out = g_mode == NOCLIP ? game::coords(game::me()) : g_pos;
    return true;
}

void setActive(bool on) { g_wantOn = on; }
void builderInput(bool on) { g_builder = on; }

// Move Player to Camera (Ctrl + the Free Cam key, or the menu row): you land where the camera is and the free cam
// ends. Kept from harm until you're on the ground.
void moveToCamera() {
    Vector3 at;
    if (!position(&at)) return util::notify("Turn the Free Cam on first (%s), fly to the spot, then move there",
                                            ui::keyName(ui::hotkey(ui::Hotkey::Freecam)).c_str());
    const bool wasNoclip = g_mode == NOCLIP;
    if (!wasNoclip) bookmarks::rememberSpot();  // in no-clip your own spot is already the camera
    if (g_ghost) ghost(false);                    // ends the free cam too
    g_start = at;                                 // no-clip mode returns you to the start on exit: make that here
    g_wantOn = false;
    if (g_mode != OFF) stop();
    Ped p = game::me();
    game::teleport(p, at);
    guardLanding(p, util::now());
    util::notify("Moved you to the camera");
}

void ghost(bool on) {
    if (on == g_ghost) return;
    player::State& s = player::state();
    if (on) {
        g_preGhost = s;
        s.freeze = s.invisible = s.everyoneIgnore = s.policeIgnore = true;
        g_ghost = true;
        g_wantOn = true;
        util::notify("Ghost Observer on: frozen, invisible, ignored, freecam");
    } else {
        player::State ghostState = s;
        s.freeze = g_preGhost.freeze;
        s.invisible = g_preGhost.invisible;
        s.everyoneIgnore = g_preGhost.everyoneIgnore;
        s.policeIgnore = g_preGhost.policeIgnore;
        player::applyOffs(ghostState);
        g_ghost = false;
        g_wantOn = false;
        util::notify("Ghost Observer off");
    }
}

void recoverAfterReload() {
    util::Ini ini;
    if (!ini.load(util::dataDir() + kStateFile) || ini.geti("freecam_active", 0) == 0) return;
    // The plugin was unloaded (hot reload or crash) while flying: give the player back a normal camera.
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    STREAMING::CLEAR_FOCUS();
    Ped p = game::me();
    if (p.valid()) {
        ENTITY::SET_ENTITY_COLLISION(p, TRUE, TRUE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
        ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    }
    saveState(false);
    util::log("recovered the camera after an unload during freecam");
}

int buildMenu() {
    int id = ui::create("Free Cam & No Clip", "creator_freecam");
    ui::get(id)
        .toggle("Free Cam", &g_wantOn,
                "Fly the camera while your character stays put. F10 by default (Shift+F10 No Clip, Ctrl+F10 move there). "
                "WASD move, Space/E up, Ctrl/Q down, Shift fast, Alt slow, mouse look, Z/X zoom. Pad: left stick, triggers.",
                [] { util::notify(g_wantOn ? "Free Cam on" : "Free Cam off"); })
        .noSave()  // never on by itself at a game start (Remember Options)
        .action("Move Player to Camera", "Puts your character where the free cam is and ends the free cam. You can't get hurt until "
                "you've landed. Hotkey: Ctrl+F10 unless changed. Undo Last Teleport takes you back.",
                [] { moveToCamera(); })
        .real("Flight Speed", &g_speed, 0.1f, 10.0f, 0.1f, "%.1fx", "Base speed 10 m/s times this. Hold to scroll fast.")
        .real("FOV", &g_fov, 10.f, 120.f, 1.f, "%.0f\xC2\xB0", "Free cam field of view (Z / X while flying).")
        .info("Camera Mode", "A script camera (your character stays put), or the no-clip fallback when none renders.", [] {
            return g_mode == OFF ? std::string("off") : g_mode == SCRIPTCAM ? (g_verified ? "script camera" : "checking...") : "no-clip";
        });
    return id;
}

void ghostRow(ui::Menu& m) {
    m.toggle("Ghost Observer Mode", &g_ghost,
             "One click: freeze + invisible + everyone and police ignore you + free cam. Hotkey: F6 under darner unless changed.",
             [] { bool want = g_ghost; g_ghost = !want; ghost(want); });
}

void tick(double now, float dt) {
    // Hotkey (Menu Settings > Hotkeys; F6 under darner unless changed) toggles Ghost Observer.
    if (ui::hotkeyPressed(ui::Hotkey::Ghost)) ghost(!g_ghost);
    if (ui::hotkeyPressed(ui::Hotkey::TeleportLook) && bookmarks::lookTeleportOn() && !ui::isOpen())
        bookmarks::teleportToLook();
    // The Free Cam key (F10 unless changed): alone, the detached free cam on / off; with Shift, No Clip on / off; with Ctrl,
    // Move Player to Camera (as the owner's Free Cam mod did).
    if (ui::hotkeyPressed(ui::Hotkey::Freecam)) {
        const bool ctrl = ui::keyDown(VK_CONTROL) || ui::keyDown(VK_LCONTROL) || ui::keyDown(VK_RCONTROL);
        const bool shift = ui::keyDown(VK_SHIFT) || ui::keyDown(VK_LSHIFT) || ui::keyDown(VK_RSHIFT);
        if (ctrl) {
            moveToCamera();
        } else if (shift) {
            const bool on = noclip::active();
            if (g_ghost) ghost(false);
            g_wantOn = false;
            if (g_mode != OFF) stop();
            if (on) noclip::off();
            else noclip::setActive(true);
            util::notify(on ? "No Clip off" : "No Clip on");
        } else if (g_ghost) {
            ghost(false);
        } else {
            g_wantOn = !g_wantOn;
            util::notify(g_wantOn ? "Free Cam on" : "Free Cam off");
        }
    }
    tickLanding(now);

    if (g_wantOn && g_mode == OFF) start();
    if (!g_wantOn && g_mode != OFF) stop();
    if (g_mode == OFF) return;

    Ped p = game::me();
    if (!p.valid()) return;
    pads::block(VH_BLOCK_KEYBOARD);  // WASD must not walk the character
    // Nor the left stick (0.12.0). With the script camera the right stick turns the freecam, not the game's camera; the
    // no-clip fallback looks through the game's camera, so that keeps the right stick.
    pads::keepCameraPad(g_mode == SCRIPTCAM);
    g_ownRightStick = g_mode == SCRIPTCAM && pads::cameraPadKept();
    ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
    move(dt);

    if (g_mode == SCRIPTCAM) {
        applyCam();
        STREAMING::SET_FOCUS_POS_AND_VEL(g_pos, game::vec(0, 0, 0));  // stream the world around the camera
        if (!g_verified && now >= g_verifyAt) {
            Vector3 rc = CAM::GET_FINAL_RENDERED_CAM_COORD();
            if (CAM::IS_CAM_RENDERING(g_cam) || game::dist(rc, g_pos) < 2.0f) {
                g_verified = true;
                util::Ini ini;
                ini.load(util::dataDir() + L"settings.ini");
                ini.set("freecam_cam_hash", util::fmt("0x%08X", g_hashes[g_candidate - 1]));
                ini.save(util::dataDir() + L"settings.ini", nullptr);
                util::log("freecam: camera type 0x%08X renders", g_hashes[g_candidate - 1]);
            } else {
                CAM::SET_CAM_ACTIVE(g_cam, FALSE);
                CAM::DESTROY_CAM(g_cam, FALSE);
                g_cam = -1;
                if (!tryCandidate()) {
                    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
                    STREAMING::CLEAR_FOCUS();
                    enterNoclip();
                    saveState(true);
                }
            }
        }
    } else {  // NOCLIP
        ENTITY::SET_ENTITY_VISIBLE(p, FALSE);
        ENTITY::SET_ENTITY_COLLISION(p, FALSE, FALSE, FALSE);
        game::teleport(p, g_pos);
    }
}

void drawHud() {
    if (g_mode == OFF || g_builder || ui::hidden() || ui::isOpen()) return;
    const std::string fk = ui::keyName(ui::hotkey(ui::Hotkey::Freecam));
    std::string s = g_ghost ? util::fmt("GHOST OBSERVER %s   speed %.1fx   FOV %.0f   |   WASD move  Space/Ctrl up/down  Shift fast  Z/X zoom  %s exit",
                                        g_mode == NOCLIP ? "(no-clip)" : "", g_speed, g_fov, ui::keyName(ui::hotkey(ui::Hotkey::Ghost)).c_str())
                            : util::fmt("FREE CAM %s   speed %.1fx   FOV %.0f   |   WASD move  Space/Ctrl up/down  Shift fast  Z/X zoom  Ctrl+%s move here  %s exit",
                                        g_mode == NOCLIP ? "(no-clip)" : "", g_speed, g_fov, fk.c_str(), fk.c_str());
    float w = float(util::utf8Len(s)) * 0.0125f * 0.56f / ui::winAspect() + ui::PX(24);
    ui::rect(0.5f - w * 0.5f, 0.955f, w, ui::PY(24), 0x06111EB0);
    ui::rect(0.5f - w * 0.5f, 0.955f, w, ui::PY(2), ui::accent());
    ui::text(s, 0.5f, 0.955f + ui::PY(13), 0.0125f, 0xE3F1F8FF, 1);
}

// Saved and loaded by themselves (persist.h): the options, not the momentary effects.
const persist::Reg kPrefs([] {
    persist::addFloat("freecam_speed", &g_speed, 0.1f, 10.f);
    persist::addFloat("freecam_fov", &g_fov, 10.f, 120.f);
});

}  // namespace freecam
