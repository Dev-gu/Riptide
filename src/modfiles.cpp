// Riptide - the mod manager's work on files: see modman.h. No natives and no menu in here.
#include "modman.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>

namespace modman {
namespace {
std::wstring lower(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(towlower(c));
    return s;
}
bool ends(const std::wstring& s, const std::wstring& t) {
    return s.size() > t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}
std::string narrow(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}
bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
// What the manager must never touch: Riptide, its loader, and names that aren't plain file names.
bool core(const std::wstring& stem) {
    const std::wstring s = lower(stem);
    return s.empty() || s == L"riptide" || s == L"vicehook" || s == L"deleted mods" || s[0] == L'.' ||
           s.find_first_of(L"\\/:*?") != std::wstring::npos;
}
bool goodExt(const std::wstring& e) { return e == L".asi" || e == L".dll"; }
std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r"), z = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, z - a + 1);
}
void readInfo(const std::wstring& file, Mod& m) {
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char b[2048];
    std::string t(b, fread(b, 1, sizeof b, f));
    fclose(f);
    if (t.compare(0, 3, "\xEF\xBB\xBF") == 0) t.erase(0, 3);
    for (size_t i = 0; i < t.size();) {
        size_t e = t.find('\n', i);
        if (e == std::string::npos) e = t.size();
        const std::string line = t.substr(i, e - i);
        i = e + 1;
        const size_t q = line.find('=');
        if (q == std::string::npos) continue;
        const std::string k = trim(line.substr(0, q)), v = trim(line.substr(q + 1));
        if (v.empty()) continue;
        if (k == "name") m.name = v;
        else if (k == "version") m.version = v;
        else if (k == "description") m.desc = v;
    }
}
std::string lastError(const char* what) {
    const DWORD e = GetLastError();
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED) return std::string(what) + ": it's in use. Close the game and try again";
    return std::string(what) + " (Windows error " + std::to_string(e) + ")";
}
}  // namespace

std::vector<Mod> scan(const std::wstring& dir) {
    std::vector<Mod> out;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring n = f.cFileName;
        Mod m;
        m.on = !ends(lower(n), L".disabled");
        if (!m.on) n.resize(n.size() - 9);
        if (n.size() < 5) continue;
        m.ext = lower(n.substr(n.size() - 4));
        m.stem = n.substr(0, n.size() - 4);
        if (!goodExt(m.ext) || core(m.stem)) continue;
        m.time = (uint64_t(f.ftLastWriteTime.dwHighDateTime) << 32) | f.ftLastWriteTime.dwLowDateTime;
        m.name = narrow(m.stem);
        readInfo(dir + m.stem + L"\\mod.txt", m);
        // Both X.asi and X.asi.disabled there: one row, the one that loads.
        auto same = std::find_if(out.begin(), out.end(), [&](const Mod& o) { return lower(o.stem) == lower(m.stem) && o.ext == m.ext; });
        if (same == out.end()) out.push_back(std::move(m));
        else if (m.on) *same = std::move(m);
    } while (FindNextFileW(h, &f));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const Mod& a, const Mod& b) { return a.time != b.time ? a.time > b.time : a.stem < b.stem; });
    return out;
}

std::string setOn(const std::wstring& dir, const std::wstring& stem, const std::wstring& ext, bool on) {
    if (core(stem) || !goodExt(ext)) return "that isn't a mod the manager may change";
    const std::wstring live = dir + stem + ext, off = live + L".disabled";
    const std::wstring &from = on ? off : live, &to = on ? live : off;
    if (!exists(from)) return exists(to) ? "" : "its file is gone";
    if (exists(to)) return "there are two copies of it in the mods folder (one on, one .disabled): remove one first";
    return MoveFileW(from.c_str(), to.c_str()) ? "" : lastError("its file couldn't be renamed");
}

std::vector<Deleted> deleted(const std::wstring& dir) {
    std::vector<Deleted> out;
    const std::wstring bin = dir + L"Deleted Mods\\";
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((bin + L"*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || f.cFileName[0] == L'.') continue;
        const std::wstring folder = f.cFileName;
        // "<stem> YYYY-MM-DD hhmmss-mmm": the file inside is <stem>.asi.disabled or <stem>.dll.disabled.
        if (folder.size() < 23) continue;
        Deleted d;
        d.folder = folder;
        d.stem = folder.substr(0, folder.size() - 22);
        for (const wchar_t* e : {L".asi", L".dll"})
            if (exists(bin + folder + L"\\" + d.stem + e + L".disabled")) d.ext = e;
        if (d.ext.empty()) continue;
        d.name = narrow(d.stem);
        d.when = narrow(folder.substr(folder.size() - 21, 10));
        out.push_back(std::move(d));
    } while (FindNextFileW(h, &f));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const Deleted& a, const Deleted& b) { return a.folder.substr(a.folder.size() - 21) > b.folder.substr(b.folder.size() - 21); });
    return out;
}

std::string restore(const std::wstring& dir, const Deleted& d) {
    const std::wstring from = dir + L"Deleted Mods\\" + d.folder + L"\\";
    const std::wstring to = dir + d.stem + d.ext + L".disabled";
    if (exists(dir + d.stem + d.ext) || exists(to)) return "a mod of that name is in the mods folder already";
    if (!MoveFileW((from + d.stem + d.ext + L".disabled").c_str(), to.c_str())) return lastError("its file couldn't be moved back");
    const std::wstring folder = from + d.stem;
    const DWORD a = GetFileAttributesW(folder.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && GetFileAttributesW((dir + d.stem).c_str()) == INVALID_FILE_ATTRIBUTES)
        MoveFileW(folder.c_str(), (dir + d.stem).c_str());
    RemoveDirectoryW(from.c_str());  // only if nothing else is left in it
    return "";
}

std::string remove(const std::wstring& dir, const std::wstring& stem, const std::wstring& ext) {
    if (core(stem) || !goodExt(ext)) return "that isn't a mod the manager may delete";
    const std::wstring live = dir + stem + ext, off = live + L".disabled";
    if (!exists(live) && !exists(off)) return "its file is already gone";
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[48];
    swprintf(stamp, 48, L" %04d-%02d-%02d %02d%02d%02d-%03d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    const std::wstring bin = dir + L"Deleted Mods\\", to = bin + stem + stamp + L"\\";
    CreateDirectoryW(bin.c_str(), nullptr);
    if (!CreateDirectoryW(to.c_str(), nullptr)) return lastError("the Deleted Mods folder couldn't be made");
    // Kept as .disabled there too, so nothing ever loads it.
    if (exists(live) && !MoveFileW(live.c_str(), (to + stem + ext + L".disabled").c_str())) return lastError("its file couldn't be moved");
    if (exists(off) && !MoveFileW(off.c_str(), (to + stem + L" (off copy)" + ext + L".disabled").c_str())) return lastError("its file couldn't be moved");
    // Its folder goes too, unless another mod of the same name (X.dll beside X.asi) still uses it.
    const std::wstring folder = dir + stem, other = dir + stem + (ext == L".asi" ? L".dll" : L".asi");
    const DWORD a = GetFileAttributesW(folder.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !exists(other) && !exists(other + L".disabled") &&
        !MoveFileW(folder.c_str(), (to + stem).c_str()))
        return lastError("the mod is deleted, but its folder couldn't be moved");
    return "";
}
}  // namespace modman
