// Riptide - Hulk Mode: turn into Kyle's monster (the story's cs_kyle_monster) and back. 1.26.0: his moves are Riptide Motion's
// own (hulkfight.cpp, rhulk.h), the same as in the Riptide Motion desktop app, and he is the powerhouse of the ground:
//   X heavy hits at random, A super jump, Y rag doll, B skull crush, d-pad down ground pound (in the air: slam down),
//   right grab & hurl (a person or a car), left thunderclap, up roar.
//
//  * Turning into him is the Peds page's model changer (game::setPlayerModel): control moves into a cs_kyle_monster
//    ped, your story character is kept hidden next to you, and Back to Normal brings it back.
//  * While you're him Superhuman is off (superhuman.cpp asks active()): nothing in its settings changes, so whatever was
//    on is on again as you turn back.
//  * He never wears a hat: whatever of his clothes is a hat, cap or helmet comes off, now and whenever the game puts one on.
//  * This file: turning into him, the buttons, the hat, the menu. hulkfight.cpp: everything he does.
#include "hulkfight.h"
#include "kerosene.h"
#include "persist.h"
#include "sh_powers.h"
#include "superhuman.h"

namespace hulk {
namespace {
using namespace hulkfight;
// ---- settings (saved in options.ini) ---------------------------------------------------------------------------
struct Opts {
    bool anyone = false;        // the powers work as anyone, not only as the Hulk
    bool tough = true;          // the Hulk can't be hurt or knocked down
    bool transformWave = true;  // turning into him sends a shockwave out
    bool noHat = true;
    bool run = true;            // the stick pushed all the way runs: A is his jump
};
Opts g_o;

enum { aTransform = hulkfight::Count, aCount };
struct Bind { const char* label; const char* ini; int defKey, defPad; const char* desc; };
const Bind kBinds[aCount] = {
    {"Hit", "hit", 'X', VK_GAMEPAD_X, "Heavy hits, a different one each time. Tap, or hold it to keep going. Out of reach he charges. Left Click hits too."},
    {"Super Jump", "leap", VK_SPACE, VK_GAMEPAD_A, "High, and a long way forward: the way you push, or the way he faces."},
    {"Rag Doll", "ragdoll", 'Y', VK_GAMEPAD_Y, "Somebody by the ankle, over his head and into the ground: one side, the other, and once more with both hands. With nobody near, Y still gets into a car."},
    {"Skull Crush", "crush", 'B', VK_GAMEPAD_B, "Somebody's head between his hands, up off the ground, and shut."},
    {"Ground Pound / Slam", "pound", 'Z', VK_GAMEPAD_DPAD_DOWN, "Both fists into the ground: everybody and everything near is thrown. In the air: straight down, and a bigger one."},
    {"Grab & Hurl", "hurl", 'T', VK_GAMEPAD_DPAD_RIGHT, "The person or car in front of him, up over his head, and away."},
    {"Thunderclap", "clap", 'G', VK_GAMEPAD_DPAD_LEFT, "A clap that blows away everybody and everything in front of him."},
    {"Roar", "roar", 'U', VK_GAMEPAD_DPAD_UP, "Knocks back everybody and every car near him, and whoever else hears it runs."},
    {"Turn Into Hulk / Back", "transform", 0, 0, "Turns you into the Hulk, or back to your character."},
};
int g_key[aCount], g_pad[aCount];
bool g_was[aCount];
const bool g_defaultsSet = [] {
    for (int a = 0; a < aCount; ++a) g_key[a] = kBinds[a].defKey, g_pad[a] = kBinds[a].defPad;
    return true;
}();

// ---- state -----------------------------------------------------------------------------------------------------
uint64_t g_kyleKey = 0;
bool g_lastHulk = false;
bool g_on = false;         // his powers are on: worked out once a frame, as the whole menu asks (active())
util::Pad g_padNow{};      // the controller as this frame found it
bool g_padThere = false;
uint32_t g_hide = 0;       // the controller buttons that are his now
float g_stand = 1.7f;      // how high the game keeps him over the ground, standing (Kyle's body about 1.7 m, a person's 1.0)
std::string g_hat = "-";   // for the lab

uint64_t kyleKey() {
    if (!g_kyleKey) g_kyleKey = util::modelKey("cs_kyle_monster");
    return g_kyleKey;
}
bool isHulk() { return game::exists(game::me()) && game::modelOf(game::me()) == kyleKey(); }
bool powersOn() { return isHulk() || g_o.anyone; }

// ---- buttons ----------------------------------------------------------------------------------------------------
bool isPad(int vk) { return vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT; }
uint32_t bitOf(int vk) {
    static const struct { int vk; uint32_t bit; } kPad[] = {{VK_GAMEPAD_A, 0x1000}, {VK_GAMEPAD_B, 0x2000}, {VK_GAMEPAD_X, 0x4000}, {VK_GAMEPAD_Y, 0x8000}, {VK_GAMEPAD_LEFT_SHOULDER, 0x0100},
        {VK_GAMEPAD_RIGHT_SHOULDER, 0x0200}, {VK_GAMEPAD_DPAD_UP, 0x0001}, {VK_GAMEPAD_DPAD_DOWN, 0x0002}, {VK_GAMEPAD_DPAD_LEFT, 0x0004}, {VK_GAMEPAD_DPAD_RIGHT, 0x0008},
        {VK_GAMEPAD_MENU, 0x0010}, {VK_GAMEPAD_VIEW, 0x0020}, {VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON, 0x0040}, {VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON, 0x0080}};
    for (const auto& p : kPad) if (p.vk == vk) return p.bit;
    return 0;
}
bool padHeld(int vk) {
    if (!vk) return false;
    const util::Pad& p = g_padNow;
    if (!g_padThere) return false;
    if (vk == VK_GAMEPAD_LEFT_TRIGGER) return p.leftTrigger > 80;
    if (vk == VK_GAMEPAD_RIGHT_TRIGGER) return p.rightTrigger > 80;
    const uint32_t bit = bitOf(vk);
    if ((bit & 0xF) && (p.buttons & 0x0200)) return false;  // RB + d-pad is the menu's and the guards' shortcut
    return (p.buttons & bit) != 0;
}
bool held(int a) { return (g_key[a] && builder::keyHeld(g_key[a])) || padHeld(g_pad[a]) || (a == Hit && builder::keyHeld(VK_LBUTTON)); }

// ---- the hat ----------------------------------------------------------------------------------------------------
void hatOff(const Ped& me, double now) {
    static Ped who;
    static double next = 0;
    static int tries = 0, logs = 0;
    if (!(who == me)) who = me, next = 0, tries = 0;
    if (!g_o.noHat || now < next) return;
    next = now + (tries < 8 ? .25 : 2);  // at once as he appears, then now and then: the game may dress him again
    ++tries;
    static const std::vector<uint32_t> kHats = [] {
        std::vector<uint32_t> v;
        for (const char* n : {"hats", "helmets"}) for (const char* pre : {"", "alt", "proxy"}) v.push_back(util::joaat((std::string(pre) + n).c_str()));
        return v;
    }();
    std::vector<metaped::Worn> on;
    std::string why;
    if (!metaped::worn(me, &on, &why)) {
        g_hat = "can't read what he wears: " + why;
        if (tries <= 3) metaped::remove(me, kHats);  // unseen, but off all the same
        if (logs < 3) ++logs, util::log("hulk: hat: %s", g_hat.c_str());
        return;
    }
    int n = 0;
    for (const metaped::Worn& w : on) {
        if (std::find(kHats.begin(), kHats.end(), w.cat) == kHats.end()) continue;
        ++n;
        std::string no;
        const bool ok = tries % 2 ? metaped::remove(me, {w.cat}, &no) : metaped::removeItem(me, w.item, &no);
        if (logs < 12) ++logs, util::log("hulk: hat off: item %08X (%08X)%s%s", w.item, w.cat, ok ? "" : ", refused: ", no.c_str());
    }
    g_hat = n ? "took one off" : "none on";
    if (tries == 1 && !n) util::log("hulk: no hat on him (%zu pieces)", on.size());
}

std::string text(int a) {
    const int k = ui::usingPad() && g_pad[a] ? g_pad[a] : g_key[a] ? g_key[a] : g_pad[a];
    return k ? builder::keyText(k) : std::string("none");
}
std::string both(int a) {
    if (!g_key[a] || !g_pad[a]) return g_key[a] ? builder::keyText(g_key[a]) : g_pad[a] ? builder::keyText(g_pad[a]) : std::string("none");
    return builder::keyText(g_key[a]) + " / " + builder::keyText(g_pad[a]);
}

// The model swaps themselves (on a job's thread: loading the model waits).
void becomeNow() {
    const uint64_t k = kyleKey();
    if (!game::modelValid(k) || !game::setPlayerModel(k)) {
        util::notify("Couldn't turn into the Hulk (the model didn't load)");
        return;
    }
    util::notify("HULK MODE: %s hits, %s super jump, %s rag doll, %s skull crush. The rest is in Hulk Mode's menu",
                 text(Hit).c_str(), text(Jump).c_str(), text(RagDoll).c_str(), text(Crush).c_str());
}
void normalNow() {
    if (game::restoreOriginal()) util::notify("Back to normal");
}

void turnInto(bool hulk) {
    if (jobs::busy()) { util::notify("Busy: %s", jobs::current()); return; }
    if (hulk) {
        if (isHulk()) return;
        if (game::vehicle().valid()) { util::notify("Get out of the vehicle first"); return; }
        jobs::post("Turning into the Hulk", becomeNow);
    } else {
        if (!game::transformed()) return;
        jobs::post("Back to normal", normalNow);
    }
}

// ---- Controls pages -------------------------------------------------------------------------------------------
int g_waiting = -1;
void bindRows(ui::Menu& m, bool pad) {
    for (int a = 0; a < aCount; ++a) {
        const int slot = a + (pad ? 100 : 0);
        m.action(kBinds[a].label, std::string(kBinds[a].desc) + (pad ? " Press this, then the controller button you want (Esc cancels)."
                                                                       : " Press this, then the key or mouse button you want (Esc cancels)."),
                 [a, pad, slot] {
                     g_waiting = slot;
                     ui::refresh();
                     ui::captureRawKey([a, pad](int vk) {
                         g_waiting = -1;
                         if (!vk) return ui::refresh();
                         if (isPad(vk) != pad) {
                             util::notify(pad ? "That's a keyboard key: press a controller button" : "That's a controller button: use the Controller page");
                             return ui::refresh();
                         }
                         int* slots = pad ? g_pad : g_key;
                         for (int j = 0; j < aCount; ++j)
                             if (j != a && slots[j] == vk) {
                                 slots[j] = 0;
                                 util::notify("%s was on %s: it has no %s now", builder::keyText(vk).c_str(), kBinds[j].label, pad ? "button" : "key");
                             }
                         slots[a] = vk;
                         g_was[a] = true;  // the key that set it does nothing yet
                         util::notify("Hulk %s: %s", kBinds[a].label, builder::keyText(vk).c_str());
                         ui::refresh();
                     });
                 })
            .val([a, pad, slot] {
                if (g_waiting == slot && ui::capturingKey()) return std::string(pad ? "Press a button..." : "Press a key...");
                const int k = pad ? g_pad[a] : g_key[a];
                return k ? builder::keyText(k) : std::string("none");
            });
    }
    m.action(pad ? "Reset Controller Buttons" : "Reset Keys", "Every one back to its default.", [pad] {
        for (int a = 0; a < aCount; ++a) (pad ? g_pad : g_key)[a] = pad ? kBinds[a].defPad : kBinds[a].defKey;
        util::notify(pad ? "Hulk controller buttons reset" : "Hulk keys reset");
        ui::refresh();
    });
}

const persist::Reg kPrefs([] {
    hulkfight::Options& f = hulkfight::options();
    persist::addBool("hulk_anyone", &g_o.anyone);
    persist::addBool("hulk_tough", &g_o.tough);
    persist::addBool("hulk_transform_wave", &g_o.transformWave);
    persist::addBool("hulk_no_hat", &g_o.noHat);
    persist::addBool("hulk_run", &g_o.run);
    static std::string names[aCount * 3];  // persist keeps the pointers
    for (int a = 0; a < aCount; ++a) {
        names[a * 3] = std::string("hulk2_key_") + kBinds[a].ini, names[a * 3 + 1] = std::string("hulk2_pad_") + kBinds[a].ini;
        persist::addInt(names[a * 3].c_str(), &g_key[a], 0, 255);
        persist::addInt(names[a * 3 + 1].c_str(), &g_pad[a], 0, 255);
        if (a == aTransform) continue;
        names[a * 3 + 2] = std::string("hulk2_") + kBinds[a].ini;
        persist::addBool(names[a * 3 + 2].c_str(), &f.on[a]);
    }
    persist::addBool("hulk2_cars", &f.cars);
    persist::addBool("hulk2_charge", &f.ram);
    persist::addBool("hulk2_heads", &f.heads);
    persist::addBool("hulk2_kills", &f.kills);
    persist::addBool("hulk2_dents", &f.dents);
    persist::addBool("hulk2_blood", &f.blood);
    persist::addBool("hulk2_shake", &f.shake);
    persist::addBool("hulk2_landing", &f.landing);
    persist::addBool("hulk2_cracks", &f.cracks);
    persist::addInt("hulk2_force", &f.force, 25, 400);
    persist::addInt("hulk2_jump", &f.jump, 25, 300);
    persist::addInt("hulk2_slam", &f.slam, 20, 90);
    persist::addInt("hulk2_radius", &f.radius, 50, 400);
});
}  // namespace

bool active() { return g_on; }
uint32_t hiddenButtons() { return g_hide; }

void tick(double now, float dt) {
    g_hide = 0;
    const Ped me = game::me();
    if (!game::exists(me)) return (void)(g_on = false);
    const bool hulk = game::modelOf(me) == kyleKey(), on = hulk || g_o.anyone;
    g_on = on;
    static bool seen = false, wasOn = false;  // the first look after loading isn't a change (a hot reload finds you the Hulk)
    if (!seen) seen = true, g_lastHulk = hulk;
    if (hulk != g_lastHulk) {
        g_lastHulk = hulk;
        g_stand = hulk ? 1.7f : 1.f;  // (he appears a little over the ground)
        util::log("hulk: %s", hulk ? "turned into the Hulk: Superhuman is off until you turn back" : "back to normal: Superhuman is as it was");
        if (hulk && g_o.transformWave) {
            superhuman::guardFor(1.5);
            hulkfight::wave(me, "Transformed", 9, 1.4f, false, false);
        }
    }
    if (hulk) {
        // A model swap after the phone opens can leave movement locked.
        // Keep Phone Guard for scripted calls, and leave story peds alone.
        PAD::DISABLE_CONTROL_ACTION(0, util::joaat("INPUT_PHONE"), TRUE);
        hatOff(me, now);
    }
    const bool typing = ui::textInputActive() || ui::capturingKey() || ui::isOpen() || builder::active();
    // While he isn't there only the button that turns you into him is looked at, if it has one: nothing else runs.
    hulkfight::In in;
    bool edge[aCount] = {};
    if (!on) for (bool& w : g_was) w = true;  // a button held as he appears has to be let go first
    if (!on && !g_key[aTransform] && !g_pad[aTransform]) {
        if (wasOn) hulkfight::reset(), restricted::ownInputs(false, false), features::holdJump(false);
        wasOn = false;
        return;
    }
    g_padThere = util::padState(&g_padNow);
    static bool transformWas = true;
    g_was[aTransform] = transformWas;
    for (int a = on ? 0 : int(aTransform); a < aCount; ++a) {
        const bool down = held(a);
        edge[a] = down && !g_was[a] && !typing;
        g_was[a] = down || typing;  // held as the menu closes: let go first
    }
    transformWas = g_was[aTransform];
    if (edge[aTransform]) turnInto(!hulk);
    if (!on) {
        if (wasOn) hulkfight::reset(), restricted::ownInputs(false, false), features::holdJump(false);
        wasOn = false;
        return;
    }
    wasOn = true;
    features::holdJump(true);
    if (g_o.tough) superhuman::guardFor(.5);

    // His body's height over the ground, learnt while he stands still.
    if (!hulkfight::busy() && !hulkfight::airborne() && PED::IS_PED_ON_FOOT(me) && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_FALLING(me) && !PED::IS_PED_JUMPING(me) && !PED::IS_PED_RAGDOLL(me) &&
        ENTITY::GET_ENTITY_SPEED(me) < 3.f) {
        const float a = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        if (a > .5f && a < 2.2f) g_stand += (a - g_stand) * .2f;
    }

    const bool mine = hulkfight::busy() || hulkfight::airborne() || hulkfight::can(me);
    restricted::ownInputs(mine, mine);
    in.blocked = typing;
    if (mine) {
        // The game's own punches, jump and holster stay out of it, with the menu open too.
        for (const char* c : {"INPUT_ATTACK", "INPUT_ATTACK2", "INPUT_MELEE_ATTACK", "INPUT_MELEE_ATTACK_LIGHT", "INPUT_MELEE_ATTACK_HEAVY", "INPUT_MELEE_GRAPPLE", "INPUT_MELEE_GRAPPLE_ATTACK",
                              "INPUT_MELEE_COUNTER", "INPUT_MELEE_BLOCK", "INPUT_JUMP", "INPUT_DIVE", "INPUT_TOGGLE_HOLSTER"})
            PAD::DISABLE_CONTROL_ACTION(0, util::joaat(c), TRUE);
        if (!typing) {
            const hulkfight::Options& f = hulkfight::options();
            g_hide = bitOf(VK_GAMEPAD_X);  // the game's jump, and its punch next to somebody (Space and X on a keyboard too)
            if (ui::usingPad()) for (int a = 0; a < hulkfight::Count; ++a) {
                // With nobody to take hold of, those two stay the game's (Y gets into a car).
                if (f.on[a] && ((a != RagDoll && a != Crush) || hulkfight::busy() || hulkfight::personNear(me))) g_hide |= bitOf(g_pad[a]);
            }
            for (int a = 0; a < hulkfight::Count; ++a) in.pressed[a] = edge[a];
            in.held = held(Hit);
            const auto k = [](int vk) { return float(ui::keyDown(vk) || (GetAsyncKeyState(vk) & 0x8000)); };
            const util::Pad p = g_padThere ? g_padNow : util::Pad{};
            const float sx = p.lx / 32767.f, sy = p.ly / 32767.f, l = std::hypot(sx, sy);
            in.x = k('D') - k('A') + (l > .25f ? sx : 0), in.y = k('W') - k('S') + (l > .25f ? sy : 0);
            // A is his jump, so on a controller the stick alone makes him run.
            if (g_o.run && ui::usingPad() && l > .92f && !hulkfight::busy()) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, util::joaat("INPUT_SPRINT"), 1.f);
        }
    }
    // D-pad Up normally opens the phone, even when Roar is rebound.
    if (hulk && !typing) g_hide |= bitOf(VK_GAMEPAD_DPAD_UP);
    hulkfight::tick(me, now, dt, g_stand, in);
}

