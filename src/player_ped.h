// The player's ped, without calling PLAYER_PED_ID every frame (Superhuman 1.7.2, No Trackers 1.0.2).
//
// Why: ViceHook (the loader Kerosene runs on) runs its plugins inside whichever game script thread calls
// PLAYER_PED_ID on the most frames. A modsdk mod that calls it every frame wins that vote, so ViceHook then ran
// Kerosene from modsdk's tick, outside any game script, where Kerosene's spawner finds no script program
// (ViceHook.log: "no script program found on any TLS slot" / "no vehicle task type in this script program").
//
// GET_PLAYER_PED(GET_PLAYER_INDEX()) names the same ped through other natives. PLAYER_PED_ID is still asked until
// the two have agreed once, and on any frame where the other way gives no ped (loading, a switch).
#pragma once

#include "natives.h"

namespace playerped {

// true once GET_PLAYER_PED(GET_PLAYER_INDEX()) has matched PLAYER_PED_ID.
inline bool& agreed() {
    static bool a = false;
    return a;
}

inline Ped get() {
    const Ped p = PLAYER::GET_PLAYER_PED(PLAYER::GET_PLAYER_INDEX());
    if (p.valid() && ENTITY::DOES_ENTITY_EXIST(p)) {
        if (agreed()) return p;
        const Ped q = PLAYER::PLAYER_PED_ID();
        if (q == p) agreed() = true;
        return q;  // until they agree, PLAYER_PED_ID decides
    }
    return PLAYER::PLAYER_PED_ID();
}

}  // namespace playerped
