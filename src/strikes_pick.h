// Which move comes next in a fight (Riptide Motion, 1.21.0). One button does it all: punches and kicks in no fixed order,
// with an ability mixed in now and then where it suits what is going on. No game code in here, so tests can roll it.
#pragma once
#include "rfight.h"

namespace strikes {
using namespace rfight;
using Move = int;  // rfight::MoveId
struct Situation {
    bool reach = false, car = false, down = false;  // someone or something in reach; it is a car; they lie on the ground
    bool beyond = false, sprint = false;              // nobody in reach but someone further ahead; you're sprinting
    int around = 0, ahead = 0;                     // people close round you; people and cars in front of you, clap range
    bool smash = true, clap = true, dash = true;   // the menu's switches
};
struct Picker {
    Move last = m_crossR;
    int since = 9;  // plain moves since the last ability

    // `roll(n)`: a whole number from 0 to n - 1, each as likely.
    template <class Roll> Move next(const Situation& s, Roll&& roll) {
        const Move m = ability(s, roll);
        if (m == m_smash || m == m_clap || m == m_dash) since = 0;
        else ++since;
        return last = m;
    }

private:
    template <class Roll> Move ability(const Situation& s, Roll&& roll) {
        int smash = 0, clap = 0, dash = 0;  // chances in percent
        if (s.dash && !s.reach && (s.beyond || s.sprint)) dash = s.beyond ? 100 : since >= 1 ? 30 : 0;  // someone out of reach: always at them, as in the app
        if (s.reach && since >= 2) {  // at least two punches between abilities, and more often in a crowd
            if (s.smash) smash = s.around >= 3 ? 26 : s.around == 2 ? 18 : s.down ? 16 : 12;
            if (s.clap) clap = s.ahead >= 3 ? 24 : s.ahead == 2 ? 16 : 11;
        }
        const int r = roll(100);
        if (r < dash) return m_dash;
        if (r < smash) return m_smash;
        if (r < smash + clap) return m_clap;
        return plain(s, roll);
    }
    template <class Roll> Move plain(const Situation& s, Roll&& roll) {
        if (s.reach && s.down) return m_kick;
        static const Move people[] = {m_crossR, m_crossL, m_hookL, m_hookR, m_uppercut, m_kick};
        static const Move cars[] = {m_kick, m_kick, m_crossR, m_crossL, m_hookR, m_uppercut};
        const Move* from = s.car ? cars : people;
        Move m = from[roll(6)];
        while (m == last) m = from[roll(6)];  // not the same one twice in a row
        return m;
    }
};
}  // namespace strikes
