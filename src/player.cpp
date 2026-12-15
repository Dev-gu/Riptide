// Riptide - Player (money moved to Money & Bank, money.cpp).
//
// Every option here uses the natives and the re-apply rhythm ViceMenu ships with (tried in game on
// 2026-11-30): the game's own scripts set these states back, so toggles are re-applied every 500 ms
// (move rate every frame) and switching one off applies the "off" value once.
#include "kerosene.h"
#include "persist.h"
#include "superhuman.h"

namespace player {
namespace {
State S;
double g_nextSlow = 0;
int g_savedMaxWanted = -1;

// ---- Criminal Profile ----
// GTA VI keeps each lead's Criminal Profile as a "temper": a value (lower is worse) the game turns into a level, plus
// a condition (1-2 cracked, 3 Irredeemable). Level 7 is Professional (5 Hardened, 4 Violent, 2 Psycho). Natives and
// bands from WorldSmith Trainer VI's research (see CREDITS); a value of 4 sits in the Professional band.
constexpr uint64_t kGetTemperValue = 0xDBC5FD94E329B1B7ull, kSetTemperValue = 0x4FA3A918D3A62600ull;
constexpr uint64_t kGetTemperLevel = 0x6FD083FFCF8D1155ull;
constexpr uint64_t kGetTemperCond = 0x8E7E5529D775CC9Full, kSetTemperCond = 0xB99BA0E3611EFFBBull;
constexpr uint32_t kLeads[2] = {0x257E5BACu, 0x2FE5AF54u};  // Jason, Lucia
constexpr int kProfessional = 7;
struct TemperOrig { bool saved = false; float value = 0; int cond = 0; };
TemperOrig g_temperOrig[2];
bool g_profHeld = false;
int g_profLogs = 0;

int temperLevel(uint32_t who) { return vh::invoke<int>(kGetTemperLevel, Any(who)); }
int temperCond(uint32_t who) { return vh::invoke<int>(kGetTemperCond, Any(who)); }
float temperValue(uint32_t who) { return vh::invoke<float>(kGetTemperValue, Any(who)); }

// Holds both leads at Professional: clears a cracked or Irredeemable condition, then nudges the value into the
// Professional band if the level isn't 7. The first time, what the game had is kept to give back when it goes off.
void holdProfessional() {
    for (int c = 0; c < 2; ++c) {
        const uint32_t who = kLeads[c];
        int lv = temperLevel(who), cond = temperCond(who);
        if (lv == kProfessional && cond == 0) continue;
        const int wasLv = lv;
        if (!g_temperOrig[c].saved) g_temperOrig[c] = {true, temperValue(who), cond};
        if (cond != 0) vh::invoke<void>(kSetTemperCond, Any(who), 0);
        float v = 4.f;
        for (int i = 0; i < 20 && (lv = temperLevel(who)) != kProfessional; ++i, v += 10.f)
            vh::invoke<void>(kSetTemperValue, Any(who), v);
        if (g_profLogs < 6) {
            ++g_profLogs;
            util::log("player: %s's Criminal Profile held at Professional (was level %d, condition %d; now level %d, value %.0f)",
                      c ? "Lucia" : "Jason", wasLv, cond, temperLevel(who), temperValue(who));
        }
    }
    g_profHeld = true;
}

// Gives back what the game had before Keep Professional went on.
void releaseProfessional() {
    for (int c = 0; c < 2; ++c) {
        if (!g_temperOrig[c].saved) continue;
        vh::invoke<void>(kSetTemperValue, Any(kLeads[c]), g_temperOrig[c].value);
        vh::invoke<void>(kSetTemperCond, Any(kLeads[c]), g_temperOrig[c].cond);
        g_temperOrig[c].saved = false;
    }
    g_profHeld = false;
    util::log("player: Criminal Profile back to the game's own");
}

const char* temperName(int lv, int cond) {
    if (cond == 3) return "Irredeemable";
    if (cond) return "Psycho (cracked)";
    switch (lv) { case 7: return "Professional"; case 5: return "Hardened"; case 4: return "Violent"; case 2: return "Psycho"; }
    return "unknown";
}

void heal() {
    Ped p = game::me();
    ENTITY::SET_ENTITY_HEALTH(p, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), Entity{}, FALSE, FALSE);
    for (int i = 0; i < 6; ++i) {  // the six per-ped vitals {current, max}
        float mx = PED::VI_GET_PED_VITAL_MAX(p, i);
        if (mx > 0) PED::VI_SET_PED_VITAL(p, mx, i);
    }
}

void setWanted(int level) {
    Ped p = game::me();
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    if (level > 0) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(p, level);  // only raises, hence the clear first
}

void neverWantedChanged() {
    Ped p = game::me();
    if (S.neverWanted) {
        g_savedMaxWanted = PLAYER::GET_MAX_WANTED_LEVEL();
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    } else {
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
        PLAYER::SET_MAX_WANTED_LEVEL(g_savedMaxWanted > 0 ? g_savedMaxWanted : 5);
    }
}
}  // namespace

