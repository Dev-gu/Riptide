// Kerosene - core: the parts of Kerosene that don't touch the game hook (strings, files, logging, the slow-work
// fiber, the model lists, the menu engine), plus the public API of features moved onto the engine.
//
// A feature that includes only "core.h" and "engine.h" cannot call the hook's natives: that is the point.
// See src/ENGINE.md.
#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "engine.h"
#include "version.h"

// Xbox pad keys as ViceHook reports them (winuser.h guards these behind _WIN32_WINNT >= 0x0604).
#ifndef VK_GAMEPAD_A
#define VK_GAMEPAD_A 0xC3
#define VK_GAMEPAD_B 0xC4
#define VK_GAMEPAD_X 0xC5
#define VK_GAMEPAD_Y 0xC6
#define VK_GAMEPAD_RIGHT_SHOULDER 0xC7
#define VK_GAMEPAD_LEFT_SHOULDER 0xC8
#define VK_GAMEPAD_LEFT_TRIGGER 0xC9
#define VK_GAMEPAD_RIGHT_TRIGGER 0xCA
#define VK_GAMEPAD_DPAD_UP 0xCB
#define VK_GAMEPAD_DPAD_DOWN 0xCC
#define VK_GAMEPAD_DPAD_LEFT 0xCD
#define VK_GAMEPAD_DPAD_RIGHT 0xCE
#define VK_GAMEPAD_MENU 0xCF
#define VK_GAMEPAD_VIEW 0xD0
#define VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON 0xD1
#define VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON 0xD2
#define VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT 0xDE
#endif

// ============================================================================================
//  util
// ============================================================================================
namespace util {
std::string fmt(const char* f, ...);
void notify(const char* f, ...);  // corner notification (skipped in clean recording mode) + log
void log(const char* f, ...);     // ViceHook.log, prefixed "[Riptide]"
std::string upper(std::string s);
std::string lower(std::string s);
std::string trim(const std::string& s);
size_t utf8Len(const std::string& s);
std::string utf8Prefix(const std::string& s, size_t chars);
std::vector<std::string> split(const std::string& s, char sep);
uint32_t joaat(const char* s);                // the game's 32-bit name hash (weather, weapons, groups)
uint64_t modelKey(const std::string& name);   // the game's 64-bit model key: MurmurHash3_x64_128 lo64
std::string toUtf8(const std::wstring& w);
std::wstring toWide(const std::string& s);
bool fileExists(const std::wstring& p);
std::wstring moduleDir();                      // folder of Kerosene.asi (the mods folder)
std::wstring dataDir();                        // <mods>\Kerosene\  (created on first use)
std::vector<std::string> readLines(const std::wstring& path);
bool writeFile(const std::wstring& path, const std::string& text);
double now();                                  // seconds, high resolution
// Every pad, merged, in XINPUT_GAMEPAD's layout: buttons (XINPUT_GAMEPAD_* bits), triggers 0..255, sticks with up
// positive. From ViceHook's getPadState when it has one (XInput pads, and under larp the pads larp reads through
// SDL, PlayStation pads included), else from XInput. False without a pad.
struct Pad { WORD buttons; BYTE leftTrigger, rightTrigger; SHORT lx, ly, rx, ry; };
bool padState(Pad* out);
// The Xbox Elite / Pro back paddles (paddles.cpp, Windows.Gaming.Input): bits 0-3 are P1-P4 held now.
uint32_t paddles();
bool paddlesSeen();          // a controller has answered through Windows.Gaming.Input
void fakePaddles(int bits);  // the simulator's paddles (-1: the real ones)

// key=value file with [no sections]; keeps unknown keys when saving.
struct Ini {
    std::vector<std::pair<std::string, std::string>> kv;
    bool load(const std::wstring& path);
    bool save(const std::wstring& path, const char* header) const;
    std::string get(const std::string& k, const std::string& def = "") const;
    float getf(const std::string& k, float def) const;
    int geti(const std::string& k, int def) const;
    void set(const std::string& k, const std::string& v);
    void setf(const std::string& k, float v);
    void seti(const std::string& k, int v);
};
}  // namespace util

