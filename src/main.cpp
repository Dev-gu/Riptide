// Riptide - entry point. Two script fibers: the UI fiber (input, menu, per-frame features, HUD) never
// waits; the worker fiber (jobs.cpp) runs anything that has to wait for the game.
#include "kerosene.h"
#include "money.h"
#include "notracker.h"
#include "persist.h"
#include "superhuman.h"

HMODULE g_module = nullptr;
bool g_unloaded = false;

namespace {
void buildMenus() {
    const int home = ui::create("Main Menu", "main_menu");  // id 0: where the menu opens
    const int playerM = player::buildMenu();
    const int superM = superhuman::buildMenu();
    const int hulkM = hulk::buildMenu();
    const int cameraM = camfov::buildMenu();
    const int moneyM = money::buildMenu();
    const int spawner = vehicles::buildSpawner();
    const int vopts = vehicles::buildOptions();
    const int trackersM = notracker::buildMenu();
    const int driveM = vautodrive::buildMenu();
    const int shopM = vshop::buildMenu();
    const int paintM = vcustom::buildMenu();
    const int savedM = vsaved::buildMenu();
    const int weaponsM = weapons::buildMenu();
    const int pedM = peds::buildMenu();
    const int wardrobeM = wardrobe::buildMenu();
    const int animsM = anims::buildMenu();
    const int npcM = npc::buildMenu();
    const int guardsM = bodyguards::buildMenu();
    const int creator = freecam::buildMenu();
    const int locs = locations::buildMenu();
    const int marks = bookmarks::buildMenu();
    const int worldM = world::buildWorld();
    const int visualsM = visuals::buildMenu();
    const int hitboxM = hitbox::buildMenu();
    const int funM = fun::buildMenu();
    const int sandboxM = sandbox::buildMenu();
    const int spotifyM = spotify::buildMenu();
    const int objectsM = objects::buildMenu();
    const int timeM = world::buildTime();
    const int mission = world::buildMission();
    const int settingsM = settingsm::buildMenu();
    const int builderM = builder::buildMenu();

    // Groups (Dev-gu, 2026-12-09: every page in one place, nothing linked twice).
    const int vehGroup = ui::create("Vehicles", "group_vehicles");
    const int spawnGroup = ui::create("Spawn & Build", "group_spawn");
    const int travelGroup = ui::create("Teleport", "group_teleport");
    const int worldGroup = ui::create("World", "group_world");
    const int visGroup = ui::create("Visuals", "group_visuals");

    ui::get(playerM)
        .link("Superhuman", superM, "Super strength, super jump, invincibility and fast running, with every finer setting.")
        .link("Hulk Mode", hulkM, "Turn into Kyle's monster: kicks, grabbing and throwing people and cars, stomps, super stomps and super jumps.")
        .link("Camera", cameraM, "Field of view for third and first person, and a fisheye lens.")
        .link("Wardrobe", wardrobeM, "Saved outfits, and Jason's and Lucia's clothing, hair, tattoos and accessories.")
        .link("Animations", animsM, "Every scenario animation in the game (dance, smoke, sit, lean, phone, workout...), on you or nearby peds.")
        .link("Money & Bank", moneyM, "Your bank balance (BuckMe and savings) and cash on hand.");
    ui::get(vopts).link("No Trackers", trackersM, "No tracker in any car you get into, and the car stops counting as stolen.");
    noclip::toggleRow(ui::get(creator));  // the same No Clip rows as in Player (Shift+F10)
    freecam::ghostRow(ui::get(creator));

    ui::get(vehGroup)
        .link("Vehicle Spawner", spawner, "Every vehicle in the game by category, with a live preview you can move, turn and flip.")
        .link("Vehicle Options", vopts, "Repair, performance, indestructible, staying on your bike, car alarms, cars that stay yours, No Trackers.")
        .link("Auto Drive", driveM, "Your car drives itself: to the waypoint, a saved spot or any named place, or just cruising around.")
        .val([] { return std::string(vautodrive::active() ? "Driving" : ""); })
        .link("Mod Shop", shopM, "Every part the game has for the car you're in: engine, body, wheels, lights, liveries. Full Upgrade does the engine side in one press.")
        .link("Paint & Nitrous", paintM, "Any colour, live as you change it, and nitrous that never runs out.")
        .link("Saved Vehicles", savedM, "Keep the car you're in with its paint and every part, and spawn it again any time.")
        .val([] { return vsaved::usedText(); });
    ui::get(spawnGroup)
        .link("Builder Mode", builderM, "Fly a free cam and place objects, vehicles and peds; pick up and move what's already there.")
        .link("Peds", pedM, "Spawn any ped beside you with a live preview, or become one.")
        .link("Object Spawner", objectsM, "Spawn any object in the game: copy what you aim at, scan what's around you, or type a key.")
        .link("Bodyguards", guardsM, "Armed guards that follow you, ride with you and fight anyone who comes for you.")
        .link("NPC Inspector", npcM, "Director mode: scan, select, marker, and command nearby peds.");
    ui::get(travelGroup)
        .link("Locations", locs, "1,400+ named places: search, nearest, by region or category, interiors.")
        .link("Waypoint, Coordinates & Saved Spots", marks, "Teleport to the waypoint, to where you look, to X Y Z, or to your saved spots.")
        .link("Free Cam & No Clip", creator, "Fly the camera or yourself through everything; Ghost Observer; move to the camera.");
    ui::get(worldGroup)
        .link("World", worldM, "Freeze traffic and peds, riot mode, clear area, density.")
        .link("Time & Weather", timeM, "Slow motion, time-of-day scrubber, weather.")
        .link("Fun", funM, "Meteor showers, meteor strikes, car and ped rain, black holes, tornadoes and shockwaves.")
        .link("Sandbox", sandboxM, "Vehicle Gun, Telekinesis, Force Field, Gravity Inverter, Freeze / Gravity / Ragdoll / Money "
              "guns, Zombie Mode, Ejector Seat, Dash and more (from Kerosene 0.12).")
        .link("Spotify Radio", spotifyM, "Your Spotify on the WKTT radio station: on or off, song keys and volume.")
        .link("Mission", mission, "Force a mission fail.");
    ui::get(visGroup)
        .link("ESP & HUD", visualsM, "ESP boxes, waypoint marker, crosshair, radar, info panel, hide from capture.")
        .link("Hitboxes", hitboxM, "The game's hit shapes on every ped, vehicle and object, skeletons and an aim inspector.");

    quick::rows(ui::get(home));
    ui::get(home)
        .link("Player", playerM, "God mode, superhuman powers, criminal profile, wanted level, wardrobe, animations, money.")
        .link("Vehicles", vehGroup, "Spawn any vehicle, Auto Drive, the Mod Shop, paint, nitrous, saved cars and every vehicle option.")
        .link("Weapons", weaponsM, "Every weapon by name, loadouts, infinite ammo, explosive rounds and gun modes.")
        .link("Spawn & Build", spawnGroup, "Builder Mode, peds, objects, bodyguards and the NPC inspector.")
        .link("Teleport", travelGroup, "Locations, waypoint, where you look, saved spots, free cam and no clip.")
        .link("World", worldGroup, "Traffic, peds, time, weather, fun and missions.")
        .link("Visuals", visGroup, "ESP, hitboxes, radar and the info panel.")
        .link("Menu Settings", settingsM, "Position, colours, hotkeys, clean recording mode, diagnostics.");
}

void uiMain() {
    srand(GetTickCount());
    settingsm::load();
    superhuman::load();
    notracker::load();
    persist::load();  // every saved option, before the first tick applies them
    speedometer::load();
    visuals::load();
    models::load();
    bookmarks::load();
    locations::load();
    buildMenus();

    const uint32_t ver = getGameVersion();
    util::log("v%s loaded (game %u, ViceHook %06X)", KEROSENE_VERSION_STRING, ver, getHookVersion());
    if (ver != KEROSENE_GAME_BUILD)
        util::notify("Riptide v%s: untested game build %u (made for " KEROSENE_GAME_BUILD_STR ")", KEROSENE_VERSION_STRING, ver);
    else
        util::notify("Riptide v%s ready: %s opens the menu (pad: %s)", KEROSENE_VERSION_STRING,
                     ui::keyName(ui::hotkey(ui::Hotkey::Menu)).c_str(),
                     ui::settings.padMenu >= 1 ? ui::padMenuName() : "RB + d-pad left");

    bool recovered = false;
    double last = util::now();
    for (;;) {
        const double now = util::now();
        const float dt = float(std::min(0.1, std::max(0.0, now - last)));
        last = now;
        if (!g_unloaded) {
            if (!recovered && game::me().valid()) {
                freecam::recoverAfterReload();
                noclip::recoverAfterReload();
                fun::recoverAfterReload();
                sandbox::recoverAfterReload();
                recovered = true;
            }
            ui::tick(now, dt);  // input first: features below read this frame's keys
            if (ui::keyPressed(ui::hotkey(ui::Hotkey::CleanMode)) && !ui::textInputActive() && !ui::capturingKey()) {
                ui::settings.cleanMode = !ui::settings.cleanMode;
                if (!ui::settings.cleanMode) util::notify("Clean recording mode off");
            }
            quick::tick();
            models::validateSome(40);
            game::learnRotationUnits();
            game::trackAim(now);
            player::tick(now);
            superhuman::tick(now);
            hulk::tick(now);
            camfov::tick(now);
            persist::tick(now);
            weapons::tick(now);
            vehicles::tick(now);
            vautodrive::tick(now);
            vcustom::tick(now);
            vshop::tick(now);
            notracker::tick(now);
            speedometer::tick(now);
            visuals::tick(now);
            peds::tick(now);
            animals::tick(now);
            hitbox::tick(now);
            fun::tick(now);
            sandbox::tick(now);
            spotify::tick(now);
            objects::tick(now);
            game::transformTick(now);
            npc::tick(now);
            bodyguards::tick(now);
            world::tick(now);
            noclip::tick(now, dt);
            freecam::tick(now, dt);
            builder::tick(now, dt);
            firstperson::tick(now);
            selftest::tick(now);
            lab::tick(now);
            npc::drawHud();
            freecam::drawHud();
            noclip::drawHud();
            visuals::draw();
            hitbox::draw();
            peds::draw();
            vehicles::draw();
            fun::draw();
            hulk::draw();
            camfov::draw();
            objects::draw();
            builder::draw();
            speedometer::draw();
            ui::draw();
        }
        WAIT(0);
    }
}
}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        g_module = module;
        DisableThreadLibraryCalls(module);
        scriptRegister(module, uiMain);
        scriptRegister(module, jobs::workerMain);
        keyboardHandlerRegister(ui::onKeyboard);
        break;
    case DLL_PROCESS_DETACH:
        firstperson::shutdown();  // puts the game's camera call and view request back (no natives)
        camfov::shutdown();       // the game's FOV store back as it was (no natives)
        keyboardHandlerUnregister(ui::onKeyboard);
        scriptUnregister(module);
        break;
    }
    return TRUE;
}