// Run Speed. Why the old slider did nothing: SET_PED_MOVE_RATE_OVERRIDE drops any value above 1.15 (its handler
// at game+0x4BE35C0 returns early when rate > 1.15f), and Kerosene sent 1.1-3.0. In GTA VI the player's on-foot
// speed comes from the animation (root motion): SET_ENTITY_VELOCITY is overwritten the next frame and warping the
// ped every frame stops it dead. What does move a sprinting player is a small relative forward force of type 1
// (measured in game 2026-12-02: sprint peak 7.0 m/s -> 7.5 m/s at 0.6, 7.8 m/s at 1.0; a type-0 push of 3.0 flung
// the player 230 m, so pushes are kept small and stop in the air or above the target speed).
// So: the move rate goes to min(mult, 1.15) and a proportional push holds about mult x the normal speed, up to
// what the engine allows (roughly +15-20%).
void runBoost(const Ped& p, float mult) {
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::min(mult, 1.15f));
    if (mult <= 1.001f) return;
    if (!PED::IS_PED_ON_FOOT(p) || ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_SWIMMING(p) ||
        PED::IS_PED_CLIMBING(p) || PED::IS_PED_FALLING(p))
        return;
    const float base = TASK::IS_PED_SPRINTING(p) ? 7.0f : TASK::IS_PED_RUNNING(p) ? 4.5f : TASK::IS_PED_WALKING(p) ? 1.6f : 0.f;
    if (base <= 0.f) return;
    const float hs = ENTITY::GET_ENTITY_SPEED(p);
    const float target = base * mult;
    if (hs < 0.8f || hs > target + 0.5f || hs > 12.f) return;
    const float f = std::max(0.f, std::min(1.5f, 0.6f * (target - hs) + 0.3f));
    ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, game::vec(0.f, f, 0.f), game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
}

// The story wallet is inventory item 7C407083 in slot F8248DC6 of your story character; the record's quantity (+0x30) is the
// cash on the HUD (2480 -> 2447 when 33 was spent, 2026-12). This read is for the display; wallet.cpp changes it (research\cash\NOTES.md).
bool walletRecord(uint64_t guid[2], uint32_t* qty) {
    constexpr uint32_t kWalletItem = 0x7C407083u, kWalletSlot = 0xF8248DC6u;
    const int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, game::basePed());  // _INVENTORY_GET_INVENTORY_ID_FROM_PED
    if (inv == -1) return false;
    alignas(16) uint64_t zero[8] = {}, g[8] = {}, d[16] = {};
    if (!vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, zero, kWalletItem, kWalletSlot, g)) return false;  // INVENTORY_GET_GUID_FROM_ITEMID
    if (!vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, g, d, FALSE)) return false;                        // INVENTORY_GET_INVENTORY_ITEM
    guid[0] = g[0];
    guid[1] = g[1];
    memcpy(qty, reinterpret_cast<const uint8_t*>(d) + 0x30, 4);
    return true;
}

State& state() { return S; }

