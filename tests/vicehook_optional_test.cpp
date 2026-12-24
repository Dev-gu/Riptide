#include "../src/vicehook_optional.h"
#include <cassert>

int main() {
    std::vector<Entity> out(2);
    simVhExports()["getHookVersion"] = reinterpret_cast<FARPROC>(+[]() { return 0x302; });
    const OptionalViceHook larp;
    assert(!larp.beams());
    assert(larp.entities(VH_WORLD_PEDS, out) == -1);

    simVhExports()["hookInstall"] = reinterpret_cast<FARPROC>(+[](HMODULE, void*, void*, void**, const void*, int) { return 1; });
    assert(!OptionalViceHook{}.beams());
    simVhExports()["memRead"] = reinterpret_cast<FARPROC>(+[](const void*, void*, size_t) { return TRUE; });
    simVhExports()["worldGetAll"] = reinterpret_cast<FARPROC>(+[](int kind, Entity*, int cap) {
        return kind == VH_WORLD_PEDS ? cap + 1 : -1;
    });
    const OptionalViceHook current;
    assert(current.beams());
    assert(current.entities(VH_WORLD_PEDS, out) == 2);
    assert(current.entities(VH_WORLD_VEHICLES, out) == -1);
}
