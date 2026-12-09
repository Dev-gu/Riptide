// Riptide - Camera: a wider (or narrower) field of view for third person and first person, and a fisheye lens.
//
// How (game build 1.0.2.1 only; the same place ChuangHoward902's gta6-fov-wheel (MIT) changes it):
//   Every camera frame the game builds is copied by one function, which stores the frame's field of view (degrees,
//   vertical) with `vmovss [rcx+0x50], xmm0` at RVA 0x53AFAC5. The frame that is drawn is a global the getter at
//   RVA 0x53D3CD0 reads (`vmovss xmm0, [rip+disp]; ret`), so its address is known. Riptide points that one store at
//   a stub of its own (a page near the game, never freed): when the frame being written is the drawn one, the stub
//   multiplies the value by Riptide's number and caps it at 150 degrees; any other frame is stored as it was.
//   The menu sets the number every frame (third or first person, eased so a change never jumps).
// The fisheye lens is the widest view plus round dark lens edges drawn over the picture: the overlay can't bend the
// game's picture (it is a separate window that only draws), so the curve of a real fisheye isn't possible.
// What keeps it from hurting anything:
//   - nothing changes until a row is moved off 100% (or Fisheye is on);
//   - the build stamp, image size, the store's 5 bytes and the getter's bytes are checked first; anything else
//     (another FOV mod there, another build) leaves the game alone and says why;
//   - the 5 bytes are swapped in one 16-byte atomic write, and put back the same way on Off, Unload and reload.
#include "kerosene.h"
#include "persist.h"

#include <intrin.h>

namespace camfov {
namespace {
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kStoreRva = 0x053AFAC5;   // vmovss [rcx+50h], xmm0
constexpr uint64_t kGetterRva = 0x053D3CD0;  // vmovss xmm0, [rip+disp]; ret: the drawn frame's FOV
const uint8_t kStore[5] = {0xC5, 0xFA, 0x11, 0x41, 0x50};

int g_third = 100, g_first = 100;   // %
bool g_fisheye = false;
int g_fishStrength = 6;             // 1-10
bool g_lensEdge = true;
bool g_keepAim = true;              // aiming keeps the game's own zoom
float g_cur = 1.f;                  // the number in force now (eased)

int g_state = 0;                    // 0 not checked, 1 usable, -1 not usable
std::string g_why;
uint64_t g_base = 0, g_finalFrame = 0;
uint8_t* g_stub = nullptr;
bool g_patched = false;
uint8_t g_orig16[16] = {}, g_new16[16] = {};
float g_lastFov = 0.f;

bool peek(uint64_t p, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(p), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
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
    uint8_t st[5] = {};
    if (!peek(g_base + kStoreRva, st, 5) || memcmp(st, kStore, 5) != 0) {
        g_why = st[0] == 0xE9 ? "another FOV mod already changed the game's camera (gta6-fov-wheel?)" : "the game's camera code isn't the expected one";
        util::log("camfov: locked: the store's bytes are %02X %02X %02X %02X %02X", st[0], st[1], st[2], st[3], st[4]);
        return false;
    }
    uint8_t g[9] = {};
    if (!peek(g_base + kGetterRva, g, 9) || g[0] != 0xC5 || g[1] != 0xFA || g[2] != 0x10 || g[3] != 0x05 || g[8] != 0xC3) {
        g_why = "the game's camera getter isn't the expected one";
        util::log("camfov: locked: the getter's bytes don't match");
        return false;
    }
    int32_t disp = 0;
    memcpy(&disp, g + 4, 4);
    const uint64_t fovGlobal = g_base + kGetterRva + 8 + int64_t(disp);
    g_finalFrame = fovGlobal - 0x50;
    if ((g_base + kStoreRva) / 16 != (g_base + kStoreRva + 4) / 16) {
        g_why = "the camera code straddles two blocks";
        return false;
    }
    g_state = 1;
    util::log("camfov: bound (drawn frame at %llX)", (unsigned long long)g_finalFrame);
    return true;
}

uint8_t* allocNear(uint64_t at) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const uint64_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uint64_t lo = at > 0x7FF00000ull ? at - 0x7FF00000ull : gran, hi = at + 0x7FF00000ull;
    for (uint64_t d = gran; d < 0x7FF00000ull; d += gran) {
        for (int sgn = 0; sgn < 2; ++sgn) {
            const uint64_t a = sgn ? ((at + d) & ~(gran - 1)) : ((at - d) & ~(gran - 1));
            if (a < lo || a > hi) continue;
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof(mi)) || mi.State != MEM_FREE) continue;
            void* p = VirtualAlloc(reinterpret_cast<void*>(a), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return static_cast<uint8_t*>(p);
        }
    }
    return nullptr;
}

