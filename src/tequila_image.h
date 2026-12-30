#pragma once

#if defined(_WIN32) && defined(_MSC_VER)
#include <cstdint>
#include <windows.h>

namespace tequila_image {
// After loading mods, Tequila Native 1.0.0 restores the mapped image size
// including its .pcdata. ViceHook initializes the pose and wardrobe code later.
// Callers still check the game's timestamp and their own routine signatures.
inline bool native1021(std::uint32_t size) {
    return size == 0x0B073000u && GetModuleHandleW(L"tequila_native.dll") != nullptr;
}
}
#endif
