// Install Update (1.13.0): the newest Riptide for this launcher, from GitHub, installed in place.
//
// Only when the player presses Settings > Advanced > Install Update. On a background thread:
//   1. ask GitHub's API for the latest release: its tag, and this launcher's zip (Riptide-<ver>-<vodka|vodka-continued|darner|larp>.zip),
//      its address (which must be one of Dev-gu/Riptide's own release downloads) and its SHA-256;
//   2. stop if that release isn't newer than this one;
//   3. download the zip to %TEMP%\Riptide-update and check its SHA-256 against GitHub's (a zip without one isn't installed);
//   4. unpack it with Windows' own tar.exe (Windows 10 and later);
//   5. install: the data files in mods\Riptide\ are copied over (settings.ini, saved outfits and the like aren't in the zip,
//      so they stay), the running Riptide.asi is moved to mods\Riptide\backup\Riptide-<old>.asi.bak (Windows lets a loaded
//      file be moved, not overwritten; .bak so no loader picks it up) and the new one copied in its place. If that copy
//      fails, the old one is put back.
// ViceHook.dll isn't replaced (the launcher has it loaded); when the zip's differs, the message says to copy it by hand.
// The new version runs from the next game start. Nothing is sent anywhere; the only requests are the API's and the zip's.
#include "selfupdate.h"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace selfupdate {
namespace {
std::atomic<int> g_phase{int(Phase::Idle)};
std::mutex g_mu;
std::string g_message;
Job g_job;

void say(const Job& job, const char* f, ...) {
    char buf[512];
    va_list a;
    va_start(a, f);
    vsnprintf(buf, sizeof buf, f, a);
    va_end(a);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_message = buf;
    }
    if (job.log) {
        char line[560];
        snprintf(line, sizeof line, "update: %s", buf);
        job.log(line);
    }
}

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), &w[0], n);
    return w;
}

// ---- versions: MAJOR.MINOR.PATCH, a leading v and anything after a - or + ignored -------------------------------------
bool parseVersion(std::string s, int out[3]) {
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
    const size_t cut = s.find_first_of("-+");
    if (cut != std::string::npos) s.erase(cut);
    out[0] = out[1] = out[2] = 0;
    int n = 0;
    size_t i = 0;
    while (i < s.size() && n < 3) {
        if (s[i] < '0' || s[i] > '9') return false;
        int x = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && x < 100000) x = x * 10 + (s[i++] - '0');
        out[n++] = x;
        if (i < s.size() && s[i++] != '.') return false;
    }
    return n >= 2 && i >= s.size();
}
bool isNewer(const std::string& a, const std::string& b) {
    int x[3], y[3];
    if (!parseVersion(a, x) || !parseVersion(b, y)) return false;
    for (int i = 0; i < 3; ++i)
        if (x[i] != y[i]) return x[i] > y[i];
    return false;
}

