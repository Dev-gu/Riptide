// Kerosene - developer lab: a command file for testing features in a running game without a menu.
//
// Write commands to mods\Kerosene\lab.run (one per line); they run in order on the worker fiber each time
// the file changes. Results go to ViceHook.log, prefixed "lab:". Nothing here runs unless that file exists.
//
// Developer builds only (0.12.0): `build.bat lab` (or build_lab.cmd) defines KEROSENE_LAB and builds it in; a plain
// build.bat and release.bat leave it out. A plugin that takes commands from a file, captures the screen (GetDC,
// StretchBlt, PrintWindow) and presses keys (SendInput) is what antivirus engines flag as remote-control malware, and
// every player's game checked for lab.run every 3 s. release.bat refuses a Kerosene.asi that still imports SendInput,
// PrintWindow or StretchBlt. Without KEROSENE_LAB, lab::tick only says once that a lab.run it finds is ignored.
//
//   shot NAME            save the game window as Kerosene\lab\NAME.bmp (960 px wide)
//   key VK MS            hold a key (hex or decimal virtual-key code) for MS milliseconds
//   wait MS              wait
//   state                log the player ped, its model, position, camera position, visibility
//   vpresets [T] / vpreset HASH [T] / vitems [T]   vehicle presets (vehpresets.cpp): the presets of the car's kit, apply
//                        one (a police preset makes a police car), its kit and parts. T: myveh (driving) or $veh (vcreate)
//   vcreate myveh        a vehicle of the model you're in
//   tpg X Y [Z]          the menu's teleport landing (teleport.cpp): the ground under X Y, or with Z that exact spot
//   loc ID|NAME          a Locations teleport, as from the menu (L1848, or the place's exact name)
//   tpcheck [CAT|ID] [FIRST] [COUNT]  teleport to every place of a category (part of its name: nature, shops; all), stand
//                        1.5 s at each and log "tpcheck:" lines (landed / water / no ground / sank, ms) and a summary.
//                        tpcheck nature checks the 140 Nature & Landmarks places (~5 min)
//   create MODEL         create a ped 3 m in front (name or 0x key); logs its reference as $ped
//   vcreate MODEL        create a vehicle 6 m in front (name or 0x key, default cheetah2), kept as $veh. Targets also take myveh
//   vplace [MODEL]       Vehicle Spawner placement, nothing made: the model's size (GET_MODEL_DIMENSIONS), the nearest road node
//                        (GET_CLOSEST_VEHICLE_NODE_WITH_HEADING), and the clear spot a spawn would take now
//   become MODEL         the menu's model changer (game::setPlayerModel)
//   restore              the menu's restore (game::restoreOriginal)
//   setmodel MODEL [b]   SET_PLAYER_MODEL with the full 64-bit key, then watch the player's model
//   switch A:B [b3 b4 b5]  the change-player-ped native on an entity reference (or $ped)
//   wallet [bank|stash] [add|set N]   log the story wallet (item 7C407083) as the inventory natives and the game's cash getter report it
//                        (the Player > Cash row); with add / set, change it through wallet.cpp first and log it again
//   wallet bank pay N | wallet bank topup N   BuckMe paid in through the game's own transaction (0.12.0, #53), as Add / Set BuckMe
//   (The memory-scan commands walletfind/walletfind2/walletset/walletset2 and statscan froze or crashed the game and are
//   gone; their code is kept in research\cash\lab_memscan_archive.cpp.txt.)
//   money [N]            cash research: log GET_PED_MONEY for you and your base ped; with N, SET_PED_MONEY then read back
//   tree ITEM [SLOT] [OUT]  write the whole inventory tree to lab\OUT (default tree.txt), so two snapshots can be diffed
//   carry [on|off]       weapon carry limits (carry.cpp): log long guns / handguns / the third kind; on raises them to 50, off writes 2 / 2 / 1 back (research only: raising them adds no places to carry)
//   wfit HASH MODE       give a weapon with an explicit landing mode: 0 keep (no swap), 1 swap (the game's pickup way, drops
//                        the replaced one), 2 store, 3 swap removing the replaced one (what the menu uses)
//   loadout              log every weapon on your body with its loadout kind and the game's carry class
//   wcat                 every weapon of the catalog (0.13.0): accepted by IS_WEAPON_VALID, group, carry class, and the unique variants
//   wvar MOD             one unique variant (0.13.0), as Give Weapons > Unique Variants gives it: the gun, then its part, each step logged
//   items                the Item Spawner's list against the game (0.13.0): what the collection tracks and has found, what you have
//   wtree                the parts of the gun in your hands (item, slot, fitted), from its inventory record (0.13.0)
//   wpart PART [SLOT]    one part fitted on the gun in your hands, the game's way (transaction into its slot, then fitted)
//   igive HASH [mark]    one item into your inventory, as the Item Spawner gives it (mark: also counted found in the collection)
//   mped [strip|items|raw|keys]  the ped you control: its MetaPed component categories by name (metaped.cpp); items: each piece
//                        with its item, definition and the key read from its record; raw (0.12.1): the entry, record and definition
//                        bytes of every piece; keys (0.12.1): the key the game builds for each piece next to the record's; strip does what
//                        Wardrobe > Take Off Everything does and logs what came off, what came back and the body layers
//   looks [$ped]         Character Looks (looks.cpp): how many looks your model (or $ped's) has, and each look's id
//   wearlook N [$ped]    look N of your model (or $ped's) on you (or $ped) through looks::wear, then the look read back
//   vmod [add|remove ITEM]  vehicle parts research (research\paint\NOTES.md): does your car have a mod component, what is in each slot
//                        (read through the game's own functions and through the native); add / remove calls the fit / remove natives
//   fow HASH [R] [STEP]  Reveal Map research (N/A, research\map\NOTES.md): SET_MINIMAP_FOW_REVEAL_COORDINATE over a square
//                        of half-size R m (default 300) around you, STEP m apart (default 25), on fog map HASH (0x..., decimal
//                        or a name). 0, world, leonida and MAP_WORLD cleared nothing.
//   fowreset HASH        RESET_MINIMAP_FOW on HASH (fogs that map again, including what you explored)
//   Minimap blips research (research\map\BLIPS.md): can a plugin put the radar's peds and vehicles on the game's own minimap?
//   blip TARGET [STYLE] [P2] [P3]  BLIP_ADD_FOR_ENTITY on TARGET: ped / veh (the nearest), me, $ped or A:B; or BLIP_ADD_FOR_COORDS
//                        for here / ahead (25 m in front). STYLE is the blip hash (0x..., decimal or a name, joaat); P2 / P3 are the
//                        entity native's next two cells (unknown, 0 by default). Logs the id and where the game says the blip is.
//   blipset sprite HASH [1] | scale F | scale2d F | mod HASH | unmod HASH | style HASH   change the last blip, then log it again
//   blipset attach TARGET [STYLE] [P3] [P4]   _BLIP_SET_ATTACHED_ENTITY (0x62918CED7CBC0752): pin the last blip to ped / veh / me /
//                        $ped / A:B. The game's scripts pass (blip, entity, 0x48C76438, 0, 1), the defaults here (openrage's NativeDB)
//   blipmove here|ahead|X Y Z   SET_BLIP_COORDS on the last blip, then log it again
//   blipfollow ped|veh|$ped|A:B SECONDS [STYLE]   a coords blip moved onto the entity every frame for SECONDS (default 10): the fallback
//                        if BLIP_ADD_FOR_ENTITY won't make blips for a plugin. Logs the drift at the end; the blip stays (blipclear)
//   blipgrid styles [ICON]   every blip style in two rows ahead of you (left to right, logged), each with ICON (default
//                        blip_car): one screenshot shows what each style looks like
//   blipgrid custom ICON STYLE[:PRIO] ...   a blip per style (0x... works), with SET_BLIP_PRIORITY PRIO when given
//   blipgrid colours STYLE ICON C1 C2 ...   one blip per C with _BLIP_OVERRIDE_COLOUR(blip, 1, C) (0xB8122E322D15FD34);
//                        C is a colour name from the game's main_colortable (color_blue ...), 0x... or a number
//   blipset colour N | nocolour | flash 0/1   the colour override / _BLIP_OVERRIDE_FLASHING on the last blip
//   mmdump               Game Minimap Blips: every known police ped (found, killed, in a vehicle, fighting, its blip) and the counts
//   blipcheck            log every lab blip: does it exist, and how far is it from its entity (does it follow?)
//   blipclear [clear]    REMOVE_BLIP every lab blip, by pointer as in GTA V and RDR2 (or _CLEAR_BLIP by id with "clear")
//   bg spawn N | bg state | bg dismiss | bg enemy [N] [armed] | bg jump M   bodyguards (see the bg branch below)
//   bg trace [on|off]        log each guard's fight every 2 s (bg fight: our target, the game's target, firing, in that fight)
#include "kerosene.h"
namespace labhold { void start(const std::string& how, const Entity& e, double spin); void spin(double s); void way(int w); void letGo(double speed, double up); void head(); void end(); }
namespace rfly { void labLookAt(Vector3 at); void labLookEnd(); }
#include "grab.h"
#include "sh_powers.h"
namespace labhull { void run(const std::vector<std::string>& t); }  // lab_hull.cpp
namespace flightfx { extern float g_markTint; }  // flightfx.cpp
namespace features { void labLimbs(int spinMode); void labLaunch(int level); void labQuickLand(int mode, float height); }  // sh_powers.h

#include <map>
#include <thread>

namespace hero { extern Entity labAimAt; extern Vector3 labAimOff; }

extern bool g_unloaded;  // main.cpp

