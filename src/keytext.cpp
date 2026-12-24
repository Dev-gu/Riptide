// The keys, mouse and controller buttons that Builder Mode and Superhuman's Hotkeys can use: their names, and which are down.
#include "kerosene.h"

namespace builder {
namespace {
bool gameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
bool isMouse(int vk) { return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2; }
}  // namespace

bool keyHeld(int vk) {
    if (vk <= 0 || vk >= 256) return false;
    if (isMouse(vk)) {
        // ViceHook passes mouse buttons on with the keys (larp's mouse never reaches GetAsyncKeyState); a quick click
        // that starts and ends between two frames still counts once.
        if (ui::keyDown(vk) || ui::keyPressed(vk)) return true;
        return gameFocused() && (GetAsyncKeyState(vk) & 0x8001);
    }
    return ui::keyDown(vk);
}

std::string keyText(int vk) {
    if (!vk) return "-";
    const std::string n = ui::keyName(vk);
    if (!n.empty()) return n;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
    switch (vk) {
    case VK_LBUTTON: return "Left Click";
    case VK_RBUTTON: return "Right Click";
    case VK_MBUTTON: return "Middle Click";
    case VK_XBUTTON1: return "Mouse 4";
    case VK_XBUTTON2: return "Mouse 5";
    case VK_TAB: return "Tab";
    case VK_BACK: return "Backspace";
    case VK_RETURN: return "Enter";
    case VK_SPACE: return "Space";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return "Shift";
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return "Ctrl";
    case VK_MENU: case VK_LMENU: case VK_RMENU: return "Alt";
    case VK_LEFT: return "Left";
    case VK_RIGHT: return "Right";
    case VK_UP: return "Up";
    case VK_DOWN: return "Down";
    case VK_INSERT: return "Insert";
    case VK_OEM_4: return "[";
    case VK_OEM_6: return "]";
    case VK_OEM_1: return ";";
    case VK_OEM_7: return "'";
    case VK_OEM_COMMA: return ",";
    case VK_OEM_PERIOD: return ".";
    case VK_OEM_2: return "/";
    case VK_OEM_5: return "\\";
    case VK_OEM_MINUS: return "-";
    case VK_OEM_PLUS: return "=";
    case VK_OEM_3: return "`";
    case VK_CAPITAL: return "Caps Lock";
    case VK_GAMEPAD_A: return "A";
    case VK_GAMEPAD_B: return "B";
    case VK_GAMEPAD_X: return "X";
    case VK_GAMEPAD_Y: return "Y";
    case VK_GAMEPAD_LEFT_SHOULDER: return "LB";
    case VK_GAMEPAD_RIGHT_SHOULDER: return "RB";
    case VK_GAMEPAD_LEFT_TRIGGER: return "LT";
    case VK_GAMEPAD_RIGHT_TRIGGER: return "RT";
    case VK_GAMEPAD_DPAD_UP: return "D-pad Up";
    case VK_GAMEPAD_DPAD_DOWN: return "D-pad Down";
    case VK_GAMEPAD_DPAD_LEFT: return "D-pad Left";
    case VK_GAMEPAD_DPAD_RIGHT: return "D-pad Right";
    case VK_GAMEPAD_MENU: return "Menu";
    case VK_GAMEPAD_VIEW: return "View";
    case VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON: return "L3";
    case VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON: return "R3";
    }
    return util::fmt("Key 0x%02X", vk);
}
}  // namespace builder
