// Riptide - entry point. Two script fibers: the UI fiber (input, menu, per-frame features, HUD) never
// waits; the worker fiber (jobs.cpp) runs anything that has to wait for the game. Only one copy of Riptide runs a
// game (instance.cpp): any other copy's UI fiber waits in instance::waitForTurn and does nothing.
#include "kerosene.h"
#include "grab.h"
#include "money.h"
#include "notracker.h"
#include "persist.h"
#include "planeride.h"
#include "shkeys.h"
#include "superhuman.h"
#include "drivetrain.h"

#include <chrono>

HMODULE g_module = nullptr;
bool g_unloaded = false;

// The version, where update.bat and install.bat /list read it from Kerosene.asi without loading it (older builds are
// read by their "v<version>" string). Kept in the file by the linker's /include below.
extern "C" {
extern const char kerosene_version_marker[];
const char kerosene_version_marker[] = "KEROSENE-VERSION:" KEROSENE_VERSION_STRING ":";
}
#ifdef _MSC_VER
#pragma comment(linker, "/include:kerosene_version_marker")
#endif

namespace {
// ---- Per-frame timings (0.11.1, settings.ini perf_log=1) -------------------------------------------------------------
// What each of Kerosene's per-frame steps costs on the game's script thread, logged every 10 s (ViceHook.log, "perf:"):
// the whole frame's average and worst, and the five steps that took the most. Off: nothing is timed (one flag read a step).
namespace perf {
bool g_on = false;
struct Step { const char* name; double sum, worst; };
Step g_steps[160];
int g_count = 0;
double g_frameSum = 0, g_frameWorst = 0, g_since = -1;
int g_frames = 0;
std::chrono::steady_clock::time_point g_frameStart;
void addMs(const char* name, double ms) {
    for (int i = 0; i < g_count; ++i)
        if (g_steps[i].name == name) {
            g_steps[i].sum += ms;
            g_steps[i].worst = std::max(g_steps[i].worst, ms);
            return;
        }
    if (g_count < 160) g_steps[g_count++] = {name, ms, ms};
}
void add(const char* name, std::chrono::steady_clock::time_point t0) {
    addMs(name, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}
void frameStart() { if (g_on) g_frameStart = std::chrono::steady_clock::now(); }
void frameEnd(double now) {
    if (!g_on) return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_frameStart).count();
    g_frameSum += ms;
    g_frameWorst = std::max(g_frameWorst, ms);
    ++g_frames;
    if (g_since < 0) g_since = now;
    if (now - g_since < 10.0 || g_frames == 0) return;
    Step top[9] = {};
    for (int i = 0; i < g_count; ++i) {
        Step s = g_steps[i];
        for (int k = 0; k < 9; ++k)
            if (!top[k].name || s.sum > top[k].sum) std::swap(s, top[k]);
    }
    std::string line;
    for (const Step& t : top)
        if (t.name) line += util::fmt("%s%s %.3f ms avg, %.2f worst", line.empty() ? "" : "; ", t.name, t.sum / g_frames, t.worst);
    util::log("perf: %d frames in %.0f s (%.1f a second): Riptide %.3f ms a frame on average, %.2f ms at worst. Most: %s", g_frames,
              now - g_since, g_frames / (now - g_since), g_frameSum / g_frames, g_frameWorst, line.c_str());
    g_count = 0;
    g_frameSum = g_frameWorst = 0;
    g_frames = 0;
    g_since = now;
}
}  // namespace perf
#define PERF(name, call) \
    do { \
        if (!perf::g_on) { call; break; } \
        const auto perfT0_ = std::chrono::steady_clock::now(); \
        call; \
        perf::add(name, perfT0_); \
    } while (0)

// The menu (0.11.0 reorganized): eleven pages on one screen, in the order they're reached for. Player holds what's about
// you (Wardrobe, Model Changer and Animations too), Vehicle what's about the car you're in, Teleport every way to move
// yourself, Spawner every way to make someone or something appear, World the world (Time & Weather too). Each feature
// is in one place; Addons shows only while there's an addon.
// The last n rows of a page moved to its top.
void first(int menu, int n) {
    auto& v = ui::get(menu).items;
    std::rotate(v.begin(), v.end() - n, v.end());
}

void buildMenus() {
    const int home = ui::create("Main Menu", "main_menu");  // id 0: where the menu opens
    const int superM = superhuman::buildMenu();
    const int hulkM = hulk::buildMenu();
    const int heroM = hero::buildMenu();  // 1.19.0
    const int cameraM = camfov::buildMenu();
    const int trackersM = notracker::buildMenu();
    const int wardrobeM = wardrobe::buildMenu();
    const int animsM = anims::buildMenu();
    const int modelChangerM = peds::buildMenu();
    const int playerM = player::buildMenu(wardrobeM, modelChangerM, animsM);
    const int weaponsM = weapons::buildMenu();
    const int vehicleM = vehicles::buildOptions();
    const int locs = locations::buildMenu();
    const int hitboxM = hitbox::buildMenu();
    const int funM = fun::buildMenu();
    const int spotifyM = spotify::buildMenu();
    const int objectsM = objects::buildMenu();
    const int teleportM = bookmarks::buildMenu();
    const int vspawner = vehicles::buildSpawner();
    const int deliveryM = delivery::buildMenu();  // 1.19.0
    const int guardsM = bodyguards::buildMenu();
    const int spawnerM = ui::create("Spawn & Build", "group_spawn");
    const int timeM = world::buildTime();
    const int worldM = world::buildWorld(timeM);
    const int npcM = npc::buildMenu();
    const int visualsM = visuals::buildMenu();
    const int creator = freecam::buildMenu();
    const int spoonerM = spooner::buildMenu();
    const int sandboxM = sandbox::buildMenu();
    const int mission = world::buildMission();
    const int addonsM = addons::buildMenu();
    workshop::buildMenu();                        // 0.13.5: Settings > Workshop (linked by settingsm)
    hud::buildMenu();                             // 0.13.5: Settings > HUD Widgets (linked by settingsm)
    const int settingsM = settingsm::buildMenu();
    const int modsM = modman::buildMenu();          // 1.18.0
    const int builderM = builder::buildMenu();
    const int favoritesM = favorites::buildMenu();  // 0.13.0
    const int searchM = search::buildMenu();        // 0.13.0: last, so every page it searches exists
    (void)locs;

    // Riptide's pages go into Kerosene's, each in one place: the powers and the camera on Player, Vehicle Spawner on
    // Vehicles, the toys on World, hitboxes on Visuals, everything that makes something on Spawn & Build.
    ui::get(playerM)
        .link("Superhuman", superM, "One switch for all of it: strength, fighting moves, flight, super jump, fast running and laser eyes, with every finer setting.")
        .link("Hulk Mode", hulkM, "Turn into Kyle's monster: heavy hits, two finishers, a super jump, ground pounds, and throwing people and cars.")
        .link("Superhero", heroM, "The laser eyes and every Superhero key.")
        .link("Camera", cameraM, "Field of view for third and first person.");
    first(playerM, 4);
    // 1.19.1 (the owner): flying belongs with the other powers, in Superhuman: on and off there, with its settings beside it.
    const int motionM = ui::create("Riptide Motion", "riptide_motion"), movesM = strike::buildMenu();
    ui::get(motionM)
        .link("Fighting Moves", movesM, "Super Strength's own punches, kicks and abilities, mixed at random as you attack.").markNew("1.21.0")
        .link("Hotkeys", shkeys::menu(), "Your own keys and controller buttons for flight, fighting and the laser eyes.").markNew("1.21.2")
        .link("Flight", hero::flightMenu(), "Every flying move, tuning shared with the desktop app, dust, ground cracks, speed and camera.");
    superhuman::allRow(ui::get(superM));
    ui::get(superM)
        .toggle("Flight", hero::flightOn(), "Fly like Superman. " + hero::howToFly())
        .link("Riptide Motion", motionM, "Riptide's own animations: flight, and the punches, kicks and abilities of Super Strength.").markNew("1.21.0");
    first(superM, 3);
    ui::get(vehicleM)
        .link("Vehicle Spawner", vspawner, "Every vehicle by category, with police, coast guard, military and taxi "
              "versions, and a live preview you can move, turn and flip.")
        .link("Garage Delivery", deliveryM, "Your own cars (and the one ScooterBros shows) brought to you by a valet, free.")
        .link("Trackers in Any Car", trackersM, "No tracker in any car you get into, and the car stops counting as stolen.");
    first(vehicleM, 3);
    ui::get(teleportM)
        .link("Free Cam & No Clip", creator, "Fly the camera or yourself through everything; Ghost Observer; move to the camera.");
    ui::get(worldM)
        .link("Fun", funM, "Meteor showers, meteor strikes, car and ped rain, black holes, tornadoes and shockwaves.")
        .link("Sandbox", sandboxM, "24 toys for the world: Tornado, Black Hole, Vehicle Gun, Super Punch, "
              "Telekinesis, Meteor Shower and more. By Gamen0ut (Riptide PR #174).")
        .link("Spotify Radio", spotifyM, "Your Spotify on the WKTT radio station: on or off, song keys and volume.")
        .link("Mission", mission, "Force a mission fail.");
    ui::get(visualsM)
        .link("Hitboxes", hitboxM, "The game's hit shapes on every ped, vehicle and object, skeletons and an aim inspector.");
    noclip::toggleRow(ui::get(creator));  // the same No Clip rows as in Player > Movement (Shift+F10)
    freecam::ghostRow(ui::get(creator));
    ui::get(spawnerM)
        .link("Builder Mode", builderM, "Fly a free cam and place objects, vehicles and peds; pick up and move what's already there.")
        .link("Spooner", spoonerM, "Place objects, vehicles and peds from a free camera: select, drag, turn, "
              "edit and attach them. By Kyuhl (Riptide PR #106).")
        .link("Ped Spawner", peds::spawnerMenu(), "Any ped in front of you, with a live preview: story characters, police, gangs, "
              "animals, by category or by name, and dressed as you like.")
        .link("Object Spawner", objectsM, "Spawn any object in the game: copy what you aim at, scan what's around you, or type a key.")
        .link("Bodyguards", guardsM, "Armed guards that follow you, ride with you and fight anyone who comes for you.")
        .link("Spawn by Hash", hashspawn::buildMenu(), "Spawn anything by hash or name: vehicles, peds, objects, "
              "clothing, vehicle parts, weapons and presets. Ctrl+V pastes.",
              [] { hashspawn::preset(hashspawn::kAuto); })
        .markNew("1.11.0")
        .link("Item Spawner", items::buildMenu(), "Put any item in your inventory: STAKS cards, treasures, "
              "magazines, story items, food, tools and more. Missing Only shows what you missed.")
        .markNew("1.11.0")
        .link("NPC Inspector", npcM, "Director mode: scan, select and mark the peds around you, then command them, give them "
              "weapons or dress them.");
    ui::get(creator)
        .toggle("Clean Recording Mode", &ui::settings.cleanMode,
                "For recording: while the menu is closed, Riptide draws nothing on screen. Hotkey in Settings > "
                "Hotkeys.")
        .noSave();  // always starts off, so a fresh game never hides the menu's notifications
    settingsm::hotkeyRow(ui::get(creator), ui::Hotkey::CleanMode, "Clean Recording Hotkey");
    settingsm::hotkeyRow(ui::get(creator), ui::Hotkey::Ghost, "Ghost Observer Hotkey");
    ui::get(home).rebuild = [=](ui::Menu& m) {
        m.link("Search All", searchM, "Find anything as you type: every option and page, plus vehicles, peds, "
               "animations and places. Use a result there or press Right to go to it. / opens it anywhere.",
               [] { search::beginTyping(); })
            .link("Favorites", favoritesM, "Your own shortlist of up to 50 rows and pages, plus favorite vehicles, "
                  "peds, weapons, items, places and animations. F (or holding A) adds or removes the row you're on.")
            .val([] { return util::fmt("%d", favorites::count() + favorites::thingTotal()); });
        m.link("Player", playerM, "Superhuman and Hulk powers, god mode, health, wanted level, movement, clothes, becoming "
               "anyone, animations, first person, cash, Jason and Lucia.")
            .link("Vehicles", vehicleM, "Spawn any vehicle, Auto Drive, the Mod Shop, paint, nitrous, siren, saved cars, "
                  "performance, vehicle jump, fuel and the speedometer.")
            .link("Weapons", weaponsM, "Every weapon by name, custom parts, loadouts, infinite ammo, no recoil, aim assist, explosive rounds and gun modes.")
            .link("Spawn & Build", spawnerM, "Builder Mode, Spooner, peds, objects, items, bodyguards, anything by its hash, and the NPC inspector.")
            .link("Teleport", teleportM, "The waypoint, where you look, 1,400+ named places, saved spots, coordinates, free cam and no clip.")
            .link("World", worldM, "Time and weather, traffic, peds, gravity, reveal the map, Fun, Sandbox and missions.")
            .link("Visuals", visualsM, "ESP for peds and vehicles, hitboxes, waypoint marker, crosshair, minimap blips, radar and the info panel.");  // the Workshop is in Settings (1.16.2)
        if (addons::known() > 0)
            m.link("Addons", addonsM, "Pages added by other plugins that use Riptide's addon API.");
        m.link("Mod Manager", modsM, "The mods in your mods folder: turn them on or off, or delete them. Also in the game's pause menu, under Mods.");
        m.link("Settings", settingsM, "Appearance, language, hotkeys, key bindings, Remember Options, experimental "
               "options, and turning everything off.");
    };
}

void uiMain() {
    // One UI per copy: a host that starts this script twice gets one menu, not two that both act on every key.
    static bool started = false;
    if (started) {
        util::log("UI script started a second time in this copy: the second one stops");
        return;
    }
    started = true;
    instance::waitForTurn();  // another copy of Kerosene may already run this game: then nothing below runs
    player::initIndoorSprint(g_module);
    srand(GetTickCount());
    settingsm::load();
    superhuman::load();
    notracker::load();
    persist::load();  // every saved option, before the first tick applies them
    {
        util::Ini ini;
        ini.load(util::dataDir() + L"settings.ini");
        perf::g_on = ini.geti("perf_log", 0) != 0;
        if (perf::g_on) {
            util::log("perf: perf_log=1: Riptide's per-frame steps are timed and logged every 10 s");
            // ViceHook 0.3.4 times its own share too (the overlay's repaints, keys and pads): one switch for both.
            if (HMODULE vh = GetModuleHandleW(L"ViceHook.dll"))
                if (auto on = reinterpret_cast<void (*)(BOOL)>(reinterpret_cast<void*>(GetProcAddress(vh, "setPerfLog"))))
                    on(TRUE);
        }
    }
    keybinds::load();
    remember::load();
    speedometer::load();
    drive::load();
    visuals::load();
    models::load();
    bookmarks::load();
    locations::load();
    buildMenus();
    remember::snapshotDefaults();  // every module has loaded its own settings: what the rows hold now is their default

    // One log line for the start (the notification says the same, so it isn't logged a second time).
    const uint32_t ver = getGameVersion();
    const std::string key = ui::keyName(ui::hotkey(ui::Hotkey::Menu));
    util::log("v%s ready (game %u, ViceHook %06X, %s): %s opens the menu", KEROSENE_VERSION_STRING, ver, getHookVersion(),
              ui::layerName(), key.c_str());
    if (ver != KEROSENE_GAME_BUILD)
        util::toast("Riptide v%s: untested game build %u (made for " KEROSENE_GAME_BUILD_STR ")", KEROSENE_VERSION_STRING, ver);
    else
        util::toast("Riptide v%s ready: %s opens the menu (pad: %s)", KEROSENE_VERSION_STRING, key.c_str(),
                    ui::padComboName(ui::padCombo(ui::Hotkey::Menu)).c_str());
    wine::startup();  // Linux (0.12.1): Wine, Proton and Gamescope; nothing on Windows

    bool recovered = false;
    double last = util::now();
    for (;;) {
        const double now = util::now();
        const float dt = float(std::min(0.1, std::max(0.0, now - last)));
        last = now;
        if (!instance::heartbeat(now)) {  // another copy took this game over: stand by until it's ours again
            instance::waitForTurn();
            last = util::now();
            continue;
        }
        if (!g_unloaded) {
            perf::frameStart();
            if (!recovered && game::me().valid()) {
                freecam::recoverAfterReload();
                noclip::recoverAfterReload();
                fun::recoverAfterReload();
                spooner::recoverAfterReload();
                sandbox::recoverAfterReload();
                flightfx::recoverAfterReload();
                planeride::recoverAfterReload();
                recovered = true;
            }
            PERF("pads::tick", pads::tick());       // the pad reader's log lines; the game's GameInput filter (pads.cpp)
            PERF("hud::draw", hud::draw(now));    // 0.13.5: addons' HUD widgets, first, so the menu is drawn over them
            PERF("ui::tick", ui::tick(now, dt));  // input first: features below read this frame's keys
            shkeys::poll(now);
            if (ui::hotkeyPressed(ui::Hotkey::CleanMode)) {
                ui::settings.cleanMode = !ui::settings.cleanMode;
                if (!ui::settings.cleanMode) util::notify("Clean recording mode off");
            }
            // Reload Plugins' pad combo (0.11.0): its key is ViceHook's own, which reloads by itself.
            if (ui::hotkeyPressed(ui::Hotkey::ReloadPlugins)) {
                util::log("hotkeys: Reload Plugins (pad)");
                if (!ui::vhReload())
                    util::notify("This ViceHook.dll can't reload on a pad combo: it needs ViceHook 0.3.3 or newer");
            }
            PERF("input::tick", input::tick(now));        // 0.13.5: addons' input and hotkeys (addon API 1.3), after the menu
            PERF("keybinds::tick", keybinds::tick(now));  // Key Bindings (0.11.0): after the menu, which had this frame's keys first
            PERF("search::tick", search::tick(now));        // Search All and Favorites' hotkeys (0.13.0)
            PERF("favorites::tick", favorites::tick(now));
            PERF("bookmarks::tickHotkeys", bookmarks::tickHotkeys());
            PERF("models::validateSome", models::validateSome(40));
            PERF("game::learnRotationUnits", game::learnRotationUnits());
            PERF("game::trackAim", game::trackAim(now));
            PERF("player::tick", player::tick(now));
            PERF("superhuman::tick", superhuman::tick(now));
            PERF("grab::tick", grab::tick(now));
            PERF("hulk::tick", hulk::tick(now, dt));
            PERF("hero::tick", hero::tick(now, dt));
            PERF("delivery::tick", delivery::tick());
            PERF("camfov::tick", camfov::tick(now));
            PERF("persist::tick", persist::tick(now));
            PERF("trainingMenu::tick", trainingMenu::tick(now));
            PERF("criminal::tick", criminal::tick(now));
            PERF("relation::tick", relation::tick(now));
            PERF("heat::tick", heat::tick(now));
            PERF("remember::tick", remember::tick(now));
            PERF("updates::tick", updates::tick(now));
            PERF("modman::tick", modman::tick());  // the pause menu's Mods: put in place once, its messages shown
            PERF("workshop::tick", workshop::tick(now));  // the Workshop (0.13.5): its downloads' results, its start check
            PERF("weapons::tick", weapons::tick(now));
            PERF("aimassist::tick", aimassist::tick(now));  // Aim Assist (0.12.1, selebate's #29): after the menu read this frame's keys
            PERF("vehicles::tick", vehicles::tick(now));
            PERF("notracker::tick", notracker::tick(now));
            PERF("wardrobe::tick", wardrobe::tick(now));
            PERF("teleport::tick", teleport::tick(now));
            PERF("drive::tick", drive::tick(now));
            PERF("speedometer::tick", speedometer::tick(now));
            PERF("visuals::tick", visuals::tick(now));
            PERF("peds::tick", peds::tick(now));
            PERF("wearlook::tick", wearlook::tick(now));  // Wear Their Look: the look put back when the game dresses Jason or Lucia again (0.11.0)
            PERF("failsafe::tick", failsafe::tick(now));  // Restore Character (Failsafe): each lead's restore point, once a session (0.12.0)
            PERF("game::transformTick", game::transformTick(now));
            PERF("npc::tick", npc::tick(now));
            PERF("bodyguards::tick", bodyguards::tick(now));
            PERF("world::tick", world::tick(now));
            PERF("restricted::tick", restricted::tick(now));  // No Restricted Areas
            PERF("sandbox::tick", sandbox::tick(now));  // Sandbox (0.12.0, Gamen0ut's #174)
            PERF("hitbox::tick", hitbox::tick(now));
            PERF("fun::tick", fun::tick(now));
            PERF("spotify::tick", spotify::tick(now));
            PERF("objects::tick", objects::tick(now));
            PERF("noclip::tick", noclip::tick(now, dt));
            PERF("animals::tick", animals::tick(now));
            PERF("freecam::tick", freecam::tick(now, dt));
            PERF("spooner::tick", spooner::tick(now, dt));  // Spooner (0.12.0, Kyuhl's #106): after the freecam
            PERF("builder::tick", builder::tick(now, dt));
            PERF("vspawn::tickLate", vspawn::tickLate(now));  // 0.13.1: what a create given up on makes is removed
            PERF("firstperson::tick", firstperson::tick(now));
            PERF("selftest::tick", selftest::tick(now));
            PERF("lab::tick", lab::tick(now));
            PERF("bodyshape::tick", bodyshape::tick(now));
            PERF("addons::tick", addons::tick(now, dt));
            PERF("npc::drawHud", npc::drawHud());
            PERF("freecam::drawHud", freecam::drawHud());
            PERF("noclip::drawHud", noclip::drawHud());
            PERF("spooner::drawHud", spooner::drawHud());
            PERF("visuals::draw", visuals::draw());
            PERF("hitbox::draw", hitbox::draw());
            PERF("peds::draw", peds::draw());
            PERF("vehicles::draw", vehicles::draw());
            PERF("fun::draw", fun::draw());
            PERF("hulk::draw", hulk::draw());
            PERF("hero::draw", hero::draw());
            PERF("camfov::draw", camfov::draw());
            PERF("objects::draw", objects::draw());
            PERF("builder::draw", builder::draw());
            PERF("aimassist::draw", aimassist::draw());
            bool tachometer = false;  // #211: Drivetrain & Sound's tachometer takes the speedometer's place while it shows
            PERF("drive::draw", tachometer = drive::draw());
            if (!tachometer) PERF("speedometer::draw", speedometer::draw());
            PERF("vpreview::drawPhone", vpreview::drawPhone(now));  // 0.14.2 (#257): the ScooterBros card
            wine::frame(now, ui::takeDrew());  // Gamescope: the overlay's last picture cleared (#38)
            perf::frameEnd(now);
            ui::draw();
        }
        WAIT(0);
    }
}
}  // namespace

