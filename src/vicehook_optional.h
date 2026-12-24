#pragma once

#include "main.h"
#include <algorithm>
#include <vector>

// LARP's ViceHook 0.3.2 lacks these exports. A direct import can stop the UI script before its first draw.
struct OptionalViceHook {
    template <class T> static T resolve(const char* name) {
        const HMODULE dll = GetModuleHandleW(L"ViceHook.dll");
        return dll ? reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(dll, name))) : nullptr;
    }

    decltype(&hookInstall) install = resolve<decltype(install)>("hookInstall");
    decltype(&memRead) read = resolve<decltype(read)>("memRead");
    decltype(&worldGetAll) all = resolve<decltype(all)>("worldGetAll");

    bool beams() const { return install && read; }

    int entities(int kind, std::vector<Entity>& out) const {
        const int cap = int(out.size());
        return all ? std::min(all(kind, out.data(), cap), cap) : -1;
    }
};

inline const OptionalViceHook& optionalViceHook() {
    static const OptionalViceHook api;
    return api;
}
