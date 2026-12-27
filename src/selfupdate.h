// Install Update (selfupdate.cpp, 1.13.0): downloads the latest release's zip for this launcher and installs it.
// Standalone on purpose (Windows and the C++ library only), so tests\selfupdate can run it outside the game.
#pragma once
#include <string>

namespace selfupdate {
enum class Phase { Idle, Working, Installed, Failed };

struct Job {
    std::wstring modsDir;     // the folder Riptide.asi runs from, ending in a backslash
    std::string flavor;       // "vodka", "vodka-continued", "darner" or "larp": which zip
    std::string current;      // this version, "1.12.2"
    std::wstring tempDir;     // where the zip is downloaded and unpacked (empty: %TEMP%)
    std::wstring apiHost = L"api.github.com";
    std::wstring apiPath = L"/repos/Dev-gu/Riptide/releases/latest";
    void (*log)(const char* line) = nullptr;
};

// Starts the install on a background thread. False if one is already running (or the thread couldn't start).
bool start(const Job& job);
// The same, on this thread (the test). True: installed.
bool run(const Job& job);

Phase phase();
std::string message();  // what's happening, or what happened: "downloading 40%", "v1.13.0 installed: restart the game"
}  // namespace selfupdate