// The stub. Data: +0x80 the drawn frame's address, +0x88 the multiplier, +0x8C the cap (degrees).
//   pushfq; push rax; mov rax,[rip+..]; cmp rcx,rax; jne skip; vmulss xmm0,xmm0,[rip+..]; vminss xmm0,xmm0,[rip+..]
//   skip: pop rax; popfq; vmovss [rcx+50h],xmm0; jmp [rip+0]; dq back
constexpr size_t kFrameOff = 0x80, kMulOff = 0x88, kCapOff = 0x8C;
bool buildStub() {
    if (g_stub) return true;
    g_stub = allocNear(g_base + kStoreRva);
    if (!g_stub) return false;
    uint8_t* p = g_stub;
    auto put = [&](std::initializer_list<uint8_t> b) { for (uint8_t x : b) *p++ = x; };
    auto rel = [&](size_t dataOff) {  // disp32 to g_stub+dataOff from the end of this 4-byte field
        const int32_t d = int32_t(int64_t(dataOff) - int64_t((p - g_stub) + 4));
        memcpy(p, &d, 4);
        p += 4;
    };
    put({0x9C, 0x50});                // pushfq; push rax
    put({0x48, 0x8B, 0x05}); rel(kFrameOff);  // mov rax, [frame]
    put({0x48, 0x39, 0xC1});          // cmp rcx, rax
    put({0x75, 16});                  // jne skip (two 8-byte instructions)
    put({0xC5, 0xFA, 0x59, 0x05}); rel(kMulOff);  // vmulss xmm0, xmm0, [mul]
    put({0xC5, 0xFA, 0x5D, 0x05}); rel(kCapOff);  // vminss xmm0, xmm0, [cap]
    put({0x58, 0x9D});                // skip: pop rax; popfq
    put({0xC5, 0xFA, 0x11, 0x41, 0x50});  // the game's own store
    put({0xFF, 0x25, 0x00, 0x00, 0x00, 0x00});
    const uint64_t back = g_base + kStoreRva + 5;
    memcpy(p, &back, 8);
    memcpy(g_stub + kFrameOff, &g_finalFrame, 8);
    const float one = 1.f, cap = 150.f;
    memcpy(g_stub + kMulOff, &one, 4);
    memcpy(g_stub + kCapOff, &cap, 4);
    FlushInstructionCache(GetCurrentProcess(), g_stub, 0x100);
    return true;
}

bool swap16(const uint8_t* from, const uint8_t* to) {
    const uint64_t block = (g_base + kStoreRva) & ~15ull;
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(block), 16, PAGE_EXECUTE_READWRITE, &old)) return false;
    bool ok = false;
    __try {
        alignas(16) long long cmp[2];
        memcpy(cmp, from, 16);
        long long hi = 0, lo = 0;
        memcpy(&lo, to, 8);
        memcpy(&hi, to + 8, 8);
        ok = _InterlockedCompareExchange128(reinterpret_cast<volatile long long*>(block), hi, lo, cmp) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<void*>(block), 16, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(block), 16);
    return ok;
}

bool patch() {
    if (g_patched) return true;
    if (!check()) return false;
    if (!buildStub()) { g_why = "no memory near the game for the stub"; g_state = -1; return false; }
    const uint64_t block = (g_base + kStoreRva) & ~15ull;
    const size_t at = size_t(g_base + kStoreRva - block);
    if (!peek(block, g_orig16, 16)) return false;
    memcpy(g_new16, g_orig16, 16);
    const int64_t rel = int64_t(reinterpret_cast<uint64_t>(g_stub)) - int64_t(g_base + kStoreRva + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { g_why = "the stub is out of reach"; g_state = -1; return false; }
    g_new16[at] = 0xE9;
    const int32_t r = int32_t(rel);
    memcpy(g_new16 + at + 1, &r, 4);
    if (!swap16(g_orig16, g_new16)) { g_why = "the game's code can't be changed"; g_state = -1; return false; }
    g_patched = true;
    util::log("camfov: on (stub %p)", g_stub);
    return true;
}

void unpatch() {
    if (!g_patched) return;
    if (swap16(g_new16, g_orig16)) g_patched = false;
    util::log("camfov: game code put back%s", g_patched ? " FAILED" : "");
}

void setMul(float k) {
    if (!g_stub) return;
    *reinterpret_cast<volatile float*>(g_stub + kMulOff) = k;
}

bool firstPerson() {
    const int m = firstperson::mode();
    if (m >= 0) return m == 2;
    return CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE) != FALSE;
}

float fishMul() { return 1.55f + 0.1f * float(std::clamp(g_fishStrength, 1, 10)); }  // 1.65x .. 2.55x
float target() {
    if (g_keepAim && PLAYER::IS_PLAYER_FREE_AIMING(game::player())) return 1.f;
    if (g_fisheye) return fishMul();
    return float(firstPerson() ? g_first : g_third) / 100.f;
}
bool wanted() { return g_fisheye || g_third != 100 || g_first != 100; }