void applyOffs(const State& b) {
    Ped p = game::me();
    if (!p.valid()) return;
    if (b.god && !S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
    if (b.invisible && !S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    if (b.freeze && !S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
    if (b.policeIgnore && !S.policeIgnore) PLAYER::SET_POLICE_IGNORE_PLAYER(p, FALSE);
    if (b.everyoneIgnore && !S.everyoneIgnore) PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, FALSE);
    if (b.noRagdoll && !S.noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    if (b.neverWanted != S.neverWanted) neverWantedChanged();
    if (std::fabs(b.runSpeed - 1.f) > 0.001f && std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
    g_nextSlow = 0;  // apply the "on" side at once
}

void reset() {
    State before = S;
    S = State{};
    applyOffs(before);
}

int buildMenu() {
    int id = ui::create("Player", "player");
    // Each toggle remembers the state before the change so applyOffs() can undo exactly that.
    auto changed = [](bool State::*flag) {
        return [flag] { State b = S; b.*flag = !(S.*flag); applyOffs(b); };
    };
    ui::get(id)
        .toggle("God Mode", &S.god, "Invincible and immune to damage, health kept full. The same switch as Superhuman > Invincibility (saved).",
                [changed] { changed(&State::god)(); superhuman::save(); })
        .toggle("Invisible", &S.invisible, "Hides your character.", changed(&State::invisible))
        .toggle("Freeze Player", &S.freeze, "Locks your character in place.", changed(&State::freeze));
    firstperson::rows(ui::get(id));
    ui::get(id)
        .toggle("Police Ignore You", &S.policeIgnore, "Police won't react to you.", changed(&State::policeIgnore))
        .toggle("Everyone Ignores You", &S.everyoneIgnore, "No ped reacts to you.", changed(&State::everyoneIgnore))
        .toggle("Never Wanted", &S.neverWanted, "Keeps your wanted level at zero and the cap at 0 stars.", changed(&State::neverWanted))
        .action("Clear Wanted Level", "Clears your current wanted level.", [] {
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(game::me());
            util::notify("Wanted level cleared");
        })
        .integer("Wanted Level", &S.wanted, 0, 5, 1, "%d stars", "Pick a level, then use Set Wanted Level.")
        .action("Set Wanted Level", "Clears, then raises your wanted level to the value above.", [] {
            setWanted(S.wanted);
            util::notify("Wanted level %d", PLAYER::GET_PLAYER_WANTED_LEVEL(game::me()));
        });
    ui::get(id)
        .action("Heal & Restore Vitals", "Full health and all six vitals.", [] { heal(); util::notify("Healed"); })
        .toggle("Keep Professional Profile", &S.professional, "Jason's and Lucia's Criminal Profile stays at Professional "
                "whatever you do, checked twice a second (a cracked or Irredeemable profile is cleared too). Off: "
                "back to what the game had.", [] {
                    if (S.professional) holdProfessional();
                    else if (g_profHeld) releaseProfessional();
                    util::notify("Criminal Profile: Jason %s, Lucia %s", temperName(temperLevel(kLeads[0]), temperCond(kLeads[0])),
                                 temperName(temperLevel(kLeads[1]), temperCond(kLeads[1])));
                })
        .real("Run Speed", &S.runSpeed, 1.0f, 1.5f, 0.05f, "%.2fx", "Faster walking, running and sprinting on foot (waits while Superhuman > Fast Running is on). GTA VI drives on-foot speed from animation and ignores move rates above 1.15, so the gain tops out around +15-20%.",
              [] { if (std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(game::me(), 1.0f); })
        .toggle("No Ragdoll", &S.noRagdoll, "You don't fall over when hit.", changed(&State::noRagdoll))
        .toggle("Unlimited Stamina", &S.stamina, "Sprint forever.")
        .toggle("Unlimited Focus", &S.special,
                "Your Focus bar stays full, also while you're using it.", [] {
                    std::string why;
                    if (S.special && !outfitlive::special::supported(&why)) {
                        S.special = false;
                        util::notify("Unlimited Focus isn't available: %s", why.c_str());
                    } else if (S.special) {
                        outfitlive::special::refill();
                    }
                })
        .action("Bring Other Protagonist", "Moves the other story character in front of you.", [] {
            Ped o = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
            if (!game::exists(o)) return util::notify("The other character is not available");
            game::teleport(o, game::offset(game::me(), 0, 2.5f, 0));
            util::notify("Brought the other character");
        });
    return id;
}

void tick(double now) {
    Ped p = game::me();
    if (!p.valid()) return;
    S.runSpeed = std::max(1.0f, std::min(1.5f, S.runSpeed));  // older settings allowed up to 3.0
    if (std::fabs(S.runSpeed - 1.f) > 0.001f && !superhuman::fastRunOn()) runBoost(p, S.runSpeed);  // Superhuman's Fast Running drives it instead
    if (S.neverWanted) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
    }
    // RB + d-pad left (the menu) also presses RB, the game's cover button, and ViceHook can't keep RB from the game:
    // a move into cover in the second after the shortcut (or while RB is still held from it) is cancelled.
    {
        const double at = ui::padToggleAt();
        static int logs = 0;
        if (at > 0 && (now - at < 1.0 || (now - at < 4.0 && ui::keyDown(VK_GAMEPAD_RIGHT_SHOULDER))) &&
            PED::IS_PED_GOING_INTO_COVER(p)) {
            TASK::CLEAR_PED_TASKS(p, FALSE, FALSE);
            if (logs < 4) ++logs, util::log("player: cover move from the menu shortcut's RB cancelled");
        }
    }
    static double s_nextFocus = 0;
    if (S.special && now >= s_nextFocus) {  // Focus drains while you aim: topped up ten times a second
        s_nextFocus = now + 0.1;
        outfitlive::special::refill();
    }
    if (now < g_nextSlow) return;
    g_nextSlow = now + 0.5;
    if (S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE); }
    if (S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, FALSE);
    if (S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
    if (S.policeIgnore) PLAYER::SET_POLICE_IGNORE_PLAYER(p, TRUE);
    if (S.everyoneIgnore) PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, TRUE);
    if (S.neverWanted) PLAYER::SET_MAX_WANTED_LEVEL(0);
    if (S.noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, FALSE);
    if (S.stamina) PED::_RESTORE_PED_STAMINA(p, 100.f);
    if (S.professional) holdProfessional();
}

// Saved and loaded by themselves (persist.h): the options, not the momentary effects.
const persist::Reg kPrefs([] {
    persist::addBool("player_invisible", &S.invisible);
    persist::addBool("player_police_ignore", &S.policeIgnore);
    persist::addBool("player_everyone_ignores", &S.everyoneIgnore);
    persist::addBool("player_never_wanted", &S.neverWanted);
    persist::addBool("player_no_ragdoll", &S.noRagdoll);
    persist::addBool("player_unlimited_stamina", &S.stamina);
    persist::addBool("player_unlimited_special", &S.special);
    persist::addBool("player_keep_professional", &S.professional);
    persist::addFloat("player_run_speed", &S.runSpeed, 1.0f, 1.5f);
});

}  // namespace player
