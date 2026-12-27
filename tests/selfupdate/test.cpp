// Runs Install Update (src/selfupdate.cpp) against a fake mods folder: tests\selfupdate\run.cmd. Needs the internet.
// 1. an "older" Riptide (a loaded DLL standing in for the running Riptide.asi) gets the latest release installed;
//    settings.ini stays, the old asi goes to Riptide\backup, the new asi is the release's;
// 2. the same version again: "you have the newest version", nothing changed.
#include "../../src/selfupdate.h"
#include <windows.h>
#include <cstdio>
#include <string>

static int fails = 0;
static void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++fails;
}
static void logLine(const char* l) { printf("  log: %s\n", l); }
static bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) return 2;
    const std::wstring root = argv[1], expectAsi = argv[2], ver = argv[3];  // root ends in a backslash
    const std::wstring mods = root + L"mods\\";
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(mods.c_str(), nullptr);
    CreateDirectoryW((mods + L"Riptide").c_str(), nullptr);
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    CopyFileW((std::wstring(sys) + L"\\version.dll").c_str(), (mods + L"Riptide.asi").c_str(), FALSE);
    HANDLE s = CreateFileW((mods + L"Riptide\\settings.ini").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    WriteFile(s, "menu_key=F4\r\n", 13, &w, nullptr);
    CloseHandle(s);
    HMODULE running = LoadLibraryExW((mods + L"Riptide.asi").c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE);
    check(running != nullptr, "the stand-in Riptide.asi is loaded (locked like the running one)");

    selfupdate::Job job;
    job.modsDir = mods;
    job.flavor = "vodka";
    if (argc > 4) { const std::wstring f = argv[4]; job.flavor.assign(f.begin(), f.end()); }  // 1.26.3: another launcher's zip
    job.current = "1.12.0";
    job.tempDir = root + L"temp\\";
    CreateDirectoryW(job.tempDir.c_str(), nullptr);
    job.log = logLine;
    const bool ok = selfupdate::run(job);
    printf("  message: %s\n", selfupdate::message().c_str());
    check(ok && selfupdate::phase() == selfupdate::Phase::Installed, "1.12.0 -> latest installs");
    check(exists(mods + L"Riptide\\backup\\Riptide-1.12.0.asi.bak"), "the old asi is in Riptide\\backup");
    check(exists(mods + L"Riptide\\settings.ini"), "settings.ini stays");
    check(exists(mods + L"Riptide\\vehicles.txt") && exists(mods + L"Riptide\\xmas\\bulb_gold.png"), "data files (and subfolders) copied");
    check(!exists(job.tempDir + L"Riptide-update"), "the temp folder is cleaned up");
    // the new asi is the release's own
    HANDLE a = CreateFileW((mods + L"Riptide.asi").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE b = CreateFileW(expectAsi.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER sa{}, sb{};
    GetFileSizeEx(a, &sa);
    GetFileSizeEx(b, &sb);
    CloseHandle(a);
    CloseHandle(b);
    check(sa.QuadPart == sb.QuadPart && sa.QuadPart > 1000000, "the new Riptide.asi is the release's");
    if (running) FreeLibrary(running);

    selfupdate::Job same = job;
    same.current = std::string(ver.begin(), ver.end());
    const bool again = selfupdate::run(same);
    printf("  message: %s\n", selfupdate::message().c_str());
    check(!again && selfupdate::message().find("newest") != std::string::npos, "the latest version again: nothing to install");

    selfupdate::Job none = job;
    none.flavor = "nope";
    none.current = "1.0.0";
    check(!selfupdate::run(none) && selfupdate::phase() == selfupdate::Phase::Failed, "a launcher with no zip fails cleanly");
    printf("  message: %s\n", selfupdate::message().c_str());
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