namespace perflog {
bool on() { return perf::g_on; }
void add(const char* name, double ms) { if (perf::g_on) perf::addMs(name, ms); }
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
        if (!reserved) drive::detach();  // #211: the gearbox back to its own values, the exhaust hooks off (no natives)
        pads::shutdown();         // the game gets every pad button back; the HID reader ends (no natives)
        bodyshape::shutdown(reserved != nullptr);  // our pose callbacks off, once no game thread is inside them (no natives)
        restricted::shutdown(reserved != nullptr);  // No Restricted Areas: its stubs straight through, the game's bytes back (no natives)
        spooner::shutdown();      // the game window's messages stop coming to this DLL (no natives)
        ui::shutdownInput();      // the same for the text boxes' key-message guard (0.13.0)
        weatherfix::shutdown();   // Fix Game Weather's three bytes back as the game has them (0.13.0)
        weather::shutdown();      // the game's own snow cover look and snow level back (0.13.0)
        firstperson::shutdown();  // puts the game's camera call and view request back (no natives)
        modman::shutdown(reserved != nullptr);  // the pause menu's two routines back (no natives)
        camfov::shutdown();       // the game's FOV store back as it was (no natives)
        wmods::shutdown();        // No Spread / No Recoil (Gamen0ut's #242): the game's values back (no natives)
        vpreview::shutdown();     // the vehicle pictures' thread stops (no natives)
        workshop::shutdown();     // the Workshop's download thread is told to stop (no natives)
        keyboardHandlerUnregister(ui::onKeyboard);
        scriptUnregister(module);
        instance::release();      // a copy that waits can take the game over (no natives)
        break;
    }
    return TRUE;
}
