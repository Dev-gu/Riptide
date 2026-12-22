// Riptide - the mod manager's work on files (modfiles.cpp), apart from the game so tests\modman can run it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace modman {
struct Mod {
    std::wstring stem;         // "SuperCar"
    std::wstring ext;          // ".asi" or ".dll"
    bool on = false;
    uint64_t time = 0;         // last written: newest first
    std::string name, version, desc;  // <stem>\mod.txt, else the stem
    std::wstring file() const { return stem + ext + (on ? L"" : L".disabled"); }
};
// dir: the mods folder, with its last backslash. Riptide and ViceHook are never listed.
std::vector<Mod> scan(const std::wstring& dir);
// On: X.asi. Off: X.asi.disabled (VODKA's launcher does the same). "" or why not.
std::string setOn(const std::wstring& dir, const std::wstring& stem, const std::wstring& ext, bool on);
// Moves the mod's file and its folder to "Deleted Mods\<stem> <time>". "" or why not.
std::string remove(const std::wstring& dir, const std::wstring& stem, const std::wstring& ext);
// 1.19.1: what's in Deleted Mods (one per folder, newest first), and putting one back (switched off, so it only loads
// once you turn it on). "" or why not.
struct Deleted { std::wstring folder; std::wstring stem, ext; std::string name, when; };
std::vector<Deleted> deleted(const std::wstring& dir);
std::string restore(const std::wstring& dir, const Deleted& d);
}  // namespace modman
