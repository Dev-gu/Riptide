// Superhuman - the entry point of the mod on its own (Superhuman.asi): Riptide's Superhuman page, with a menu and settings of
// its own and nothing else. Every power is Riptide's own source (../src), so a fix there is a fix here.
//
// Riptide has all of this built in. Both at once would throw everything twice and patch the same places in the game, so
// this mod waits while Riptide runs (riptideRuns below) and only starts when it has seen that there is no Riptide.
#include "kerosene.h"
#include "grab.h"
#include "persist.h"
#include "planeride.h"
#include "shkeys.h"
#include "superhuman.h"

HMODULE g_module = nullptr;
bool g_unloaded = false;

namespace {
// Every Riptide keeps a block of shared memory named after the game's process (src/instance.cpp) from its first frame
// until it unloads; the first number in it is the copy that runs the game, 0 for none. Opened for a moment only: held open,
// it would outlive Riptide.
bool riptideRuns() {
    wchar_t name[64];
    swprintf(name, 64, L"Local\\Riptide.Instance.%lu", GetCurrentProcessId());
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (!map) return false;
    bool runs = false;
    if (const void* p = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(int64_t))) {
        runs = *static_cast<const volatile int64_t*>(p) != 0;
        UnmapViewOfFile(p);
    }
    CloseHandle(map);
    return runs;
}

// Plugins start in any order: Riptide gets three seconds to show up before anything here touches the game.
void waitForNoRiptide() {
    bool told = false;
    double clear = util::now();
    for (;;) {
        const double now = util::now();
        if (riptideRuns()) {
            clear = now;
            if (!told) {
                told = true;
                util::log("Riptide runs this game and has Superhuman built in (Player > Superhuman): this mod waits and does nothing");
            }
        } else if (now - clear >= 3.0) {
            return;
        }
        WAIT(told ? 500 : 0);
    }
}

int buildSettings() {
    const int id = ui::create("Settings", "menu_settings"), about = ui::create("About", "about");
    ui::get(id).remember = false;
    ui::Settings& s = ui::settings;
    auto save = [] { settingsm::save(); };
    ui::Menu& m = ui::get(id);
    settingsm::hotkeyRow(m, ui::Hotkey::Menu, "Open / Close Menu");
    m.list("Theme", &s.accent, ui::themeNames(), "How the menu looks. Your own: a .ini file in Superhuman\\themes, in the same format as Riptide's.", save)
        .real("Position X", &s.x, 0.0f, 0.75f, 0.005f, "%.3f", "Horizontal position (0 = left edge).", save)
        .real("Position Y", &s.y, 0.0f, 0.40f, 0.005f, "%.3f", "Vertical position (0 = top edge).", save)
        .real("Menu Width", &s.width, 0.20f, 0.34f, 0.005f, "%.3f", "Width as a fraction of the screen.", save)
        .toggle("Pricedown Headings", &s.pricedown, "Page titles in the GTA Pricedown font.", save)
        .toggle("Footer Key Hints", &s.showHints, "Show the controls under the menu.", save)
        .toggle("Warning & Error Notifications", &s.warnings, "Notifications that say why something didn't work. Off: they are only in ViceHook.log.", save)
        .action("Reset Menu Look", "Default theme, position and size. The menu's key stays.", [] {
            ui::Settings keep = ui::settings;
            ui::settings = ui::Settings{};
            std::copy(std::begin(keep.keys), std::end(keep.keys), std::begin(ui::settings.keys));
            std::copy(std::begin(keep.pads), std::end(keep.pads), std::begin(ui::settings.pads));
            settingsm::save();
            util::notify("Menu look reset");
        })
        .link("About", about, "Version, credits and licences.");
    ui::get(about)
        .info("Superhuman", "The powers of Riptide, the all-in-one story-mode menu, as a mod of their own.", [] { return std::string("v" KEROSENE_VERSION_STRING); })
        .info("Riptide", "The whole menu, with Superhuman built in: github.com/Dev-gu/Riptide. With both installed Riptide's own Superhuman runs and this mod waits.")
        .info("Game Build", "Made and checked on " KEROSENE_GAME_BUILD_STR ".", [] {
            const uint32_t v = getGameVersion();
            return v == KEROSENE_GAME_BUILD ? std::string(KEROSENE_GAME_BUILD_STR " (OK)") : util::fmt("%u (untested)", v);
        })
        .info("Kerosene", "The menu engine comes from Kerosene by ACDevkit and contributors (MIT licence): github.com/ACDevkit/Kerosene.")
        .info("ViceHook", "Script hook: github.com/0x000NULL/vicehook (MIT).")
        .info("GTA VI NativeDB", "Native names and signatures: ScriptHook VI's NativeDB (CC BY 4.0), github.com/modpapi/scripthook-vi.")
        .info("KLVS and Z-ROX", "The skeleton routines behind the custom animations follow the method of the Modmee Character Editor, "
              "built on the research of KLVS and the Z-ROX contributors (GPL-3.0-or-later; no code included).")
        .info("Licences", "In the licenses folder of the download.");
    return id;
}

