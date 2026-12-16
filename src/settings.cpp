// Riptide - Menu settings, diagnostics, about. Settings live in Kerosene\settings.ini.
#include "kerosene.h"
#include "persist.h"
#include "superhuman.h"

extern bool g_unloaded;  // main.cpp

namespace settingsm {
namespace {
std::wstring path() { return util::dataDir() + L"settings.ini"; }
int g_waiting = -1;  // the hotkey waiting for a key press (Menu Settings > Hotkeys), or -1

struct NativeCheck { const char* feature; const char* name; uint64_t id; };
// The natives each feature group stands on, checked with nativeExists in the running game.
const NativeCheck kChecks[] = {
    {"Spawner", "spawnVehicle (ViceHook)", 0},
    {"Spawner", "IS_MODEL_A_VEHICLE", 0xD21824F5CAB09D98ull},
    {"Spawner", "SET_PED_INTO_VEHICLE", 0x61E3F9C208A4F29Dull},
    {"Spawner", "DELETE_VEHICLE", 0x73B58F071DF56F62ull},
    {"Vehicle", "SET_VEHICLE_FIXED", 0x562E51A9867EED7Dull},
    {"Vehicle", "SET_VEHICLE_CHEAT_POWER_INCREASE", 0xAD41E5E73182066Bull},
    {"Vehicle", "MODIFY_VEHICLE_TOP_SPEED", 0x8B353295CA526C73ull},
    {"Vehicle", "GET_ENTITY_SPEED (speedometer)", 0x5ACC207E04945AEFull},
    {"Model", "SET_PLAYER_MODEL", 0x895CEAF912BFC7FFull},
    {"Model", "IS_MODEL_A_PED", 0x292E82253C0F6216ull},
    {"Story", "_CREATE_PERSISTENT_CHARACTER", 0x9A7C26AEB0891C98ull},
    {"NPC", "GET_PED_NEARBY_PEDS", 0x8173B594DC070A03ull},
    {"NPC", "GET_CLOSEST_PED", 0x58807E9B3CC54789ull},
    {"NPC", "GET_SCREEN_COORD_FROM_WORLD_COORD", 0x3374F13934AF2850ull},
    {"NPC", "TASK_COMBAT_PED", 0xF8453B7B0E991B7Bull},
    {"NPC", "TASK_FLEE_PED", 0x9202831602BAE8A5ull},
    {"NPC", "_GIVE_WEAPON_COLLECTION_TO_PED", 0x338DA2FB7665FB50ull},
    {"Weapons", "VI_GIVE_ITEM_TO_PED_ASYNC", 0xF6B90B9A3B4F8493ull},
    {"Weapons", "IS_PED_CARRYING_WEAPON (loadouts)", 0x2BD74AAD0D65E791ull},
    {"Weapons", "_REMOVE_PED_WEAPONS_OF_TYPE (loadouts)", 0xEA2BB98924C11E6Cull},
    {"Freecam", "CREATE_CAMERA", 0x15B993B9A8320786ull},
    {"Freecam", "RENDER_SCRIPT_CAMS", 0x1B6BD1B0CCD7EE98ull},
    {"World", "SET_TIME_SCALE", 0xAF7AB7A9697D509Full},
    {"World", "SET_WEATHER_TYPE", 0x01F6A4A5A6E8B0E5ull},
    {"World", "CLEAR_AREA", 0x15882A4EC477D569ull},
};
}  // namespace

void load() {
    util::Ini ini;
    if (!ini.load(path())) return;
    ui::Settings& s = ui::settings;
    s.x = std::max(0.f, std::min(0.75f, ini.getf("menu_x", s.x)));
    s.y = std::max(0.f, std::min(0.40f, ini.getf("menu_y", s.y)));
    s.width = std::max(0.20f, std::min(0.34f, ini.getf("menu_width", s.width)));
    ui::reloadThemes();
    s.accent = std::max(0, std::min(ui::themeCount() - 1, ini.geti("accent", s.accent)));
    if (int t = ui::themeByFile(ini.get("theme_file")); t >= 0) s.accent = t;  // custom themes are kept by file name
    s.showLogo = ini.geti("show_logo", s.showLogo) != 0;
    s.snow = ini.geti("snow", s.snow) != 0;
    s.showHints = ini.geti("show_hints", s.showHints) != 0;
    s.pricedown = ini.geti("pricedown_headings", s.pricedown) != 0;
    s.textNudge = std::max(-0.3f, std::min(0.3f, ini.getf("text_nudge", s.textNudge)));
    s.experimental = ini.geti("experimental", s.experimental) != 0;
    s.padMenu = std::max(0, std::min(4, ini.geti("pad_menu", s.padMenu)));
    // pad_attack_v2: the values moved (1 is now RB + d-pad right); an older pad_attack (paddles only) is ignored.
    s.padAttack = std::max(0, std::min(5, ini.geti("pad_attack_v2", s.padAttack)));
    for (int i = 0; i < int(ui::Hotkey::Count); ++i) {
        const ui::Hotkey h = ui::Hotkey(i);
        const std::string v = util::lower(util::trim(ini.get(ui::hotkeyIniKey(h), "auto")));
        s.keys[i] = (v.empty() || v == "auto") ? 0 : ui::keyFromName(v);
        if (!s.keys[i] && !v.empty() && v != "auto")
            util::log("settings: %s = %s is not a key Riptide can use; using %s", ui::hotkeyIniKey(h), v.c_str(),
                      ui::keyName(ui::autoHotkey(h)).c_str());
    }
    // Clean recording mode always starts off, so a fresh game never hides the menu's notifications.
}

void save() {
    util::Ini ini;
    ini.load(path());  // keep keys other modules store here (freecam_cam_hash)
    const ui::Settings& s = ui::settings;
    ini.setf("menu_x", s.x);
    ini.setf("menu_y", s.y);
    ini.setf("menu_width", s.width);
    ini.seti("accent", s.accent);
    ini.set("theme_file", ui::themeFile(s.accent));
    ini.seti("show_logo", s.showLogo);
    ini.seti("snow", s.snow);
    ini.seti("show_hints", s.showHints);
    ini.seti("pricedown_headings", s.pricedown);
    ini.setf("text_nudge", s.textNudge);
    ini.seti("experimental", s.experimental);
    ini.seti("pad_menu", s.padMenu);
    ini.seti("pad_attack_v2", s.padAttack);
    for (int i = 0; i < int(ui::Hotkey::Count); ++i)
        ini.set(ui::hotkeyIniKey(ui::Hotkey(i)), s.keys[i] ? ui::keyName(s.keys[i]) : std::string("auto"));
    ini.save(path(), "# Riptide settings (written by the menu; safe to edit while the game is closed)\n"
                     "# Hotkeys (menu_key, clean_key, ghost_key, noclip_key, first_person_key, freecam_key, waypoint_key): F1-F12, Home, End,\n"
                     "# Page Up, Page Down, Delete, Num *, Num /, Num -, Num +, Scroll Lock, Pause, or auto\n"
                     "# (auto under darner: F4/F12/F6/F11/F5/F10/End). Shift + the Free Cam key toggles No Clip, Ctrl + it moves you to the camera.\n");
}

int buildMenu() {
    int id = ui::create("Menu Settings", "menu_settings");
    int diag = ui::create("Diagnostics", "diagnostics");
    int about = ui::create("About", "about");
    int keysM = ui::create("Hotkeys", "hotkeys");
    std::vector<std::string> accents = ui::themeNames();
    ui::Settings& s = ui::settings;
    auto saveNow = [] { save(); };

    ui::get(id)
        .real("Position X", &s.x, 0.0f, 0.75f, 0.005f, "%.3f", "Horizontal position (0 = left edge). Saved automatically.", saveNow)
        .real("Position Y", &s.y, 0.0f, 0.40f, 0.005f, "%.3f", "Vertical position (0 = top edge).", saveNow)
        .real("Menu Width", &s.width, 0.20f, 0.34f, 0.005f, "%.3f", "Width as a fraction of the screen.", saveNow)
        .list("Accent Color", &s.accent, accents, "Neon accent for the selection bar, sliders and gradients. Christmas (Limited) adds a red and green banner, falling snow and a candy-cane title bar. "
              "Custom themes: drop a .ini file in Riptide\\themes and it's listed here (see themes\\README.txt). "
              "A theme file you're editing is re-read as soon as you save it.", saveNow)
        .action("Reload Themes", "Re-scan Riptide\\themes for theme files (also done every time the menu opens).", [] {
            int n = ui::reloadThemes();
            util::notify("%d custom theme%s found", n, n == 1 ? "" : "s");
        })
        .toggle("Show Logo Banner", &s.showLogo, "The Riptide banner (Riptide\\banner.png) in the header, or the drawn wordmark.", saveNow)
        .toggle("Snow", &s.snow, "Falling snow in the banner on the Christmas theme (and custom themes with snow=1). Off: the menu is completely still while you aren't moving through it.", saveNow)
        .toggle("Footer Key Hints", &s.showHints, "Show the controls under the menu.", saveNow)
        .toggle("Pricedown Headings", &s.pricedown, "Page titles in the GTA Pricedown font. Off: the overlay's Segoe UI.", saveNow)
        .real("Text Vertical Nudge", &s.textNudge, -0.30f, 0.30f, 0.02f, "%+.2f", "Raise or lower text inside its rows if it sits off-centre on your setup.", saveNow)
        .toggle("Experimental Options", &s.experimental,
                "EXP options are built on natives whose GTA VI arguments aren't confirmed in game yet. Off: they're locked.", saveNow)
        .toggle("Clean Recording Mode", &s.cleanMode,
                "For OBS: while the menu is closed, Riptide draws nothing (no marker, freecam bar or notifications). Hotkey: see Hotkeys.")
        .link("Hotkeys", keysM, "The keys that open the menu, toggle clean recording, Ghost Observer, No Clip, First Person and Free Cam. Press one, then the new key.")
        .link("Diagnostics", diag, "What this game build supports, checked live.")
        .action("Reload Data Files", "Re-read vehicles.txt, peds.txt, bookmarks.txt and locations.txt from the Riptide folder.", [] {
            models::load();
            bookmarks::load();
            locations::load();
            util::notify("Data files reloaded");
        })
        .action("Turn Everything Off", "Switch off every Riptide effect: Superhuman powers, player, world, visuals, NPC, free cam, noclip.", [] {
            superhuman::reset(true);
            freecam::ghost(false);
            freecam::setActive(false);
            noclip::off();
            firstperson::off();
            player::reset();
            world::reset();
            visuals::reset();
            hitbox::reset();
            peds::reset();
            vehicles::reset();
            builder::reset();
            fun::reset();
            sandbox::reset();
            vautodrive::reset();
            vcustom::reset();
            hulk::reset();
            objects::reset();
            npc::reset();
            util::notify("All Riptide effects off");
        })
        .action("Reset UI", "Default position, size and colours.", [] {
            ui::Settings keep = ui::settings;
            ui::settings = ui::Settings{};
            ui::settings.experimental = keep.experimental;
            for (int i = 0; i < int(ui::Hotkey::Count); ++i) ui::settings.keys[i] = keep.keys[i];  // Hotkeys has its own reset
            save();
            util::notify("Menu UI reset");
        })
        .action("Unload Riptide", "Turns everything off and ignores the menu key until the game restarts (or ViceHook's Insert reload).", [] {
            freecam::ghost(false);
            freecam::setActive(false);
            noclip::off();
            firstperson::off();
            player::reset();
            world::reset();
            visuals::reset();
            hitbox::reset();
            peds::reset();
            vehicles::reset();
            builder::reset();
            fun::reset();
            sandbox::reset();
            vautodrive::reset();
            vcustom::reset();
            hulk::reset();
            objects::reset();
            npc::reset();
            superhuman::reset(false);  // off now; your saved Superhuman settings come back next time
            persist::hold();           // and so do your saved options
            ui::close();
            g_unloaded = true;
            util::notify("Riptide unloaded");
        })
        .link("About", about, "Version, credits and licences.");

    // Hotkeys: press a row, then the new key (Esc cancels). Two hotkeys can't share a key.
    ui::get(keysM).rebuild = [](ui::Menu& m) {
        for (int i = 0; i < int(ui::Hotkey::Count); ++i) {
            const ui::Hotkey h = ui::Hotkey(i);
            m.action(ui::hotkeyLabel(h),
                     "Press this, then the key you want: F1-F12, Home, End, Page Up/Down, Delete, numpad */-+, Scroll Lock "
                     "or Pause. Esc cancels.",
                     [h] {
                         g_waiting = int(h);
                         ui::refresh();
                         ui::captureKey([h](int vk) {
                             g_waiting = -1;
                             if (!vk) {
                                 util::notify("%s unchanged", ui::hotkeyLabel(h));
                                 return ui::refresh();
                             }
                             for (int j = 0; j < int(ui::Hotkey::Count); ++j)
                                 if (j != int(h) && ui::hotkey(ui::Hotkey(j)) == vk) {
                                     util::notify("%s is already %s: change that one first", ui::keyName(vk).c_str(),
                                                  ui::hotkeyLabel(ui::Hotkey(j)));
                                     return ui::refresh();
                                 }
                             ui::settings.keys[int(h)] = vk;
                             save();
                             std::string who;
                             if (ui::reservedKey(vk, &who))
                                 util::notify("%s: %s (careful: it is also %s)", ui::hotkeyLabel(h), ui::keyName(vk).c_str(), who.c_str());
                             else
                                 util::notify("%s: %s", ui::hotkeyLabel(h), ui::keyName(vk).c_str());
                             ui::refresh();
                         });
                     })
                .val([h] {
                    if (g_waiting == int(h) && ui::capturingKey()) return std::string("Press a key...");
                    const std::string name = ui::keyName(ui::hotkey(h));
                    return ui::settings.keys[int(h)] ? name : name + " (auto)";
                });
        }
        m.action("Reset Hotkeys", "Back to automatic. Under darner: F4 menu, F12 clean recording, F6 Ghost Observer, F11 No Clip, F5 First Person, "
                 "F10 Free Cam, End Teleport to Waypoint, Home Teleport to Where You Look, Page Up Builder Mode (darner keeps F1-F3 and F7-F9 for itself).", [] {
                for (int& k : ui::settings.keys) k = 0;
                save();
                std::string all;
                for (int i = 0; i < int(ui::Hotkey::Count); ++i) all += (i ? " / " : "") + ui::keyName(ui::hotkey(ui::Hotkey(i)));
                util::notify("Hotkeys reset: %s", all.c_str());
                ui::refresh();
            })
            .list("Pad: Menu Button", &ui::settings.padMenu, {"RB + Left only", "Paddle P1", "Paddle P2", "Paddle P3", "Paddle P4"},
                  "The back paddle that opens and closes the menu (Xbox Elite / Pro controllers; leave the paddles unmapped in the "
                  "Xbox Accessories app). RB + d-pad left always works too.", [] { save(); })
            .list("Pad: Guards Attack", &ui::settings.padAttack, {"Off", "RB + Right", "Paddle P1", "Paddle P2", "Paddle P3", "Paddle P4"},
                  "What sends your bodyguards at the person you aimed at (hold LT on them, or look at them): RB + d-pad right, "
                  "or a back paddle (Xbox Elite controllers only; other makes' back buttons send nothing Riptide can read).",
                  [] { save(); })
            .info("Paddles", "Whether a controller has answered through Windows.Gaming.Input (where the paddles are read).",
                  [] { return std::string(util::paddlesSeen() ? "Controller found" : "No controller seen yet"); })
            .info("Emulator", "The automatic keys depend on it: darner uses F1-F3 and F7-F9 for its own menus and mouse aiming, larp F9 and F10.",
                  [] { return std::string(ui::layerName()); });
    };

    ui::get(diag).rebuild = [](ui::Menu& m) {
        m.info("Riptide", "Plugin version.", [] { return std::string("v" KEROSENE_VERSION_STRING); })
            .info("Game Build", "Riptide was built and checked against " KEROSENE_GAME_BUILD_STR ".", [] {
                uint32_t v = getGameVersion();
                return v == KEROSENE_GAME_BUILD ? std::string(KEROSENE_GAME_BUILD_STR " (OK)") : util::fmt("%u (untested)", v);
            })
            .info("ViceHook", "Hook version.", [] {
                uint32_t v = getHookVersion();
                return util::fmt("%u.%u.%u", (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
            })
            .info("Vehicle Models", "Accepted by the game / checked / listed.", [] {
                return util::fmt("%d / %d / %zu", models::accepted(models::VEHICLES), models::checked(models::VEHICLES), models::list(models::VEHICLES).size());
            })
            .info("Ped Models", "Accepted by the game / checked / listed.", [] {
                return util::fmt("%d / %d / %zu", models::accepted(models::PEDS), models::checked(models::PEDS), models::list(models::PEDS).size());
            })
            .info("Camera Rotation Units", "Learned in game from the gameplay camera.", [] { return std::string(game::rotIsDegrees() ? "degrees" : "radians"); })
            .info("Background Job", "", [] { return jobs::busy() ? std::string(jobs::current()) : std::string("idle"); })
            .info("Weapon Carry Classes", "Loadouts sort weapons into long guns, handguns and melee by the class the game itself reads "
                  "(game build 1.0.2.1). Without it they go by weapon group.", [] {
                std::string why;
                return carry::supported(&why) ? std::string("read from the game") : "by weapon group (" + why + ")";
            });
        for (const NativeCheck& c : kChecks) {
            bool ok = c.id == 0 || game::nativeOk(c.id);
            m.info(util::fmt("%s: %s", c.feature, c.name), ok ? "Bound in this game build." : "NOT found in this game build: the feature can't work.",
                   [ok] { return std::string(ok ? "bound" : "MISSING"); });
            if (!ok) m.na();
        }
    };

    ui::get(about)
        .info("Riptide", "An all-in-one story-mode menu for GTA VI under darner, built on the ViceHook SDK.", [] { return std::string("v" KEROSENE_VERSION_STRING); })
        .info("Based On", "Riptide's menu engine, spawner and most features come from Kerosene by ACDevkit (MIT licence, see LICENSE). "
              "Superhuman, Money & Bank, No Trackers, the Free Cam keys and Saved Outfits were folded in from the owner's own mods.",
              [] { return std::string(RIPTIDE_BASED_ON); })
        .info("Target", "", [] { return std::string(KEROSENE_GAME_BUILD_STR); })
        .info("ViceHook", "Script hook, overlay and spawn calls: github.com/0x000NULL/vicehook (MIT).")
        .info("GTA VI NativeDB", "Native names and signatures: ScriptHook VI's NativeDB (CC BY 4.0), github.com/modpapi/scripthook-vi.")
        .info("Model Names", "Public GTA VI name list (ViceViewerVI, MIT; OpenVI-CE file list). Keys are MurmurHash3 of the names.")
        .info("Offline Only", "Story mode only. Riptide never touches online play.");
    return id;
}

}  // namespace settingsm