const persist::Reg kPrefs([] {
    persist::addInt("cam_fov_third", &g_third, 40, 250);
    persist::addInt("cam_fov_first", &g_first, 40, 250);
    persist::addBool("cam_fisheye", &g_fisheye);
    persist::addInt("cam_fisheye_strength", &g_fishStrength, 1, 10);
    persist::addBool("cam_lens_edge", &g_lensEdge);
    persist::addBool("cam_keep_aim_zoom", &g_keepAim);
});
}  // namespace

void tick(double) {
    static double last = util::now();
    const double now = util::now();
    const float dt = float(std::clamp(now - last, 0.0, 0.1));
    last = now;
    if (!wanted()) {
        if (g_patched) {
            g_cur += (1.f - g_cur) * std::min(1.f, dt * 8.f);
            if (std::fabs(g_cur - 1.f) < 0.01f) { g_cur = 1.f; setMul(1.f); unpatch(); }
            else setMul(g_cur);
        }
        return;
    }
    if (g_state < 0) return;
    if (!g_patched && !patch()) {
        util::notify("Camera FOV can't run: %s", g_why.c_str());
        return;
    }
    g_cur += (target() - g_cur) * std::min(1.f, dt * 6.f);
    setMul(g_cur);
    g_lastFov = CAM::GET_FINAL_RENDERED_CAM_FOV();
}

// The fisheye's lens edges: a dark round frame, darker towards the corners, drawn as horizontal bars outside a
// circle (three rings, each more see-through). Sizes are in units of the window's height (0.5: half of it).
void draw() {
    if (!g_fisheye || !g_lensEdge || !g_patched || ui::hidden() || ui::isOpen()) return;
    const float aspect = std::max(0.5f, ui::winAspect());
    const int rows = 180;  // thin strips: 64 showed steps along the edge at 1080p
    const float outer = 0.98f - 0.03f * float(std::clamp(g_fishStrength, 1, 10));  // strength 6: 0.80
    // a dark rim that fades in over a few rings, so the lens edge is soft
    constexpr int kRings = 6;
    const float ringR[kRings] = {outer, outer - 0.02f, outer - 0.04f, outer - 0.065f, outer - 0.09f, outer - 0.12f};
    const uint32_t ringA[kRings] = {0xF0, 0x70, 0x48, 0x30, 0x1C, 0x10};
    for (int ring = 0; ring < kRings; ++ring) {
        const float rr = ringR[ring];
        for (int i = 0; i < rows; ++i) {
            const float y0 = float(i) / rows, y1 = float(i + 1) / rows;
            const float cy = (y0 + y1) * 0.5f - 0.5f;
            const float half = std::fabs(cy) < rr ? std::sqrt(rr * rr - cy * cy) : 0.f;
            const float halfW = half / aspect;  // in units of the window's width
            const float left = 0.5f - halfW, right = 0.5f + halfW;
            if (left > 0.f) ui::rect(0.f, y0, left, y1 - y0, ringA[ring]);
            if (right < 1.f) ui::rect(right, y0, 1.f - right, y1 - y0, ringA[ring]);
        }
    }
}

void shutdown() {
    unpatch();
}

void labState() {
    util::log("lab: camfov: state %d (%s) patched %d mul %.3f target %.3f first %d fov %.2f third %d%% first %d%% fisheye %d",
              g_state, g_why.c_str(), g_patched, g_cur, target(), firstPerson(), CAM::GET_FINAL_RENDERED_CAM_FOV(), g_third, g_first, g_fisheye);
}

int buildMenu() {
    const int id = ui::create("Camera", "camera");
    ui::Menu& m = ui::get(id);
    m.integer("Third Person FOV", &g_third, 40, 250, 5, "%d%%",
              "How much of the world you see in third person. 100% is the game's own; higher is wider, lower zooms in.")
        .integer("First Person FOV", &g_first, 40, 250, 5, "%d%%",
                 "How much you see in first person (Player > First Person). 100% is the game's own.")
        .toggle("Fisheye", &g_fisheye, "An ultra-wide lens with round dark edges, like an action camera. Overrides the two rows above while on.")
        .integer("Fisheye Strength", &g_fishStrength, 1, 10, 1, "%d", "How wide the fisheye lens is.")
        .toggle("Fisheye Lens Edges", &g_lensEdge, "The round dark edges of the fisheye (drawn on Riptide's overlay, so they don't show in OBS Game Capture).")
        .toggle("Keep Aim Zoom", &g_keepAim, "Aiming goes back to the game's own zoom, so guns aim the way they always do.")
        .action("Reset Camera", "Back to the game's own view.", [] {
            g_third = g_first = 100;
            g_fisheye = false;
            ui::refresh();
            util::notify("Camera back to the game's own view");
        })
        .info("Status", "Whether the game's camera could be changed.", [] {
            if (g_state < 0) return "unavailable: " + g_why;
            if (!g_patched) return std::string("game's own view");
            return util::fmt("%.0f%% now, %.0f degrees", g_cur * 100.f, CAM::GET_FINAL_RENDERED_CAM_FOV());
        });
    return id;
}

}  // namespace camfov