// ============================================================================================
//  jobs: slow work runs on a second script fiber, so the menu keeps drawing while a spawn waits
// ============================================================================================
// Kerosene's later files carry translation calls; Riptide shows the English text as it is.
namespace i18n {
inline std::string tr(const std::string& text) { return text; }
}  // namespace i18n

namespace jobs {
bool post(const char* label, std::function<void()> fn);  // false: the queue is full (the user was told)
bool busy();
const char* current();
void workerMain();  // script entry of the worker fiber
}  // namespace jobs

// ============================================================================================
//  models: data\vehicles.txt and data\peds.txt
// ============================================================================================
namespace models {
struct Model {
    std::string name;
    std::string category;
    uint64_t key = 0;
    int8_t state = 0;  // 0 unchecked, 1 the game accepts it, -1 rejected
};
struct Category {
    std::string name;
    std::vector<int> items;  // indexes into list()
};
enum Kind { VEHICLES, PEDS };
void load();
std::vector<Model>& list(Kind k);
std::vector<Category>& categories(Kind k);
void validateSome(int budget);   // a few model checks per frame until done
int checked(Kind k);
int accepted(Kind k);
bool validationDone();
const Model* find(Kind k, uint64_t key);
std::string prettyName(const std::string& name);  // "sandking_4dr" -> "Sandking 4dr"
// peds.txt categories (Kerosene 0.12): animals are "Animals/<class>/<habitat>"; police-like units count as police
inline bool isAnimalCategory(const std::string& c) { return c == "Animals" || c.rfind("Animals/", 0) == 0; }
inline bool isCopCategory(const std::string& c) {
    return c == "Police & Law" || c == "SWAT & Tactical" || c == "Military & Coast Guard" || c == "Security & Guards";
}
}  // namespace models

// ============================================================================================
//  ui
// ============================================================================================
namespace ui {
enum class Type : uint8_t { Action, Toggle, Int, Float, List, Link, Info };
enum class Badge : uint8_t { None, Exp, NA };

struct Item {
    Type type = Type::Action;
    std::string label, desc;
    std::function<void()> fn;  // Action: on select. Toggle/Int/Float/List: after a change. Link: before entering.
    bool* b = nullptr;
    int* i = nullptr;
    float* f = nullptr;
    int imin = 0, imax = 0, istep = 1;
    float fmin = 0, fmax = 0, fstep = 0.1f;
    const char* fmt = nullptr;
    std::vector<std::string> opts;
    int target = -1;
    Badge badge = Badge::None;
    std::function<std::string()> value;  // optional right-hand text (Action/Info/Link)
    std::function<bool()> starred;       // optional: this row can be a favorite, and whether it is one
    std::function<void()> flipStar;      // F / holding A on it
    std::function<void()> onRight;       // optional: Right on an Action row
    std::string rightHint;               // and what it does, for the footer
    uint64_t tag = 0;                    // what the row stands for, for features that follow the highlight (a model key)
    bool adjustable() const { return type == Type::Toggle || type == Type::Int || type == Type::Float || type == Type::List; }
};

struct Menu {
    std::string title;
    std::string image;      // Pricedown title image name (Kerosene\titles\<image>.png), optional
    int tex = -2;
    std::vector<Item> items;
    std::function<void(Menu&)> rebuild;  // dynamic menus: run on enter and on ui::refresh()
    std::string filter;                  // search text for long lists
    bool noSearch = false;               // Search and Pinned Options leave its rows out (they only make sense there)

