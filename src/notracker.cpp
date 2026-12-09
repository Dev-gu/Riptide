// Riptide - No Trackers (from the owner's No Trackers mod 1.1.0): takes the tracker out of any car you get into
// (break in, carjack or just get in), so it can't call the police on you.
//
// Two ways, both used:
//  1. The game's own tracker removal, the code ViceX's "Remove tracker" runs (worldsmith's facts via ViceX-darner's
//     notes, as modsdk 1.5 packaged them, MIT): the car the player is in (a global the game keeps), its item box,
//     every item whose type is the advanced tracker, removed with the game's remove function, then the game is told
//     the items changed. Build 1.0.2.1 only: the image's timestamp and size, every function's first bytes and both
//     type vtables are checked first; every read and call is under SEH and a fault switches this way off.
//  2. The vehicle part natives the game's scripts use (Kerosene's mod-shop trace): read each tracker slot, take the
//     part off, and take the three named tracker parts off.
// As you get in it's repeated every half second for 15 s (a script may fit one as you enter), then every 5 s.
// The car also stops counting as stolen. Settings live in settings.ini (notracker_*).
#include "kerosene.h"
#include "notracker.h"

#include <cstring>

namespace notracker {
namespace {
bool g_on = true, g_unstolen = true, g_skipMissions = false;

constexpr uint64_t kGetPart = 0x5F92584040AFFA8Bull;
constexpr uint64_t kRemovePart = 0xBAF45734DD937C4Eull;
const char* const kNames[] = {"tracker", "integrated_tracker", "advanced_tracker"};
constexpr int kNameCount = 3;

// ---- the game's own removal (way 1) ----------------------------------------------------------------------------
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint32_t kRecorderFn = 0x00CA4DE0;   // records the player's vehicle: lea rcx, [global] at +9
constexpr uint32_t kPlayerVehicleGlobal = 0x0AB760C8;
constexpr uint32_t kVehicleItemsFn = 0x04E68150;
constexpr uint32_t kRemoveItemFn = 0x004691A0;
constexpr uint32_t kItemsChangedFn = 0x0082C970;
constexpr uint32_t kItemTypeVtables[2] = {0x063E2240, 0x063E21F0};
constexpr uint32_t kVehicleId = 0x9C, kItemCount = 0x304, kItemList = 0x308, kMostItems = 0x200, kItemScan = 0x80;
constexpr uint32_t kAdvancedTracker = 0x8C570222;

struct Head { uint32_t rva; uint8_t n; uint8_t b[24]; };
const Head kHeads[] = {
    {kRecorderFn, 12, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x89, 0xCE, 0x48, 0x8D, 0x0D}},
    {kVehicleItemsFn, 13, {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x04, 0x00, 0x75}},
    {kRemoveItemFn, 23, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x68, 0x44, 0x8B, 0xA1,
                         0x04, 0x03, 0x00, 0x00}},
    {kItemsChangedFn, 18, {0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53, 0xB8, 0x38, 0x10, 0x00, 0x00, 0xE8}},
};

using ItemsFn = uint8_t*(__fastcall*)(uint32_t id);
using RemoveFn = void(__fastcall*)(void* container, uint32_t handle);
using ChangedFn = void(__fastcall*)(void* list, void* vehicle, uint32_t what, void* extra);

uint64_t g_base = 0;
uint64_t g_vt[2] = {};
int g_state = 0;  // 0 not checked, 1 usable, -1 not
std::string g_why;

bool plausible(uint64_t v) { return v >= 0x10000 && ((v - 0x10000) >> 16) < 0x7FFFFFFF && (v & 3) == 0; }

