// Riptide - scenes: what you built in Builder Mode, kept in a text file each (Riptide\scenes\NAME.txt).
//
// Only the files live here: reading, writing, renaming, deleting. Builder Mode puts the pieces in the world.
#pragma once
#include "kerosene.h"

namespace scenes {
struct Piece {
    int mode = 0;            // Builder Mode's mode: 0 object, 1 vehicle, 2 ped
    uint64_t key = 0;
    Vector3 pos{}, rot{};    // rot in degrees (order 2)
    bool frozen = false;     // stays exactly there
    bool still = false;      // a ped that stands where it's put
    std::string name;
};
struct Scene {
    std::string name;
    std::wstring path;       // empty until it's saved
    Vector3 base{};          // the middle of it, at its lowest point
    float radius = 0.f;      // from the middle to its furthest piece
    std::vector<Piece> pieces;
};
std::vector<Scene> all();                               // every readable scene file, by name
bool find(const std::string& name, Scene* out);         // case ignored
bool save(Scene& s);                                    // to its path, or a new file named after it
bool rename(Scene& s, const std::string& name);         // keeps the file, changes the name in it
bool erase(const Scene& s);
uint64_t favKey(const std::string& name);               // its key among the favorites
}  // namespace scenes
