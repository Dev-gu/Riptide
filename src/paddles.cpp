// Riptide - the back paddles of an Xbox Elite / Pro controller (Dev-gu, 2026-12-08: P1 opens the menu, P2 sends the
// bodyguards at what you aimed at).
//
// XInput (and so ViceHook's pad state) has no paddle buttons. Windows.Gaming.Input does: GamepadButtons Paddle1-4,
// reported while the paddles are left unmapped in the Xbox Accessories app. Read on the script fiber, once a frame,
// with no thread of our own (a thread would outlive a ViceHook Insert reload). The gamepad list is looked up again
// every second while it is empty: Windows fills it a moment after the first call.
#include "core.h"

#include <roapi.h>
#include <windows.gaming.input.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#pragma comment(lib, "runtimeobject.lib")

namespace {
using Microsoft::WRL::ComPtr;
namespace WGI = ABI::Windows::Gaming::Input;

ComPtr<WGI::IGamepadStatics> g_statics;
bool g_failed = false, g_seen = false;
double g_nextList = 0, g_readAt = -1;
uint32_t g_bits = 0;
int g_fake = -1;  // the simulator's paddles (-1: read the real ones)

bool statics() {
    if (g_statics) return true;
    if (g_failed) return false;
    const Microsoft::WRL::Wrappers::HStringReference cls(RuntimeClass_Windows_Gaming_Input_Gamepad);
    HRESULT hr = RoGetActivationFactory(cls.Get(), IID_PPV_ARGS(&g_statics));
    if (hr == CO_E_NOTINITIALIZED) {  // no apartment on this thread and none implicit: join the multithreaded one
        RoInitialize(RO_INIT_MULTITHREADED);
        hr = RoGetActivationFactory(cls.Get(), IID_PPV_ARGS(&g_statics));
    }
    if (FAILED(hr)) {
        g_failed = true;
        util::log("paddles: Windows.Gaming.Input isn't available (0x%08X): no paddle buttons", unsigned(hr));
        return false;
    }
    return true;
}

uint32_t read() {
    if (!statics()) return 0;
    const double now = util::now();
    if (!g_seen && now < g_nextList) return 0;
    ComPtr<ABI::Windows::Foundation::Collections::IVectorView<WGI::Gamepad*>> list;
    unsigned n = 0;
    if (FAILED(g_statics->get_Gamepads(&list)) || !list || FAILED(list->get_Size(&n)) || n == 0) {
        g_nextList = now + 1.0;
        return 0;
    }
    uint32_t bits = 0;
    for (unsigned i = 0; i < n && i < 4; ++i) {
        ComPtr<WGI::IGamepad> pad;
        if (FAILED(list->GetAt(i, &pad)) || !pad) continue;
        WGI::GamepadReading r{};
        if (FAILED(pad->GetCurrentReading(&r))) continue;
        const unsigned b = unsigned(r.Buttons);
        if (b & WGI::GamepadButtons_Paddle1) bits |= 1;
        if (b & WGI::GamepadButtons_Paddle2) bits |= 2;
        if (b & WGI::GamepadButtons_Paddle3) bits |= 4;
        if (b & WGI::GamepadButtons_Paddle4) bits |= 8;
    }
    if (!g_seen) {
        g_seen = true;
        util::log("paddles: %u controller(s) seen through Windows.Gaming.Input", n);
    }
    return bits;
}
}  // namespace

namespace util {
// Bits 0-3: paddles P1-P4 held now. Read once a frame (the first call in a frame reads, the rest reuse it).
uint32_t paddles() {
    if (g_fake >= 0) return uint32_t(g_fake);
    const double now = util::now();
    if (now != g_readAt) g_readAt = now, g_bits = read();
    return g_bits;
}
bool paddlesSeen() { return g_fake >= 0 || g_seen; }
void fakePaddles(int bits) { g_fake = bits; }
}  // namespace util