void draw() {}

void reset() {
    hulkfight::reset();
    restricted::ownInputs(false, false);
    features::holdJump(false);
}

void labState() {
    util::log("lab: hulk: hulk %d powers %d stand %.2f hat: %s, kyle key %016llX me %016llX, hidden %04X", isHulk(), powersOn(), g_stand, g_hat.c_str(), (unsigned long long)kyleKey(),
              (unsigned long long)game::modelOf(game::me()), g_hide);
    hulkfight::labState();
}
void labAct(const std::string& a) {
    // the lab runs as a job itself, so these swap right here instead of queueing behind it
    if (a == "become") { if (!isHulk()) becomeNow(); return; }
    if (a == "normal") { if (game::transformed()) normalNow(); return; }
    if (a == "transform") return turnInto(!isHulk());
    hulkfight::labMove(a);
}

int buildMenu() {
    const int id = ui::create("Hulk Mode", "hulk");
    const int powersM = ui::create("Hulk Powers", "hulk_powers");
    const int numsM = ui::create("Hulk Strength", "hulk_numbers");
    const int keysM = ui::create("Hulk Keys", "hulk_keys");
    const int padM = ui::create("Hulk Controller", "hulk_pad");
    hulkfight::Options& f = hulkfight::options();
    ui::Menu& m = ui::get(id);
    m.action("Turn Into Hulk", "Become Kyle's monster. While you're him Superhuman is off, and it comes back as it was when you turn back.", [] { turnInto(true); })
        .val([] { return isHulk() ? std::string("you are") : std::string(); })
        .action("Back to Normal", "Turn back into your own character, where you stand.", [] { turnInto(false); });
    m.info("Status", "His moves need free hands and both feet on the ground.", [] {
        if (hulkfight::broken()) return std::string("not on this game version");
        if (!powersOn()) return std::string("you're yourself");
        return std::string(hulkfight::busy() || hulkfight::airborne() || hulkfight::can(game::me()) ? "on" : "waiting: on foot, with nothing in your hands");
    });
    for (int a = 0; a < hulkfight::Count; ++a) m.info(kBinds[a].label, kBinds[a].desc, [a] { return both(a); });
    m.info("Last", "The last thing the Hulk did.", [] { return hulkfight::last().empty() ? std::string("-") : hulkfight::last(); })
        .link("Powers", powersM, "Switch each power on or off.")
        .link("Strength & Sizes", numsM, "How hard he hits, how far things reach, how high he jumps.")
        .link("Keys", keysM, "Change the keyboard keys.")
        .link("Controller", padM, "Change the controller buttons.")
        .action("Restore Defaults", "Every Hulk setting and key back to how it first played.", [] {
            g_o = Opts{}, hulkfight::options() = hulkfight::Options{};
            for (int a = 0; a < aCount; ++a) g_key[a] = kBinds[a].defKey, g_pad[a] = kBinds[a].defPad;
            ui::refresh();
            util::notify("Hulk Mode settings restored");
        });
    ui::Menu& p = ui::get(powersM);
    for (int a = 0; a < hulkfight::Count; ++a) p.toggle(kBinds[a].label, &f.on[a], kBinds[a].desc);
    p.toggle("Charge", &f.ram, "A hit on somebody out of reach is a charge, shoulder first.")
        .toggle("Cars Too", &f.cars, "He hits, throws and hurls vehicles as well as people.")
        .toggle("Finishers Take The Head Off", &f.heads, "Rag Doll and Skull Crush end that way.")
        .toggle("Hits Kill", &f.kills, "Whoever he hits doesn't get up again. Off: they are only hurt.")
        .toggle("Landings Throw Everything", &f.landing, "Coming down from a super jump throws everything round him.")
        .toggle("Broken Ground", &f.cracks, "Pounds, landings and walls leave cracks.")
        .toggle("Car Dents", &f.dents, "Vehicles dent where he hits them.")
        .toggle("Blood", &f.blood, "His hits leave blood.")
        .toggle("Camera Shake", &f.shake, "Hits, pounds and landings shake the camera.")
        .toggle("Never A Hat", &g_o.noHat, "Kyle's cap comes off, and stays off.")
        .toggle("Run With The Stick", &g_o.run, "On a controller, pushing the stick all the way runs: A is his super jump.")
        .toggle("Can't Be Hurt", &g_o.tough, "Nothing hurts the Hulk or knocks him down.")
        .toggle("Shockwave When You Turn", &g_o.transformWave, "Turning into the Hulk throws everyone near you.")
        .toggle("Powers For Any Character", &g_o.anyone, "The Hulk powers work as anyone, not only as the Hulk. Superhuman is off while this is on.");
    ui::get(numsM)
        .integer("Force", &f.force, 25, 400, 25, "%d%%", "How hard everything he does throws people and cars.")
        .integer("Super Jump Power", &f.jump, 25, 300, 25, "%d%%", "How high and how far he jumps. 100% is about 27 m up and 140 m on.")
        .integer("Slam Speed", &f.slam, 20, 90, 5, "%d m/s", "How fast he comes down when he slams from the air.")
        .integer("Shockwave Reach", &f.radius, 50, 400, 25, "%d%%", "How far pounds, claps, roars and landings reach. 100% is 9 m, 16 m for the roar and 32 m for the clap.");
    bindRows(ui::get(keysM), false);
    bindRows(ui::get(padM), true);
    return id;
}

// lab: grab this one (a car or a person)
void labHold(const Entity&) { hulkfight::labMove("hurl"); }

}  // namespace hulk
