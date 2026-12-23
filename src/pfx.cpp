// The game's particle effects, played at a point in the world.
#include "kerosene.h"

namespace pfx {
namespace {
constexpr uint32_t kCore = 0xC27BFEA1u;  // joaat("core")
constexpr uint64_t kLoopedAt = 0x98DF1D7AC33CD18Cull, kOnceAt = 0xAEF262DAD70A4BA1ull;
struct Timed { int h; double until; };
std::vector<Timed> g_timed;
}  // namespace
bool ready() {
    if (STREAMING::HAS_NAMED_PTFX_ASSET_LOADED(kCore)) return true;
    STREAMING::REQUEST_NAMED_PTFX_ASSET(kCore);
    return false;
}
int start(uint32_t fx, Vector3 at, float scale, Vector3 rot) {
    if (!ready()) return 0;
    GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
    return vh::invoke<int>(kLoopedAt, int(fx), at, rot, scale, FALSE, FALSE, FALSE, FALSE, 0);
}
void once(uint32_t fx, Vector3 at, float scale, Vector3 rot) {
    if (!ready()) return;
    GRAPHICS::USE_PARTICLE_FX_ASSET(int(kCore));
    vh::invoke<int>(kOnceAt, int(fx), at, rot, scale, FALSE, FALSE, FALSE, FALSE, 0);
}
void release(int& h) {
    if (h <= 0) return;
    GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE);
    h = 0;
}
void stop(int& h) {
    if (h <= 0) return;
    GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE);
    GRAPHICS::REMOVE_PARTICLE_FX(h, FALSE);
    h = 0;
}
void timed(uint32_t fx, Vector3 at, float scale, double secs, Vector3 rot) {
    const int h = start(fx, at, scale, rot);
    if (h > 0) g_timed.push_back({h, util::now() + secs});
}
void tick(double now) {
    for (size_t i = 0; i < g_timed.size();) {
        if (now >= g_timed[i].until) {
            release(g_timed[i].h);
            g_timed.erase(g_timed.begin() + long(i));
        } else {
            ++i;
        }
    }
}
void stopAll() {
    for (Timed& t : g_timed) stop(t.h);
    g_timed.clear();
}
}  // namespace pfx