    Menu& action(std::string label, std::string desc, std::function<void()> fn);
    Menu& toggle(std::string label, bool* v, std::string desc, std::function<void()> onChange = {});
    Menu& integer(std::string label, int* v, int mn, int mx, int step, const char* fmt, std::string desc,
                  std::function<void()> onChange = {});
    Menu& real(std::string label, float* v, float mn, float mx, float step, const char* fmt, std::string desc,
               std::function<void()> onChange = {});
    Menu& list(std::string label, int* idx, std::vector<std::string> opts, std::string desc,
               std::function<void()> onChange = {});
    Menu& link(std::string label, int target, std::string desc, std::function<void()> before = {});
    Menu& info(std::string label, std::string desc, std::function<std::string()> value = {});
    Menu& exp();                       // marks the last item experimental (EXP badge)
    Menu& na();                        // marks the last item unavailable (N/A badge, does nothing)
    Menu& val(std::function<std::string()> v);  // right-hand text for the last item
    Menu& tag(uint64_t t);                      // ui::Item::tag of the last item
    Menu& right(std::function<void()> fn, std::string hint);  // Right on the last item (an Action)
    Menu& star(std::function<bool()> is, std::function<void()> flip);  // the last item can be a favorite (favs::star)
};

int create(const char* title, const char* image = nullptr);
Menu& get(int id);
void push(int id);
void pop();
void open();
void close();
void openAt(const std::vector<int>& path);  // open on that page, with the pages before it to go back through
bool inPath(int id);                        // that page is open or behind the open one
bool isOpen();
void refresh();  // re-run the current menu's rebuild()
void rebuildClosed(int id);  // fills a page in as entering it would, unless it's open (or behind the open one)
int currentMenu();
const Item* currentItem();
// Lab (play-testing) only: open the menu at a path of row labels (the last one highlighted), press / adjust the
// highlighted row, move the highlight, and list the open page's rows with their values.
bool labNav(const std::vector<std::string>& path, std::string* err);
bool labPress();
bool labStar();  // F on the highlighted row
bool labAdjust(int dir);
bool labMove(int rows);
std::string labRows();  // the highlighted row of the open menu (nullptr when closed or empty)
int labMenuCount();
std::string labPage(int id);  // rebuilds the page as entering it would; "Title (n rows)"
int labItemCount(int id);
std::string labItemLabel(int id, int k);
bool labItemAdjustable(int id, int k);
std::string labItemValue(int id, int k);
bool labItemPoke(int id, int k, int dir);
void textInput(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done);
bool textInputActive();

// Input as ViceHook reports it to plugins (keeps working while the game's input is blocked).
void onKeyboard(DWORD key, WORD repeats, BYTE scan, BOOL ext, BOOL alt, BOOL wasDown, BOOL isUp);
bool paddlePressed(int n);  // paddle Pn (1-4) went down this frame
bool padAttackPressed();    // the Bodyguards Attack pad shortcut (settings.padAttack) went down this frame
const char* padMenuName(); // "P1" or "RB+Left": what opens the menu on a pad now
double padToggleAt();  // when an RB pad shortcut (RB + d-pad left or right) was last pressed (util::now()), 0: never
bool keyDown(int vk);
bool keyPressed(int vk);  // went down this frame
bool usingPad();          // the last button pressed was on a controller

void tick(double now, float dt);  // input, navigation
void draw();                        // the menu itself, on top of everything Riptide draws
bool hidden();                    // clean recording mode: draw nothing
// Hide From Capture: ask Windows to leave ViceHook's overlay window (the menu, HUDs and visuals) out of screen
// capture (OBS display capture, screenshots, screen sharing) while you still see it. Windows 10 2004 or later.
// Re-applied every 2 s, as ViceHook can recreate the window.
void hideFromCapture(bool on);
int captureState();               // 1: hidden from capture, 0: off (or no overlay yet), -1: Windows refused (logged)

// Drawing helpers for HUD elements (fade-free, pixel-snapped).
float PX(float px);
float PY(float py);
float winAspect();  // width / height
void rect(float x, float y, float w, float h, uint32_t rgba);
void text(const std::string& s, float x, float cy, float size, uint32_t rgba, int align);
void box(float x, float y, float w, float h, float radiusPx, uint32_t rgba);  // a rounded box
// Key caps with what each does, centred in a width; what doesn't fit is left out from the end.
void keyHints(const std::vector<std::pair<std::string, std::string>>& hints, float x, float w, float cy);
// A solid straight line between two window points (fractions 0..1), thickness in pixels. The overlay draws
// rectangles only, so a slanted line is a run of short axis-aligned bars (one per pixel step across, capped);
// it is clipped to the window first. Cheap for near-flat lines, about 1 rect per `thick` pixels at 45 degrees.
void line(float x0, float y0, float x1, float y1, float thickPx, uint32_t rgba);
uint32_t accent();
uint32_t accent2();

struct Settings {
    float x = 0.030f, y = 0.070f, width = 0.250f;
    int accent = 0;             // Riptide
    bool showLogo = true;
    bool snow = true;           // Christmas (and themes with snow=1): falling snow in the banner
    float textNudge = 0.0f;
    bool experimental = true;   // allow features built on unverified natives
    bool cleanMode = false;     // clean recording: hide all Kerosene drawing and notifications
    bool showHints = true;      // footer key hints
    bool pricedown = true;      // page titles in Pricedown (Kerosene\pricedown letter images)
    int keys[16] = {};                   // hotkeys by ui::Hotkey (room to grow); 0: automatic (see hotkey())
    // the owner's controller (Turtle Beach) sends nothing for its back buttons, so the RB combos are the defaults.
    int padMenu = 0;            // pad button that opens / closes the menu: 0 RB + d-pad left only, 1-4 paddle P1-P4 (RB + left still works)
    int padAttack = 1;          // sends the bodyguards at what you aimed at: 0 none, 1 RB + d-pad right, 2-5 paddle P1-P4
};
extern Settings settings;

// Hotkeys, set in Menu Settings > Hotkeys or settings.ini (menu_key, clean_key, ghost_key, noclip_key, first_person_key: a key
// name such as F6, or auto). Automatic: F7 / F8 / F9 / F11 / F5, but F4 / F12 / F6 / F11 / F5 / F10 under darner, which uses F1-F3,
// F7, F8 and F9 itself, and F7 / F8 / F6 / F11 / F5 under larp, which uses F9 and F10.
enum class Hotkey : uint8_t { Menu, CleanMode, Ghost, Noclip, FirstPerson, Freecam, Waypoint, TeleportLook, Builder, Telekinesis, AutoDrive, Count };
int hotkey(Hotkey h);                       // the key in effect
int autoHotkey(Hotkey h);                   // the automatic key on this emulator
const char* hotkeyLabel(Hotkey h);          // "Open / Close Menu"
const char* hotkeyIniKey(Hotkey h);         // "menu_key"
std::string keyName(int vk);                // "F6", "Page Up"; "" for a key that can't be a hotkey
int keyFromName(const std::string& name);   // keyName's inverse (case ignored; also 0x75); 0 if unknown
bool reservedKey(int vk, std::string* who); // used by the emulator or ViceHook: who says by what
enum class Layer : uint8_t { Victory, Darner, Larp, Vodka };
Layer layer();                              // the layer the game runs in, by its program's name
bool underDarner();                         // the game runs in darner (not VIctory)
const char* layerName();                    // "VIctory", "darner", "larp (CNF)", "Vodka"
bool larpFamily();                          // larp or a fork of it (Vodka): LARP_* settings, larp's mouse handling
// The next key pressed goes to `done` (0: Esc, cancelled), not to the menu. Runs on the UI fiber.
void captureKey(std::function<void(int)> done);
bool capturingKey();
void captureAnyKey(std::function<void(int)> done);  // any key or pad button (Builder Mode's controls); Esc cancels
void finishCapture(int vk);                         // a capture's key found another way (a mouse button)
// Themes: the built-in ones (kAccentNames, by settings.accent 0..kAccentCount-1), then every
// Kerosene\themes\*.ini file, in name order. settings.accent indexes this combined list.
std::vector<std::string> themeNames();
int themeCount();
std::string themeFile(int idx);           // "" for a built-in theme
int themeByFile(const std::string& file); // -1 if that file isn't there
int reloadThemes();                       // re-scan themes\ (also done whenever the menu opens); returns how many
extern const char* const kAccentNames[];
extern const int kAccentCount;
extern const int kChristmasAccent;
}  // namespace ui

