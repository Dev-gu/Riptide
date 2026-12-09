// padcheck - shows what your controller sends, to see whether its back buttons reach Windows as Xbox paddles.
//
// Riptide reads paddles through Windows.Gaming.Input (GamepadButtons Paddle1-4). This window shows, live:
//   * Gamepad: the buttons Windows.Gaming.Input reports (Paddle1-4 among them, if the controller sends them);
//   * Raw: every button of every game controller, by number (some controllers send back buttons as extra buttons);
//   * XInput: the classic button bits (a back button mapped to A, say, shows up here as A).
// Every change also goes to padcheck.log next to this program. Close the window when done.
#include <windows.h>
#include <roapi.h>
#include <windows.gaming.input.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>
#include <xinput.h>

#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::ComPtr;
namespace WGI = ABI::Windows::Gaming::Input;
namespace WFC = ABI::Windows::Foundation::Collections;

static ComPtr<WGI::IGamepadStatics> g_pads;
static ComPtr<WGI::IRawGameControllerStatics> g_raws;
static std::string g_text, g_last;
static FILE* g_log = nullptr;

static std::string gamepadNames(unsigned b) {
    static const struct { unsigned bit; const char* name; } k[] = {
        {WGI::GamepadButtons_Menu, "Menu"}, {WGI::GamepadButtons_View, "View"}, {WGI::GamepadButtons_A, "A"},
        {WGI::GamepadButtons_B, "B"}, {WGI::GamepadButtons_X, "X"}, {WGI::GamepadButtons_Y, "Y"},
        {WGI::GamepadButtons_DPadUp, "Up"}, {WGI::GamepadButtons_DPadDown, "Down"}, {WGI::GamepadButtons_DPadLeft, "Left"},
        {WGI::GamepadButtons_DPadRight, "Right"}, {WGI::GamepadButtons_LeftShoulder, "LB"}, {WGI::GamepadButtons_RightShoulder, "RB"},
        {WGI::GamepadButtons_LeftThumbstick, "LS"}, {WGI::GamepadButtons_RightThumbstick, "RS"},
        {WGI::GamepadButtons_Paddle1, "PADDLE1"}, {WGI::GamepadButtons_Paddle2, "PADDLE2"},
        {WGI::GamepadButtons_Paddle3, "PADDLE3"}, {WGI::GamepadButtons_Paddle4, "PADDLE4"}};
    std::string s;
    for (auto& e : k) if (b & e.bit) s += std::string(s.empty() ? "" : " ") + e.name;
    return s.empty() ? "-" : s;
}

static std::string xinputNames(WORD b) {
    static const struct { WORD bit; const char* name; } k[] = {
        {XINPUT_GAMEPAD_DPAD_UP, "Up"}, {XINPUT_GAMEPAD_DPAD_DOWN, "Down"}, {XINPUT_GAMEPAD_DPAD_LEFT, "Left"},
        {XINPUT_GAMEPAD_DPAD_RIGHT, "Right"}, {XINPUT_GAMEPAD_START, "Menu"}, {XINPUT_GAMEPAD_BACK, "View"},
        {XINPUT_GAMEPAD_LEFT_THUMB, "LS"}, {XINPUT_GAMEPAD_RIGHT_THUMB, "RS"}, {XINPUT_GAMEPAD_LEFT_SHOULDER, "LB"},
        {XINPUT_GAMEPAD_RIGHT_SHOULDER, "RB"}, {XINPUT_GAMEPAD_A, "A"}, {XINPUT_GAMEPAD_B, "B"},
        {XINPUT_GAMEPAD_X, "X"}, {XINPUT_GAMEPAD_Y, "Y"}};
    std::string s;
    for (auto& e : k) if (b & e.bit) s += std::string(s.empty() ? "" : " ") + e.name;
    return s.empty() ? "-" : s;
}