bool readQ(uint64_t at, uint64_t* out) {
    __try {
        *out = *reinterpret_cast<const uint64_t*>(at);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 1: the bytes match, 0: they don't, -1: unreadable.
int guardedCmp(uint64_t at, const uint8_t* b, size_t n) {
    __try {
        return memcmp(reinterpret_cast<const void*>(at), b, n) == 0 ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool fail(const char* why) {
    g_why = why;
    return false;
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uint64_t>(getGameBase());
    uint64_t q = 0, a = 0, b = 0, disp = 0;
    if (!g_base || !readQ(g_base + 0x3C, &q)) return fail("the game image can't be read");
    const uint32_t pe = uint32_t(q);
    if (pe < 0x40 || pe > 0x1000 || !readQ(g_base + pe + 8, &a) || !readQ(g_base + pe + 0x18 + 0x38, &b))
        return fail("the game image can't be read");
    if (uint32_t(a) != KEROSENE_GAME_BUILD || uint32_t(b) != kImageSize) return fail("needs game build 1.0.2.1");
    for (const Head& h : kHeads) {
        const int r = guardedCmp(g_base + h.rva, h.b, h.n);
        if (r != 1) {
            util::log("notracker: the game's code at %08X %s", h.rva, r < 0 ? "can't be read" : "isn't the expected one");
            return fail("the game's tracker code isn't the expected one");
        }
    }
    if (!readQ(g_base + kRecorderFn + 12, &disp)) return fail("the game's tracker code can't be read");
    if (uint32_t(int64_t(kRecorderFn) + 16 + int32_t(uint32_t(disp))) != kPlayerVehicleGlobal) return fail("the player's-vehicle global moved");
    for (int k = 0; k < 2; ++k) {
        uint64_t first = 0;
        if (!readQ(g_base + kItemTypeVtables[k], &first) || first < g_base || first >= g_base + kItemTypeVtables[k])
            return fail("the tracker item type isn't the expected one");
        g_vt[k] = g_base + kItemTypeVtables[k];
    }
    g_state = 1;
    util::log("notracker: the game's tracker removal is bound");
    return true;
}

uint64_t typeObjectOf(uint64_t item) {
    for (uint32_t at = 0; at + 8 <= kItemScan; at += 8) {
        uint64_t p = 0, first = 0;
        if (!readQ(item + at, &p) || !plausible(p)) continue;
        if (readQ(p, &first) && first && (first == g_vt[0] || first == g_vt[1])) return p;
    }
    return 0;
}

// The trackers in the player's car: how many (-1: not in a car, -2: faulted), and removed if `remove`.
// No C++ objects in here (SEH).
int gameTrackers(bool remove) {
    __try {
        const uint64_t car = *reinterpret_cast<const uint64_t*>(g_base + kPlayerVehicleGlobal);
        if (!plausible(car)) return -1;
        const uint32_t id = *reinterpret_cast<const uint32_t*>(car + kVehicleId);
        uint8_t* box = reinterpret_cast<ItemsFn>(g_base + kVehicleItemsFn)(id);
        if (!plausible(reinterpret_cast<uint64_t>(box))) return 0;
        uint32_t count = *reinterpret_cast<const uint32_t*>(box + kItemCount);
        if (count > kMostItems) count = kMostItems;
        const uint64_t list = *reinterpret_cast<const uint64_t*>(box + kItemList);
        if (!count || !plausible(list)) return 0;
        uint32_t handles[32];
        int n = 0;
        for (uint32_t i = 0; i < count && n < 32; ++i) {  // the handles first: each removal shifts the list
            const uint64_t item = reinterpret_cast<const uint64_t*>(list)[i];
            if (!plausible(item)) continue;
            const uint64_t type = typeObjectOf(item);
            uint64_t keyType = 0;
            if (!type || !readQ(type + 8, &keyType) || uint32_t(keyType >> 32) != kAdvancedTracker) continue;
            const uint64_t inner = *reinterpret_cast<const uint64_t*>(item + 0x10);
            if (!plausible(inner)) continue;
            handles[n++] = *reinterpret_cast<const uint32_t*>(inner + 0xC);
        }
        if (remove && n > 0) {
            for (int i = 0; i < n; ++i) reinterpret_cast<RemoveFn>(g_base + kRemoveItemFn)(box, handles[i]);
            reinterpret_cast<ChangedFn>(g_base + kItemsChangedFn)(box + 0x10, reinterpret_cast<void*>(car), 0xB, box + 0x60);
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}

int gameWay(bool remove) {
    if (!check()) return -1;
    const int r = gameTrackers(remove);
    if (r == -2) {
        g_state = -1;
        g_why = "the game's tracker code faulted (off until you restart)";
        util::log("notracker: the game's tracker removal faulted; off for this session");
    }
    return r;
}

// ---- the car being worked on -----------------------------------------------------------------------------------
Vehicle g_car;
double g_since = 0, g_next = 0;
uint32_t g_had[kNameCount] = {};
bool g_told = false, g_wasStolen = false;
int g_logs = 0, g_removed = 0;

void readSlots(const Vehicle& car, uint32_t out[kNameCount]) {
    for (int i = 0; i < kNameCount; ++i) out[i] = vh::invoke<uint32_t>(kGetPart, car, util::joaat(kNames[i]));
}

// Both ways. Returns how many the game's own way removed.
int strip(const Vehicle& car, bool inside) {
    int removed = 0;
    if (inside) {  // the game's way works on the car you're sitting in
        const int had = gameWay(false);
        if (had > 0) {
            removed = std::max(0, gameWay(true));
            g_removed += removed;
            if (g_logs < 40) ++g_logs, util::log("notracker: the game's removal: %d on this car, removed %d", had, removed);
        }
    }
    uint32_t now[kNameCount];
    readSlots(car, now);
    for (int i = 0; i < kNameCount; ++i) {
        const uint32_t named = util::joaat(kNames[i]);
        if (now[i] && now[i] != named) vh::invoke<void>(kRemovePart, car, now[i]);
        vh::invoke<void>(kRemovePart, car, named);
    }
    return removed;
}

std::wstring iniPath() { return util::dataDir() + L"settings.ini"; }
}  // namespace

void load() {
    util::Ini ini;
    if (!ini.load(iniPath())) return;
    g_on = ini.geti("notracker_remove", g_on) != 0;
    g_unstolen = ini.geti("notracker_unstolen", g_unstolen) != 0;
    g_skipMissions = ini.geti("notracker_skip_missions", g_skipMissions) != 0;
}

void save() {
    util::Ini ini;
    ini.load(iniPath());
    ini.seti("notracker_remove", g_on);
    ini.seti("notracker_unstolen", g_unstolen);
    ini.seti("notracker_skip_missions", g_skipMissions);
    ini.save(iniPath(), "# Riptide settings (written by the menu; safe to edit while the game is closed)\n");
}

void tick(double now) {
    if (!g_on) {
        g_car = Vehicle{};
        return;
    }
    const Ped me = game::me();
    if (!me.valid()) return;
    Vehicle car = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    const bool inside = car.valid();
    if (!inside) car = PED::GET_VEHICLE_PED_IS_ENTERING(me, FALSE);
    if (!car.valid() || !ENTITY::DOES_ENTITY_EXIST(car)) {
        g_car = Vehicle{};
        return;
    }
    if (car != g_car) {
        g_car = car;
        g_since = now;
        g_next = 0;
        g_told = false;
        readSlots(car, g_had);
        g_wasStolen = VEHICLE::IS_VEHICLE_STOLEN(car) != FALSE;
    }
    if (now < g_next) return;
    g_next = now + (now - g_since < 15.0 ? 0.5 : 5.0);
    if (g_skipMissions && ENTITY::IS_ENTITY_A_MISSION_ENTITY(car)) {
        if (!g_told && g_logs < 40) ++g_logs, util::log("notracker: a mission's car, left alone (Leave Mission Cars Alone is on)");
        g_told = true;
        return;
    }
    strip(car, inside);
    if (g_unstolen) VEHICLE::SET_VEHICLE_IS_STOLEN(car, FALSE);
    if (!g_told && now - g_since >= 1.0) {
        g_told = true;
        uint32_t after[kNameCount];
        readSlots(car, after);
        if (g_logs < 40) {
            ++g_logs;
            util::log("notracker: car %s%s: tracker slots before %08X %08X %08X, now %08X %08X %08X; stolen %s, now %s",
                      peds::nameOf(game::modelOf(car)).c_str(), ENTITY::IS_ENTITY_A_MISSION_ENTITY(car) ? " (a script's)" : "",
                      g_had[0], g_had[1], g_had[2], after[0], after[1], after[2], g_wasStolen ? "yes" : "no",
                      VEHICLE::IS_VEHICLE_STOLEN(car) ? "yes" : "no");
        }
    }
}

int buildMenu() {
    const int id = ui::create("No Trackers");
    auto persist = [] { save(); };
    ui::get(id)
        .toggle("Remove Car Trackers", &g_on,
                "Takes the tracker out of any car you get into (break in, carjack or just get in), so it can't call the police on you. "
                "Repeated for 15 s as you get in, then every 5 s while you drive.", persist)
        .toggle("Car Stops Counting as Stolen", &g_unstolen, "The car you're in no longer counts as stolen.", persist)
        .toggle("Leave Mission Cars Alone", &g_skipMissions,
                "Off (recommended): every car is cleaned. On: cars a mission script owns keep their tracker (the game's break-in "
                "script owns every car you break into, so this also skips those).", persist)
        .action("Remove Tracker Now", "Takes the tracker out of the car you're sitting in right now.", [] {
            const Vehicle car = game::vehicle();
            if (!game::exists(car)) return util::notify("Get in a car first");
            const int removed = strip(car, true);
            if (g_unstolen) VEHICLE::SET_VEHICLE_IS_STOLEN(car, FALSE);
            util::notify(removed > 0 ? "Tracker removed" : "No tracker left on this car");
        })
        .info("This Car", "Trackers on the car you're sitting in, as the game's own code counts them. Checked every second.", [] {
            static double s_at = -10;
            static std::string s_text;
            const double t = util::now();
            if (t - s_at < 1.0) return s_text;
            s_at = t;
            if (!game::exists(game::vehicle())) return s_text = "not in a car";
            const int n = gameWay(false);
            return s_text = n < 0 ? std::string("n/a") : n == 0 ? std::string("no tracker") : util::fmt("%d tracker%s", n, n == 1 ? "" : "s");
        })
        .info("Removed This Session", "How many trackers the game's own removal has taken out since the game started.",
              [] { return std::to_string(g_removed); })
        .info("Game Code", "The game's own tracker removal (build 1.0.2.1). Without it the part natives still run.", [] {
            return check() ? std::string("bound") : g_why;
        });
    return id;
}

}  // namespace notracker
