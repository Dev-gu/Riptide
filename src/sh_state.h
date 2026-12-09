// Riptide - Superhuman: which powers are on, and at what level (from the owner's Superhuman mod, src/menu.h).
#pragma once

namespace mods {

enum Feature { kStrength = 0, kJump, kInvincible, kFastRun, kFeatureCount };

struct State {
    bool on[kFeatureCount] = {false, false, false, false};
    int level[kFeatureCount] = {1, 1, 0, 1};  // index into the feature's levels
};

}  // namespace mods
