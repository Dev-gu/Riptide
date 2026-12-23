// One button on its way to an action (1.22.0): presses that belong to a two-button shortcut, or to the menu, never count.
// Pure, so tests/keygate_test.cpp can hold every order of pressing against it.
#pragma once

namespace keygate {
constexpr double kBefore = .2;  // the shortcut's other button was down up to this long before the press: it is the shortcut's
constexpr double kWait = .12;   // a press waits this long for the other button
constexpr double kTap = .06;    // a tap shorter than the wait still counts, for this long, once it is let go
struct Gate {
    enum State { Up, Waiting, On, Spent } state = Up;
    double since = 0, tapUntil = -1;
    // down: the button. partnered: some shortcut has it. partnerAt: when that shortcut's other button was last down (now, while
    // it is). locked: the menu is open, or a key is being picked. True: it counts as down.
    bool step(bool down, bool partnered, double partnerAt, bool locked, double now) {
        const bool chord = partnered && now - partnerAt <= kBefore;
        if (locked) return state = down ? Spent : Up, tapUntil = -1, false;
        if (!down) {
            if (state == Waiting && !chord) tapUntil = now + kTap;
            state = Up;
            return now < tapUntil;
        }
        if (state == Up) state = !partnered ? On : chord ? Spent : Waiting, since = now, tapUntil = -1;
        else if (state != Spent && partnered && partnerAt >= now) state = Spent;  // the other one came later
        else if (state == Waiting && now - since >= kWait) state = On;
        return state == On;
    }
};
}  // namespace keygate