#if !defined(_WIN32) || !defined(KEROSENE_LAB)
// Release builds, plain build.bat builds and the simulator: no lab. One look for a lab.run left from a developer build,
// on the first tick only, so whoever wrote it knows why nothing runs (the simulator has no files to look at).
namespace lab {
void tick(double) {
#ifdef _WIN32
    static bool looked = false;
    if (looked) return;
    looked = true;
    if (util::fileExists(util::dataDir() + L"lab.run"))
        util::log("lab: the command file is ignored: this build has no lab (build it with build.bat lab)");
#endif
}
}  // namespace lab
#else
namespace lab {
namespace {
FILETIME g_stamp{};
double g_nextCheck = 0;
Ped g_lastPed;
Vehicle g_lastVeh;  // vcreate
Entity g_lastObj;   // obj / ray
std::vector<Entity> g_rowObjs;  // objrow
int g_labCam = -1;              // camlook / objrow: a script camera
// A script camera at `eye` looking at `at` (type 0x019286A9 renders in this build: freecam_cam_hash)
void labCamLook(Vector3 eye, Vector3 at, float fov = 55.f) {
    if (g_labCam < 0) {
        g_labCam = CAM::CREATE_CAMERA(0x019286A9u, FALSE);
        if (g_labCam < 0) { util::log("lab: camera not created"); return; }
        CAM::SET_CAM_ACTIVE(g_labCam, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
    }
    const float dx = at.x - eye.x, dy = at.y - eye.y, dz = at.z - eye.z;
    const float h = std::sqrt(dx * dx + dy * dy);
    const float pitch = std::atan2(dz, h), yaw = std::atan2(-dx, dy);  // radians; dirFrom's inverse
    const float k = game::rotIsDegrees() ? 57.2957795f : 1.f;
    CAM::SET_CAM_COORD(g_labCam, eye, FALSE);
    CAM::SET_CAM_ROT(g_labCam, game::vec(pitch * k, 0.f, yaw * k), 2, FALSE);
    CAM::SET_CAM_FOV(g_labCam, fov);
}
void labCamOff() {
    if (g_labCam < 0) return;
    CAM::SET_CAM_ACTIVE(g_labCam, FALSE);
    CAM::DESTROY_CAM(g_labCam, FALSE);
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    g_labCam = -1;
}
alignas(16) uint64_t g_last[8] = {};  // the last inventory GUID found

uint64_t g_bufs[4][64];
uint64_t g_lastResult = 0;  // first result cell of the last `native` call, usable as $r in the next one

void shot(const std::string& name);
// ---- the game's decal types: _REQUEST_SCRIPTED_DECAL_TEXTURES looks them up in a hash table by joaat(name) ----
std::vector<uint32_t> g_types;
// The table is read from outside the game (flight-diag\1.20.2\table.py): walking it here with VirtualQuery held the script
// thread for 30 s and the game closed itself (2026-12-21). This only tries the types listed in lab\types.txt (hex, one a line).
void decalTypes() {
    util::log("lab: game base %p", reinterpret_cast<void*>(getGameBase()));
    g_types.clear();
    if (FILE* f = _wfopen((util::dataDir() + L"lab\\types.txt").c_str(), L"r")) {
        unsigned v = 0;
        while (g_types.size() < 2000 && fscanf(f, "%x", &v) == 1) g_types.push_back(v);
        fclose(f);
    }
    // Only the ones the game makes a mark of count.
    const Vector3 a = game::offset(game::me(), 0, 4.f, -.95f);
    std::vector<uint32_t> good;
    int tried = 0;
    for (uint32_t t : g_types) {
        const int id = flightfx::mark(t, a, game::vec(0, 0, 1), game::vec(0, 1, 0), .5f, .5f, 5.f, 1.f);
        if (id > 0) good.push_back(t), GRAPHICS::REMOVE_DECAL(id);
        if (++tried % 8 == 0) WAIT(0);
    }
    util::log("lab: decal types: %d found, %d can be made", int(g_types.size()), int(good.size()));
    g_types = good;
    std::string line;
    int i = 0;
    for (uint32_t t : g_types) {
        line += util::fmt("%d:%08X ", i++, t);
        if (line.size() > 600) util::log("lab: types %s", line.c_str()), line.clear();
    }
    if (!line.empty()) util::log("lab: types %s", line.c_str());
}
void decalGrid(const std::string& name, int first, int count, float size, bool trail) {
    const Ped me = game::me();
    const float gap = size * 1.25f;
    std::vector<int> ids;
    const Vector3 mid = game::offset(me, 0, 3.f + gap * 1.5f, -.95f);
    GRAPHICS::REMOVE_DECALS_IN_RANGE(mid, 8.f);
    for (int n = 0; n < count && first + n < int(g_types.size()); ++n) {
        const uint32_t t = g_types[size_t(first + n)];
        const float x = (n % 5 - 2) * gap, y = 3.f + (3 - n / 5) * gap;
        const Vector3 a = game::offset(me, x, y, -.95f), b = game::offset(me, x, y + 1.f, -.95f);
        if (trail) {
            GRAPHICS::START_PETROL_TRAIL_DECALS(int(t), .25f);
            for (int k = 0; k <= 6; ++k) GRAPHICS::ADD_PETROL_TRAIL_DECAL_INFO(game::offset(me, x + (k % 2 ? .15f : -.15f) * size, y + (k / 6.f - .5f) * size, -.93f), 1.f);
            GRAPHICS::END_PETROL_TRAIL_DECALS();
        } else {
            ids.push_back(flightfx::mark(t, a, game::vec(0, 0, 1), game::vec(b.x - a.x, b.y - a.y, 0), size, size, 30.f, 1.f));
        }
        util::log("lab: decalgrid %s row %d column %d: %d %08X id %d", name.c_str(), n / 5 + 1, n % 5 + 1, first + n, t, trail ? 0 : ids.back());
    }
    const Vector3 eye = game::offset(me, 0, 3.f + gap * 1.4f, gap * 3.9f);  // straight down, a touch behind so up on the picture is ahead
    labCamLook(eye, mid, 60.f);
    WAIT(900);
    shot(name);
    WAIT(100);
    labCamOff();
    for (int id : ids) if (id > 0) GRAPHICS::REMOVE_DECAL(id);
    if (trail) GRAPHICS::REMOVE_DECALS_IN_RANGE(mid, 8.f);
}

uint64_t parseU64(const std::string& s) {
    if (s.empty()) return 0;
    return strtoull(s.c_str(), nullptr, (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? 16 : 10);
}
uint64_t modelArg(const std::string& s) {
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return parseU64(s);
    return util::modelKey(s);
}
Entity entityArg(const std::string& s) {
    if (s == "$ped") return g_lastPed;
    if (s == "$veh") return g_lastVeh;
    if (s == "$obj") return g_lastObj;
    if (s == "aim") return game::aimedEntity();
    if (s == "myveh") return game::vehicle();
    if (s == "me") return game::me();
    auto c = s.find(':');
    if (c == std::string::npos) return Entity{};
    Entity e;
    e.a = strtoull(s.substr(0, c).c_str(), nullptr, 16);
    e.b = strtoull(s.substr(c + 1).c_str(), nullptr, 16);
    return e;
}

// ---- minimap blips research ----
struct LabBlip { int id = 0; Entity e; bool coords = false; Vector3 at; };
std::vector<LabBlip> g_blips;  // every blip the lab made, so blipclear can take them all away
constexpr size_t kMaxLabBlips = 64;

uint32_t hashArg(const std::string& n) {  // 0x..., decimal, or a name (joaat); empty is 0
    if (n.empty()) return 0;
    const bool num = n.find_first_not_of("0123456789") == std::string::npos;
    const bool hex = n.size() > 2 && n[0] == '0' && (n[1] == 'x' || n[1] == 'X');
    return num || hex ? uint32_t(parseU64(n)) : util::joaat(n.c_str());
}
Entity nearestOf(const std::vector<Entity>& v) {
    const Vector3 me = game::coords(game::me());
    Entity best;
    float bestD = 1e9f;
    for (const Entity& e : v) {
        if (!game::exists(e)) continue;
        const float d = game::dist(game::coords(e), me);
        if (d < bestD) { bestD = d; best = e; }
    }
    return best;
}
void logBlip(const char* tag, const LabBlip& b) {
    const BOOL there = HUD::DOES_BLIP_EXIST(b.id);
    const Vector3 bc = HUD::GET_BLIP_COORDS(b.id);
    const bool alive = b.coords || game::exists(b.e);
    const Vector3 ec = b.coords ? b.at : (alive ? game::coords(b.e) : Vector3{});
    util::log("lab: %s blip %d exists %d at (%.1f, %.1f, %.1f); %s (%.1f, %.1f, %.1f), %.1f m apart (2D)", tag, b.id, there ? 1 : 0,
              bc.x, bc.y, bc.z, b.coords ? "coords" : (alive ? "entity" : "entity gone"), ec.x, ec.y, ec.z,
              std::sqrt((bc.x - ec.x) * (bc.x - ec.x) + (bc.y - ec.y) * (bc.y - ec.y)));
}

HWND g_wnd = nullptr;
BOOL CALLBACK findWnd(HWND h, LPARAM) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r;
    GetClientRect(h, &r);
    if (r.right - r.left < 640) return TRUE;
    g_wnd = h;
    return FALSE;
}

bool saveBmp(const std::wstring& path, HDC dc, HBITMAP bmp, int w, int h) {
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = w;
    bi.biHeight = h;  // bottom-up
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;
    const int stride = ((w * 3 + 3) & ~3);
    std::vector<uint8_t> px(size_t(stride) * h);
    if (!GetDIBits(dc, bmp, 0, h, px.data(), reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS)) return false;
    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(bi);
    fh.bfSize = DWORD(fh.bfOffBits + px.size());
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&bi, sizeof(bi), 1, f);
    fwrite(px.data(), 1, px.size(), f);
    fclose(f);
    return true;
}

void shot(const std::string& name) {
    g_wnd = nullptr;
    EnumWindows(findWnd, 0);
    if (!g_wnd) return util::log("lab: no game window");
    RECT rc;
    GetClientRect(g_wnd, &rc);
    POINT tl{0, 0};
    ClientToScreen(g_wnd, &tl);
    const int sw = rc.right, sh = rc.bottom, dw = 960, dh = std::max(1, sh * 960 / std::max(1, sw));
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, dw, dh);
    HGDIOBJ old = SelectObject(mem, bmp);
    SetStretchBltMode(mem, HALFTONE);
    if (GetForegroundWindow() == g_wnd) {
        StretchBlt(mem, 0, 0, dw, dh, screen, tl.x, tl.y, sw, sh, SRCCOPY | CAPTUREBLT);
    } else {
        // Covered by another window: ask DWM for the game's own surface instead of the screen.
        HDC full = CreateCompatibleDC(screen);
        HBITMAP fb = CreateCompatibleBitmap(screen, sw, sh);
        HGDIOBJ fo = SelectObject(full, fb);
        PrintWindow(g_wnd, full, PW_CLIENTONLY | 0x2 /* PW_RENDERFULLCONTENT */);
        StretchBlt(mem, 0, 0, dw, dh, full, 0, 0, sw, sh, SRCCOPY);
        SelectObject(full, fo);
        DeleteObject(fb);
        DeleteDC(full);
    }
    SelectObject(mem, old);
    CreateDirectoryW((util::dataDir() + L"lab").c_str(), nullptr);
    std::wstring path = util::dataDir() + L"lab\\" + util::toWide(name) + L".bmp";
    bool ok = saveBmp(path, mem, bmp, dw, dh);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    util::log("lab: shot %s %s (%dx%d, foreground %s)", name.c_str(), ok ? "saved" : "FAILED", sw, sh,
              GetForegroundWindow() == g_wnd ? "yes" : "no");
}

bool gameForeground() {
    g_wnd = nullptr;
    EnumWindows(findWnd, 0);
    return g_wnd && GetForegroundWindow() == g_wnd;
}

void sendKey(int vk, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (up ? KEYEVENTF_KEYUP : 0);
    SendInput(1, &in, sizeof(INPUT));
}

void key(int vk, int ms) {
    if (!gameForeground()) return util::log("lab: key skipped (the game isn't the foreground window)");
    INPUT in[1]{};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wScan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    in[0].ki.dwFlags = KEYEVENTF_SCANCODE;
    SendInput(1, in, sizeof(INPUT));
    const double end = util::now() + ms / 1000.0;
    while (util::now() < end) WAIT(0);
    in[0].ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP;
    SendInput(1, in, sizeof(INPUT));
}

void logState(const char* tag) {
    Ped p = game::me();
    Vector3 c = game::coords(p);
    Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
    util::log("lab: %s player %llX:%llX model %016llX heading %.2f at (%.2f, %.2f, %.2f) cam (%.2f, %.2f, %.2f) visible %d alive %d "
              "speed %.2f",
              tag, (unsigned long long)p.a, (unsigned long long)p.b, (unsigned long long)game::modelOf(p), game::heading(p), c.x, c.y, c.z,
              cam.x, cam.y, cam.z, ENTITY::IS_ENTITY_VISIBLE(p) ? 1 : 0, ENTITY::IS_ENTITY_DEAD(p) ? 0 : 1,
              ENTITY::GET_ENTITY_SPEED(p));
}


void run(const std::vector<std::string>& lines) {
    for (const std::string& raw : lines) {
        std::string line = util::trim(raw);
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> t;
        for (const std::string& s : util::split(line, ' '))
            if (!s.empty()) t.push_back(s);
        const std::string cmd = util::lower(t[0]);
        auto arg = [&](size_t i) { return i < t.size() ? t[i] : std::string(); };
        util::log("lab: > %s", line.c_str());
        // Kept out of the long chain below (the compiler limits how deep an else-if chain can nest).
        if (cmd == "deliver") {  // deliver [scan|MODEL [near]]: Garage Delivery: your cars, or deliver one
            delivery::labAct(arg(1), arg(2));
            continue;
        }
        if (cmd == "hull") {  // hull spawn|info|rays|hold|boom|traffic|fx|end: planes in flight (lab_hull.cpp)
            labhull::run(t);
            continue;
        }
        if (cmd == "hero") {  // hero [fly|land|heat on|off|reload|defaults|pose NAME|turn BONE X Y Z|clear]: Superhero
            if (arg(1) == "aim") {  // hero aim TARGET|off [R F U]
                hero::labAimAt = arg(2) == "off" ? Entity{} : entityArg(arg(2));
                hero::labAimOff = game::vec(float(atof(arg(3).c_str())), float(atof(arg(4).c_str())), float(atof(arg(5).c_str())));
                continue;
            }
            if (arg(1) == "is") {  // hero is TARGET: there, dead, how far, how fast
                const Entity e = entityArg(arg(2));
                const bool there = e.valid() && game::exists(e);
                const Vector3 m = game::coords(game::me()), c = there ? game::coords(e) : m;
                util::log("lab: is %s there %d dead %d away %.0f m speed %.1f", arg(2).c_str(), int(there), there ? int(ENTITY::IS_ENTITY_DEAD(e)) : -1,
                          std::sqrt((c.x - m.x) * (c.x - m.x) + (c.y - m.y) * (c.y - m.y) + (c.z - m.z) * (c.z - m.z)), there ? ENTITY::GET_ENTITY_SPEED(e) : 0.f);
                continue;
            }
            hero::labAct(arg(1), arg(2), arg(3), arg(4), arg(5));
            continue;
        } else if (cmd == "hulk") {  // hulk [become|normal|kick|grab|stomp|transform|hold TARGET]: Hulk Mode's state, or press one of its controls
            if (arg(1) == "hold") hulk::labHold(entityArg(arg(2)));
            else if (!arg(1).empty()) hulk::labAct(arg(1));
            WAIT(0);
            hulk::labState();
            continue;
        }
        if (cmd == "trace") {  // trace MS [EVERY]: your body each frame (or every Nth) for MS: height, speeds, the game's flags
            const Ped me = game::me();
            const double end = util::now() + (arg(1).empty() ? 1500.0 : atof(arg(1).c_str())) / 1000.0;
            const int every = arg(2).empty() ? 1 : std::max(1, atoi(arg(2).c_str()));
            const double t0 = util::now();
            Vector3 prev = game::coords(me);
            double prevT = t0;
            for (int f = 0; util::now() < end; ++f) {
                const Vector3 c = game::coords(me);
                const double tn = util::now();
                const float dt = float(std::max(1e-4, tn - prevT));
                const Vector3 v = game::vec((c.x - prev.x) / dt, (c.y - prev.y) / dt, (c.z - prev.z) / dt);  // from the last frame
                prev = c;
                prevT = tn;
                if (f % every == 0) {
                    util::log("lab: trace %.3f z %.2f above %.2f v %.1f %.1f %.1f jump %d air %d fall %d rag %d foot %d", util::now() - t0, c.z,
                              ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE), v.x, v.y, v.z, int(PED::IS_PED_JUMPING(me)),
                              int(ENTITY::IS_ENTITY_IN_AIR(me)), int(PED::IS_PED_FALLING(me)), int(PED::IS_PED_RAGDOLL(me)),
                              int(PED::IS_PED_ON_FOOT(me)));
                }
                WAIT(0);
            }
            continue;
        }
        if (cmd == "facecam") {  // facecam: turn to where the game camera looks (then "place" offsets go the way keys walk you)
            const Vector3 d = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
            const float h = std::atan2(-d.x, d.y);
            ENTITY::SET_ENTITY_HEADING(game::me(), h);
            util::log("lab: facecam heading %.2f rad", h);
            continue;
        }
        if (cmd == "ready") {  // ready: is a story session on (the play tester waits for this after the title screen)
            const Ped me = game::me();
            util::log("lab: ready player %d playing %d faded %d loading %d layer %s", int(game::exists(me)),
                      int(PLAYER::IS_PLAYER_PLAYING(game::player())), int(CAM::IS_SCREEN_FADED_OUT()),
                      int(DLC::GET_IS_LOADING_SCREEN_ACTIVE()), ui::layerName());
            continue;
        }
        if (cmd == "die") {  // die: god mode off, and no health left
            player::state().god = false;
            const Ped me = game::me();
            ENTITY::SET_ENTITY_INVINCIBLE(me, FALSE), ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, TRUE);
            ENTITY::SET_ENTITY_HEALTH(me, 0, Entity{}, FALSE, FALSE);
            WAIT(0);
            util::log("lab: die: dead %d health %d", int(ENTITY::IS_ENTITY_DEAD(me)) & 0xff, ENTITY::GET_ENTITY_HEALTH(me));
            continue;
        }
        if (cmd == "testprep") {  // testprep [X Y [HEADING_DEG]]: god mode, never wanted, wanted cleared, noon, sunny, then a flat open spot
            player::State& st = player::state();
            st.god = true;
            st.neverWanted = true;
            const Ped me = game::me();
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
            PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(me, TRUE);
            PLAYER::SET_MAX_WANTED_LEVEL(0);
            CLOCK::SET_CLOCK_TIME(12, 0, 0, FALSE);
            MISC::SET_WEATHER_TYPE(util::joaat("sunny"), TRUE, FALSE, TRUE, 0.0f, FALSE, FALSE);
            // Default: the open apron in front of the Allied Air hangar, Vice City International Airport (flat concrete, no grass).
            const float x = arg(1).empty() ? -2147.0f : float(atof(arg(1).c_str()));
            const float y = arg(2).empty() ? -355.0f : float(atof(arg(2).c_str()));
            bookmarks::rememberSpot();
            if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
            game::teleportToGround(me, x, y, 100.f);
            if (!arg(3).empty()) ENTITY::SET_ENTITY_HEADING(me, float(atof(arg(3).c_str())) * 0.0174533f);
            for (int i = 0; i < 30; ++i) WAIT(0);
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
            const Vector3 p = game::coords(me);
            util::log("lab: testprep at %.1f %.1f %.1f god %d never wanted %d wanted %d", p.x, p.y, p.z, int(st.god),
                      int(st.neverWanted), PLAYER::GET_PLAYER_WANTED_LEVEL(me));
            continue;
        }
        if (cmd == "pfx") {  // pfx NAME SCALE MS [RING_R N] [ONCE]: an effect at your feet (or on a ring round you) for MS, then released
            const Vector3 me = game::offset(game::me(), 0, 0, -0.95f);
            const uint32_t fx = util::joaat(arg(1).c_str());
            const float scale = arg(2).empty() ? 1.f : float(atof(arg(2).c_str()));
            const double secs = (arg(3).empty() ? 1000.0 : atof(arg(3).c_str())) / 1000.0;
            const float r = arg(4).empty() ? 0.f : float(atof(arg(4).c_str()));
            const int n = arg(5).empty() ? 1 : std::max(1, atoi(arg(5).c_str()));
            const bool one = arg(6) == "once";
            for (int i = 0; i < 40 && !pfx::ready(); ++i) WAIT(0);
            for (int k = 0; k < n; ++k) {
                const float a = float(k) * 6.2831853f / float(n);
                const Vector3 at = game::vec(me.x + std::cos(a) * r, me.y + std::sin(a) * r, me.z);
                if (one) pfx::once(fx, at, scale);
                else pfx::timed(fx, at, scale, secs);
            }
            util::log("lab: pfx %s (%08X) x%d scale %.2f %s", arg(1).c_str(), fx, n, scale, one ? "once" : "looped");
            continue;
        }
        if (cmd == "decaltypes") {  // decaltypes: the game's table of ground marks (its decal types), read from memory; build 1.0.2.1
            decalTypes();
            continue;
        }
        if (cmd == "tint") {  // tint GREY: how bright the next marks and cracks are (1 as drawn, 0 black)
            flightfx::g_markTint = float(atof(arg(1).c_str()));
            util::log("lab: tint %.2f", flightfx::g_markTint);
            continue;
        }
        if (cmd == "decalgrid") {  // decalgrid NAME FIRST COUNT SIZE [trail]: those types laid in rows of 5 in front of you, seen from above, in lab\NAME.bmp
            decalGrid(arg(1), atoi(arg(2).c_str()), atoi(arg(3).c_str()), arg(4).empty() ? 1.3f : float(atof(arg(4).c_str())), arg(5) == "trail");
            continue;
        }
        if (cmd == "decal") {  // decal TYPE W H [AHEAD]: one mark ahead of you, its side pointing the way you face
            const uint32_t t = arg(1).substr(0, 2) == "0x" ? uint32_t(parseU64(arg(1))) : util::joaat(arg(1).c_str());
            const float dist = arg(4).empty() ? 3.f : float(atof(arg(4).c_str()));
            const Vector3 a = game::offset(game::me(), 0, dist, -.95f), b = game::offset(game::me(), 0, dist + 1.f, -.95f);
            const int id = flightfx::mark(t, a, game::vec(0, 0, 1), game::vec(b.x - a.x, b.y - a.y, 0), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), 30.f, 1.f);
            util::log("lab: decal %08X id %d", t, id);
            continue;
        }
        if (cmd == "cracks") {  // cracks MODE TYPE WIDE: what a hard landing's cracks are made of (flightfx.cpp)
            flightfx::Look& l = flightfx::look();
            l.crackMode = atoi(arg(1).c_str());
            l.crackType = arg(2).substr(0, 2) == "0x" ? uint32_t(parseU64(arg(2))) : util::joaat(arg(2).c_str());
            l.crackWide = arg(3).empty() ? 1.f : float(atof(arg(3).c_str()));
            util::log("lab: cracks mode %d type %08X wide %.2f", l.crackMode, l.crackType, l.crackWide);
            continue;
        }
        if (cmd == "dust") {  // dust ROLL DIRT SIZE [once]: which particles the flight's dust is
            flightfx::Look& l = flightfx::look();
            l.roll = util::joaat(arg(1).c_str()), l.dirt = util::joaat(arg(2).c_str());
            l.dustSize = arg(3).empty() ? 1.f : float(atof(arg(3).c_str()));
            l.dustOnce = arg(4) == "once";
            util::log("lab: dust %s %s size %.2f %s", arg(1).c_str(), arg(2).c_str(), l.dustSize, l.dustOnce ? "once" : "looped");
            continue;
        }
        if (cmd == "ring") {  // ring WAVES PUFFS LAST SIZE ALPHA R G B [LEAD] [TYPE]: the dust round a ground smash and a clap (flightfx::Ring)
            flightfx::Ring& r = flightfx::ring();
            const auto f = [&](int i, float was) { return arg(i).empty() ? was : float(atof(arg(i).c_str())); };
            r.waves = int(f(1, float(r.waves))), r.puffs = int(f(2, float(r.puffs))), r.last = f(3, r.last), r.size = f(4, r.size), r.alpha = f(5, r.alpha);
            r.r = f(6, r.r), r.g = f(7, r.g), r.b = f(8, r.b), r.lead = f(9, r.lead), r.type = arg(10).empty() ? 0 : util::joaat(arg(10).c_str());
            util::log("lab: ring %d waves of %d, last %.2f s, size %.2f alpha %.2f colour %.2f %.2f %.2f lead %.2f type %08X", r.waves, r.puffs, r.last, r.size, r.alpha, r.r, r.g, r.b, r.lead, r.type);
            continue;
        }
        if (cmd == "pfxscan") {  // pfxscan SUBSTR [MAX]: effect names in the game's memory (exp_ ent_ veh_ bul_ ...) that contain SUBSTR
            // On a thread of its own: a long scan on the script thread stalls the game until it crashes (2026-12-14).
            const std::string want = util::lower(arg(1));
            const size_t maxOut = arg(2).empty() ? 160 : size_t(atoi(arg(2).c_str()));
            std::thread([want, maxOut] {
                std::vector<std::string> found;
                static const char* const kPre[] = {"exp_", "ent_", "veh_", "bul_", "scr_", "ptfx_", "wheel_", "liquid_", "blood_",
                                                   "proj_", "env_", "amb_", "water_", "weap_", "muz_", "imp_"};
                MEMORY_BASIC_INFORMATION mbi{};
                uint8_t* p = nullptr;
                std::vector<char> buf;
                size_t scanned = 0;
                while (VirtualQuery(p, &mbi, sizeof(mbi)) == sizeof(mbi) && found.size() < 4000 && scanned < (6ull << 30)) {
                    uint8_t* next = static_cast<uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
                    const DWORD prot = mbi.Protect & 0xFF;
                    if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && !(mbi.Protect & PAGE_GUARD) &&
                        (prot == PAGE_READWRITE || prot == PAGE_READONLY) && mbi.RegionSize <= (64u << 20)) {
                        buf.resize(mbi.RegionSize);
                        SIZE_T got = 0;
                        if (ReadProcessMemory(GetCurrentProcess(), mbi.BaseAddress, buf.data(), mbi.RegionSize, &got) && got > 8) {
                            scanned += got;
                            const char* bb = buf.data();
                            for (size_t i = 1; i + 8 < got; ++i) {
                                if (bb[i - 1] != 0 || bb[i] < 'a' || bb[i] > 'z') continue;
                                bool pre = false;
                                for (const char* k : kPre) {
                                    const size_t kl = strlen(k);
                                    if (i + kl < got && memcmp(bb + i, k, kl) == 0) { pre = true; break; }
                                }
                                if (!pre) continue;
                                size_t e = i;
                                while (e < got && e - i < 80 && ((bb[e] >= 'a' && bb[e] <= 'z') || (bb[e] >= '0' && bb[e] <= '9') || bb[e] == '_')) ++e;
                                if (e >= got || bb[e] != 0 || e - i < 6) continue;
                                std::string s(bb + i, e - i);
                                if (!want.empty() && s.find(want) == std::string::npos) continue;
                                if (std::find(found.begin(), found.end(), s) == found.end()) found.push_back(s);
                            }
                        }
                    }
                    if (next <= p) break;
                    p = next;
                    Sleep(0);
                }
                std::sort(found.begin(), found.end());
                util::log("lab: pfxscan '%s': %d names (%.0f MB read)", want.c_str(), int(found.size()), double(scanned) / 1048576.0);
                std::string line;
                for (size_t i = 0; i < found.size() && i < maxOut; ++i) {
                    line += found[i] + " ";
                    if (line.size() > 600) { util::log("lab: pfx names %s", line.c_str()); line.clear(); }
                }
                if (!line.empty()) util::log("lab: pfx names %s", line.c_str());
                util::log("lab: pfxscan finished");
            }).detach();
            continue;
        }
        if (cmd == "clock") {  // clock HOUR: the time of day
            CLOCK::SET_CLOCK_TIME(atoi(arg(1).c_str()), 0, 0, FALSE);
            continue;
        }
        if (cmd == "camme") {  // camme DIST YAWDEG HEIGHT [FOV]: a fixed camera round you (yaw 0 = in front, looking back at you)
            const Ped me = game::me();
            const Vector3 at = game::offset(me, 0, 0, 0.3f);
            const float h = game::heading(me) + float(atof(arg(2).c_str())) * 0.0174533f;
            const float dist = arg(1).empty() ? 6.f : float(atof(arg(1).c_str()));
            // the ped's forward is (-sin h, cos h)
            const Vector3 eye = game::vec(at.x - std::sin(h) * dist, at.y + std::cos(h) * dist, at.z + float(atof(arg(3).c_str())));
            labCamLook(eye, at, arg(4).empty() ? 55.f : float(atof(arg(4).c_str())));
            continue;
        }
        if (cmd == "vparts") {  // vparts [fit SLOTNAME N]: your car's parts, what changed since the last look
            vshop::labParts(arg(1), arg(2), arg(3));
            continue;
        }
        if (cmd == "search") {  // search TEXT: the Search page with the results for that text

            search::labSearch(line.size() > 7 ? line.substr(7) : std::string());
            util::log("lab: %s", ui::labRows().c_str());
            continue;
        }
        if (cmd == "drive") {  // drive [go|stop|wander]: Auto Drive's state, or start to the waypoint / cruise / stop; set KMH STYLE; lane X Y TOX TOY [SPEED]
            if (arg(1) == "go") vautodrive::start();
            else if (arg(1) == "stop") vautodrive::stop();
            else if (arg(1) == "wander") vautodrive::labWander();
            else if (arg(1) == "set") vautodrive::labSet(atoi(arg(2).c_str()), atoi(arg(3).c_str()));
            else if (arg(1) == "lane") vautodrive::labLane(float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), float(atof(arg(4).c_str())), float(atof(arg(5).c_str())), float(atof(arg(6).c_str())));
            else if (arg(1) == "to" || arg(1) == "road") vautodrive::labGo(float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), arg(1) == "road");
            util::log("lab: autodrive: %s", vautodrive::labState().c_str());
            continue;
        }
        bool rest = false;  // the second half of the commands (one chain of them all is too deep for the compiler)
        if (cmd == "camfov") {  // camfov: the Camera page's state
            camfov::labState();
            continue;
        }
        if (cmd == "qland") {  // qland MODE [HEIGHT]: how a super jump's landing is kept standing (sh_powers.h)
            features::labQuickLand(atoi(arg(1).c_str()), arg(2).empty() ? 4.f : float(atof(arg(2).c_str())));
            continue;
        }
        if (cmd == "bikecrash") {  // bikecrash N SPEED: your bike from 18 m back straight ahead at SPEED m/s (put something there), and whether you're still on it
            const Vehicle v = game::vehicle();
            if (!game::exists(v)) { util::log("lab: bikecrash: not on a vehicle"); continue; }
            const Vector3 back = game::offset(v, 0, -18.f, 0.1f), f = game::offset(v, 0, 1.f, 0), at = game::coords(v);
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(v, back, FALSE, FALSE, FALSE, 0.f);
            const float speed = float(atof(arg(2).c_str()));
            ENTITY::SET_ENTITY_VELOCITY(v, game::vec((f.x - at.x) * speed, (f.y - at.y) * speed, 0));
            WAIT(3000);
            util::log("lab: bikecrash: on a bike %d", game::vehicle() == v ? 1 : 0);
            continue;
        }
        if (cmd == "sit") {  // sit TARGET: into its driver's seat at once
            PED::SET_PED_INTO_VEHICLE(game::me(), entityArg(arg(1)), -1);
            VEHICLE::SET_VEHICLE_ENGINE_ON(entityArg(arg(1)), TRUE, TRUE, FALSE);
            continue;
        }
        if (cmd == "limbs") {  // limbs [SPINMODE]
            features::labLimbs(arg(1).empty() ? -1 : atoi(arg(1).c_str()));
            continue;
        }
        if (cmd == "route") {  // route X Y Z SPEED: you along a straight line there, level, SPEED m/s: the same trip for every benchmark
            const Entity e = game::vehicle().valid() ? Entity(game::vehicle()) : Entity(game::me());
            const Vector3 from = game::coords(e), to = game::vec(float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())));
            const float dx = to.x - from.x, dy = to.y - from.y, len = std::sqrt(dx * dx + dy * dy), speed = float(atof(arg(4).c_str()));
            ENTITY::SET_ENTITY_HEADING(e, std::atan2(-dx, dy));
            const double t0 = util::now();
            while (speed > 0.f && len > 1.f) {
                const float k = std::min(1.f, float(util::now() - t0) * speed / len);
                ENTITY::SET_ENTITY_VELOCITY(e, game::vec(0, 0, 0));
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, game::vec(from.x + dx * k, from.y + dy * k, to.z), FALSE, FALSE, FALSE, 0.f);
                if (k >= 1.f) break;
                WAIT(0);
            }
            util::log("lab: route %.0f m in %.1f s", len, util::now() - t0);
            continue;
        }
        if (cmd == "aimput") {  // aimput TARGET D: on the ground at your feet's height, D m along the camera's line
            const Entity e = entityArg(arg(1));
            const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD(), dir = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2)), me = ENTITY::GET_ENTITY_COORDS(game::me(), FALSE);
            const float d = float(atof(arg(2).c_str())), l = std::max(0.01f, std::sqrt(dir.x * dir.x + dir.y * dir.y));
            Vector3 to = me;
            to.x = c.x + dir.x / l * d;
            to.y = c.y + dir.y / l * d;
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, to, FALSE, FALSE, FALSE, -1.0f);
            util::log("lab: aimput at (%.1f, %.1f) looking up %.2f", to.x, to.y, dir.z);
            continue;
        }
        if (cmd == "shot") shot(arg(1).empty() ? "shot" : arg(1));
        else if (cmd == "key") key(int(parseU64(arg(1))), std::max(1, int(parseU64(arg(2)))));
        else if (cmd == "wait") {
            const double end = util::now() + parseU64(arg(1)) / 1000.0;
            while (util::now() < end) WAIT(0);
        } else if (cmd == "sweep") {  // sweep FROM TO: open pages FROM..TO and flip every setting on them, then put it back
            const int from = arg(1).empty() ? 0 : int(parseU64(arg(1)));
            const int to = arg(2).empty() ? ui::labMenuCount() - 1 : std::min(ui::labMenuCount() - 1, int(parseU64(arg(2))));
            // Left alone: switches that take the camera or controls away, unload, or ask the game for a story switch.
            const char* skip[] = {"Free Cam", "No Clip", "Experimental Options", "Enable Paddles", "Pause Game"};
            int pages = 0, flipped = 0, bad = 0;
            for (int id = from; id <= to; ++id) {
                util::log("lab: sweep page %d %s", id, ui::labPage(id).c_str());
                ++pages;
                for (int k = 0; k < ui::labItemCount(id); ++k) {
                    if (!ui::labItemAdjustable(id, k)) continue;
                    const std::string label = ui::labItemLabel(id, k);
                    bool skipIt = false;
                    for (const char* s : skip) skipIt = skipIt || label == s;
                    if (skipIt) { util::log("lab: sweep   skip %s", label.c_str()); continue; }
                    const std::string v0 = ui::labItemValue(id, k);
                    ui::labItemPoke(id, k, +1);
                    for (int w = 0; w < 6; ++w) WAIT(0);
                    if (ui::labItemValue(id, k) == v0) {  // at the top already: go down and back up
                        ui::labItemPoke(id, k, -1);
                        for (int w = 0; w < 6; ++w) WAIT(0);
                        ui::labItemPoke(id, k, +1);
                    } else {
                        ui::labItemPoke(id, k, -1);
                    }
                    for (int w = 0; w < 3; ++w) WAIT(0);
                    const std::string v1 = ui::labItemValue(id, k);
                    ++flipped;
                    if (v1 != v0) { ++bad; util::log("lab: sweep   NOT PUT BACK %s: %s -> %s", label.c_str(), v0.c_str(), v1.c_str()); }
                }
            }
            util::log("lab: sweep done: %d pages, %d settings flipped and put back, %d not put back", pages, flipped, bad);
        } else if (cmd == "meteor") {  // meteor DX DY SIZE: one meteor at your feet + (DX, DY) m
            fun::labMeteor(float(std::atof(arg(1).c_str())), float(std::atof(arg(2).c_str())), arg(3).empty() ? 1 : std::atoi(arg(3).c_str()));
        } else if (cmd == "fun") {  // fun: what the Fun page has going
            fun::labState();
        } else if (cmd == "objs") {  // objs: what the Object Spawner holds
            objects::labState();
        } else if (cmd == "ospawn") {  // ospawn KEY: the Object Spawner spawns it (after the lab run: the worker is held)
            objects::labSpawn(modelArg(arg(1)));
        } else if (cmd == "oscan") {  // oscan: the Object Spawner's Scan Around Me (after the lab run)
            objects::labScan();
        } else if (cmd == "vitals") {  // vitals MS: wait MS, logging your lowest health and whether you went down
            const double end = util::now() + parseU64(arg(1)) / 1000.0;
            const Ped me = game::me();
            const int start = ENTITY::GET_ENTITY_HEALTH(me);
            int low = start, downs = 0;
            bool was = false;
            while (util::now() < end) {
                low = std::min(low, int(ENTITY::GET_ENTITY_HEALTH(me)));
                const bool down = PED::IS_PED_RAGDOLL(me) != FALSE;
                if (down && !was) ++downs;
                was = down;
                WAIT(0);
            }
            util::log("lab: vitals health %d -> lowest %d, knocked down %d times, alive %d", start, low, downs,
                      ENTITY::IS_ENTITY_DEAD(me) ? 0 : 1);
        } else if (cmd == "state") logState(arg(1).empty() ? "state" : arg(1).c_str());
        else if (cmd == "near") {  // near veh|ped [MIN MAX SPEED]: one of the street's own, in sight, as $veh or $ped; the fastest car over SPEED m/s, else the nearest
            const bool veh = arg(1) != "ped", heli = arg(1) == "heli";
            const float lo = arg(2).empty() ? 8.f : float(atof(arg(2).c_str())), hi = arg(3).empty() ? 45.f : float(atof(arg(3).c_str())), sp = float(atof(arg(4).c_str()));
            const Ped me = game::me();
            const Vector3 m = game::coords(me);
            Entity best{};
            float bestAt = 1e9f, bestV = 0;
            const auto look = [&](const Entity& e) {
                if (!game::exists(e) || (ENTITY::IS_ENTITY_DEAD(e) & 0xff) || !(ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me, e, TRUE, FALSE) & 0xff)) return;
                const Vector3 c = game::coords(e);
                const float d = std::sqrt((c.x - m.x) * (c.x - m.x) + (c.y - m.y) * (c.y - m.y) + (c.z - m.z) * (c.z - m.z)), v = ENTITY::GET_ENTITY_SPEED(e);
                if (d < lo || d > hi || v < sp || d >= bestAt || (heli && ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(e, FALSE) < 12.f)) return;
                best = e, bestAt = d, bestV = v;
            };
            static std::vector<Entity> all(2048);
            if (veh) for (int i = 0, n = std::min(worldGetAll(VH_WORLD_VEHICLES, all.data(), int(all.size())), int(all.size())); i < n; ++i) look(all[i]);
            else for (const Ped& q : game::nearbyPeds(hi, 60)) if (!(PED::IS_PED_IN_ANY_VEHICLE(q, FALSE, FALSE, FALSE) & 0xff)) look(q);
            if (best.valid()) { if (veh) g_lastVeh = Vehicle(best); else g_lastPed = Ped(best); }
            util::log("lab: near %s: %s %.0f m away, %.1f m/s", veh ? "veh" : "ped", best.valid() ? "found" : "NONE", best.valid() ? bestAt : 0.f, bestV);
        }
        else if (cmd == "stars") {  // stars N: N wanted stars, by the game's own police
            player::state().neverWanted = false;
            PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(game::me(), FALSE);
            WAIT(1000);
            PLAYER::SET_MAX_WANTED_LEVEL(5);
            const Ped me = game::me();
            PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(me, atoi(arg(1).c_str()));
            WAIT(100);
            util::log("lab: stars: %d", PLAYER::GET_PLAYER_WANTED_LEVEL(me));
        }
        else if (cmd == "floaters") {  // floaters: anybody and anything within 200 m that hangs in the air and does not move
            const Ped me = game::me();
            int n = 0, seen = 0;
            const auto look = [&](const Entity& e, const char* what) {
                if (!game::exists(e) || e == Entity(me) || ENTITY::GET_ENTITY_SPEED(e) > .05f) return;
                ++seen;
                const Vector3 c = game::coords(e);
                Vector3 h, m;
                if (game::rayHit(c, Vector3{c.x, c.y, c.z - 3.f}, 1 | 2 | 16, e, nullptr, &h, &m)) return;
                ++n;
                util::log("lab: FLOATER: %s at %.1f %.1f %.1f, %.0f m away, dead %d", what, c.x, c.y, c.z, std::sqrt(std::pow(c.x - game::coords(me).x, 2) + std::pow(c.y - game::coords(me).y, 2)), ENTITY::IS_ENTITY_DEAD(e) & 0xff);
            };
            static std::vector<Entity> all(2048);
            for (int i = 0, k = std::min(worldGetAll(VH_WORLD_PEDS, all.data(), int(all.size())), int(all.size())); i < k; ++i) look(all[i], PED::IS_PED_IN_ANY_VEHICLE(Ped(all[i]), FALSE, FALSE, FALSE) & 0xff ? "someone in a vehicle" : "someone");
            for (int i = 0, k = std::min(worldGetAll(VH_WORLD_VEHICLES, all.data(), int(all.size())), int(all.size())); i < k; ++i) look(all[i], "a vehicle");
            util::log("lab: floaters: %d of %d that stand still", n, seen);
        }
        else if (cmd == "fps") {  // fps SECS: frames a second over that long, and the longest one
            const double t0 = util::now(), end = t0 + std::max(.2, atof(arg(1).c_str()));
            double was = t0, longest = 0;
            int n = 0;
            while (util::now() < end) { WAIT(0); const double t = util::now(); longest = std::max(longest, t - was), was = t, ++n; }
            util::log("lab: fps %.1f, longest frame %.0f ms", n / (was - t0), longest * 1000);
        }
        else if (cmd == "vcreate") {  // vcreate MODEL: a vehicle 6 m ahead, kept as $veh (name or 0x key)
            const uint64_t key = arg(1) == "myveh" ? game::modelOf(game::vehicle()) : modelArg(arg(1).empty() ? "cheetah2" : arg(1));
            const bool loaded = game::loadModel(key, 5000);
            Vehicle v;
            const bool ok = game::createVehicle(key, game::offset(game::me(), 0.f, 8.f, 0.5f), game::heading(game::me()), &v);
            game::releaseModel(key);
            if (ok) g_lastVeh = v;
            util::log("lab: vcreate %016llX loaded %d -> %s %llX:%llX", (unsigned long long)key, loaded ? 1 : 0, ok ? "ok" : "FAILED",
                      (unsigned long long)v.a, (unsigned long long)v.b);
        }
        else if (cmd == "weather") weather::applyName(arg(1));  // weather NAME: a weather type (id or menu label)
        else if (cmd == "wstate") weather::logState(arg(1).empty() ? "state" : arg(1).c_str());
        else if (cmd == "wnormal") weather::backToNormal();
        else if (cmd == "wdump") weather::dumpTypes();
        else if (cmd == "wfix") weatherfix::logState();       // Fix Game Weather: season, story, locks, holds (0.13.0)
        else if (cmd == "wfixgo") weatherfix::letGoNow();     // Fix Game Weather: let go of a forced weather now
        else if (cmd == "wfallen") weather::fallenLab();       // the game's fallen snow settings (found once; 0.13.0)
        else if (cmd == "wfset") weather::fallenSetLab(arg(1), arg(2), float(atof(arg(3).c_str())));  // wfset ITEM|all FIELD VALUE
        else if (cmd == "wground") weather::groundLab(atoi(arg(1).c_str()));  // wground 0..4: None, Light, Covered, Deep, Extreme
        else if (cmd == "wlevel") weather::snowLevelLab(float(atof(arg(1).c_str())));  // wlevel X: only the snow level
        else if (cmd == "date") {  // date DAY MONTH YEAR (month as the game counts it); logs the date before and after
            util::log("lab: date was %d/%d/%d", CLOCK::GET_CLOCK_DAY_OF_MONTH(), CLOCK::GET_CLOCK_MONTH(), CLOCK::GET_CLOCK_YEAR());
            CLOCK::SET_CLOCK_DATE(int(parseU64(arg(1))), int(parseU64(arg(2))), int(parseU64(arg(3))));
            util::log("lab: date now %d/%d/%d", CLOCK::GET_CLOCK_DAY_OF_MONTH(), CLOCK::GET_CLOCK_MONTH(), CLOCK::GET_CLOCK_YEAR());
        }
        else if (cmd == "tcmod") {  // tcmod NAME [SECONDS]: a timecycle modifier by name (SET_TRANSITION_TIMECYCLE_MODIFIER takes its hash)
            const float t = arg(2).empty() ? 1.0f : float(atof(arg(2).c_str()));
            vh::invoke<void>(0x0B7E27F3006D85F6ull, util::joaat(util::lower(arg(1)).c_str()), t);
            util::log("lab: timecycle modifier %s (0x%08X) over %.1f s, index now %d", arg(1).c_str(), util::joaat(util::lower(arg(1)).c_str()), t,
                      GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX());
        }
        else if (cmd == "tcclear") { GRAPHICS::CLEAR_TIMECYCLE_MODIFIER(); util::log("lab: timecycle modifier cleared"); }
        else if (cmd == "wrain") { MISC::SET_RAIN(float(atof(arg(1).c_str()))); util::log("lab: rain %s", arg(1).c_str()); }  // wrain LEVEL: -1 = the weather's
        else if (cmd == "wsnow") weather::snowLab(float(atof(arg(1).c_str())));  // wsnow LEVEL: 0..1, -0.01 = the weather's
        else if (cmd == "pspawn") peds::spawnNamed(arg(1));  // Ped Spawner: model name or 0x key
        else if (cmd == "vplace") util::log("lab: %s", vehicles::placementProbe(arg(1)).c_str());
        else if (cmd == "create") {
            uint64_t k = modelArg(arg(1));
            game::loadModel(k, 6000);
            Ped p;
            Ped m = game::me();
            bool ok = game::createPed(k, game::offset(m, 0, 3, 0), game::heading(m), &p);
            if (ok) g_lastPed = p;
            util::log("lab: create %016llX %s %llX:%llX", (unsigned long long)k, ok ? "ok" : "FAILED",
                      (unsigned long long)p.a, (unsigned long long)p.b);
        } else if (cmd == "become") {
            bool ok = game::setPlayerModel(modelArg(arg(1)));
            util::log("lab: become %s", ok ? "ok" : "FAILED");
        } else if (cmd == "restore") {
            util::log("lab: restore %s", game::restoreOriginal() ? "ok" : "FAILED");
        } else if (cmd == "setmodel") {
            uint64_t k = modelArg(arg(1));
            bool ld = game::loadModel(k, 6000);
            vh::invoke<void>(0x895CEAF912BFC7FFull, game::player(), k, arg(2) == "1" ? TRUE : FALSE);
            util::log("lab: setmodel %016llX (loaded %d) queued", (unsigned long long)k, ld ? 1 : 0);
            for (int i = 0; i < 40; ++i) {
                if (game::modelOf(game::me()) == k) {
                    util::log("lab: setmodel took effect after %d frames", i);
                    break;
                }
                WAIT(0);
            }
            logState("after setmodel");
        } else if (cmd == "switch") {
            Entity e = entityArg(arg(1));
            BOOL b3 = arg(2).empty() ? TRUE : BOOL(parseU64(arg(2)));
            BOOL b4 = BOOL(parseU64(arg(3))), b5 = BOOL(parseU64(arg(4)));
            uint64_t r = vh::invoke<uint64_t>(0x0AB768C90340657Cull, game::player(), e, b3, b4, b5);
            util::log("lab: switch to %llX:%llX -> %llu", (unsigned long long)e.a, (unsigned long long)e.b,
                      (unsigned long long)(r & 0xFF));
        } else if (cmd == "item" || cmd == "jitem") {
            std::string why;
            Ped target = game::me();
            if (cmd == "jitem") target = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(0x072B3FF4u));
            bool ok = vspawn::giveItem(target, uint32_t(parseU64(arg(1))), arg(2).empty() ? 1 : int(parseU64(arg(2))), &why);
            util::log("lab: item %s %s", ok ? "ok" : "FAILED", why.c_str());
        } else if (cmd == "jgive") {
            // jgive ITEM SLOT: give Jason an item with the target slot in the block's +0x20
            std::string why;
            Ped target = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(0x072B3FF4u));
            bool ok = vspawn::giveItemRaw(target, uint32_t(parseU64(arg(1))), 1ull | (0xFFFFFFFFull << 32),
                                          (0xE4DF46D5ull << 32) | uint32_t(parseU64(arg(2))), 1, &why);
            util::log("lab: jgive %s %s", ok ? "ok" : "FAILED", why.c_str());
        } else if (cmd == "impact") {
            weapons::testImpact(int(parseU64(arg(1))));
            util::log("lab: impact %s done", arg(1).c_str());
        } else if (cmd == "wgive") {
            util::log("lab: wgive -> %s", vspawn::giveItem(game::me(), uint32_t(parseU64(arg(1))), 1, nullptr) ? "ok" : "FAILED");
        } else if (cmd == "wfit") {
            // wfit HASH MODE: give a weapon landing 0 keep (equip if there's room) / 1 swap (the pickup way) / 2 store
            util::log("lab: wfit %s %s -> %s", arg(1).c_str(), arg(2).c_str(),
                      weapons::giveWithFit(uint32_t(parseU64(arg(1))), int(parseU64(arg(2)))).c_str());
        } else if (cmd == "loadout") {
            util::log("lab: %s", weapons::loadoutState().c_str());
        } else if (cmd == "wcat") {
            util::log("lab: %s", weapons::catalogLab().c_str());
        } else if (cmd == "wvar") {
            util::log("lab: %s", weapons::variantLab(uint32_t(parseU64(arg(1)))).c_str());
        } else if (cmd == "items") {
            util::log("lab: %s", items::scanLab().c_str());
        } else if (cmd == "wtree") {
            util::log("lab: %s", wmods::treeLab().c_str());
        } else if (cmd == "wpart") {
            util::log("lab: %s", wmods::fitLab(uint32_t(parseU64(arg(1))), uint32_t(parseU64(arg(2)))).c_str());
        } else if (cmd == "igive") {
            util::log("lab: igive %s: %s", arg(1).c_str(), items::giveLab(uint32_t(parseU64(arg(1))), arg(2) == "mark").c_str());
        } else if (cmd == "carry") {
            util::log("lab: %s", weapons::carryState(arg(1)).c_str());
        } else if (cmd == "inv") {
            util::log("lab: inventory %s", weapons::inventory(arg(1).empty() ? game::me() : entityArg(arg(1))).c_str());
        } else if (cmd == "coll") {
            uint32_t c = arg(1)[0] == '0' ? uint32_t(parseU64(arg(1))) : util::joaat(arg(1).c_str());
            uint32_t r = arg(2).empty() ? util::joaat("loadout") : (arg(2)[0] == '0' ? uint32_t(parseU64(arg(2))) : util::joaat(arg(2).c_str()));
            WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED(game::me(), c, r);
            util::log("lab: collection %08X reason %08X given", c, r);
        } else if (cmd == "fg") {
            const double end = util::now() + std::max<uint64_t>(1, parseU64(arg(1))) ;
            while (!gameForeground() && util::now() < end) WAIT(100);
            util::log("lab: fg %s", gameForeground() ? "yes" : "timed out");
        } else if (cmd == "scen" || cmd == "nscen") {
            Ped p = cmd == "nscen" ? g_lastPed : game::me();
            uint32_t h = arg(1)[0] == '0' ? uint32_t(parseU64(arg(1))) : util::joaat(arg(1).c_str());
            int t = arg(2).empty() ? 0 : int(strtol(arg(2).c_str(), nullptr, 10));
            TASK::TASK_START_SCENARIO_IN_PLACE_HASH(p, h, t, TRUE, 0, -1.0f, FALSE);
            for (int i = 0; i < 30; ++i) WAIT(50);
            util::log("lab: scen %08X using %d active %d task %d", h, PED::IS_PED_USING_ANY_SCENARIO(p, FALSE) ? 1 : 0,
                      TASK::IS_PED_ACTIVE_IN_SCENARIO(p, FALSE) ? 1 : 0, TASK::PED_HAS_USE_SCENARIO_TASK(p) ? 1 : 0);
        } else if (cmd == "owned") {
            // owned FILE: lines "ITEM CAT SLOT" (hex); logs every item the story character's inventory holds
            Ped p = game::basePed();
            int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, p);
            int n = 0, k = 0;
            std::string acc;
            for (const std::string& l : util::readLines(util::dataDir() + L"lab\\" + util::toWide(arg(1)))) {
                std::vector<std::string> f = util::split(util::trim(l), ' ');
                if (f.empty() || f[0].empty()) continue;
                uint32_t it = uint32_t(strtoul(f[0].c_str(), nullptr, 16));
                int c = vh::invoke<int>(0x0368842118780FA2ull, inv, it, FALSE);
                if (c > 0) {
                    acc += util::fmt("%s:%s:%s:%d ", f[0].c_str(), f.size() > 1 ? f[1].c_str() : "", f.size() > 2 ? f[2].c_str() : "", c);
                    if (++n % 8 == 0) { util::log("lab: owned %s", acc.c_str()); acc.clear(); }
                }
                if (++k % 500 == 0) WAIT(0);
            }
            if (!acc.empty()) util::log("lab: owned %s", acc.c_str());
            util::log("lab: owned inv %d: %d of %d items", inv, n, k);
        } else if (cmd == "tree") {
            // tree ITEM [SLOT] [OUT]: find ITEM (in SLOT) anywhere, climb to the root, then write the whole inventory tree to lab\OUT (default tree.txt)
            Ped p = game::basePed();
            int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, p);
            alignas(16) uint64_t zero[8] = {}, g[8] = {}, d[16] = {};
            if (!vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, zero, uint32_t(parseU64(arg(1))), uint32_t(parseU64(arg(2).empty() ? "0" : arg(2))), g)) {
                util::log("lab: tree: item not found");
                continue;
            }
            for (int up = 0; up < 16; ++up) {
                memset(d, 0, sizeof(d));
                if (!vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, g, d, FALSE)) break;
                uint32_t par[4];
                memcpy(par, reinterpret_cast<uint8_t*>(d) + 0x14, 16);
                if (!(par[0] | par[1] | par[2] | par[3])) break;
                memset(g, 0, sizeof(g));
                memcpy(g, par, 16);
            }
            FILE* f = _wfopen((util::dataDir() + L"lab\\" + util::toWide(arg(3).empty() ? "tree.txt" : arg(3))).c_str(), L"w");
            int nodes = 0;
            std::function<void(const uint64_t*, int)> walk = [&](const uint64_t* guid, int depth) {
                alignas(16) uint64_t dd[16] = {};
                if (!vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, guid, dd, FALSE)) return;
                const uint8_t* b = reinterpret_cast<const uint8_t*>(dd);
                uint32_t item, slot, kids;
                memcpy(&item, b + 0x10, 4);
                memcpy(&slot, b + 0x24, 4);
                memcpy(&kids, b + 0x38, 4);
                if (f) fprintf(f, "%*s%08X slot %08X kids %u flags %02X %02X q %016llX guid %016llX%016llX\n", depth * 2, "", item, slot, kids, b[0x28], b[0x3c],
                                (unsigned long long)dd[6], (unsigned long long)guid[0], (unsigned long long)guid[1]);
                ++nodes;
                if (depth > 12) return;
                for (uint32_t i = 0; i < kids && i < 4096; ++i) {
                    alignas(16) uint64_t cd[16] = {};
                    if (!vh::invoke<BOOL>(0xD4C7C4BB3265B7A0ull, inv, guid, int(i), cd)) continue;
                    alignas(16) uint64_t cg[8] = {};
                    memcpy(cg, cd, 16);
                    walk(cg, depth + 1);
                }
                if (nodes % 64 == 0) WAIT(0);
            };
            walk(g, 0);
            if (f) fclose(f);
            util::log("lab: tree: %d nodes written", nodes);
        } else if (cmd == "wear") {
            // wear ITEM [0|1] [CHARSLOT] [REASON]: (un)equip a wardrobe item of the story character
            Ped p = game::basePed();
            int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, p);
            uint32_t cslot = arg(3).empty() ? 0xD07C7F8Du : uint32_t(parseU64(arg(3)));
            alignas(16) uint64_t zero[8] = {}, chr[8] = {}, wr[8] = {}, it[8] = {};
            BOOL a = arg(3) == "root" ? TRUE : vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, zero, 0x4F31C2D3u, cslot, chr);
            BOOL b = a && vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, chr, 0x350BCC77u, 0x3DABBFA7u, wr);
            uint32_t item = uint32_t(parseU64(arg(1)));
            BOOL c = FALSE;
            if (b) {
                alignas(16) uint64_t wd[16] = {};
                vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, wr, wd, FALSE);
                uint32_t kids;
                memcpy(&kids, reinterpret_cast<uint8_t*>(wd) + 0x38, 4);
                for (uint32_t i = 0; i < kids && i < 4096 && !c; ++i) {
                    alignas(16) uint64_t cd[16] = {};
                    if (!vh::invoke<BOOL>(0xD4C7C4BB3265B7A0ull, inv, wr, int(i), cd)) continue;
                    uint32_t id;
                    memcpy(&id, reinterpret_cast<uint8_t*>(cd) + 0x10, 4);
                    if (id == item) { memcpy(it, cd, 16); c = TRUE; }
                }
            }
            int r = -999;
            if (c) r = vh::invoke<int>(0x7AD89F2F8CBCEE1Dull, inv, it, arg(2) == "0" ? FALSE : TRUE, uint32_t(parseU64(arg(4))));
            util::log("lab: wear %08X char %d wardrobe %d item %d -> %d", item, a ? 1 : 0, b ? 1 : 0, c ? 1 : 0, r);
        } else if (cmd == "wardrobe" || cmd == "put") {
            // wardrobe: log what the story character owns/wears.  put ITEM [0|1] [MALE] [REASON]: (un)equip an owned item
            wardrobe::Contents c;
            std::string why;
            if (!wardrobe::load(game::basePed(), &c, &why, cmd == "put" ? int(parseU64(arg(3).empty() ? "1" : arg(3))) : (arg(1).empty() ? 1 : int(parseU64(arg(1)))))) { util::log("lab: wardrobe: %s", why.c_str()); continue; }
            if (cmd == "wardrobe") {
                std::string acc;
                for (auto& o : c.items) if (o.worn) acc += util::fmt("%08X@%08X ", o.item, o.slot);
                util::log("lab: wardrobe char %08X male %d items %zu worn: %s", c.characterSlot, c.male, c.items.size(), acc.c_str());
            } else {
                uint32_t item = uint32_t(parseU64(arg(1)));
                bool done = false;
                for (auto& o : c.items)
                    if (o.item == item) {
                        int r = wardrobe::equip(c.inv, o.guid, arg(2) != "0", uint32_t(parseU64(arg(4).empty() ? "0" : arg(4))));
                        util::log("lab: put %08X slot %08X was %d -> %d", item, o.slot, o.worn ? 1 : 0, r);
                        done = true;
                        break;
                    }
                if (!done) util::log("lab: put %08X: not owned", item);
            }
        } else if (cmd == "rec") {
            // rec ITEM: raw inventory record of an item in Jason's wardrobe
            wardrobe::Contents c;
            std::string why;
            if (!wardrobe::load(game::basePed(), &c, &why, 1)) { util::log("lab: rec: %s", why.c_str()); continue; }
            for (auto& o : c.items) {
                if (o.item != uint32_t(parseU64(arg(1)))) continue;
                alignas(16) uint64_t d[16] = {};
                vh::invoke<BOOL>(0x3B546F7668FF1710ull, c.inv, o.guid, d, FALSE);
                for (int i = 0; i < 16; i += 4)
                    util::log("lab: rec +%02X %016llX %016llX %016llX %016llX", i * 8, (unsigned long long)d[i], (unsigned long long)d[i + 1],
                              (unsigned long long)d[i + 2], (unsigned long long)d[i + 3]);
            }
        } else if (cmd == "idef") {
            // idef ITEM: the item database definition's (item, variant) pairs, via the engine's lookup at rva 0x3E479A0
            using Lookup = const uint8_t* (*)(uint32_t, uint32_t);
            const auto base = reinterpret_cast<uintptr_t>(getGameBase());
            const uint8_t* d = reinterpret_cast<Lookup>(base + 0x3E479A0)(0, uint32_t(parseU64(arg(1))));
            if (!d) { util::log("lab: idef: none"); continue; }
            uint32_t n;
            memcpy(&n, d + 0x3c, 4);
            const uint32_t* e = *reinterpret_cast<const uint32_t* const*>(d + 0x40);
            std::string acc;
            for (uint32_t i = 0; i < n && i < 64; ++i) acc += util::fmt("%08X:%08X ", e[i * 2], e[i * 2 + 1]);
            util::log("lab: idef %u: %s", n, acc.c_str());
        } else if (cmd == "pmap") {
            // pmap CHAR: the persistent character record's key -> value map (record table at rva 0x78ABA10, 0x948-byte records)
            const auto base = reinterpret_cast<uintptr_t>(getGameBase());
            const uint8_t* tab = *reinterpret_cast<const uint8_t* const*>(base + 0x78ABA10);
            const uint16_t n = *reinterpret_cast<const uint16_t*>(base + 0x78ABA18);
            const uint32_t want = uint32_t(parseU64(arg(1)));
            for (uint16_t i = 0; tab && i < n; ++i) {
                const uint8_t* r = tab + size_t(i) * 0x948;
                if (*reinterpret_cast<const uint32_t*>(r) != want) continue;
                const uint32_t* e = *reinterpret_cast<const uint32_t* const*>(r + 0x10);
                const uint16_t cnt = *reinterpret_cast<const uint16_t*>(r + 0x18);
                std::string acc;
                for (uint16_t j = 0; e && j < cnt; ++j) {
                    acc += util::fmt("%08X=%08X,%08X,%08X ", e[j * 4], e[j * 4 + 1], e[j * 4 + 2], e[j * 4 + 3]);
                    if (j % 6 == 5) { util::log("lab: pmap %s", acc.c_str()); acc.clear(); }
                }
                util::log("lab: pmap %s (%u entries)", acc.c_str(), cnt);
            }
        } else if (cmd == "pool") {
            // pool FROM TO: entries of the item-set pool at rva 0x78A34D0 (count +4, 0x80-byte entries from +8; list at +0x48, generation at +0x78)
            const auto base = reinterpret_cast<uintptr_t>(getGameBase());
            const uint32_t cap = *reinterpret_cast<const uint32_t*>(base + 0x78A34D4);
            for (uint32_t i = uint32_t(parseU64(arg(1))); i <= uint32_t(parseU64(arg(2))) && i < cap; ++i) {
                const uint8_t* e = reinterpret_cast<const uint8_t*>(base + 0x78A34D8 + size_t(i) * 0x80);
                const uint32_t cnt = *reinterpret_cast<const uint32_t*>(e + 0x4C);
                const uint32_t* l = *reinterpret_cast<const uint32_t* const*>(e + 0x50);
                std::string acc;
                for (uint32_t j = 0; l && j < cnt && j < 12; ++j) acc += util::fmt("%08X:%08X ", l[j * 2], l[j * 2 + 1]);
                util::log("lab: pool %02X gen %u head %08X %08X n %u: %s", i, *reinterpret_cast<const uint16_t*>(e + 0x78),
                          *reinterpret_cast<const uint32_t*>(e), *reinterpret_cast<const uint32_t*>(e + 4), cnt, acc.c_str());
            }
        } else if (cmd == "pset") {
            // pset IDX POS ITEM: overwrite one item of an item-set pool entry's list in place
            const auto base = reinterpret_cast<uintptr_t>(getGameBase());
            uint8_t* e = reinterpret_cast<uint8_t*>(base + 0x78A34D8 + size_t(parseU64(arg(1))) * 0x80);
            const uint32_t cnt = *reinterpret_cast<const uint32_t*>(e + 0x4C), pos = uint32_t(parseU64(arg(2)));
            uint32_t* l = *reinterpret_cast<uint32_t**>(e + 0x50);
            if (l && pos < cnt) l[pos * 2] = uint32_t(parseU64(arg(3)));
            util::log("lab: pset %s[%u] = %s (n %u)", arg(1).c_str(), pos, arg(3).c_str(), cnt);
        } else if (cmd == "wlist") {
            // wlist [1|0]: every item in Jason's (1) or Lucia's (0) wardrobe, worn ones marked *
            wardrobe::Contents c;
            std::string why;
            if (!wardrobe::load(game::basePed(), &c, &why, arg(1).empty() ? -1 : int(parseU64(arg(1))))) { util::log("lab: wlist: %s", why.c_str()); continue; }
            std::string acc;
            int n = 0;
            for (auto& o : c.items) {
                acc += util::fmt("%s%08X@%08X ", o.worn ? "*" : "", o.item, o.slot);
                if (++n % 10 == 0) { util::log("lab: wlist %s", acc.c_str()); acc.clear(); }
            }
            if (!acc.empty()) util::log("lab: wlist %s", acc.c_str());
            util::log("lab: wlist char %08X male %d: %zu items", c.characterSlot, c.male, c.items.size());
        } else if (cmd == "mped") {
            // mped [strip | items]: the MetaPed component categories of the ped you control, by name (issue #13), and with strip
            // what Take Off Everything does, with its result
            std::vector<uint32_t> cats;
            std::string why;
            if (!metaped::read(game::me(), &cats, &why)) { util::log("lab: mped: %s", why.c_str()); continue; }
            util::log("lab: mped %zu components: %s", cats.size(), metaped::list(cats).c_str());
            if (arg(1) == "items") {
                // mped items: every piece with its item, category and the key Kerosene reads from the game's record of it
                // (0.10.0, issue #1: checks the record layout behind Put Clothes Back and outfits on any ped)
                std::vector<metaped::Worn> w;
                if (!metaped::worn(game::me(), &w, &why)) { util::log("lab: mped items: %s", why.c_str()); continue; }
                int keyed = 0;
                for (const metaped::Worn& x : w) {
                    keyed += x.keyAt >= 0;
                    util::log("lab: mped item %08X %-18s def %llX key %s%016llX %08X (record +%d)", x.item, metaped::name(x.cat).c_str(),
                              (unsigned long long)x.def, x.keyAt >= 0 ? "" : "NONE ", (unsigned long long)x.key.lo, x.key.hi, x.keyAt);
                }
                util::log("lab: mped items: %zu pieces, %d with a key from the game's record", w.size(), keyed);
            }
            if (arg(1) == "raw" || arg(1) == "keys") {
                // mped raw: the bytes behind every piece (0.12.1): its entry (0x28), the record it points to (0x60) and the definition
                // (0x60), in memory order, for pieces whose record holds no key that `mped items` can read.
                // mped keys: for every piece, the key the game's own builder makes for this body from the item (default pack 0 and
                // the pack-less form), next to the key `mped items` reads from the record; bytes in memory order, as the game stores them.
                auto hex = [](const uint8_t* b, size_t n) { std::string o; for (size_t i = 0; i < n; ++i) o += util::fmt("%02X%s", b[i], i + 1 < n ? " " : ""); return o; };
                if (arg(1) == "raw") {
                    std::vector<metaped::RawPiece> raw;
                    if (!metaped::rawPieces(game::me(), &raw, &why)) { util::log("lab: mped raw: %s", why.c_str()); continue; }
                    util::log("lab: mped raw: %zu pieces, body gender %d", raw.size(), metaped::bodyGender(game::me()));
                    for (size_t i = 0; i < raw.size(); ++i) {
                        const metaped::RawPiece& r = raw[i];
                        util::log("lab: mped raw %zu item %08X %s def %llX record %llX", i, r.item, metaped::name(r.cat).c_str(), (unsigned long long)r.def, (unsigned long long)r.rec);
                        util::log("lab: mped raw %zu entry  %s", i, hex(r.entry, sizeof r.entry).c_str());
                        util::log("lab: mped raw %zu record %s", i, r.haveRecord ? hex(r.record, sizeof r.record).c_str() : "unreadable");
                        util::log("lab: mped raw %zu def    %s", i, r.haveDef ? hex(r.definition, sizeof r.definition).c_str() : "unreadable");
                    }
                } else {
                    std::vector<metaped::Worn> w;
                    if (!metaped::worn(game::me(), &w, &why)) { util::log("lab: mped keys: %s", why.c_str()); continue; }
                    util::log("lab: mped keys: %zu pieces, body gender %d", w.size(), metaped::bodyGender(game::me()));
                    for (const metaped::Worn& x : w) {
                        uint8_t rec[12] = {}, bld[12] = {};
                        memcpy(rec, &x.key.lo, 8); memcpy(rec + 8, &x.key.hi, 4);
                        metaped::PieceKey k;
                        std::string kwhy;
                        const bool built = x.item && metaped::pieceKey(game::me(), x.item, &k, &kwhy, 0);
                        if (built) { memcpy(bld, &k.lo, 8); memcpy(bld + 8, &k.hi, 4); }
                        util::log("lab: mped key item %08X %-18s record %s | built %s (fits male %d female %d)", x.item, metaped::name(x.cat).c_str(),
                                  x.keyAt >= 0 ? hex(rec, 12).c_str() : "NONE", built ? hex(bld, 12).c_str() : (x.item ? kwhy.c_str() : "no item (body part)"),
                                  x.item ? metaped::itemFits(x.item, 0) : -1, x.item ? metaped::itemFits(x.item, 1) : -1);
                    }
                }
            }
            if (arg(1) == "strip") {
                const metaped::StripResult r = metaped::strip(game::me(), arg(2) == "body");  // mped strip body: as for a story character
                util::log("lab: mped strip: %s, body %d kept %d, asked [%s], off [%s], back [%s], left on [%s] %s", r.ok ? "ran" : "failed",
                          r.base ? 1 : 0, r.baseKept ? 1 : 0, metaped::list(r.requested).c_str(), metaped::list(r.removed).c_str(),
                          metaped::list(r.returned).c_str(), metaped::list(r.leftOn).c_str(), r.why.c_str());
                if (metaped::read(game::me(), &cats, &why)) util::log("lab: mped now %zu components: %s", cats.size(), metaped::list(cats).c_str());
            }
        } else if (cmd == "looks" || cmd == "wearlook") {
            // looks [$ped] / wearlook N [$ped]: Character Looks (looks.cpp, pull request #26) on you or the last ped created here
            const bool onPed = (cmd == "looks" ? arg(1) : arg(2)) == "$ped";
            const Ped who = onPed ? g_lastPed : game::me();
            std::vector<uint32_t> ids;
            std::string why;
            if (!looks::list(who, &ids, &why)) { util::log("lab: %s: %s", cmd.c_str(), why.c_str()); continue; }
            std::string list;
            for (size_t i = 0; i < ids.size(); ++i) list += util::fmt("%s%zu:%08X", i ? " " : "", i, ids[i]);
            util::log("lab: looks of %s: %zu [%s]", peds::nameOf(game::modelOf(who)).c_str(), ids.size(), list.c_str());
            if (cmd == "wearlook") {
                std::vector<uint32_t> before, after;
                metaped::read(who, &before, nullptr);
                const double t0 = util::now();
                why.clear();
                const looks::Result r = looks::wear(who, int(parseU64(arg(1))), &why);
                WAIT(1500);
                metaped::read(who, &after, nullptr);
                util::log("lab: wearlook %s: %s%s%s after %.2f s; look %zu -> %zu components: %s", arg(1).c_str(), looks::text(r), why.empty() ? "" : ": ",
                          why.c_str(), util::now() - t0, before.size(), after.size(), metaped::list(after).c_str());
            }
        } else if (cmd == "vmod") {
            // vmod [add ITEM | remove ITEM]: does your vehicle have a mod component, what sits in each slot (read through
            // the game's own functions AND through the native), and with add / remove: the fit / remove natives called the way VISE
            // calls them (vehicle = 2 cells, item, false), then the slots again. Sit in the car first.
            const Entity v = Entity(game::vehicle());
            vmods::Info in;
            const bool ok = vmods::inspect(v, &in);
            util::log("lab: vmod vehicle %llX:%llX image %s entity %llX CVehicle %llX ecs %08X modComp %llX modCompC1E %llX", (unsigned long long)v.a,
                      (unsigned long long)v.b, ok ? "ok" : "NOT 1.0.2.1", (unsigned long long)in.entity, (unsigned long long)in.vehicle, in.ecs,
                      (unsigned long long)in.comp, (unsigned long long)in.compC1E);
            struct SlotName { const char* name; uint32_t hash; };
            static const SlotName kSlots[] = {{"BOOST", 0xCF237743u}, {"TRACKER", 0x8C570222u}, {"PAINT1", 0xFDB508CBu}, {"PAINT2", 0x96853611u},
                                              {"PAINT3", 0x5A3D8325u}, {"PAINT_SEC", 0x32A87BF6u}};
            auto report = [&](const char* tag) {
                for (const SlotName& sn : kSlots) {
                    uint32_t raw = 0;
                    const bool rawOk = vmods::slot(in, sn.hash, &raw);
                    nativeInit(0x5F92584040AFFA8Bull);
                    nativePush64(v.a);
                    nativePush64(v.b);
                    nativePush64(sn.hash);
                    uint64_t* r = nativeCall();
                    util::log("lab: vmod %s %-9s %08X: game fn %s %08X | native %016llX %016llX", tag, sn.name, sn.hash, rawOk ? "ok" : "--", raw,
                              (unsigned long long)r[0], (unsigned long long)r[1]);
                }
            };
            report("slots");
            if (arg(1) == "add" || arg(1) == "remove") {
                const uint32_t item = uint32_t(parseU64(arg(2)));
                const bool add = arg(1) == "add";
                nativeInit(add ? 0xF8D9720AB9633C40ull : 0xBAF45734DD937C4Eull);
                nativePush64(v.a);
                nativePush64(v.b);
                nativePush64(item);
                if (add) nativePush64(0);
                uint64_t* r = nativeCall();
                util::log("lab: vmod %s %08X -> %016llX %016llX", arg(1).c_str(), item, (unsigned long long)r[0], (unsigned long long)r[1]);
                WAIT(500);
                report("after");
            }
        } else if (cmd == "lookped") {  // the flight's camera turns to $ped
            if (game::exists(g_lastPed)) rfly::labLookAt(game::coords(g_lastPed));
        } else if (cmd == "lookend") {
            rfly::labLookEnd();
        } else if (cmd == "lookveh") {
            if (game::exists(g_lastVeh)) rfly::labLookAt(game::coords(g_lastVeh));
        } else if (cmd == "hold") {  // hold feet|shoulder|veh [TURNS_A_SECOND], hold spin N, hold throw SPEED [UP], hold head, hold end: someone or something in your hands
            const std::string h = arg(1);
            if (h == "end") labhold::end();
            else if (h == "head") labhold::head();
            else if (h == "way") labhold::way(atoi(arg(2).c_str()));
            else if (h == "spin") labhold::spin(atof(arg(2).c_str()));
            else if (h == "throw") labhold::letGo(atof(arg(2).c_str()), atof(arg(3).c_str()));
            else labhold::start(h, h == "veh" ? Entity(g_lastVeh) : Entity(g_lastPed), atof(arg(2).c_str()));
        } else if (cmd == "disarm") {  // disarm: every weapon in your hands and on you gone, and in the hands of everyone within 40 m (clean fist fights)
            int n = 0;
            const auto strip = [&](const Ped& p) {
                for (int round = 0; round < 3; ++round)
                    for (int at = 0; at < 24; ++at) {
                        alignas(16) uint64_t g[4] = {};
                        if (!(vh::invoke<BOOL>(0xA71ADD9A96D61DDEull, p, at, g, TRUE) & 0xff) || !(g[0] | g[1])) continue;
                        vh::invoke<int>(0x6E7EEB7AAE3C48EAull, p, g, 0x8F86DE4Fu), ++n;
                    }
                WEAPON::SET_CURRENT_PED_WEAPON(p, 0x5595784Fu, TRUE, 0, FALSE, FALSE, 0);
            };
            strip(game::me());
            for (const Ped& p : game::pedsNear(game::me(), 24)) strip(p);
            WAIT(100);
            util::log("lab: disarm: %d taken, armed now %d", n, WEAPON::IS_PED_ARMED(game::me(), 7) & 0xff);
        } else if (cmd == "grab") {  // grab watch 0|1: logs every step of the game's own grab
            if (arg(1) == "set") features::options().unbreakableGrab = arg(2) != "0";  // grab set 0|1: the setting itself, not saved
            else if (arg(1) == "move") grab::labMove(uint32_t(parseU64(arg(2))), uint32_t(parseU64(arg(3))));  // grab move 0xMINE 0xTHEIRS: that move, for you and who is in front of you
            else grab::labWatch(arg(2) != "0");
        } else if (cmd == "native") {
            // native 0xID args...: raw native call. me = player ped, veh = your vehicle (2 cells each), $r = the last result, &N = zeroed 256-byte buffer N, -N / 0xN / N = one cell
            nativeInit(parseU64(arg(1)));
            std::string desc;
            for (int i = 2; !arg(i).empty(); ++i) {
                const std::string a = arg(i);
                if (a == "me" || a == "veh" || a == "$veh") {  // veh: the vehicle you're in, $veh: the last vcreate (two cells, like me)
                    Entity p = a == "me" ? Entity(game::me()) : a == "$veh" ? Entity(g_lastVeh) : Entity(game::vehicle());
                    nativePush64(p.a);
                    nativePush64(p.b);
                } else if (a == "$ped" || a == "$veh" || a == "$obj") {  // the lab's last spawn (two cells)
                    const Entity p = entityArg(a);
                    nativePush64(p.a);
                    nativePush64(p.b);
                } else if (a == "$r") {  // the previous native's first result cell
                    nativePush64(g_lastResult);
                } else if (a[0] == '&' || a[0] == '@') {  // &N zeroed, @N as filled by bset
                    int n = (a[1] - '0') & 3;
                    if (a[0] == '&') memset(g_bufs[n], 0, sizeof g_bufs[n]);
                    nativePush64(reinterpret_cast<uint64_t>(g_bufs[n]));
                } else if (a[0] == '-') {
                    nativePush64(uint64_t(int64_t(-int64_t(parseU64(a.substr(1))))) & 0xFFFFFFFFull);
                } else {
                    nativePush64(parseU64(a));
                }
                desc += a + " ";
            }
            uint64_t* r = nativeCall();
            g_lastResult = r[0];
            util::log("lab: native %s %s-> %016llX %016llX", arg(1).c_str(), desc.c_str(), (unsigned long long)r[0], (unsigned long long)r[1]);
            for (int n = 0; n < 4; ++n)
                if (g_bufs[n][0] || g_bufs[n][1] || g_bufs[n][2])
                    util::log("lab: native buf%d %016llX %016llX %016llX %016llX %016llX %016llX", n, (unsigned long long)g_bufs[n][0], (unsigned long long)g_bufs[n][1],
                              (unsigned long long)g_bufs[n][2], (unsigned long long)g_bufs[n][3], (unsigned long long)g_bufs[n][4], (unsigned long long)g_bufs[n][5]);
        } else if (cmd == "area") {  // area R [FLAGS]: the game's CLEAR_AREA alone, logs how much of what was there went
            const float r = arg(1).empty() ? 50.f : float(parseU64(arg(1)));
            world::labArea(std::max(5.f, std::min(300.f, r)), arg(2).empty() ? 0x0B5C0583u : uint32_t(parseU64(arg(2))));
        } else if (cmd == "fow" || cmd == "fowreset") {
            const std::string n = arg(1);
            const bool num = !n.empty() && n.find_first_not_of("0123456789") == std::string::npos;
            const uint32_t h = (n.size() > 2 && n[0] == '0' && (n[1] == 'x' || n[1] == 'X')) || num ? uint32_t(parseU64(n)) : util::joaat(n.c_str());
            if (cmd == "fowreset") {
                MAP::RESET_MINIMAP_FOW(h);
                util::log("lab: fowreset %08X (%s)", h, n.c_str());
                continue;
            }
            const float r = arg(2).empty() ? 300.f : float(atof(arg(2).c_str()));
            const float step = std::max(5.f, arg(3).empty() ? 25.f : float(atof(arg(3).c_str())));
            const Vector3 c = game::coords(game::me());
            int sent = 0;
            for (float y = c.y - r; y <= c.y + r; y += step)
                for (float x = c.x - r; x <= c.x + r; x += step) {
                    HUD::SET_MINIMAP_FOW_REVEAL_COORDINATE(game::vec(x, y, 0.f), h);
                    if (++sent % 250 == 0) WAIT(0);
                }
            MAP::_SET_MINIMAP_FOW_SHOULD_UPDATE(TRUE, h);
            util::log("lab: fow %08X (%s): %d reveals over a %.0f m square; open the pause map to look", h, n.c_str(), sent, 2 * r);
        } else if (cmd == "blip") {
            const std::string what = util::lower(arg(1));
            const uint32_t style = hashArg(arg(2));
            if (g_blips.size() >= kMaxLabBlips) { util::log("lab: blip: %zu lab blips already, run blipclear first", g_blips.size()); continue; }
            LabBlip b;
            if (what == "here" || what == "ahead") {
                b.coords = true;
                b.at = what == "here" ? game::coords(game::me()) : game::offset(game::me(), 0.f, 25.f, 0.f);
                b.id = MAP::BLIP_ADD_FOR_COORDS(style, b.at);
            } else {
                if (what == "ped") b.e = nearestOf(game::pedsNear(game::me(), 16));
                else if (what == "veh") b.e = nearestOf(game::vehiclesNear(game::me(), 16));
                else b.e = entityArg(arg(1));
                if (!b.e.valid() || !game::exists(b.e)) { util::log("lab: blip: no %s found", what.empty() ? "target" : what.c_str()); continue; }
                const int had = HUD::GET_BLIP_FROM_ENTITY(b.e, style);
                b.id = MAP::BLIP_ADD_FOR_ENTITY(style, b.e, hashArg(arg(3)), int(parseU64(arg(4))), game::vec(0.f, 0.f, 0.f), FALSE);
                util::log("lab: blip: %s %llX:%llX model %016llX, %.1f m away, GET_BLIP_FROM_ENTITY before: %d", what.c_str(),
                          (unsigned long long)b.e.a, (unsigned long long)b.e.b, (unsigned long long)game::modelOf(b.e),
                          game::dist(game::coords(b.e), game::coords(game::me())), had);
            }
            util::log("lab: blip %s style %08X (%s) -> id %d", what.c_str(), style, arg(2).empty() ? "0" : arg(2).c_str(), b.id);
            if (b.id == 0 || b.id == -1) { util::log("lab: blip: the game made no blip (id %d)", b.id); continue; }
            g_blips.push_back(b);
            logBlip("new", b);
            if (!b.coords) util::log("lab: blip: GET_BLIP_FROM_ENTITY after: %d", HUD::GET_BLIP_FROM_ENTITY(b.e, style));
        } else if (cmd == "blipset") {
            if (g_blips.empty()) { util::log("lab: blipset: no lab blip, run blip first"); continue; }
            LabBlip& b = g_blips.back();
            const std::string k = util::lower(arg(1));
            const uint32_t h = hashArg(arg(2));
            if (k == "attach") {
                const std::string what = util::lower(arg(2));
                Entity e;
                if (what == "ped") e = nearestOf(game::pedsNear(game::me(), 16));
                else if (what == "veh") e = nearestOf(game::vehiclesNear(game::me(), 16));
                else e = entityArg(arg(2));
                if (!e.valid() || !game::exists(e)) { util::log("lab: blipset attach: no %s found", what.empty() ? "target" : what.c_str()); continue; }
                const uint32_t style = arg(3).empty() ? 0x48C76438u : hashArg(arg(3));
                const int p3 = arg(4).empty() ? 0 : int(parseU64(arg(4)));
                const BOOL p4 = arg(5).empty() ? TRUE : (arg(5) != "0");
                const int got = _UNNAMED::_0x62918CED7CBC0752(b.id, e, int(style), p3, p4);
                util::log("lab: blipset %d attach %s %llX:%llX style %08X p3 %d p4 %d -> %d", b.id, what.c_str(), (unsigned long long)e.a,
                          (unsigned long long)e.b, style, p3, p4 ? 1 : 0, got);
                if (got != 0 && got != -1) b.id = got;  // it may hand back a new handle
                b.e = e;
                b.coords = false;
            } else if (k == "colour" || k == "nocolour") {
                const int n = int(parseU64(arg(2)));
                util::log("lab: blipset %d %s %d -> %d", b.id, k.c_str(), n,
                          MAP::_0xB8122E322D15FD34(b.id, k == "colour" ? TRUE : FALSE, n) ? 1 : 0);
            } else if (k == "flash") {
                const BOOL on = arg(2) != "0";
                util::log("lab: blipset %d flash %d -> %d", b.id, on ? 1 : 0, MAP::_0x432C7F795B63E048(b.id, on, on) ? 1 : 0);
            } else if (k == "scale2d") {
                const float f = float(atof(arg(2).c_str()));
                util::log("lab: blipset %d scale2d %.2f -> %d", b.id, f, _UNNAMED::_0xD46FFD61197283D9(b.id, f, f) ? 1 : 0);
            } else if (k == "sprite") {
                HUD::SET_BLIP_SPRITE(b.id, h, arg(3) == "1" ? TRUE : FALSE);
                util::log("lab: blipset %d sprite %08X (%s)", b.id, h, arg(2).c_str());
            } else if (k == "scale") {
                const float f = float(atof(arg(2).c_str()));
                util::log("lab: blipset %d scale %.2f -> %d", b.id, f, HUD::SET_BLIP_SCALE(b.id, f) ? 1 : 0);
            } else if (k == "mod" || k == "unmod") {
                const BOOL ok = k == "mod" ? MAP::BLIP_ADD_MODIFIER(b.id, h) : MAP::BLIP_REMOVE_MODIFIER(b.id, h);
                util::log("lab: blipset %d %s %08X (%s) -> %d", b.id, k.c_str(), h, arg(2).c_str(), ok ? 1 : 0);
            } else if (k == "style") {
                util::log("lab: blipset %d style %08X (%s) -> %d", b.id, h, arg(2).c_str(), MAP::_BLIP_SET_STYLE(b.id, h) ? 1 : 0);
            } else {
                util::log("lab: blipset: sprite HASH [1] | scale F | scale2d F | mod HASH | unmod HASH | style HASH | attach TARGET [STYLE] [P3] [P4]");
                continue;
            }
            logBlip("set", b);
        } else if (cmd == "blipmove") {
            if (g_blips.empty()) { util::log("lab: blipmove: no lab blip, run blip first"); continue; }
            LabBlip& b = g_blips.back();
            const std::string w = util::lower(arg(1));
            Vector3 to = w == "ahead" ? game::offset(game::me(), 0.f, 25.f, 0.f) : game::coords(game::me());
            if (w != "here" && w != "ahead" && !arg(3).empty())
                to = game::vec(float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())));
            const BOOL ok = HUD::SET_BLIP_COORDS(b.id, to);
            if (b.coords) b.at = to;
            util::log("lab: blipmove %d to (%.1f, %.1f, %.1f) -> %d", b.id, to.x, to.y, to.z, ok ? 1 : 0);
            logBlip("moved", b);
        } else if (cmd == "blipfollow") {
            const std::string what = util::lower(arg(1));
            Entity e;
            if (what == "ped") e = nearestOf(game::pedsNear(game::me(), 16));
            else if (what == "veh") e = nearestOf(game::vehiclesNear(game::me(), 16));
            else e = entityArg(arg(1));
            if (!e.valid() || !game::exists(e)) { util::log("lab: blipfollow: no %s found", what.empty() ? "target" : what.c_str()); continue; }
            if (g_blips.size() >= kMaxLabBlips) { util::log("lab: blipfollow: %zu lab blips already, run blipclear first", g_blips.size()); continue; }
            const double secs = arg(2).empty() ? 10.0 : std::max(1.0, std::min(120.0, atof(arg(2).c_str())));
            LabBlip b;
            b.e = e;  // logBlip compares with the entity
            b.id = MAP::BLIP_ADD_FOR_COORDS(hashArg(arg(3)), game::coords(e));
            util::log("lab: blipfollow %s %llX:%llX -> id %d, following for %.0f s", what.c_str(), (unsigned long long)e.a,
                      (unsigned long long)e.b, b.id, secs);
            if (b.id == 0 || b.id == -1) continue;
            g_blips.push_back(b);
            const Vector3 start = game::coords(e);
            int frames = 0, fails = 0;
            const double end = util::now() + secs;
            while (util::now() < end && game::exists(e) && HUD::DOES_BLIP_EXIST(b.id)) {
                if (!HUD::SET_BLIP_COORDS(b.id, game::coords(e))) ++fails;
                ++frames;
                WAIT(0);
            }
            const Vector3 now = game::exists(e) ? game::coords(e) : start;
            util::log("lab: blipfollow %d: %d frames, %d SET_BLIP_COORDS returned 0, entity moved %.1f m%s", b.id, frames, fails,
                      game::dist(start, now), game::exists(e) ? "" : " (then despawned)");
            logBlip("followed", b);
        } else if (cmd == "blipgrid") {
            // Two rows, 25 m and 45 m ahead, 10 m apart, left to right as the minimap shows them (it turns with you).
            static const char* const kStyles[] = {
                "blip_style_enemy", "blip_style_friendly", "blip_style_neutral", "blip_style_companion", "blip_style_cop",
                "blip_style_objective", "blip_style_objective_minor", "blip_style_mission", "blip_style_pickup_object",
                "blip_style_personal_vehicle", "blip_style_temporary_vehicle", "blip_style_cop_persistent",
                "blip_style_race_finish", "blip_style_loot_objective", "blip_style_pickup_weapon", "blip_style_safehouse",
                "blip_style_heat_vehicle", "blip_style_parking_spot"};
            const bool colours = util::lower(arg(1)) == "colours", custom = util::lower(arg(1)) == "custom";
            std::vector<int> prio;  // custom: STYLE[:PRIORITY] each
            std::vector<std::pair<uint32_t, int>> items;  // style, colour value (-1: none)
            std::vector<std::string> what;
            uint32_t icon;
            if (custom) {  // blipgrid custom ICON STYLE[:PRIO] ...: a style per blip, with SET_BLIP_PRIORITY when given
                icon = hashArg(arg(2).empty() ? "blip_npc" : arg(2));
                for (size_t i = 3; !arg(i).empty(); ++i) {
                    const std::string a = arg(i);
                    const size_t c = a.find(':');
                    items.push_back({hashArg(a.substr(0, c)), -1});
                    prio.push_back(c == std::string::npos ? -1 : atoi(a.substr(c + 1).c_str()));
                    what.push_back(a);
                }
            } else if (colours) {
                const uint32_t style = hashArg(arg(2).empty() ? "blip_style_neutral" : arg(2));
                icon = hashArg(arg(3).empty() ? "blip_car" : arg(3));
                for (size_t i = 4; !arg(i).empty(); ++i) { items.push_back({style, int(hashArg(arg(i)))}); what.push_back(arg(i)); }  // color_blue, 0x..., or a number
            } else {
                icon = hashArg(arg(2).empty() ? "blip_car" : arg(2));
                for (const char* st : kStyles) { items.push_back({util::joaat(st), -1}); what.push_back(st); }
            }
            const int perRow = 9;
            for (size_t i = 0; i < items.size() && g_blips.size() < kMaxLabBlips; ++i) {
                const int row = int(i) / perRow, col = int(i) % perRow;
                const int inRow = std::min(perRow, int(items.size()) - row * perRow);
                const float x = (float(col) - float(inRow - 1) * 0.5f) * 10.f, y = 25.f + 20.f * float(row);
                LabBlip b;
                b.coords = true;
                b.at = game::offset(game::me(), x, y, 0.f);
                b.id = MAP::BLIP_ADD_FOR_COORDS(items[i].first, b.at);
                if (!b.id) { util::log("lab: blipgrid %s: no blip", what[i].c_str()); continue; }
                HUD::SET_BLIP_SPRITE(b.id, icon, FALSE);
                if (i < prio.size() && prio[i] >= 0) TASK::_0x028F05B3DB4CB0FA(b.id, prio[i]);
                int ok = -1;
                if (items[i].second >= 0) ok = MAP::_0xB8122E322D15FD34(b.id, TRUE, items[i].second) ? 1 : 0;
                g_blips.push_back(b);
                util::log("lab: blipgrid row %d, %d from the left: %s%s -> id %d", row + 1, col + 1, what[i].c_str(),
                          ok < 0 ? "" : ok ? " (colour set)" : " (colour refused)", b.id);
            }
        } else if (cmd == "mmdump") {
            visuals::dumpMinimap();
        } else if (cmd == "blipcheck") {
            if (g_blips.empty()) util::log("lab: blipcheck: no lab blips");
            for (const LabBlip& b : g_blips) logBlip("check", b);
        } else if (cmd == "blipclear") {
            // REMOVE_BLIP takes the blip by pointer in GTA V and RDR2 (it zeroes it), so it gets the address of a cell holding the
            // id: given a bare id, a native that wants a pointer would read a small number as an address and crash the game.
            const bool byId = util::lower(arg(1)) == "clear";
            for (const LabBlip& b : g_blips) {
                alignas(16) uint64_t cell[2] = {uint64_t(uint32_t(b.id)), 0};
                BOOL ok = TRUE;
                if (byId) ok = MAP::_CLEAR_BLIP(b.id);
                else HUD::REMOVE_BLIP(Any(reinterpret_cast<uintptr_t>(cell)));
                util::log("lab: blipclear %d via %s -> %d, cell now %lld, exists %d", b.id, byId ? "_CLEAR_BLIP" : "REMOVE_BLIP(&id)", ok ? 1 : 0,
                          (long long)int32_t(uint32_t(cell[0])), HUD::DOES_BLIP_EXIST(b.id) ? 1 : 0);
            }
            util::log("lab: blipclear: %zu lab blips handled", g_blips.size());
            g_blips.clear();
        } else if (cmd == "money") {
            // money [SET]: log the ped-cash natives for you and your base ped; with SET, write it to both and read it back.
            // (Cash research: the story wallet is an inventory item, see `wallet` and research\cash\NOTES.md.)
            Ped me = game::me();
            Ped base = game::basePed();
            util::log("lab: money before: me %d base %d", int(PED::GET_PED_MONEY(me)), int(PED::GET_PED_MONEY(base)));
            if (!arg(1).empty()) {
                const int v = int(parseU64(arg(1)));
                PED::SET_PED_MONEY(me, v);
                if (base.a != me.a || base.b != me.b) PED::SET_PED_MONEY(base, v);
                WAIT(0);
                util::log("lab: money after SET %d: me %d base %d", v, int(PED::GET_PED_MONEY(me)), int(PED::GET_PED_MONEY(base)));
            }
        } else if (cmd == "fp") {
            // fp [on|off|catch]: First Person state, the camera component's view-mode fields and flags (firstperson.cpp)
            firstperson::lab(arg(1));
        } else {
            rest = true;
        }
        if (!rest) continue;
        if (cmd == "wallet") {
            // wallet: log the story wallet as the inventory natives report it (item 7C407083), to compare with your on-screen cash
            // wallet add N | wallet set N: change it through the game's own inventory code (wallet.cpp), then log both reads
            uint64_t g[2] = {};
            uint32_t q = 0;
            if (player::walletRecord(g, &q)) util::log("lab: wallet guid %016llX%016llX quantity %u", (unsigned long long)g[0], (unsigned long long)g[1], q);
            else util::log("lab: wallet: not found in this character's inventory");
            int64_t cash = -1;
            const wallet::Result rr = wallet::read(&cash);
            util::log("lab: wallet game getter: %s, cash %lld", wallet::text(rr), (long long)cash);
            int64_t all[4] = {};
            if (wallet::balances(all) == wallet::Result::Ok)
                util::log("lab: wallet game balances: cash %lld, bank %lld, stash %lld, total %lld", (long long)all[0], (long long)all[1], (long long)all[2], (long long)all[3]);
            for (wallet::Bucket b : {wallet::Bucket::Bank, wallet::Bucket::Stash}) {
                int64_t q1 = 0;
                int n1 = 0;
                const wallet::Result rb = wallet::readBucket(b, &q1, &n1);
                util::log("lab: wallet %s: %s, %d stack(s), first stack %lld", b == wallet::Bucket::Bank ? "bank (BuckMe = first stack)" : "stash", wallet::text(rb), n1, (long long)q1);
            }
            // wallet [bank|stash] add|set N: bank / stash change the game's other two money containers (BuckMe is the first Bank stack)
            int ai = 1;
            wallet::Bucket bk = wallet::Bucket::Wallet;
            if (arg(1) == "bank" || arg(1) == "stash") {
                bk = arg(1) == "bank" ? wallet::Bucket::Bank : wallet::Bucket::Stash;
                ai = 2;
            }
            if (arg(ai) == "add" || arg(ai) == "set") {
                int64_t b = 0, a = 0;
                const int64_t n = int64_t(parseU64(arg(ai + 1)));
                const wallet::Result r = arg(ai) == "add" ? wallet::add(n, &b, &a, bk) : wallet::set(n, &b, &a, bk);
                WAIT(0);
                util::log("lab: wallet %s %s %lld: %s, %lld -> %lld", ai == 2 ? arg(1).c_str() : "wallet", arg(ai).c_str(), (long long)n, wallet::text(r), (long long)b, (long long)a);
                if (player::walletRecord(g, &q)) util::log("lab: wallet after, as the inventory natives report it: %u", q);
            }
            // wallet bank pay N / wallet bank topup N (0.12.0, #53): BuckMe through the game's own transaction, as Add / Set BuckMe
            if (arg(1) == "bank" && (arg(2) == "pay" || arg(2) == "topup")) {
                int64_t b = 0, a = 0;
                const int64_t n = int64_t(parseU64(arg(3)));
                const wallet::Result r = arg(2) == "pay" ? wallet::creditBank(n, &b, &a) : wallet::topUpBank(n, &b, &a);
                util::log("lab: wallet bank %s %lld: %s, bank %lld -> %lld", arg(2).c_str(), (long long)n, wallet::text(r), (long long)b, (long long)a);
            }
        } else if (cmd == "bset") {
            // bset N clear | bset N OFF VAL...: write 32-bit values into scratch buffer N from byte offset OFF
            int n = int(parseU64(arg(1))) & 3;
            if (arg(2) == "clear") memset(g_bufs[n], 0, sizeof g_bufs[n]);
            else {
                size_t off = size_t(parseU64(arg(2)));
                for (int i = 3; !arg(i).empty() && off + 4 <= sizeof g_bufs[n]; ++i, off += 4) {
                    uint32_t v = uint32_t(parseU64(arg(i)));
                    memcpy(reinterpret_cast<uint8_t*>(g_bufs[n]) + off, &v, 4);
                }
            }
        } else if (cmd == "focusbar") {
            util::log("lab: focusbar %.2f (enabled %d, active %d)", outfitlive::special::amount(), int(PLAYER::IS_SPECIAL_ABILITY_ENABLED(game::me(), 0)),
                      int(PLAYER::IS_SPECIAL_ABILITY_ACTIVE(game::me(), 0)));
        } else if (cmd == "look") {
            wardrobe::labLook(arg(1), arg(2));
        } else if (cmd == "rebuild") {
            util::log("lab: rebuild %s", game::rebuildStoryCharacter(uint32_t(parseU64(arg(1)))) ? "ok" : "FAILED");
        } else if (cmd == "pout") {
            // pout CHAR [OUTFIT]: log (and set) a story character's outfit override
            const uint32_t ch = uint32_t(parseU64(arg(1)));
            if (!arg(2).empty()) vh::invoke<void>(0x12E2F421D207632Dull, ch, uint32_t(parseU64(arg(2))));
            util::log("lab: pout %08X = %08X", ch, uint32_t(vh::invoke<int>(0x8213FCAC2369AA2Bull, ch)));
        } else if (cmd == "story") {
            // story HASH [here]: log the story character's ped; "here" puts it 2 m in front of you, "back" returns it
            static Vector3 saved{};
            uint32_t h = uint32_t(parseU64(arg(1)));
            Entity pc = PERSCHAR::VI_GET_PERSISTENT_CHARACTER(h);
            Ped sp = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
            Vector3 c = game::coords(sp);
            util::log("lab: story %08X ped %llX:%llX exists %d at %.1f %.1f %.1f visible %d", h, (unsigned long long)sp.a, (unsigned long long)sp.b,
                      game::exists(sp) ? 1 : 0, c.x, c.y, c.z, ENTITY::IS_ENTITY_VISIBLE(sp) ? 1 : 0);
            if (arg(2) == "spawn") {
                Ped np = PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
                for (int i = 0; i < 40 && !game::exists(np); ++i) { WAIT(50); np = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc); }
                sp = np;
                saved = game::coords(sp);
                Vector3 t = game::offset(game::me(), 0.8f, 2.2f, 0);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(sp, t, FALSE, FALSE, FALSE, -1.0f);
                ENTITY::SET_ENTITY_HEADING(sp, game::heading(game::me()) + 180.0f);
                ENTITY::SET_ENTITY_VISIBLE(sp, TRUE);
                ENTITY::FREEZE_ENTITY_POSITION(sp, TRUE);
                util::log("lab: story spawned %llX:%llX exists %d visible %d", (unsigned long long)sp.a, (unsigned long long)sp.b, game::exists(sp) ? 1 : 0,
                          ENTITY::IS_ENTITY_VISIBLE(sp) ? 1 : 0);
            } else if (arg(2) == "despawn") {
                ENTITY::FREEZE_ENTITY_POSITION(sp, FALSE);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(sp, saved, FALSE, FALSE, FALSE, -1.0f);
                ENTITY::SET_ENTITY_VISIBLE(sp, FALSE);
            } else if (arg(2) == "here" && game::exists(sp)) {
                saved = c;
                Vector3 t = game::offset(game::me(), 0, 2.5f, 0);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(sp, t, FALSE, FALSE, FALSE, -1.0f);
                ENTITY::SET_ENTITY_VISIBLE(sp, TRUE);
            } else if (arg(2) == "back" && game::exists(sp)) {
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(sp, saved, FALSE, FALSE, FALSE, -1.0f);
            }
        } else if (cmd == "jraw" || cmd == "mraw") {
            // jraw ITEM C3 C4 C5: VI_GIVE_ITEM_TO_PED_ASYNC to Jason's ped (mraw: to you) with raw block cells
            std::string why;
            Ped target = cmd == "mraw" ? game::me() : PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(0x072B3FF4u));
            bool ok = vspawn::giveItemRaw(target, uint32_t(parseU64(arg(1))), parseU64(arg(2)), parseU64(arg(3)), parseU64(arg(4)), &why);
            int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, target);
            for (int i = 0; i < 20; ++i) WAIT(0);
            util::log("lab: %s %s %s count now %d", cmd.c_str(), ok ? "ok" : "FAILED", why.c_str(),
                      vh::invoke<int>(0x0368842118780FA2ull, inv, uint32_t(parseU64(arg(1))), FALSE));
        } else if (cmd == "dress") {
            wardrobe::testWear(uint32_t(parseU64(arg(1))));
            util::log("lab: dress %s queued", arg(1).c_str());
        } else if (cmd == "guidscan") {
            // guidscan ITEM FILE [last]: try every slot in lab\FILE for ITEM under the root (or the last GUID)
            Ped p = game::basePed();
            int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, p);
            alignas(16) uint64_t parent[8] = {}, out[8] = {};
            if (arg(3) == "last") memcpy(parent, g_last, sizeof(parent));
            uint32_t item = uint32_t(parseU64(arg(1)));
            int k = 0, hits = 0;
            for (const std::string& l : util::readLines(util::dataDir() + L"lab\\" + util::toWide(arg(2)))) {
                uint32_t slot = uint32_t(strtoul(util::trim(l).c_str(), nullptr, 16));
                memset(out, 0, sizeof(out));
                if (vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, parent, item, slot, out)) {
                    util::log("lab: guidscan %08X in slot %08X -> %016llX %016llX", item, slot, (unsigned long long)out[0], (unsigned long long)out[1]);
                    if (!hits++) memcpy(g_last, out, sizeof(g_last));
                }
                if (++k % 1000 == 0) WAIT(0);
            }
            util::log("lab: guidscan %08X: %d hits of %d", item, hits, k);
        } else if (cmd == "guid") {
            // guid ITEM SLOT [from]   find an item's GUID under the last GUID found (or none), log it
            uint64_t* last = g_last;
            Ped p = game::basePed();
            int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, p);
            alignas(16) uint64_t parent[8] = {}, out[8] = {};
            if (arg(3) == "last") memcpy(parent, last, sizeof(parent));
            uint32_t item = uint32_t(parseU64(arg(1))), slot = uint32_t(parseU64(arg(2)));
            BOOL ok = vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, parent, item, slot, out);
            util::log("lab: guid %08X in %08X -> %d  %016llX %016llX %016llX %016llX", item, slot, ok ? 1 : 0, (unsigned long long)out[0],
                      (unsigned long long)out[1], (unsigned long long)out[2], (unsigned long long)out[3]);
            if (ok) memcpy(last, out, sizeof(g_last));
            if (arg(4) == "kids") {
                for (const std::string& s : util::split(arg(5), ',')) {
                    uint32_t sl = uint32_t(strtoul(s.c_str(), nullptr, 16));
                    int c = vh::invoke<int>(0x60C53ABAFCC11B47ull, inv, last, sl);
                    alignas(16) uint64_t eq[8] = {}, data[32] = {};
                    BOOL e = vh::invoke<BOOL>(0x4DA0A53541FEDA8Eull, inv, last, sl, 0, eq);
                    BOOL g = e ? vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, eq, data, FALSE) : FALSE;
                    util::log("lab:   slot %08X kids %d equipped %d %016llX %016llX item? %d %016llX %016llX %016llX %016llX", sl, c, e ? 1 : 0,
                              (unsigned long long)eq[0], (unsigned long long)eq[1], g ? 1 : 0, (unsigned long long)data[0],
                              (unsigned long long)data[1], (unsigned long long)data[2], (unsigned long long)data[3]);
                }
            }
        } else if (cmd == "visible") {
            Entity e = entityArg(arg(1));
            ENTITY::SET_ENTITY_VISIBLE(e, arg(2) != "0");
            util::log("lab: visible -> %d", ENTITY::IS_ENTITY_VISIBLE(e) ? 1 : 0);
        } else if (cmd == "run") {
            // run MS SPRINT MODE VAL [TYPE]: hold W (and Shift) on the player, applying MODE each frame
            // (none | moverate | force | nudge), and measure how far the player gets.
            if (arg(5) != "npc" && arg(6) != "npc") {
                const double until = util::now() + 120.0;  // wait for the player to be in the game window
                while ((!gameForeground() || ui::isOpen()) && util::now() < until) WAIT(250);
            }
            const bool keys = gameForeground() && !ui::isOpen();
            const double ms = double(parseU64(arg(1)));
            const bool sprint = arg(2) == "1";
            const std::string mode = arg(3);
            const float val = float(atof(arg(4).c_str()));
            Ped e = arg(5) == "npc" || arg(6) == "npc" ? Ped(g_lastPed) : game::me();
            const bool useKeys = keys && e == game::me();
            const std::string held = (arg(6).empty() || arg(6) == "npc") ? std::string("W") : util::upper(arg(6));
            if (useKeys) {
                for (char c : held) sendKey(c, false);
                if (sprint) sendKey(VK_SHIFT, false);
            } else {
                Vector3 to = game::offset(e, 0, 200.f, 0);
                TASK::TASK_GO_STRAIGHT_TO_COORD(e, to.x, to.y, to.z, sprint ? 3.0f : 2.0f, Any(20000), 0, Any(0), 0.5f, 0.f, 0);
            }
            double tw = util::now();
            while (util::now() - tw < 0.8) WAIT(0);  // get going first
            Vector3 p0 = game::coords(e);
            const double t0 = util::now();
            double prevT = t0;
            int n = 0;
            while (util::now() - t0 < ms / 1000.0) {
                const double tnow = util::now();
                const float dts = float(std::min(0.1, std::max(0.0, tnow - prevT)));
                if (mode == "moverate") PED::SET_PED_MOVE_RATE_OVERRIDE(e, val);
                else if (mode == "speed") player::runBoost(e, val, dts);
                else if (mode == "force" && !ENTITY::IS_ENTITY_IN_AIR(e) && ENTITY::GET_ENTITY_SPEED(e) < 12.f)
                    ENTITY::APPLY_FORCE_TO_ENTITY(e, arg(5).empty() ? 4 : int(parseU64(arg(5))), game::vec(0, val, 0), game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
                else if (mode == "nudge") {
                    Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE);
                    Vector3 p = game::coords(e);
                    p.x += v.x * dts * (val - 1.f);
                    p.y += v.y * dts * (val - 1.f);
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, p, TRUE, TRUE, FALSE, -1.0f);
                }
                if (n % 8 == 0) {
                    Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE);
                    util::log("lab:   t=%.2f hs=%.2f walk=%d run=%d sprint=%d foot=%d air=%d mbr=%.2f", tnow - t0,
                              std::sqrt(v.x * v.x + v.y * v.y), TASK::IS_PED_WALKING(e) ? 1 : 0, TASK::IS_PED_RUNNING(e) ? 1 : 0,
                              TASK::IS_PED_SPRINTING(e) ? 1 : 0, PED::IS_PED_ON_FOOT(e) ? 1 : 0, ENTITY::IS_ENTITY_IN_AIR(e) ? 1 : 0,
                              TASK::GET_PED_DESIRED_MOVE_BLEND_RATIO(e));
                }
                ++n;
                prevT = util::now();
                WAIT(0);
            }
            Vector3 p1 = game::coords(e);
            const double dt = std::max(0.001, util::now() - t0);
            if (useKeys) {
                for (char c : held) sendKey(c, true);
                if (sprint) sendKey(VK_SHIFT, true);
            } else {
                TASK::CLEAR_PED_TASKS(e, FALSE, FALSE);
            }
            util::log("lab: run(%s) sprint=%d %s %.2f: %.2f m in %.2f s = %.2f m/s (%d frames, ragdoll %d)", useKeys ? "keys" : "task", sprint ? 1 : 0,
                      mode.c_str(), val, game::dist(p0, p1), dt, game::dist(p0, p1) / dt, n, PED::IS_PED_RAGDOLL(e) ? 1 : 0);
        } else if (cmd == "undo") {  // Undo Last Teleport, as the menu does it
            const Vector3 p = game::coords(game::mover());
            util::log("lab: undo from %.1f %.1f %.1f", p.x, p.y, p.z);
            bookmarks::undo();
        } else if (cmd == "jump") {  // jump: the game's own jump task on you, then the flight traced until you've landed
            Ped e = game::me();
            // jump [LEVEL]: the game's jump task; with a level (0 High, 1 Higher, 2 Sky) Super Jump's launch is forced at
            // that level too, in case the task's jump isn't seen as one. Then the flight traced until you've landed.
            // "jump watch": no task, wait up to 10 s for you to jump yourself (keys sent from outside), then trace.
            const bool watch = arg(1) == "watch";
            if (!watch) TASK::TASK_JUMP(e, TRUE);
            int jf = -1;
            for (int i = 0; i < (watch ? 600 : 30) && jf < 0; ++i) { WAIT(0); if (PED::IS_PED_JUMPING(e)) jf = i; }
            util::log("lab: jump: jumping after %d frames", jf);
            if (!watch && !arg(1).empty()) features::labLaunch(atoi(arg(1).c_str()));
            const double t0 = util::now();
            float top = game::coords(e).z, z0 = top, minVz = 0;
            int rag = 0, frames = 0, fallF = 0;
            bool left = false;
            while (util::now() - t0 < 14.0) {
                WAIT(0);
                ++frames;
                const Vector3 c = game::coords(e);
                static float lastZ = 0;
                static double lastT = 0;
                const double tn = util::now();
                if (lastT > 0 && tn - lastT > 0.001 && tn - lastT < 0.2) minVz = std::min(minVz, float((c.z - lastZ) / (tn - lastT)));
                lastZ = c.z;
                lastT = tn;
                top = std::max(top, c.z);
                if (PED::IS_PED_RAGDOLL(e)) ++rag;
                if (PED::IS_PED_FALLING(e)) ++fallF;
                if (c.z > z0 + 1.f) left = true;
                if (left && !ENTITY::IS_ENTITY_IN_AIR(e) && !PED::IS_PED_FALLING(e) && c.z < z0 + 3.f && util::now() - t0 > 1.0) break;
            }
            util::log("lab: jump %.1f m up, fastest fall %.1f m/s, ragdoll frames %d, falling frames %d, of %d, %.1f s", top - z0, -minVz, rag, fallF, frames, util::now() - t0);
        } else if (cmd == "vdmg") {  // vdmg X Y Z DAMAGE RADIUS: SET_VEHICLE_DAMAGE on the last spawned vehicle (offsets in its axes)
            const Entity v = g_lastVeh;
            const bool ok = game::nativeOk(0xA1DD317EA8FD4F29ull);
            const float before = game::exists(v) ? VEHICLE::GET_VEHICLE_BODY_HEALTH(v) : -1.f;
            if (ok && game::exists(v)) {
                VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(v, TRUE);
                vh::invoke<void>(0xA1DD317EA8FD4F29ull, v, float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())),
                                 float(atof(arg(4).c_str())), float(atof(arg(5).c_str())), TRUE);
            }
            util::log("lab: vdmg native %s, body %.0f -> %.0f", ok ? "present" : "MISSING", before, game::exists(v) ? VEHICLE::GET_VEHICLE_BODY_HEALTH(v) : -1.f);
        } else if (cmd == "floors") {  // floors X Y: every floor straight down there; tpz X Y Z: teleportToGround with a height
            const std::vector<float> f = game::floorsAt(float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), 400.f);
            std::string out;
            for (float z : f) out += util::fmt(" %.1f", z);
            util::log("lab: floors (%zu):%s", f.size(), out.c_str());
        } else if (cmd == "tpz") {
            float z = 0;
            const bool ok = game::teleportToGround(game::mover(), float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), &z);
            util::log("lab: tpz landed %.1f (%s)", z, ok ? "floor" : "map height");
        } else if (cmd == "where") {
            const Vector3 p = game::coords(game::mover());
            util::log("lab: at %.1f %.1f %.1f heading %.1f", p.x, p.y, p.z, game::heading(game::mover()));
        } else if (cmd == "bg") {
            // bg spawn N | bg state | bg aim | bg esp | bg inside | bg station [wait|patrol|off] [N] | bg dismiss | bg enemy (an unarmed ped 12 m ahead attacks you) | bg jump M (you move M m ahead)
            const std::string sub = arg(1);
            if (sub == "spawn") bodyguards::spawnSquad(std::max(1, int(parseU64(arg(2)))));
            else if (sub == "state") bodyguards::logState();
            else if (sub == "mind") bodyguards::labMindControl();
            else if (sub == "esp") bodyguards::logEsp();
            else if (sub == "inside") bodyguards::labInside();
            else if (sub == "station") {
                const std::string mode = arg(2);
                const int m = mode == "wait" ? 1 : mode == "patrol" ? 2 : mode == "off" ? 0 : -1;
                const int n = mode.empty() || arg(3).empty() ? -1 : int(parseU64(arg(3)));
                bodyguards::labStation(m, n);
            }
            else if (sub == "arm") bodyguards::labArm();
            else if (sub == "rearm") bodyguards::labRearm();
            else if (sub == "path") bodyguards::labPath();
            else if (sub == "climb") {
                // bg climb on|off|drop N; no args dumps the settings.
                const std::string mode = arg(2);
                const int drop = arg(3).empty() ? -1 : int(parseU64(arg(3)));
                if (mode.empty() || mode == "on" || mode == "off" || mode == "drop")
                    bodyguards::labClimb(mode, drop);
                else util::log("lab: bg climb: use on|off|drop N");
            }
            else if (sub == "aim") {
                int how = 0;
                game::aimedPed(&how, true);
                const game::AimInfo& a = game::lastAim();
                const auto hx = [](const Entity& e) {
                    return util::fmt("%llX:%llX", (unsigned long long)e.a, (unsigned long long)e.b);
                };
                util::log("lab: bg aim: player %d free %d %s lock %d %s cone %d %s nearest %s %.1f m %.1f deg winner %d %s",
                          game::player(), a.free ? 1 : 0, hx(a.freePed).c_str(), a.lock ? 1 : 0, hx(a.lockPed).c_str(),
                          a.cone ? 1 : 0, hx(a.conePed).c_str(), hx(a.nearestPed).c_str(), a.nearestDist, a.nearestAngle,
                          how, hx(a.ped).c_str());
            }
            else if (sub == "dismiss") bodyguards::dismissAll();
            else if (sub == "enemy") {
                // bg enemy [N] [armed]: N attackers in an arc 12-30 m ahead; "armed" gives them the Gunslinger set
                const int n = std::max(1, std::min(8, int(parseU64(arg(2)))));
                const bool armed = arg(3) == "armed";
                const uint64_t k = util::modelKey("a_m_y_aa_touristglam_casual_heavy_mid_00");
                game::loadModel(k, 6000);
                Ped m = game::me();
                for (int i = 0; i < n; ++i) {
                    Ped p;
                    const float x = (float(i) - float(n - 1) / 2.f) * 4.f, y = n == 1 ? 12.f : 25.f;
                    if (!game::createPed(k, game::offset(m, x, y, 0), game::heading(m) + 3.14159f, &p)) continue;
                    g_lastPed = p;
                    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
                    if (armed) game::giveWeaponSet(p, 1);
                    TASK::TASK_COMBAT_PED(p, m, 0, 0, 0, 0);
                    util::log("lab: enemy %llX:%llX attacking", (unsigned long long)p.a, (unsigned long long)p.b);
                }
                game::releaseModel(k);
            } else if (sub == "jump") {
                Entity e = game::mover();
                game::teleport(e, game::offset(e, 0, float(atof(arg(2).c_str())), 0.5f));
            }
        } else if (cmd == "tp") {
            // tp X Y Z [HEADING_RAD]: move the player
            Ped e = game::me();
            bookmarks::rememberSpot();
            if (arg(3).empty() || atof(arg(3).c_str()) == 0.0)  // no Z: find the ground
                game::teleportToGround(e, float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), 100.f);
            else
                game::teleport(e, game::vec(float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str()))));
            if (!arg(4).empty()) ENTITY::SET_ENTITY_HEADING(e, float(atof(arg(4).c_str())));  // radians
        } else if (cmd == "vpresets" || cmd == "vpreset" || cmd == "vitems" || cmd == "vkeep") {
            // vpresets [T]: the presets of the car's kit; vpreset HASH [T]: apply one; vitems [T]: its kit and parts.
            // T: myveh (default when driving) or $veh (the last vcreate)
            const bool one = cmd == "vpreset" || cmd == "vkeep";
            Entity t = entityArg(arg(one ? 2 : 1).empty() ? std::string(game::vehicle().valid() ? "myveh" : "$veh") : arg(one ? 2 : 1));
            if (!game::exists(t)) { util::log("lab: %s: no vehicle (sit in one, or vcreate first)", cmd.c_str()); continue; }
            std::string list;
            if (cmd == "vitems") {
                for (uint32_t it : vpresets::items(t)) list += util::fmt(" %08X", it);
                util::log("lab: vitems %016llX kit %08X:%s", (unsigned long long)game::modelOf(t), vpresets::kitOf(t), list.empty() ? " (none read)" : list.c_str());
            } else if (!one) {
                for (uint32_t h : vpresets::possible(t)) list += util::fmt(" %08X", h);
                util::log("lab: vpresets %016llX kit %08X:%s", (unsigned long long)game::modelOf(t), vpresets::kitOf(t), list.empty() ? " (none)" : list.c_str());
            } else if (cmd == "vkeep") {  // vkeep HASH [T]: the preset, keeping the parts it would take off (the body)
                const uint32_t h = uint32_t(parseU64(arg(1)));
                util::log("lab: vkeep %08X -> %s, kit now %08X", h, vpresets::applyKeepingBody(t, h) ? "applied" : "nothing to apply", vpresets::kitOf(t));
            } else {
                const uint32_t h = uint32_t(parseU64(arg(1)));
                util::log("lab: vpreset %08X -> %s, kit now %08X", h, vpresets::apply(t, h) ? "applied" : "nothing to apply", vpresets::kitOf(t));
            }
        } else if (cmd == "tpg") {
            // tpg X Y [Z]: the menu's landing (teleport.cpp): the ground under X Y, or with Z that exact spot
            teleport::Request r;
            r.to = game::vec(float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())));
            r.mode = arg(3).empty() ? teleport::Mode::Ground : teleport::Mode::Exact;
            r.label = "lab tpg";
            const teleport::Result res = teleport::land(r);
            util::log("lab: tpg %s, ground %.1f, put at %.1f%s, %d ms", res.ok ? "landed" : "NO GROUND", res.ground, res.z,
                      res.water ? " (water)" : "", res.ms);
        } else if (cmd == "loc") {
            // loc ID|NAME: a Locations teleport (L1848, or the exact name with spaces)
            std::string q = line.substr(line.find(' ') == std::string::npos ? line.size() : line.find(' ') + 1);
            if (!locations::teleportTo(q)) util::log("lab: loc: no place \"%s\" (or a teleport is running)", q.c_str());
        } else if (cmd == "tpcheck") {
            // tpcheck [CATEGORY|ID] [FIRST] [COUNT]: every place of a category ("nature", "" = "all"), one by one
            const std::string c = arg(1) == "all" ? std::string() : arg(1);
            util::log("lab: %s", locations::check(c, int(parseU64(arg(2))), arg(3).empty() ? 100000 : int(parseU64(arg(3)))).c_str());
        } else if (cmd == "goto") {
            // goto E DIST SPEED: run straight ahead
            Entity e = entityArg(arg(1));
            Vector3 to = game::offset(e, 0, float(atof(arg(2).c_str())), 0);
            TASK::TASK_GO_TO_COORD_ANY_MEANS(e, to, float(atof(arg(3).c_str())), Entity{}, FALSE, 0, -1.0f);
        } else if (cmd == "wander") {
            TASK::TASK_WANDER_STANDARD(entityArg(arg(1)), 10.f, 10);
        } else if (cmd == "measure" || cmd == "boost" || cmd == "nudge" || cmd == "force" || cmd == "moverate") {
            // measure E MS | boost E MULT MS | force E F MS | moverate E RATE MS: average speed over the time
            Entity e = entityArg(arg(1));
            const bool hasVal = cmd != "measure";
            const float val = hasVal ? float(atof(arg(2).c_str())) : 0.f;
            const double ms = double(parseU64(arg(hasVal ? 3 : 2)));
            Vector3 p0 = game::coords(e);
            const double t0 = util::now();
            double sum = 0;
            int n = 0;
            double prevT = t0;
            while (util::now() - t0 < ms / 1000.0) {
                if (cmd == "boost") {
                    Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE);
                    float hs = std::sqrt(v.x * v.x + v.y * v.y);
                    if (hs > 0.5f && !ENTITY::IS_ENTITY_IN_AIR(e)) ENTITY::SET_ENTITY_VELOCITY(e, game::vec(v.x * val, v.y * val, v.z));
                } else if (cmd == "nudge") {
                    const double tnow = util::now();
                    const float dts = float(std::min(0.1, std::max(0.0, tnow - prevT)));
                    Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE);
                    float hs = std::sqrt(v.x * v.x + v.y * v.y);
                    if (hs > 0.5f && !ENTITY::IS_ENTITY_IN_AIR(e)) {
                        Vector3 p = game::coords(e);
                        p.x += v.x * dts * (val - 1.f);
                        p.y += v.y * dts * (val - 1.f);
                        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, p, BOOL(parseU64(arg(4))), BOOL(parseU64(arg(5))), BOOL(parseU64(arg(6))), -1.0f);
                    }
                } else if (cmd == "force") {
                    ENTITY::APPLY_FORCE_TO_ENTITY(e, arg(4).empty() ? 1 : int(parseU64(arg(4))), game::vec(0, val, 0), game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
                } else if (cmd == "moverate") {
                    PED::SET_PED_MOVE_RATE_OVERRIDE(e, val);
                }
                sum += ENTITY::GET_ENTITY_SPEED(e);
                ++n;
                prevT = util::now();
                WAIT(0);
            }
            Vector3 p1 = game::coords(e);
            const double dt = std::max(0.001, util::now() - t0);
            util::log("lab: ragdoll %d", PED::IS_PED_RAGDOLL(e) ? 1 : 0);
            util::log("lab: %s %.2f: avg speed %.2f m/s over %d frames, moved %.2f m in %.2f s (%.2f m/s)", cmd.c_str(), val,
                      n ? sum / n : 0.0, n, game::dist(p0, p1), dt, game::dist(p0, p1) / dt);
        } else if (cmd == "dims") {
            // dims TARGET [KEY]: GET_MODEL_DIMENSIONS with the full 64-bit model key (TARGET's model, or KEY)
            const Entity e = entityArg(arg(1).empty() ? "me" : arg(1));
            const uint64_t key = arg(2).empty() ? game::modelOf(e) : modelArg(arg(2));
            alignas(16) float mn[4] = {}, mx[4] = {};
            nativeInit(0x2FAB58182347222Aull);
            nativePush64(key);
            nativePush64(reinterpret_cast<uint64_t>(mn));
            nativePush64(reinterpret_cast<uint64_t>(mx));
            nativeCall();
            util::log("lab: dims %016llX min (%.3f, %.3f, %.3f) max (%.3f, %.3f, %.3f)", (unsigned long long)key, mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]);
        } else if (cmd == "bones") {
            // bones TARGET: GTA VI bone ids are joaat(lower-case GTA V bone name); logs each bone's offset from the entity
            const Entity e = entityArg(arg(1).empty() ? "me" : arg(1));
            const Vector3 o = game::coords(e);
            static const char* const kB[] = {"skel_root", "skel_pelvis", "skel_spine_root", "skel_spine0", "skel_spine1", "skel_spine2",
                "skel_spine3", "skel_neck_1", "skel_head", "skel_l_clavicle", "skel_l_upperarm", "skel_l_forearm", "skel_l_hand",
                "skel_r_clavicle", "skel_r_upperarm", "skel_r_forearm", "skel_r_hand", "skel_l_thigh", "skel_l_calf", "skel_l_foot",
                "skel_l_toe0", "skel_r_thigh", "skel_r_calf", "skel_r_foot", "skel_r_toe0", "skel_neck0", "skel_neck1", "skel_neck_2",
                "skel_l_finger00", "skel_r_finger00", "ik_head", "facial_facialroot", "skel_spine4", "skel_head_nub"};
            for (const char* b : kB) {
                const int h = int(util::joaat(b));
                const int idx = PED::GET_PED_BONE_INDEX(e, h);
                const Vector3 c = PED::GET_PED_BONE_COORDS(e, h, game::vec(0, 0, 0));
                const Vector3 w = idx >= 0 ? ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, idx) : Vector3{};
                util::log("lab: bone %-18s %08X idx %4d coords (%+.2f, %+.2f, %+.2f) world-by-idx (%+.2f, %+.2f, %+.2f)", b, uint32_t(h), idx,
                          c.x - o.x, c.y - o.y, c.z - o.z, idx >= 0 ? w.x - o.x : 0.f, idx >= 0 ? w.y - o.y : 0.f, idx >= 0 ? w.z - o.z : 0.f);
            }
        } else if (cmd == "builder") {
            // builder on | off | state | ACTION (place, mode, next, turn_l, ...): Builder Mode by script
            const std::string a = arg(1);
            if (a == "on") builder::setActive(true);
            else if (a == "off") builder::setActive(false);
            else if (!a.empty() && a != "state") builder::labAct(a);
            builder::labState();
        } else if (cmd == "rayz") {
            // rayz X Y FLAGS: straight down from 30 m above X, Y; what it hits first
            const float x = float(atof(arg(1).c_str())), y = float(atof(arg(2).c_str()));
            Entity e;
            Vector3 at{}, n{};
            const bool hit = game::rayHit(game::vec(x, y, 60.f), game::vec(x, y, -20.f), int(parseU64(arg(3))), game::me(), &e, &at, &n);
            util::log("lab: rayz %s at z %.2f entity %s model %016llX", hit ? "hit" : "miss", at.z, e.valid() && game::exists(e) ? "yes" : "no",
                      e.valid() && game::exists(e) ? (unsigned long long)game::modelOf(e) : 0ull);
        } else if (cmd == "rayveh") {
            // rayveh FLAGS: straight down onto each of the 4 nearest vehicles (not yours)
            int n = 0;
            for (const Vehicle& v : game::vehiclesNear(game::me(), 16)) {
                if (n++ >= 4) break;
                const Vector3 c = game::coords(v);
                Entity e;
                Vector3 at{}, nn{};
                const bool hit = game::rayHit(game::vec(c.x, c.y, c.z + 20.f), game::vec(c.x, c.y, c.z - 20.f), int(parseU64(arg(1))), game::me(), &e, &at, &nn);
                util::log("lab: rayveh %016llX (%.1f, %.1f) z %.2f frozen? coll %d: %s at z %.2f entity %s", (unsigned long long)game::modelOf(v), c.x, c.y, c.z,
                          int(ENTITY::GET_ENTITY_COLLISION_DISABLED(v)), hit ? "hit" : "miss", at.z, e.valid() && e == v ? "that car" : e.valid() ? "other" : "none");
            }
        } else if (cmd == "vbones") {
            // vbones TARGET: a vehicle's wheel bones by hash and by name
            const Entity e = entityArg(arg(1).empty() ? "myveh" : arg(1));
            const Vector3 o = game::coords(e);
            static const char* const kB[] = {"wheel_lf", "wheel_rf", "wheel_lr", "wheel_rr", "chassis", "bodyshell", "door_dside_f", "bonnet", "boot"};
            for (const char* b : kB) {
                const int byHash = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(e, int(util::joaat(b)));
                const int byName = vh::invoke<int>(0x3893EDB145357016ull, e, b);
                const int idx = byHash >= 0 ? byHash : byName;
                const Vector3 w = idx >= 0 ? ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(e, idx) : o;
                util::log("lab: vbone %-14s by hash %4d by name %4d world (%+.2f, %+.2f, %+.2f)", b, byHash, byName, w.x - o.x, w.y - o.y, w.z - o.z);
            }
        } else if (cmd == "rot") {
            const Entity e = entityArg(arg(1).empty() ? "me" : arg(1));
            const Vector3 r = ENTITY::GET_ENTITY_ROTATION(e, 2), f = ENTITY::GET_ENTITY_FORWARD_VECTOR(e);
            const Vector3 o = game::coords(e), a = game::offset(e, 0, 1, 0), u = game::offset(e, 0, 0, 1), rr = game::offset(e, 1, 0, 0);
            util::log("lab: rot (%.3f, %.3f, %.3f) heading %.3f fwd (%.3f, %.3f, %.3f) offset fwd (%.3f, %.3f, %.3f) up (%.3f, %.3f, %.3f) right (%.3f, %.3f, %.3f)",
                      r.x, r.y, r.z, game::heading(e), f.x, f.y, f.z, a.x - o.x, a.y - o.y, a.z - o.z, u.x - o.x, u.y - o.y, u.z - o.z,
                      rr.x - o.x, rr.y - o.y, rr.z - o.z);
        } else if (cmd == "flip") {  // flip TARGET: upside down where it is
            const Entity e = entityArg(arg(1));
            const Vector3 r = ENTITY::GET_ENTITY_ROTATION(e, 2), p = game::coords(e);
            ENTITY::SET_ENTITY_COORDS(e, game::vec(p.x, p.y, p.z + 1.5f), FALSE, FALSE, FALSE, FALSE, -1.0f);
            ENTITY::SET_ENTITY_ROTATION(e, game::vec(180.f, 0.f, r.z), 2, TRUE);
        } else if (cmd == "alpha") {
            const Entity e = entityArg(arg(1));
            ENTITY::SET_ENTITY_ALPHA(e, int(parseU64(arg(2))), FALSE);
            util::log("lab: alpha -> %d", ENTITY::GET_ENTITY_ALPHA(e));
        } else if (cmd == "freeze") {
            const Entity e = entityArg(arg(1));
            ENTITY::FREEZE_ENTITY_POSITION(e, arg(2) != "0");
            util::log("lab: freeze %s", arg(2).c_str());
        } else if (cmd == "collide") {
            const Entity e = entityArg(arg(1));
            ENTITY::SET_ENTITY_COLLISION(e, arg(2) != "0", arg(2) != "0", FALSE);
            util::log("lab: collide %s", arg(2).c_str());
        } else if (cmd == "gravity") {
            const Entity e = entityArg(arg(1));
            ENTITY::SET_ENTITY_HAS_GRAVITY(e, arg(2) != "0");
            util::log("lab: gravity %s", arg(2).c_str());
        } else if (cmd == "vel") {
            const Entity e = entityArg(arg(1));
            ENTITY::SET_ENTITY_VELOCITY(e, game::vec(float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), float(atof(arg(4).c_str()))));
            WAIT(0);
            const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, e, FALSE);
            util::log("lab: vel now (%.2f, %.2f, %.2f)", v.x, v.y, v.z);
        } else if (cmd == "move") {  // move TARGET R F U: put it at an offset from you
            const Entity e = entityArg(arg(1));
            game::teleport(e, game::offset(game::me(), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), float(atof(arg(4).c_str()))));
        } else if (cmd == "rocket") {
            // rocket WEAPON [UP] [SPEED] [OWNER]: SHOOT_SINGLE_BULLET_BETWEEN_COORDS from UP m above a point 25 m ahead down to it
            const uint32_t w = arg(1).empty() ? 0xFFE8A461u : hashArg(arg(1));
            const float up = arg(2).empty() ? 60.f : float(atof(arg(2).c_str()));
            const float speed = arg(3).empty() ? -1.f : float(atof(arg(3).c_str()));
            Vector3 to = game::offset(game::me(), 0, 25, 0);
            float z = 0;
            if (game::groundZ(to, &z)) to.z = z;
            const Vector3 from = game::vec(to.x + 8.f, to.y + 8.f, to.z + up);
            const Entity owner = arg(4) == "me" ? Entity(game::me()) : Entity{};
            nativeInit(0x389F90D37989AB34ull);
            const Vector3 args3[2] = {from, to};
            for (const Vector3& v : args3) { uint64_t c[2]; memcpy(c, &v, 16); nativePush64(c[0]); nativePush64(c[1]); }
            nativePush64(250);  // damage
            nativePush64(1);    // p3
            nativePush64(w);
            nativePush64(owner.a); nativePush64(owner.b);
            nativePush64(1);    // audible
            float sp = speed; uint32_t spb; memcpy(&spb, &sp, 4); nativePush64(spb);
            nativePush64(0);
            nativeCall();
            util::log("lab: rocket %08X from (%.1f, %.1f, %.1f) to (%.1f, %.1f, %.1f) speed %.1f", w, from.x, from.y, from.z, to.x, to.y, to.z, speed);
        } else if (cmd == "boom") {  // boom TYPE SIZE [AHEAD]: ADD_EXPLOSION ahead of you
            Vector3 at = game::offset(game::me(), 0, arg(3).empty() ? 20.f : float(atof(arg(3).c_str())), 0);
            float z = 0;
            if (game::groundZ(at, &z)) at.z = z;
            FIRE::ADD_EXPLOSION(at, int(parseU64(arg(1))), arg(2).empty() ? 1.f : float(atof(arg(2).c_str())), TRUE, FALSE, 1.0f);
            util::log("lab: boom type %s at (%.1f, %.1f, %.1f)", arg(1).c_str(), at.x, at.y, at.z);
        } else if (cmd == "shake") {  // shake NAME AMP: SHAKE_GAMEPLAY_CAM(joaat-free int? try a name hash), amplitude
            CAM::SHAKE_GAMEPLAY_CAM(int(hashArg(arg(1))), float(atof(arg(2).c_str())));
            util::log("lab: shake %s %s", arg(1).c_str(), arg(2).c_str());
        } else if (cmd == "fire") {  // fire [AHEAD]: START_SCRIPT_FIRE
            Vector3 at = game::offset(game::me(), 0, arg(1).empty() ? 8.f : float(atof(arg(1).c_str())), 0);
            float z = 0;
            if (game::groundZ(at, &z)) at.z = z;
            const int f = FIRE::START_SCRIPT_FIRE(at, 25.0f, 0, 1.0f, 0);
            util::log("lab: fire -> %d", f);
        } else if (cmd == "obj") {  // obj NAME|0xKEY [AHEAD]: spawnObject, kept as $obj ($veh slot is separate)
            const uint64_t key = modelArg(arg(1));
            const bool loaded = game::loadModel(key, 5000);
            Object o;
            const BOOL ok = spawnObject(key, game::offset(game::me(), 0, arg(2).empty() ? 5.f : float(atof(arg(2).c_str())), 1.f), &o);
            if (ok) g_lastObj = o;
            util::log("lab: obj %016llX loaded %d -> %s %llX:%llX", (unsigned long long)key, loaded ? 1 : 0, ok ? "ok" : "FAILED",
                      (unsigned long long)o.a, (unsigned long long)o.b);
        } else if (cmd == "valid") {  // valid NAME...: is each model name known to the game (and what kind)
            for (size_t i = 1; i < t.size(); ++i) {
                const uint64_t key = modelArg(t[i]);
                util::log("lab: valid %s %016llX valid %d veh %d ped %d", t[i].c_str(), (unsigned long long)key,
                          game::modelValid(key) ? 1 : 0, game::modelIsVehicle(key) ? 1 : 0, game::modelIsPed(key) ? 1 : 0);
            }
        } else if (cmd == "validfile") {  // validfile FILE: each name in lab\FILE (one per line); logs the ones the game knows
            int k = 0, hits = 0;
            std::string acc;
            for (const std::string& l : util::readLines(util::dataDir() + L"lab\\" + util::toWide(arg(1)))) {
                const std::string nm = util::trim(l);
                if (nm.empty()) continue;
                const uint64_t key = util::modelKey(nm);
                if (game::modelValid(key)) {
                    const bool veh = game::modelIsVehicle(key), ped = game::modelIsPed(key);
                    acc += util::fmt("%s%s ", nm.c_str(), veh ? "(veh)" : ped ? "(ped)" : "");
                    if (++hits % 8 == 0) { util::log("lab: validfile %s", acc.c_str()); acc.clear(); }
                }
                if (++k % 200 == 0) WAIT(0);
            }
            if (!acc.empty()) util::log("lab: validfile %s", acc.c_str());
            util::log("lab: validfile %d valid of %d", hits, k);
        } else if (cmd == "light") {  // light SECONDS R G B RANGE INTENSITY [AHEAD] [UP]: DRAW_LIGHT_WITH_RANGE every frame
            const Vector3 at = game::offset(game::me(), 0, arg(7).empty() ? 6.f : float(atof(arg(7).c_str())),
                                            arg(8).empty() ? 1.5f : float(atof(arg(8).c_str())));
            const int frames = int(float(atof(arg(1).c_str())) * 60.f);
            for (int i = 0; i < frames; ++i) {
                GRAPHICS::DRAW_LIGHT_WITH_RANGE(at, atoi(arg(2).c_str()), atoi(arg(3).c_str()), atoi(arg(4).c_str()),
                                                float(atof(arg(5).c_str())), float(atof(arg(6).c_str())));
                WAIT(0);
            }
            util::log("lab: light done (%d frames)", frames);
        } else if (cmd == "bolt") {  // bolt [AHEAD]: _FORCE_LIGHTNING_FLASH_AT_COORDS that far ahead (default 30 m)
            const Vector3 at = game::offset(game::me(), 0, arg(1).empty() ? 30.f : float(atof(arg(1).c_str())), 0.f);
            MISC::_FORCE_LIGHTNING_FLASH_AT_COORDS(at);
            util::log("lab: bolt at (%.1f, %.1f, %.1f)", at.x, at.y, at.z);
        } else if (cmd == "efly") {  // efly TARGET SECONDS: move it from 60 m up ahead down to the ground ahead, a frame at a time
            const Entity e = entityArg(arg(1));
            const float secs = arg(2).empty() ? 2.f : float(atof(arg(2).c_str()));
            const Vector3 to = game::offset(game::me(), 0, 25.f, -1.f), from = game::vec(to.x + 40.f, to.y + 40.f, to.z + 60.f);
            ENTITY::SET_ENTITY_COLLISION(e, FALSE, FALSE, FALSE);
            const int frames = int(secs * 60.f);
            for (int i = 0; i <= frames; ++i) {
                const float u = float(i) / float(frames);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, game::vec(from.x + (to.x - from.x) * u, from.y + (to.y - from.y) * u, from.z + (to.z - from.z) * u), FALSE, FALSE, FALSE, 0.f);
                ENTITY::SET_ENTITY_ROTATION(e, game::vec(float(i) * 7.f, float(i) * 4.f, 0.f), 2, FALSE);
                if (i % 6 == 0) FIRE::ADD_EXPLOSION(game::coords(e), 0, 0.25f, FALSE, FALSE, 0.f);
                WAIT(0);
            }
            util::log("lab: efly done at (%.1f, %.1f, %.1f)", game::coords(e).x, game::coords(e).y, game::coords(e).z);
        } else if (cmd == "objscan") {  // objscan [RANGE]: rays all round the camera; every object model hit, with its size
            const float range = arg(1).empty() ? 120.f : float(atof(arg(1).c_str()));
            const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
            std::map<uint64_t, int> seen;
            std::map<uint64_t, Entity> one;
            int rays = 0;
            for (int el = -40; el <= 10; el += 3)
                for (int az = 0; az < 360; az += 3) {
                    const float e = float(el) * 0.0174533f, z = float(az) * 0.0174533f;
                    const Vector3 to = game::vec(c.x + std::cos(z) * std::cos(e) * range, c.y + std::sin(z) * std::cos(e) * range, c.z + std::sin(e) * range);
                    const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(c, to, -1, game::me(), 7);
                    alignas(16) uint64_t hit[2] = {}, endc[2] = {}, norm[2] = {}, ent[2] = {};
                    vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, endc, norm, ent, FALSE);
                    ++rays;
                    if (rays % 40 == 0) WAIT(0);
                    Entity en; en.a = ent[0]; en.b = ent[1];
                    if (!(hit[0] & 0xFF) || !game::exists(en) || !ENTITY::IS_ENTITY_AN_OBJECT(en)) continue;
                    const uint64_t m = game::modelOf(en);
                    if (!seen[m]++) one[m] = en;
                }
            util::log("lab: objscan %d rays, %d object models", rays, int(seen.size()));
            for (auto& [m, n] : seen) {
                engine::Vec3 mn{}, mx{};
                const bool ok = hitbox::bounds(m, &mn, &mx);
                const Vector3 at = game::coords(one[m]);
                util::log("lab: objscan model %016llX hits %d size %.2f x %.2f x %.2f at (%.1f, %.1f, %.1f) dist %.0f", (unsigned long long)m, n,
                          ok ? mx.x - mn.x : 0.f, ok ? mx.y - mn.y : 0.f, ok ? mx.z - mn.z : 0.f, at.x, at.y, at.z, game::dist(at, c));
            }
        } else if (cmd == "objrow") {  // objrow [gap=M] [back=M] KEY[:TINT]...: those objects in a row 10 m ahead of you, frozen, a camera on them
            const Vector3 me = game::coords(game::me());
            const Vector3 ahead = game::offset(game::me(), 0, 1.f, 0);
            const float fl = std::max(0.01f, std::sqrt((ahead.x - me.x) * (ahead.x - me.x) + (ahead.y - me.y) * (ahead.y - me.y)));
            const Vector3 fw = game::vec((ahead.x - me.x) / fl, (ahead.y - me.y) / fl, 0.f);
            const Vector3 rt = game::vec(fw.y, -fw.x, 0.f);
            float gap = 4.5f, back = 0;
            std::vector<std::string> keys;
            for (size_t i = 1; i < t.size(); ++i)
                if (t[i].rfind("gap=", 0) == 0) gap = float(atof(t[i].c_str() + 4));
                else if (t[i].rfind("back=", 0) == 0) back = float(atof(t[i].c_str() + 5));
                else keys.push_back(t[i]);
            const int n = int(keys.size());
            const Vector3 mid = game::vec(me.x + fw.x * 10.f, me.y + fw.y * 10.f, me.z + 2.0f);
            for (int i = 0; i < n; ++i) {
                const std::string& k = keys[size_t(i)];
                const size_t colon = k.find(':');
                const uint64_t key = modelArg(k.substr(0, colon));
                const float side = (float(i) - float(n - 1) * 0.5f) * gap;
                const Vector3 p = game::vec(mid.x + rt.x * side, mid.y + rt.y * side, mid.z);
                Object o;
                const bool loaded = game::loadModel(key, 3000);
                const BOOL ok = loaded && spawnObject(key, p, &o);
                if (ok) { ENTITY::FREEZE_ENTITY_POSITION(o, TRUE); g_rowObjs.push_back(o); g_lastObj = o; }
                if (ok && colon != std::string::npos) OBJECT::SET_OBJECT_TINT_INDEX(o, atoi(k.c_str() + colon + 1));
                const Vector3 got = ok ? game::coords(o) : p;
                util::log("lab: objrow %d %016llX loaded %d spawned %d at (%.1f, %.1f, %.1f)", i, (unsigned long long)key, loaded ? 1 : 0,
                          ok ? 1 : 0, got.x, got.y, got.z);
            }
            if (back <= 0) back = std::max(8.f, float(n) * gap * 0.95f);
            labCamLook(game::vec(mid.x - fw.x * back, mid.y - fw.y * back, mid.z + back * .12f), mid);
        } else if (cmd == "camlook") {  // camlook X Y Z DIST YAWDEG HEIGHT: a script camera DIST m from the point, looking at it
            const Vector3 at = game::vec(float(atof(arg(1).c_str())), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())));
            const float dist = float(atof(arg(4).c_str())), yaw = float(atof(arg(5).c_str())) * 0.0174533f;
            labCamLook(game::vec(at.x + std::sin(yaw) * dist, at.y - std::cos(yaw) * dist, at.z + float(atof(arg(6).c_str()))), at);
        } else if (cmd == "hshot") {  // hshot WEAPON DMG [EPH]: a bullet of mine from 0.6 m in front of $ped's face into its head; EPH: EXPLODE_PED_HEAD first
            const Ped p = g_lastPed;
            const Hash w = Hash(parseU64(arg(1)));
            const Vector3 h = PED::GET_PED_BONE_COORDS(p, int(util::joaat("skel_head")), game::vec(0, 0, 0));
            const Vector3 f = game::offset(p, 0, 0.6f, 0);
            if (arg(3) == "1") PED::EXPLODE_PED_HEAD(p, w);
            MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(game::vec(f.x, f.y, h.z), h, atoi(arg(2).c_str()), TRUE, w, game::me(), arg(4) != "0", 300.f, arg(5) == "1");
            util::log("lab: hshot %s dmg %s eph %s", arg(1).c_str(), arg(2).c_str(), arg(3).c_str());
        } else if (cmd == "pcam") {  // pcam: a camera 1.8 m from $ped's head (dead or alive), from my side
            const Ped p = g_lastPed;
            const Vector3 h = ENTITY::GET_ENTITY_COORDS(p, FALSE);
            const Vector3 m = ENTITY::GET_ENTITY_COORDS(game::me(), FALSE);
            float dx = m.x - h.x, dy = m.y - h.y; const float l = std::sqrt(dx * dx + dy * dy) + 0.001f; dx /= l, dy /= l;
            const float pd = arg(1).empty() ? 1.8f : float(atof(arg(1).c_str())), ph = arg(2).empty() ? 0.9f : float(atof(arg(2).c_str()));
            labCamLook(game::vec(h.x + dx * pd, h.y + dy * pd, h.z + ph), h);
            util::log("lab: pcam dead %d health %d", ENTITY::IS_ENTITY_DEAD(p), ENTITY::GET_ENTITY_HEALTH(p));
        } else if (cmd == "camoff") {
            labCamOff();
        } else if (cmd == "objclear") {
            for (Entity& e : g_rowObjs) game::deleteEntity(e);
            labCamOff();
            util::log("lab: objclear %d", int(g_rowObjs.size()));
            g_rowObjs.clear();
        } else if (cmd == "ray") {  // ray [DIST]: a probe from the camera along its aim; logs what it hit
            const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
            const Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
            const float len = arg(1).empty() ? 150.f : float(atof(arg(1).c_str()));
            const Vector3 to = game::vec(c.x + d.x * len, c.y + d.y * len, c.z + d.z * len);
            const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(c, to, -1, game::me(), 7);
            alignas(16) uint64_t hit[2] = {}, endc[2] = {}, norm[2] = {}, ent[2] = {};
            const uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, endc, norm, ent, FALSE);
            Entity e; e.a = ent[0]; e.b = ent[1];
            const float* ep = reinterpret_cast<const float*>(endc);
            const bool ex = game::exists(e);
            util::log("lab: ray status %u hit %d at (%.1f, %.1f, %.1f) entity %llX:%llX exists %d ped %d veh %d obj %d model %016llX", st, int(hit[0] & 0xFF),
                      ep[0], ep[1], ep[2], (unsigned long long)e.a, (unsigned long long)e.b, ex ? 1 : 0, ex && ENTITY::IS_ENTITY_A_PED(e) ? 1 : 0,
                      ex && ENTITY::IS_ENTITY_A_VEHICLE(e) ? 1 : 0, ex && ENTITY::IS_ENTITY_AN_OBJECT(e) ? 1 : 0,
                      (unsigned long long)(ex ? game::modelOf(e) : 0));
            if (ex) g_lastObj = e;
        } else if (cmd == "pos") {  // pos TARGET: where it is, relative to you too
            const Entity e = entityArg(arg(1));
            const Vector3 c = game::coords(e), m = game::coords(game::me());
            float gz = 0;
            const bool g = game::groundZ(c, &gz);
            util::log("lab: pos (%.2f, %.2f, %.2f) rel you (%+.2f, %+.2f, %+.2f) ground %s %.2f heading %.2f", c.x, c.y, c.z, c.x - m.x, c.y - m.y,
                      c.z - m.z, g ? "at" : "unknown", gz, game::heading(e));
        } else if (cmd == "place") {  // place TARGET R F U: SET_ENTITY_COORDS_NO_OFFSET at an offset from you
            const Entity e = entityArg(arg(1));
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, game::offset(game::me(), float(atof(arg(2).c_str())), float(atof(arg(3).c_str())), float(atof(arg(4).c_str()))),
                                                FALSE, FALSE, FALSE, -1.0f);
        } else if (cmd == "head") {  // head TARGET RADIANS
            ENTITY::SET_ENTITY_HEADING(entityArg(arg(1)), float(atof(arg(2).c_str())));
        } else if (cmd == "aboom") {  // aboom TYPE SIZE AHEAD UP [AUDIBLE] [INVISIBLE] [SHAKE]: an explosion in the air
            const Vector3 at = game::offset(game::me(), 0, float(atof(arg(3).c_str())), float(atof(arg(4).c_str())));
            FIRE::ADD_EXPLOSION(at, int(parseU64(arg(1))), float(atof(arg(2).c_str())), arg(5) != "0", arg(6) == "1",
                                arg(7).empty() ? 0.f : float(atof(arg(7).c_str())));
            util::log("lab: aboom type %s size %s", arg(1).c_str(), arg(2).c_str());
        } else if (cmd == "hpop") {  // hpop TYPE SCALE [VFX|-] [AUDIBLE] [INVISIBLE]: an explosion at $ped's head (VFX: ADD_EXPLOSION_WITH_USER_VFX)
            Ped p = g_lastPed;
            if (!game::exists(p)) for (const Ped& q : game::nearbyPeds(20.f, 1)) p = q;  // else the nearest person
            g_lastPed = p;
            // the person stands still, faced by a camera 2.5 m in front of their head, then the blast
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
            ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
            {
                const Vector3 hh = PED::GET_PED_BONE_COORDS(p, int(util::joaat("skel_head")), game::vec(0, 0, 0));
                labCamLook(game::offset(p, 0.6f, 2.2f, 0.55f), hh);
                const double until = util::now() + 1.0;
                while (util::now() < until) WAIT(0);
            }
            ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
            const Vector3 h = PED::GET_PED_BONE_COORDS(p, int(util::joaat("skel_head")), game::vec(0, 0, 0));
            const int type = int(parseU64(arg(1)));
            const float sc = float(atof(arg(2).c_str()));
            const bool aud = arg(4) == "1", inv = arg(5) == "1";
            if (!arg(3).empty() && arg(3) != "-")
                FIRE::ADD_EXPLOSION_WITH_USER_VFX(h, type, uint32_t(parseU64(arg(3)) ? parseU64(arg(3)) : util::joaat(arg(3).c_str())), sc, aud, inv, 0.f);
            else
                FIRE::ADD_EXPLOSION(h, type, sc, aud, inv, 0.f);
            util::log("lab: hpop at %.2f %.2f %.2f type %d scale %.2f vfx %s audible %d invisible %d", h.x, h.y, h.z, type, sc, arg(3).c_str(), aud, inv);
        } else if (cmd == "efire") {  // efire TARGET: START_ENTITY_FIRE
            const Entity e = entityArg(arg(1));
            FIRE::START_ENTITY_FIRE(e, 1.0f, 0, 0);
            util::log("lab: efire started");
        } else if (cmd == "menu") {  // menu Row>Row>Row: open the menu there (the last row highlighted), as with the keys
            std::vector<std::string> path;
            for (const std::string& part : util::split(util::trim(line.substr(4)), '>'))
                if (!util::trim(part).empty()) path.push_back(util::trim(part));
            std::string err;
            const bool ok = ui::labNav(path, &err);
            util::log("lab: menu %s%s", ok ? "ok" : "FAILED: ", err.c_str());
            util::log("lab: rows %s", ui::labRows().c_str());
        } else if (cmd == "press") {  // press: Enter on the highlighted row
            const bool mark = arg(1) == "star";  // press star: F, the row becomes a favorite or stops being one
            util::log("lab: press %s", (mark ? ui::labStar() : ui::labPress()) ? "ok" : "FAILED (menu closed, or that row has no star?)");
            WAIT(0);
            util::log("lab: rows %s", ui::labRows().c_str());
        } else if (cmd == "adj") {  // adj N: Left/Right N times on the highlighted row (negative: left)
            const int n = atoi(arg(1).c_str());
            bool ok = true;
            for (int i = 0; i < std::abs(n); ++i) ok = ui::labAdjust(n < 0 ? -1 : 1) && ok;
            util::log("lab: adj %d %s", n, ok ? "ok" : "FAILED");
            util::log("lab: rows %s", ui::labRows().c_str());
        } else if (cmd == "down") {  // down N: the highlight N rows down (negative: up)
            util::log("lab: down %s", ui::labMove(atoi(arg(1).c_str())) ? "ok" : "FAILED");
        } else if (cmd == "rows") {
            util::log("lab: rows %s", ui::labRows().c_str());
        } else if (cmd == "projtest") {  // projtest: the game's own projection vs hitbox.cpp's for a few points round you
            const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD(), r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
            const Vector3 gc = CAM::GET_GAMEPLAY_CAM_COORD(), gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
            util::log("lab: cam final (%.2f %.2f %.2f) rot (%.3f %.3f %.3f) fov %.2f | gameplay (%.2f %.2f %.2f) rot (%.3f %.3f %.3f) fov %.2f | aspect %.3f",
                      c.x, c.y, c.z, r.x, r.y, r.z, CAM::GET_FINAL_RENDERED_CAM_FOV(), gc.x, gc.y, gc.z, gr.x, gr.y, gr.z,
                      CAM::GET_GAMEPLAY_CAM_FOV(), ui::winAspect());
            const Entity me = game::me();
            const Vector3 pts[] = {game::coords(me), game::offset(me, 0, 0, 0.7f), game::offset(me, 0, 0, -0.9f), game::offset(me, 1, 0, 0),
                                   game::offset(me, 0, 5, 0), game::offset(me, 3, 8, 1)};
            for (const Vector3& w : pts) {
                alignas(16) float x[4] = {}, y[4] = {};
                const BOOL on = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(w, reinterpret_cast<Any>(x), reinterpret_cast<Any>(y));
                float hx = -1, hy = -1;
                const bool ok = hitbox::projectPoint(engine::Vec3{w.x, w.y, w.z}, &hx, &hy);
                util::log("lab: proj (%.1f %.1f %.1f): game %d %.4f %.4f | ours %d %.4f %.4f", w.x, w.y, w.z, on, x[0], y[0], ok, hx, hy);
            }
        } else if (cmd == "close") {
            ui::close();
            util::log("lab: menu closed");
        } else if (cmd == "unload") {
            hulk::reset();  // a car held overhead is put down (the next copy can't know it's there)
            g_unloaded = true;
            util::log("lab: unloaded (menu and features stopped; reload with ViceHook's Insert)");
        } else if (cmd == "del") {  // del TARGET
            Entity e = entityArg(arg(1));
            util::log("lab: del -> %s", game::deleteEntity(e) ? "gone" : "still there");
        } else {
            util::log("lab: unknown command %s", cmd.c_str());
        }
    }
    util::log("lab: done");
}
}  // namespace

void tick(double now) {
    if (now < g_nextCheck) return;
    g_nextCheck = now + 0.2;  // 0.11.1: a file look every 3 s, not twice a second (a disk call on the game's frame, for everyone)
    static bool init = false;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    std::wstring path = util::dataDir() + L"lab.run";
    const bool there = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) != 0;
    const bool first = !init;
    init = true;
    if (!there) return;
    if (CompareFileTime(&fa.ftLastWriteTime, &g_stamp) == 0) return;
    g_stamp = fa.ftLastWriteTime;
    if (first) return;  // don't replay an old file on load
    std::vector<std::string> lines = util::readLines(path);
    static std::vector<std::string> last;
    if (lines == last) return;  // the same file seen twice (its time changed again while it was written)
    last = lines;
    jobs::post("Lab", [lines] { run(lines); });
}
}  // namespace lab
#endif  // _WIN32 && KEROSENE_LAB