void buildMenus() {
    const int home = ui::create("Superhuman", "main_menu");  // id 0: where the menu opens
    const int powers = superhuman::buildMenu();
    const int laser = hero::buildMenu();
    const int moves = strike::buildMenu();
    ui::get(laser).title = "Laser Eyes";  // Riptide's Superhero page
    const int settings = buildSettings();
    // The powers are the first page here, not one link down as in Riptide.
    superhuman::allRow(ui::get(home));
    ui::get(home)
        .toggle("Flight", hero::flightOn(), "Fly like Superman. " + hero::howToFly());
    for (const ui::Item& it : ui::get(powers).items) ui::get(home).items.push_back(it);
    ui::get(home)
        .link("Fighting Moves", moves, "Super Strength's own punches, kicks and abilities, mixed at random as you attack.")
        .link("Flight Settings", hero::flightMenu(), "Every flying move, tuning, dust, ground cracks, speed and camera.")
        .link("Laser Eyes", laser, "Beams from your eyes: width, glow, damage, Auto Lock and more.")
        .link("Hotkeys", shkeys::menu(), "Your own keys and controller buttons for flight, fighting and the laser eyes.")
        .link("Settings", settings, "The menu's key, theme and position.");
}

void uiMain() {
    static bool started = false;  // a host that starts this script twice gets one menu
    if (started) return;
    started = true;
    waitForNoRiptide();
    instance::waitForTurn();  // a second copy of this mod
    srand(GetTickCount());
    settingsm::load();
    superhuman::load();
    persist::load();
    models::load();
    buildMenus();

    const uint32_t ver = getGameVersion();
    const std::string key = ui::keyName(ui::hotkey(ui::Hotkey::Menu));
    util::log("v%s ready (game %u, ViceHook %06X, %s): %s opens the menu", KEROSENE_VERSION_STRING, ver, getHookVersion(), ui::layerName(), key.c_str());
    if (ver != KEROSENE_GAME_BUILD)
        util::toast("Superhuman v%s: untested game build %u (made for " KEROSENE_GAME_BUILD_STR ")", KEROSENE_VERSION_STRING, ver);
    else
        util::toast("Superhuman v%s ready: %s opens the menu (pad: %s)", KEROSENE_VERSION_STRING, key.c_str(),
                    ui::padComboName(ui::padCombo(ui::Hotkey::Menu)).c_str());
    wine::startup();

    bool recovered = false;
    double last = util::now(), nextLook = 0;
    for (;;) {
        const double now = util::now();
        const float dt = float(std::min(0.1, std::max(0.0, now - last)));
        last = now;
        if (!instance::heartbeat(now)) {
            instance::waitForTurn();
            last = util::now();
            continue;
        }
        if (!g_unloaded && now >= nextLook) {  // Riptide put in while the game runs (ViceHook's plugin reload)
            nextLook = now + 1.0;
            if (riptideRuns()) {
                superhuman::reset(false);
                persist::hold();
                settingsm::stopEffects();
                ui::close();
                g_unloaded = true;
                util::log("Riptide started: Superhuman is off until the game restarts (Riptide has it built in)");
                util::notify("Riptide has Superhuman built in, so this mod switched itself off. Restart the game before you play.");
            }
        }
        if (!g_unloaded) {
            if (!recovered && game::me().valid()) {
                flightfx::recoverAfterReload();
                planeride::recoverAfterReload();
                recovered = true;
            }
            pads::tick();
            ui::tick(now, dt);  // input first: the powers read this frame's keys
            shkeys::poll(now);
            game::learnRotationUnits();
            game::trackAim(now);
            superhuman::tick(now);
            grab::tick(now);
            hero::tick(now, dt);
            persist::tick(now);
            pfx::tick(now);
            vspawn::tickLate(now);  // what a create given up on makes is removed
            hero::draw();
            wine::frame(now, ui::takeDrew());
        }
        ui::draw();
        WAIT(0);
    }
}
}  // namespace

namespace perflog {
bool on() { return false; }
void add(const char*, double) {}
}  // namespace perflog

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        g_module = module;
        DisableThreadLibraryCalls(module);
        scriptRegister(module, uiMain);
        scriptRegister(module, jobs::workerMain);
        keyboardHandlerRegister(ui::onKeyboard);
        break;
    case DLL_PROCESS_DETACH:
        pads::shutdown();                        // the game gets every pad button back
        bodyshape::shutdown(reserved != nullptr);  // our pose callbacks off, once no game thread is inside them
        ui::shutdownInput();
        keyboardHandlerUnregister(ui::onKeyboard);
        scriptUnregister(module);
        instance::release();
        break;
    }
    return TRUE;
}
