// Riptide - put a whole story outfit (a MetaPed outfit preset, such as Punisher 078CE2AE) on the player at once,
// through the game's own outfit code, with no respawn.
//
// Why: the old way set the story character's outfit and then despawned and respawned the character so the game
// rebuilt it. In play (2026-12-07) that moved Dev-gu somewhere else and the outfit didn't show. Menyoo DX12 3.1.0,
// which applied this same outfit for Dev-gu, calls the game's outfit functions directly. Its call, read from its
// dxgi.dll (function at 0x1800C0A20) and the game's code (game_scarlett_master.exe 1.0.2.1):
//   key   = lookup(&key, modelHash32, outfitHash)   game+0x075E940: key = {u32 outfit, u64 0xFF03000000000000}, filled in
//           (modelHash32 is the dword at [[ped+0x20]+0x5C]; key.outfit is 0 when the model has no such outfit)
//   if the ped is the local player ([game+0xAB56E38] == ped): key byte 0x0A = 0x0F, flag = 2, else flag = 0
//   stream(&out16, ped, 2, &key, flag, &zero32)     game+0x2797AE0: streams the outfit's parts in and applies them
//           when they are loaded (game+0x19E4E60), on the game's own update.
// Safety: only on build 1.0.2.1 with the first bytes of both functions as recorded; every raw read is checked and
// every call is under SEH; a fault switches this off for the session; only the local player's own ped is used.
#include "kerosene.h"

#include <cstring>

namespace outfitlive {

#if defined(_WIN32) && defined(_MSC_VER)
namespace {
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kLocalPedRva = 0x0AB56E38;  // CPed* of the local player (Menyoo: local_player_ped)
constexpr uint64_t kLookupRva = 0x0075E940;    // lookup_metaped_outfit
constexpr uint64_t kStreamRva = 0x02797AE0;    // stream_and_apply_metaped_outfit
const uint8_t kLookupHead[12] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0xB8, 0x00, 0x00, 0x00, 0x00, 0x00};
const uint8_t kStreamHead[12] = {0x56, 0x57, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0x4D, 0x89, 0xCA};

using LookupFn = void*(__fastcall*)(void* key, uint32_t model, uint32_t outfit);
using StreamFn = void(__fastcall*)(void* out, uint64_t ped, uint8_t prio, const void* key, uint8_t flag, void* extra);

uint64_t g_base = 0;
int g_state = 0;  // 0 not checked, 1 usable, -1 not usable
std::string g_why;
// The streaming request may keep pointers to these until the parts are loaded, so they live here, not on the stack.
alignas(16) uint8_t g_out[64];
alignas(16) uint8_t g_extra[64];
alignas(16) uint8_t g_key[32];

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}
bool peek(uint64_t p, void* out, size_t n) {
    if (!readable(p, n)) return false;
    memcpy(out, reinterpret_cast<const void*>(p), n);
    return true;
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uint64_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !peek(g_base + 0x3C, &pe, 4) || pe < 0x40 || pe > 0x1000 || !peek(g_base + pe + 8, &stamp, 4) ||
        !peek(g_base + pe + 0x18 + 0x38, &size, 4)) {
        g_why = "the game image can't be read";
        return false;
    }
    if (stamp != KEROSENE_GAME_BUILD || size != kImageSize) {
        g_why = util::fmt("needs game build 1.0.2.1 (this one is %08X)", stamp);
        return false;
    }
    uint8_t a[12], b[12];
    if (!peek(g_base + kLookupRva, a, 12) || memcmp(a, kLookupHead, 12) || !peek(g_base + kStreamRva, b, 12) ||
        memcmp(b, kStreamHead, 12)) {
        g_why = "the game's outfit code isn't the expected one";
        util::log("outfit: locked: the outfit functions' bytes don't match");
        return false;
    }
    g_state = 1;
    util::log("outfit: bound (image %llX)", static_cast<unsigned long long>(g_base));
    return true;
}

// No C++ objects in here (SEH).
int guardedApply(uint64_t ped, uint32_t model, uint32_t outfit) {
    __try {
        memset(g_key, 0, sizeof(g_key));
        reinterpret_cast<LookupFn>(g_base + kLookupRva)(g_key, model, outfit);
        uint32_t got = 0;
        memcpy(&got, g_key, 4);
        if (got == 0) return 2;  // this model has no such outfit
        g_key[0x0A] = 0x0F;      // the local player's request, as the game's own callers mark it
        memset(g_out, 0, sizeof(g_out));
        memset(g_extra, 0, sizeof(g_extra));
        reinterpret_cast<StreamFn>(g_base + kStreamRva)(g_out, ped, 2, g_key, 2, g_extra);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}
}  // namespace