static void poll() {
    char buf[512];
    std::string t = "Press each back button, one at a time, and watch the lines below.\r\n\r\n";
    // Windows.Gaming.Input gamepads.
    ComPtr<WFC::IVectorView<WGI::Gamepad*>> pads;
    unsigned n = 0;
    if (g_pads && SUCCEEDED(g_pads->get_Gamepads(&pads)) && pads && SUCCEEDED(pads->get_Size(&n))) {
        for (unsigned i = 0; i < n; ++i) {
            ComPtr<WGI::IGamepad> p;
            WGI::GamepadReading r{};
            if (FAILED(pads->GetAt(i, &p)) || !p || FAILED(p->GetCurrentReading(&r))) continue;
            snprintf(buf, sizeof buf, "Gamepad %u: %s\r\n", i, gamepadNames(unsigned(r.Buttons)).c_str());
            t += buf;
        }
    }
    if (n == 0) t += "Gamepad: none seen (yet)\r\n";
    // Raw game controllers: every button by number.
    ComPtr<WFC::IVectorView<WGI::RawGameController*>> raws;
    unsigned rn = 0;
    if (g_raws && SUCCEEDED(g_raws->get_RawGameControllers(&raws)) && raws && SUCCEEDED(raws->get_Size(&rn))) {
        for (unsigned i = 0; i < rn; ++i) {
            ComPtr<WGI::IRawGameController> c;
            if (FAILED(raws->GetAt(i, &c)) || !c) continue;
            INT32 nb = 0, ns = 0, na = 0;
            c->get_ButtonCount(&nb);
            c->get_SwitchCount(&ns);
            c->get_AxisCount(&na);
            UINT16 vid = 0, pid = 0;
            c->get_HardwareVendorId(&vid);
            c->get_HardwareProductId(&pid);
            std::vector<boolean> b(size_t(nb > 0 ? nb : 1));
            std::vector<WGI::GameControllerSwitchPosition> sw(size_t(ns > 0 ? ns : 1));
            std::vector<DOUBLE> ax(size_t(na > 0 ? na : 1));
            UINT64 ts = 0;
            std::string held;
            if (SUCCEEDED(c->GetCurrentReading(UINT32(nb), b.data(), UINT32(ns), sw.data(), UINT32(na), ax.data(), &ts)))
                for (INT32 k = 0; k < nb; ++k)
                    if (b[size_t(k)]) held += (held.empty() ? "" : " ") + std::to_string(k);
            snprintf(buf, sizeof buf, "Raw %u (%04X:%04X, %d buttons): %s\r\n", i, vid, pid, nb, held.empty() ? "-" : held.c_str());
            t += buf;
        }
    }
    if (rn == 0) t += "Raw: none seen (yet)\r\n";
    // XInput.
    for (DWORD i = 0; i < 4; ++i) {
        XINPUT_STATE s{};
        if (XInputGetState(i, &s) != ERROR_SUCCESS) continue;
        snprintf(buf, sizeof buf, "XInput %lu: %s\r\n", i, xinputNames(s.Gamepad.wButtons).c_str());
        t += buf;
    }
    g_text = t;
    if (t != g_last) {
        g_last = t;
        if (g_log) {
            SYSTEMTIME st;
            GetLocalTime(&st);
            fprintf(g_log, "[%02d:%02d:%02d.%03d]\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
            for (char ch : t) if (ch != '\r') fputc(ch, g_log);
            fflush(g_log);
        }
    }
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        poll();
        InvalidateRect(w, nullptr, TRUE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT r;
        GetClientRect(w, &r);
        r.left += 12, r.top += 12;
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        SelectObject(dc, f);
        DrawTextA(dc, g_text.c_str(), int(g_text.size()), &r, DT_LEFT | DT_TOP);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    RoInitialize(RO_INIT_MULTITHREADED);
    RoGetActivationFactory(Microsoft::WRL::Wrappers::HStringReference(RuntimeClass_Windows_Gaming_Input_Gamepad).Get(),
                           IID_PPV_ARGS(&g_pads));
    RoGetActivationFactory(Microsoft::WRL::Wrappers::HStringReference(RuntimeClass_Windows_Gaming_Input_RawGameController).Get(),
                           IID_PPV_ARGS(&g_raws));
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string lp = path;
    lp = lp.substr(0, lp.find_last_of("\\/") + 1) + "padcheck.log";
    if (fopen_s(&g_log, lp.c_str(), "w") != 0) g_log = nullptr;

    WNDCLASSA wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "padcheck";
    RegisterClassA(&wc);
    HWND w = CreateWindowA("padcheck", "padcheck - press your back buttons", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           620, 320, nullptr, nullptr, inst, nullptr);
    ShowWindow(w, show);
    SetTimer(w, 1, 50, nullptr);
    MSG m;
    while (GetMessageA(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    if (g_log) fclose(g_log);
    return 0;
}