// Favorites (favorites.cpp): the kinds are Builder Mode's modes in its order, then scenes.
namespace favs {
enum Kind { kObject, kVehicle, kPed, kScene, kKinds };
struct Fav { uint64_t key; std::string name; };
const std::vector<Fav>& list(int kind);
bool has(int kind, uint64_t key);
void add(int kind, uint64_t key, const std::string& name);
void remove(int kind, uint64_t key);
void toggle(int kind, uint64_t key, const std::string& name);  // and says so
int rev();  // goes up with every change
void star(ui::Menu& m, int kind, uint64_t key, const std::string& name);  // the last row added can be a favorite
}  // namespace favs

// Search and Pinned Options (quick.cpp): the top of the main menu.
namespace quick {
void rows(ui::Menu& home);
void tick();                                  // UI fiber, every frame: walks the menu, a page at a time
bool canPin(int menu, const ui::Item& it);
bool pinned(int menu, const ui::Item& it);
void flipPin(int menu, const ui::Item& it);
bool owns(int menu);                          // the results or the pins page
void labSearch(const std::string& text);      // lab: the results page for that text
}  // namespace quick

// ============================================================================================
//  features on the engine (no hook types in their API)
// ============================================================================================
namespace bodyguards {
int buildMenu();
void tick(double now);
bool isBodyguard(const engine::Handle& e);
void spawnSquad(int n);
bool adopt(const engine::Handle& p);  // this ped joins you like a mind-controlled person; false: full or not a ped
void dismissAll();
void logState();  // lab: each guard's group, relationship, distance, combat state
}  // namespace bodyguards
namespace peds {
std::string nameOf(uint64_t key);  // model name if it's in the lists, else "0x..."
}  // namespace peds
// Speedometer: the speed of the vehicle you're in, on screen (speedometer.cpp).
namespace speedometer {
void load();       // settings.ini: speedo_on, speedo_units, speedo_pos
int buildMenu();   // linked from Vehicle Options
void tick(double now);
void draw();
bool enabled();
}  // namespace speedometer
// Hitboxes: the game's own 3D bounds of peds, vehicles and objects, ped body parts and skeletons, and an aim
// inspector (hitbox.cpp). The drawing helpers are for other features too (the Ped Spawner's preview, Fun).
namespace vehicles {
bool isPreviewHandle(const engine::Handle& h);  // the spawner's see-through preview (the ESP leaves it alone)
}  // namespace vehicles
namespace hitbox {
int buildMenu();
void tick(double now);
void draw();
void reset();
bool active();
bool bounds(uint64_t model, engine::Vec3* mn, engine::Vec3* mx);  // GET_MODEL_DIMENSIONS, cached; false: no usable size
// style for peds: 0 bounding box, 1 body parts, 2 skeleton, 3 box + skeleton (others always get their box)
void drawEntity(const engine::Handle& e, uint32_t rgba, int style, float thickPx);
bool screenRect(const engine::Handle& h, float* x0, float* y0, float* x1, float* y1);  // the box's screen extent (ESP)
bool projectPoint(engine::Vec3 w, float* x, float* y);  // window fractions; also a little off screen; false behind
void drawLine3(engine::Vec3 a, engine::Vec3 b, uint32_t rgba, float thickPx);  // clipped at the camera
}  // namespace hitbox
// Fun: meteor showers, strikes, vortexes and other world-scale effects (fun.cpp).
namespace fun {
int buildMenu();
void labMeteor(float dx, float dy, int size);  // lab: one meteor at your feet + (dx, dy), with the page's settings
void labState();                               // lab: log what Fun has going (props, orbiters, meteors)
void recoverAfterReload();                     // the rocks a copy unloaded by Insert left: removed
void tick(double now);
void draw();
void reset();
}  // namespace fun
// Object Spawner: any object model, found by aiming, a scan around you, or a typed key (objects.cpp).
namespace objects {
int buildMenu();
void tick(double now);
void draw();
void reset();
void labState();             // lab: log what the spawner holds
void labSpawn(uint64_t key);  // lab: spawn that model with the page's options
void labScan();              // lab: Scan Around Me
struct Shelf {               // one shelf of models for Builder Mode
    std::string name;
    std::vector<std::pair<std::string, uint64_t>> items;
};
std::vector<Shelf> catalog();  // the rocks, the last scan's finds and the whole prop library
int catalogRev();              // goes up when catalog() would give something else
void scanAround();             // Scan Around Me
bool parseKey(const std::string& typed, uint64_t* out);  // "0x..." or a model name
bool made(const engine::Handle& e);                      // the Object Spawner made it
}  // namespace objects
// Visuals: ped and vehicle ESP, waypoint marker, crosshair, radar, info panel (visuals.cpp).
namespace visuals {
void load();       // settings.ini: vis_*
int buildMenu();
void tick(double now);
void draw();
void reset();      // Turn Everything Off / Unload: every visual off, Hide From Capture off
void dumpMinimap();  // lab mmdump: what Game Minimap Blips sees (every police ped, and the counts) to ViceHook.log
}  // namespace visuals