bool supported(std::string* why) {
    const bool ok = check();
    if (!ok && why) *why = g_why;
    return ok;
}

bool apply(uint32_t outfit, std::string* why) {
    auto fail = [&](const char* w) { if (why) *why = w; return false; };
    if (!outfit) return fail("no outfit");
    if (!check()) return fail(g_why.c_str());
    uint64_t ped = 0, arch = 0;
    uint32_t model = 0;
    if (!peek(g_base + kLocalPedRva, &ped, 8) || !readable(ped, 0x100)) return fail("no player character right now");
    if (!peek(ped + 0x20, &arch, 8) || !peek(arch + 0x5C, &model, 4) || !model) return fail("the character's model can't be read");
    const int r = guardedApply(ped, model, outfit);
    if (r == 1) {
        g_state = -1;
        g_why = "the game's outfit code faulted; live outfit changes are off until you restart";
        util::log("outfit: the game's outfit code faulted (outfit %08X, model %08X): switched off", outfit, model);
        return fail(g_why.c_str());
    }
    if (r == 2) {
        util::log("outfit: model %08X has no outfit %08X", model, outfit);
        return fail("this character has no such outfit");
    }
    util::log("outfit: %08X on model %08X requested", outfit, model);
    return true;
}
#else
bool supported(std::string* why) { if (why) *why = "not available on this build"; return false; }
bool apply(uint32_t, std::string* why) { if (why) *why = "not available on this build"; return false; }
#endif


// ---- Unlimited Special Ability: refill the local player's special (Focus) bar through the game's own refill.
// Menyoo DX12's "Infinite Eagle Eye" (its dxgi.dll at 0x1800C9064): comp = get_ped_special_comp(id), id being the
// dword at ped+0x9C (the same entity id No Trackers and the wallet read); the byte at comp+0x10 is the player slot
// (0..15); ped_refill_special_bar(slot) fills that player's bar (game+0x0991D00: table at game+0xAAF40A0).
namespace special {
#if defined(_WIN32) && defined(_MSC_VER)
namespace {
constexpr uint64_t kCompRva = 0x0527B390, kRefillRva = 0x00991D00;
const uint8_t kCompHead[12] = {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15, 0x14, 0x40, 0x94, 0x05};
const uint8_t kRefillHead[12] = {0x84, 0xC9, 0x78, 0x17, 0x0F, 0xB6, 0xC1, 0x48, 0x8D, 0x15, 0x92, 0x23};
using CompFn = uint64_t(__fastcall*)(uint32_t id);
using RefillFn = void(__fastcall*)(uint8_t slot);
int g_ok = 0;  // 0 not checked, 1 usable, -1 not usable
std::string g_whyNot;

int guardedRefill(uint64_t base, uint32_t id) {
    __try {
        const uint64_t comp = reinterpret_cast<CompFn>(base + kCompRva)(id);
        if (!comp) return 2;
        const uint8_t slot = *reinterpret_cast<const uint8_t*>(comp + 0x10);
        if (slot > 0x0F) return 2;
        reinterpret_cast<RefillFn>(base + kRefillRva)(slot);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}
}  // namespace

bool supported(std::string* why) {
    if (!g_ok) {
        g_ok = -1;
        uint8_t a[12], b[12];
        if (!check()) g_whyNot = g_why;
        else if (!peek(g_base + kCompRva, a, 12) || memcmp(a, kCompHead, 12) || !peek(g_base + kRefillRva, b, 12) || memcmp(b, kRefillHead, 12))
            g_whyNot = "the game's special ability code isn't the expected one";
        else
            g_ok = 1;
        if (g_ok < 0) util::log("special: unavailable: %s", g_whyNot.c_str());
    }
    if (g_ok < 0 && why) *why = g_whyNot;
    return g_ok > 0;
}

bool refill() {
    if (!supported()) return false;
    uint64_t ped = 0;
    uint32_t id = 0;
    if (!peek(g_base + kLocalPedRva, &ped, 8) || !peek(ped + 0x9C, &id, 4) || !id) return false;
    const int r = guardedRefill(g_base, id);
    if (r == 1) {
        g_ok = -1;
        g_whyNot = "the game's special ability code faulted; off until you restart";
        util::log("special: the refill faulted: switched off");
    }
    return r == 0;
}
#else
bool supported(std::string* why) { if (why) *why = "not available on this build"; return false; }
bool refill() { return false; }
#endif
}  // namespace special

}  // namespace outfitlive
