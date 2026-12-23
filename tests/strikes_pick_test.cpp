// How the fight mixes its moves: abilities only where they suit, never on end, no punch twice in a row, switches kept.
#include "../src/strikes_pick.h"

#include <iostream>
#include <random>

using namespace strikes;
int main() {
    std::mt19937 r{7};
    const auto roll = [&](int n) { return int(r() % unsigned(n)); };
    const struct { const char* name; Situation s; } cases[] = {
        {"one person", {.reach = true, .around = 1, .ahead = 1}},
        {"crowd", {.reach = true, .around = 4, .ahead = 3}},
        {"on the ground", {.reach = true, .down = true, .around = 1, .ahead = 1}},
        {"car", {.reach = true, .car = true}},
        {"nobody", {}},
        {"out of reach", {.beyond = true, .ahead = 1}},
        {"out of reach, no dash", {.beyond = true, .ahead = 1, .dash = false}},
        {"sprint at them", {.beyond = true, .sprint = true, .ahead = 1}},
        {"crowd, all off", {.reach = true, .around = 4, .ahead = 3, .smash = false, .clap = false, .dash = false}},
    };
    bool ok = true;
    for (const auto& c : cases) {
        Picker p;
        int n[kMoves] = {};
        Move was = m_crossR;
        bool wasAbility = false;
        for (int i = 0; i < 20000; ++i) {
            const Move m = p.next(c.s, roll);
            const bool ability = m == m_smash || m == m_clap || m == m_dash;
            ok &= !(ability && wasAbility && !c.s.beyond) && (m != was || c.s.down || c.s.beyond);
            ok &= !(m == m_dash && c.s.reach) && !((m == m_smash || m == m_clap) && !c.s.reach);
            ok &= !(m == m_smash && !c.s.smash) && !(m == m_clap && !c.s.clap) && !(m == m_dash && !c.s.dash);
            was = m, wasAbility = ability, ++n[m];
        }
        std::cout << c.name << ":";
        for (int m = 0; m < kMoves; ++m) std::cout << " " << kMove[m].name << " " << n[m] / 200 << "%";
        std::cout << "\n";
    }
    std::cout << (ok ? "OK\n" : "FAILED\n");
    return ok ? 0 : 1;
}
