// Riptide - Superhuman: the owner's Superhuman mod (strength, jump, invincibility, fast running and every finer
// setting), now a page of the menu instead of four pause-menu mods. The powers themselves are sh_powers.cpp, the
// mod's own code. Settings live in Riptide\superhuman.ini and are saved on every change.
//
// Invincibility is the same switch as Player > God Mode (player::state().god), so the two can't disagree.
#include "kerosene.h"
#include "planeride.h"
#include "sh_powers.h"
#include "superhuman.h"

namespace superhuman {
namespace {
#ifdef SUPERHUMAN_MOD  // no Player page there
#define IN_RIPTIDE(text)
#else
#define IN_RIPTIDE(text) text
#endif
mods::State g_s;
bool g_loaded = false;
// The one switch for all of it (Dev-gu, 2026-12-25). g_all: what the menu shows. g_kept: which powers were on as it was switched
// off, so they come back as you had them; the first time it switches every one of them on.
bool g_all = false;
int g_kept = 0;

struct Power {
    mods::Feature f;
    const char* key;
    const char* levelKey;  // nullptr: plain on/off
    const char* name;
    const char* levelName;
    const char* help;
    const char* levels[3];
};
const Power kPowers[] = {
    {mods::kStrength, "strength", "strength_level", "Super Strength", "Strength Power",
     "Punches and kicks send people and cars flying: cars dent where you hit them.",
     {"Strong", "Super", "Hulk"}},
    {mods::kJump, "jump", "jump_level", "Super Jump", "Jump Height",
     "Jump much higher and farther. You can't get hurt or knocked over until you land.", {"High", "Higher", "Sky"}},
    {mods::kInvincible, "invincible", nullptr, "Invincibility", nullptr,
     "Nothing can hurt or kill you, and your health stays full." IN_RIPTIDE(" The same switch as Player > God Mode."), {}},
    {mods::kFastRun, "fastrun", "fastrun_level", "Fast Running", "Running Speed",
     "Walk, run and sprint faster on foot." IN_RIPTIDE(" While it's on, Player > Run Speed waits."), {"1.5x", "2x", "3x"}},
};

struct Flag {
    const char* key;
    const char* label;
    bool features::Options::*field;
    int page;
    const char* help;
};
enum Page { kThrowing = 0, kFighting, kBody, kPageCount };
const Flag kFlags[] = {
    {"throw_people", "Throw People", &features::Options::throwPeople, kThrowing, "A Super Strength hit sends people flying."},
    {"throw_cars", "Throw Cars", &features::Options::throwCars, kThrowing, "A Super Strength hit sends cars flying."},
    {"throw_objects", "Throw Objects", &features::Options::throwObjects, kThrowing, "Bins, cones, signs and the rest fly too."},
    {"push_cars", "Push Parked Cars", &features::Options::pushCars, kThrowing, "Walking into a parked car pushes it away."},
    {"dents", "Car Dents", &features::Options::dents, kThrowing, "A punched car dents where you hit it."},
    {"blood", "Blood", &features::Options::blood, kFighting, "Hits leave blood."},
    {"head_bursts", "Hulk Head Bursts", &features::Options::headBursts, kFighting, "At Hulk strength, every punch to the face bursts the person's head (it kills them)."},
    {"limb_bursts", "Hulk Limb Bursts", &features::Options::limbBursts, kFighting, "At Hulk strength, every other punch or kick bursts the arm or leg it hits, or the one closest to it (it kills them)."},
    {"punches_kill", "Punches Can Kill", &features::Options::punchesKill, kFighting, "No one-hit kills: every punch throws them, and about the third (the second to the head) kills. Off: never kills."},
    {"unbreakable_grab", "Unbreakable Grab", &features::Options::unbreakableGrab, kFighting,
     "The game's own grab (hold R or the right trigger): nobody pushes you off. Tap left click or X for a headlock, again to slam them. Hold it to choke them from behind. Works with Super Strength off: its punches use the same buttons."},
    {"heavy", "Heavy Body", &features::Options::heavy, kBody, "You weigh several times a normal person (Advanced > Body Weight)."},
    {"jump_no_damage", "Super Jump: No Landing Damage", &features::Options::jumpNoDamage, kBody,
     "Nothing hurts you from take-off to landing."},
    {"soft_landing", "Super Jump: Slow Fall", &features::Options::softLanding, kBody, "Floats you down slowly and eases you onto the ground. Off: you fall at normal speed and land with the game's own landing."},
    {"jump_on_feet", "Super Jump: Land On Your Feet", &features::Options::jumpLandOnFeet, kBody,
     "No tumbling and no damage from take-off to landing, even from Sky: you fall upright at full speed and land standing, ready to run (no curl-up on the ground)."},
    {"infinite_stamina", "Fast Running: Endless Stamina", &features::Options::infiniteStamina, kBody, "Sprint forever while Fast Running is on."},
};
struct Num {
    const char* key;
    const char* label;
    int min, max, step;
    int features::Options::*field;
    const char* fmt;
    const char* help;
};
const Num kNums[] = {
    {"weight", "Body Weight", 1, 10, 1, &features::Options::weight, "%dx", "How many people you weigh, with Heavy Body on."},
    {"ped_force", "People Throw Force", 25, 400, 25, &features::Options::pedForcePct, "%d%%", "How hard people fly."},
    {"car_force", "Object Throw Force", 25, 400, 25, &features::Options::carForcePct, "%d%%", "How hard cars and objects fly."},
    {"body_spin", "Body Spin", 0, 300, 25, &features::Options::spinPct, "%d%%", "How much a punched person turns in the air. Where your fist or foot meets them decides which way."},
    {"dent_size", "Dent Size", 25, 300, 25, &features::Options::dentPct, "%d%%", "How big a punched car's dent is."},
    {"hits_to_explode", "Car Hits to Explode", 0, 20, 1, &features::Options::hitsToExplode, "%d",
     "Punch the same car this many times (with no 30 s break) and it blows up. 0: never."},
    {"jump_power", "Super Jump Power", 50, 300, 10, &features::Options::jumpPct, "%d%%", "Scales every Jump Height."},
};

std::wstring path() { return util::dataDir() + L"superhuman.ini"; }

int levelFrom(const Power& p, const std::string& v, int def) {
    const std::string l = util::lower(util::trim(v));
    for (int i = 0; i < 3; ++i)
        if (p.levels[i] && l == util::lower(p.levels[i])) return i;
    if (!l.empty() && l.find_first_not_of("0123456789") == std::string::npos) return std::max(0, std::min(2, atoi(l.c_str())));
    return def;
}

void defaults() {
    g_s = mods::State{};
    // What Dev-gu played with (2026-12-06): Super Strength (Super) and Invincibility on, Higher jumps, 2x running.
    g_s.on[mods::kStrength] = true;
    g_s.level[mods::kStrength] = 1;
    g_s.level[mods::kJump] = 1;
    g_s.level[mods::kFastRun] = 1;
    features::options() = features::Options{};
}

enum Part { kPStrength = 1, kPJump = 2, kPRun = 4, kPGod = 8, kPFlight = 16, kPLasers = 32, kPEverything = 63 };
int partsOn() {
    return (g_s.on[mods::kStrength] ? kPStrength : 0) | (g_s.on[mods::kJump] ? kPJump : 0) | (g_s.on[mods::kFastRun] ? kPRun : 0) | (player::state().god ? kPGod : 0) |
           (*hero::flightOn() ? kPFlight : 0) | (*hero::lasersOn() ? kPLasers : 0);
}
void applyGod(bool want) {
    player::State before = player::state();
    player::state().god = want;
    if (before.god != want) player::applyOffs(before);
}
// Everything there is, with whatever belongs to it.
void everything() {
    g_s.level[mods::kStrength] = 2;  // heads and limbs only burst at Hulk strength
    features::Options& o = features::options();
    o.throwPeople = o.throwCars = o.throwObjects = o.pushCars = o.dents = o.blood = o.headBursts = o.limbBursts = true;
    planeride::on() = planeride::people() = planeride::moves() = planeride::ringOn() = true;
    flightfx::settings().boom = flightfx::settings().dust = flightfx::settings().cracks = flightfx::settings().rubble = true;
    strike::allMoves();
}
void setAll(bool on) {
    int want = 0;
    if (!on) { if (g_kept) g_kept = partsOn(); }  // before it was ever switched on by this, that brings everything
    else if ((g_kept & (kPStrength | kPFlight)) == (kPStrength | kPFlight)) want = g_kept;
    else g_kept = want = kPEverything, everything();
    g_s.on[mods::kStrength] = want & kPStrength, g_s.on[mods::kJump] = want & kPJump, g_s.on[mods::kFastRun] = want & kPRun;
    *hero::flightOn() = want & kPFlight, *hero::lasersOn() = want & kPLasers;
    applyGod(want & kPGod);
    g_all = on;
    save();
    util::log("superhuman: all in one %s (%d)", on ? "on" : "off", want);
    ui::refresh();
}
}  // namespace

void load() {
    defaults();
    bool god = true;
    util::Ini ini;
    if (ini.load(path())) {
        for (const Power& p : kPowers) {
            const bool on = ini.geti(p.key, p.f == mods::kInvincible ? 1 : g_s.on[p.f]) != 0;
            if (p.f == mods::kInvincible) god = on;
            else g_s.on[p.f] = on;
            if (p.levelKey) g_s.level[p.f] = levelFrom(p, ini.get(p.levelKey), g_s.level[p.f]);
        }
        g_kept = ini.geti("all_kept", 0);
        features::Options& o = features::options();
        for (const Flag& f : kFlags) o.*(f.field) = ini.geti(f.key, o.*(f.field)) != 0;
        for (const Num& n : kNums) o.*(n.field) = std::max(n.min, std::min(n.max, ini.geti(n.key, o.*(n.field))));
    }
    applyGod(god);
    g_loaded = true;
}

void save() {
    util::Ini ini;
    ini.load(path());
    for (const Power& p : kPowers) {
        ini.seti(p.key, p.f == mods::kInvincible ? player::state().god : g_s.on[p.f]);
        if (p.levelKey) ini.set(p.levelKey, p.levels[std::max(0, std::min(2, g_s.level[p.f]))]);
    }
    ini.seti("all_kept", g_kept);
    const features::Options& o = features::options();
    for (const Flag& f : kFlags) ini.seti(f.key, o.*(f.field));
    for (const Num& n : kNums) ini.seti(n.key, o.*(n.field));
    ini.save(path(), "# " IN_RIPTIDE("Riptide - ") "Superhuman (written by the menu; safe to edit while the game is closed)\n"
                     "# Powers: 1 on, 0 off. Levels: strength_level Strong/Super/Hulk, jump_level High/Higher/Sky,\n"
                     "# fastrun_level 1.5x/2x/3x." IN_RIPTIDE(" invincible is also Player > God Mode.") "\n");
}

void guardFor(double secs) { features::guardFor(uint64_t(secs * 1000.0)); }

void setStrength(bool on) { g_s.on[mods::kStrength] = on, save(); }
void flipStrength() { setStrength(!g_s.on[mods::kStrength]); }
bool strengthSaved() { return g_s.on[mods::kStrength]; }
// Hulk Mode (1.26.0): while you're the Hulk every power of Superhuman's is off. Only what they do stops: the switches and
// superhuman.ini stay as they are, so what was on is on again the moment you turn back.
bool strengthOn() { return g_loaded && g_s.on[mods::kStrength] && !hulk::active(); }
bool jumpOn() { return g_s.on[mods::kJump] && !hulk::active(); }
bool fastRunOn() { return g_s.on[mods::kFastRun] && !hulk::active(); }

void tick(double) {
    if (!g_loaded) return;
    g_all = g_s.on[mods::kStrength] && *hero::flightOn();
    mods::State s = g_s;
    if (hulk::active()) s.on[mods::kStrength] = s.on[mods::kJump] = s.on[mods::kFastRun] = false;
    s.on[mods::kInvincible] = player::state().god;
    features::tick(s, GetTickCount64());
}

void reset(bool persist) {
    for (bool& b : g_s.on) b = false;
    applyGod(false);
    tick(0);  // undo at once what the powers applied
    if (persist) save();
}

void allRow(ui::Menu& m) {
    m.toggle("Superhuman", &g_all, "The one switch for all of it: Super Strength and its fighting moves, flight and everything you do up there, Super Jump, Fast Running, Invincibility and the laser eyes. "
                                   "Below you can still switch each one off. Off and on again brings them back as you had them.", [] { setAll(g_all); }).markNew("1.25.0");
}

int buildMenu() {
    const int id = ui::create("Superhuman");
    const int pages[kPageCount] = {ui::create("Throwing & Cars"), ui::create("Fighting"),
                                   ui::create("Body, Jump & Run")};
    const int adv = ui::create("Advanced");
    auto persist = [] { save(); };
    ui::Menu& m = ui::get(id);
    m.info("Status", "While you're the Hulk every Superhuman power waits, and comes back as you turn back.", [] { return std::string(hulk::active() ? "off: you're the Hulk" : "on"); });
    for (const Power& p : kPowers) {
        if (p.f == mods::kInvincible) {
            m.toggle(p.name, &player::state().god, p.help, [] {
                player::State before = player::state();
                before.god = !before.god;
                player::applyOffs(before);
                save();
            });
            continue;
        }
        m.toggle(p.name, &g_s.on[p.f], p.help, persist);
        std::vector<std::string> lv;
        for (const char* l : p.levels) lv.push_back(l);
        m.list(p.levelName, &g_s.level[p.f], lv, std::string("How strong ") + p.name + " is. Takes effect at once.", persist);
    }
    m.link("Throwing & Cars", pages[kThrowing], "What Super Strength throws, pushes and dents.")
        .link("Fighting", pages[kFighting], "Blood, killing punches, head and limb bursts, and a grab nobody breaks.")
        .link("Body, Jump & Run", pages[kBody], "Heavy body, jump safety, endless stamina.")
        .link("Advanced", adv, "Body weight, throw forces, dent size, and jump power.")
        .action("Restore Defaults", "Every Superhuman setting back to how the mod first played (Super Strength and Invincibility on).", [] {
            defaults();
            applyGod(true);
            save();
            ui::refresh();
            util::notify("Superhuman settings restored");
        })
        .action("All Powers Off", "Switches every power off, flight and laser eyes too. Your finer settings are kept.", [] {
            setAll(false);
            util::notify("Superhuman powers off");
        });
    for (const Flag& f : kFlags) ui::get(pages[f.page]).toggle(f.label, &(features::options().*(f.field)), f.help, persist);
    for (const Num& n : kNums)
        ui::get(adv).integer(n.label, &(features::options().*(n.field)), n.min, n.max, n.step, n.fmt, n.help, persist);
    return id;
}

}  // namespace superhuman