// ---- JSON: just enough for a release (string fields, read in order) --------------------------------------------------
// The string value of "key" at or after `from`; `at` gets where the key was. Empty: not found.
std::string field(const std::string& body, size_t from, const char* key, size_t* at = nullptr) {
    const std::string k = std::string("\"") + key + "\"";
    size_t p = body.find(k, from);
    while (p != std::string::npos) {
        size_t i = p + k.size();
        while (i < body.size() && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' || body[i] == '\n')) ++i;
        if (i < body.size() && body[i] == ':') {
            ++i;
            while (i < body.size() && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' || body[i] == '\n')) ++i;
            if (i < body.size() && body[i] == '"') {
                const size_t e = body.find('"', i + 1);
                if (e == std::string::npos || e - i - 1 > 400) return {};
                if (at) *at = p;
                return body.substr(i + 1, e - i - 1);
            }
        }
        p = body.find(k, p + 1);
    }
    return {};
}

// ---- HTTPS -----------------------------------------------------------------------------------------------------------
HINTERNET openSession(const Job& job) {
    const std::wstring agent = L"Riptide/" + wide(job.current) + L" (Install Update)";
    HINTERNET s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) WinHttpSetTimeouts(s, 8000, 8000, 10000, 30000);
    return s;
}

// GET https://host/path (redirects followed). Into `body` (up to `cap` bytes) or, with `file`, into that file.
// `onProgress(got, total)` for downloads. Returns the HTTP status, 0 for no answer.
int get(const Job& job, const std::wstring& host, const std::wstring& path, std::string* body, HANDLE file, size_t cap,
        bool json) {
    HINTERNET s = openSession(job);
    if (!s) return 0;
    int status = 0;
    HINTERNET c = WinHttpConnect(s, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         WINHTTP_FLAG_SECURE)
                    : nullptr;
    if (r && WinHttpSendRequest(r, json ? L"Accept: application/vnd.github+json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS,
                                json ? DWORD(-1L) : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, nullptr)) {
        DWORD code = 0, size = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                            &size, WINHTTP_NO_HEADER_INDEX);
        status = int(code);
        DWORD total = 0;
        size = sizeof total;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &total,
                            &size, WINHTTP_NO_HEADER_INDEX);
        std::vector<char> buf(64 * 1024);
        size_t got = 0;
        int shown = -1;
        for (;;) {
            DWORD n = 0;
            if (!WinHttpReadData(r, buf.data(), DWORD(buf.size()), &n)) {
                status = 0;
                break;
            }
            if (n == 0) break;
            got += n;
            if (got > cap) {
                status = 0;
                break;
            }
            if (file) {
                DWORD wrote = 0;
                if (!WriteFile(file, buf.data(), n, &wrote, nullptr) || wrote != n) {
                    status = 0;
                    break;
                }
                const int pct = total ? int(uint64_t(got) * 100 / total) : -1;
                if (status == 200 && pct >= 0 && pct / 10 != shown / 10) {
                    shown = pct;
                    std::lock_guard<std::mutex> lock(g_mu);
                    char m[64];
                    snprintf(m, sizeof m, "downloading %d%%", pct);
                    g_message = m;
                }
            } else {
                body->append(buf.data(), n);
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return status;
}

// ---- files -----------------------------------------------------------------------------------------------------------
bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool isDir(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
void makeDirs(const std::wstring& dir) {  // dir ends in a backslash
    for (size_t i = 3; i < dir.size(); ++i)
        if (dir[i] == L'\\') CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
}
// Deletes a folder this file made (the staging folder) and everything in it.
void removeTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                removeTree(dir + n + L"\\");
            } else {
                SetFileAttributesW((dir + n).c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW((dir + n).c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}
// Copies everything in `from` into `to` (both end in a backslash), over what's there. Counts the files it couldn't copy.
void copyTree(const std::wstring& from, const std::wstring& to, int* copied, int* failed) {
    makeDirs(to);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((from + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            copyTree(from + n + L"\\", to + n + L"\\", copied, failed);
        } else if (CopyFileW((from + n).c_str(), (to + n).c_str(), FALSE)) {
            ++*copied;
        } else {
            ++*failed;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
bool sameFile(const std::wstring& a, const std::wstring& b) {
    HANDLE x = CreateFileW(a.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE y = CreateFileW(b.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    bool same = x != INVALID_HANDLE_VALUE && y != INVALID_HANDLE_VALUE;
    if (same) {
        LARGE_INTEGER sx{}, sy{};
        same = GetFileSizeEx(x, &sx) && GetFileSizeEx(y, &sy) && sx.QuadPart == sy.QuadPart;
        std::vector<char> bx(64 * 1024), by(64 * 1024);
        while (same) {
            DWORD nx = 0, ny = 0;
            if (!ReadFile(x, bx.data(), DWORD(bx.size()), &nx, nullptr) || !ReadFile(y, by.data(), DWORD(by.size()), &ny, nullptr) ||
                nx != ny) {
                same = false;
                break;
            }
            if (nx == 0) break;
            same = memcmp(bx.data(), by.data(), nx) == 0;
        }
    }
    if (x != INVALID_HANDLE_VALUE) CloseHandle(x);
    if (y != INVALID_HANDLE_VALUE) CloseHandle(y);
    return same;
}

// The file's SHA-256 as 64 lowercase hex digits ("" if it couldn't be read).
std::string sha256(const std::wstring& path) {
    std::string hex;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f != INVALID_HANDLE_VALUE && BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<unsigned char> buf(256 * 1024);
        bool ok = true;
        for (;;) {
            DWORD n = 0;
            if (!ReadFile(f, buf.data(), DWORD(buf.size()), &n, nullptr)) {
                ok = false;
                break;
            }
            if (n == 0) break;
            if (BCryptHashData(hash, buf.data(), n, 0) != 0) {
                ok = false;
                break;
            }
        }
        unsigned char out[32];
        if (ok && BCryptFinishHash(hash, out, sizeof out, 0) == 0) {
            static const char* d = "0123456789abcdef";
            for (unsigned char b : out) {
                hex += d[b >> 4];
                hex += d[b & 15];
            }
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return hex;
}

// Windows' own tar.exe unpacks the zip (no window; two minutes at most).
bool unzip(const std::wstring& zip, const std::wstring& into) {
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const std::wstring tar = std::wstring(sys) + L"\\tar.exe";
    if (!exists(tar)) return false;
    std::wstring cmd = L"\"" + tar + L"\" -xf \"" + zip + L"\" -C \"" + into.substr(0, into.size() - 1) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tar.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 120000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);  // the tar this started, and only it
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

bool fail(const Job& job, const char* why) {
    say(job, "%s", why);
    g_phase.store(int(Phase::Failed));
    return false;
}

HMODULE g_self = nullptr;
DWORD WINAPI worker(void*) {
    run(g_job);
    FreeLibraryAndExitThread(g_self, 0);  // the reference start() took, so a reload can't unmap this code under it
}
}  // namespace

bool run(const Job& job) {
    g_phase.store(int(Phase::Working));
    say(job, "asking GitHub for the latest release");

    // 1. the release
    std::string rel;
    const int st = get(job, job.apiHost, job.apiPath, &rel, nullptr, 1u << 20, true);
    if (st != 200) return fail(job, st ? "GitHub didn't answer with a release (try again later)" : "couldn't reach GitHub (offline?)");
    std::string tag = field(rel, 0, "tag_name");
    int v[3];
    if (!parseVersion(tag, v)) return fail(job, "GitHub's answer had no version");
    const std::string ver = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
    if (!isNewer(ver, job.current)) {
        say(job, "you have the newest version (v%s)", job.current.c_str());
        g_phase.store(int(Phase::Idle));
        return false;
    }
    const std::string zipName = "Riptide-" + ver + "-" + job.flavor + ".zip";
    size_t at = std::string::npos;
    std::string name = field(rel, 0, "name", &at);
    while (!name.empty() && name != zipName) name = field(rel, at + 1, "name", &at);
    if (name.empty()) return fail(job, ("v" + ver + " has no " + job.flavor + " zip; download it from GitHub by hand").c_str());
    size_t urlAt = std::string::npos, digestAt = std::string::npos;
    const std::string url = field(rel, at, "browser_download_url", &urlAt);
    std::string digest = field(rel, at, "digest", &digestAt);
    if (digestAt == std::string::npos || digestAt > urlAt) digest.clear();  // the next asset's
    const std::string prefix = "https://github.com/Dev-gu/Riptide/releases/download/";
    if (url.compare(0, prefix.size(), prefix) != 0 || url.find("..") != std::string::npos) return fail(job, "the zip's address isn't Riptide's GitHub");
    if (digest.compare(0, 7, "sha256:") != 0 || digest.size() != 71) return fail(job, "GitHub gave no checksum for the zip, so it wasn't installed");
    digest.erase(0, 7);

    // 2. the download
    wchar_t tmp[MAX_PATH];
    std::wstring base = job.tempDir;
    if (base.empty()) {
        const DWORD n = GetTempPathW(MAX_PATH, tmp);
        if (!n || n >= MAX_PATH) return fail(job, "no temp folder");
        base = tmp;
    }
    if (base.back() != L'\\') base += L'\\';
    const std::wstring stage = base + L"Riptide-update\\";
    removeTree(stage);
    makeDirs(stage);
    const std::wstring zip = stage + wide(zipName);
    HANDLE f = CreateFileW(zip.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return fail(job, "couldn't write the download to the temp folder");
    say(job, "downloading v%s (%s)", ver.c_str(), job.flavor.c_str());
    const int dl = get(job, L"github.com", wide(url.substr(18)), nullptr, f, 64u << 20, false);
    CloseHandle(f);
    if (dl != 200) {
        removeTree(stage);
        return fail(job, "the download didn't finish (try again)");
    }
    if (sha256(zip) != digest) {
        removeTree(stage);
        return fail(job, "the download doesn't match GitHub's checksum, so it wasn't installed");
    }

    // 3. unpack
    say(job, "unpacking v%s", ver.c_str());
    const std::wstring out = stage + L"files\\";
    makeDirs(out);
    if (!unzip(zip, out)) {
        removeTree(stage);
        return fail(job, "couldn't unpack the zip (Windows' tar.exe is missing or failed)");
    }
    const std::wstring src = out + L"mods\\";
    if (!exists(src + L"Riptide.asi") || !isDir(src + L"Riptide")) {
        removeTree(stage);
        return fail(job, "the zip isn't laid out as expected; nothing was changed");
    }

    // 4. install
    say(job, "installing v%s", ver.c_str());
    const std::wstring dir = job.modsDir;
    int copied = 0, failed = 0;
    copyTree(src + L"Riptide\\", dir + L"Riptide\\", &copied, &failed);
    const std::wstring backupDir = dir + L"Riptide\\backup\\";
    makeDirs(backupDir);
    const std::wstring asi = dir + L"Riptide.asi", old = backupDir + L"Riptide-" + wide(job.current) + L".asi.bak";
    if (exists(asi) && !MoveFileExW(asi.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        removeTree(stage);
        return fail(job, "couldn't move the running Riptide.asi aside; nothing else was changed");
    }
    if (!CopyFileW((src + L"Riptide.asi").c_str(), asi.c_str(), FALSE)) {
        MoveFileExW(old.c_str(), asi.c_str(), MOVEFILE_REPLACE_EXISTING);
        removeTree(stage);
        return fail(job, "couldn't copy the new Riptide.asi; the old one is back");
    }
    // ViceHook.dll: vodka and darner zips carry it in mods\, larp's in bin\ (next to the game's mods folder).
    std::wstring hookNew = src + L"ViceHook.dll", hookOld = dir + L"ViceHook.dll";
    if (!exists(hookNew)) {
        hookNew = out + L"bin\\ViceHook.dll";
        hookOld = dir + L"..\\bin\\ViceHook.dll";
    }
    const bool hookDiffers = exists(hookNew) && exists(hookOld) && !sameFile(hookNew, hookOld);
    removeTree(stage);

    if (failed) {
        say(job, "v%s installed, but %d data files couldn't be replaced: restart the game, then Install Update again", ver.c_str(), failed);
    } else if (hookDiffers) {
        say(job, "v%s installed: close the game, copy ViceHook.dll from the v%s zip by hand, then start it", ver.c_str(), ver.c_str());
    } else {
        say(job, "v%s installed: restart the game to use it", ver.c_str());
    }
    if (job.log) {
        char line[200];
        snprintf(line, sizeof line, "update: %d data files copied; the old Riptide.asi is in Riptide\\backup", copied);
        job.log(line);
    }
    g_phase.store(int(Phase::Installed));
    return true;
}

bool start(const Job& job) {
    int idle = int(Phase::Idle), failed = int(Phase::Failed);
    if (!g_phase.compare_exchange_strong(idle, int(Phase::Working)) && !g_phase.compare_exchange_strong(failed, int(Phase::Working)))
        return false;  // running, or installed already (one install a game start)
    g_job = job;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &g_self)) {
        g_phase.store(int(Phase::Idle));
        return false;
    }
    HANDLE t = CreateThread(nullptr, 256 * 1024, worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!t) {
        FreeLibrary(g_self);
        g_phase.store(int(Phase::Idle));
        return false;
    }
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(t);
    return true;
}

Phase phase() { return Phase(g_phase.load()); }
std::string message() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_message;
}
}  // namespace selfupdate
