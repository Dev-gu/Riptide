// Riptide: Spotify Radio - switches for the separate "LARP Spotify Radio" mod by Alex Guale Munoz and contributors
// (github.com/alexguale0508/LARP-SpotifyRadio, GPL-3.0). That mod puts Spotify on the WKTT station as its own plugin
// (zSpotifyRadioTrial.dll) with its own sound program (SpotifySpatialAudio.exe). None of its code is in here: Riptide
// only renames its plugin file (so it loads or doesn't at the next start), mutes or turns its program in the Windows
// volume mixer (at once), presses the media keys, and reads the song name it publishes.
#include "core.h"

#include <atomic>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>

#include "kerosene.h"
#include "persist.h"

#pragma comment(lib, "ole32.lib")

namespace spotify {
namespace {

const wchar_t* const kPlugin = L"zSpotifyRadioTrial.dll";
const wchar_t* const kPluginOff = L"zSpotifyRadioTrial.dll.off";
const wchar_t* const kHelper = L"SpotifySpatialAudio.exe";

bool g_on = false;          // the menu's switch: follows the plugin file's name
float g_volume = 100.f;     // percent, in the Windows mixer
bool g_pausedByUs = false;  // Off paused the music: On plays it again
double g_next = 0;

const persist::Reg kSaved([] { persist::addFloat("spotify_volume", &g_volume, 0.f, 100.f); });

std::wstring path(const wchar_t* name) { return util::moduleDir() + L"\\" + name; }
bool pluginOn() { return util::fileExists(path(kPlugin)); }
bool installed() { return pluginOn() || util::fileExists(path(kPluginOff)); }

// What the plugin shares while it runs: whether the radio is heard, and the song.
struct Shared {
    uint32_t magic;
    volatile LONG active;
    volatile LONG64 tick;
    volatile LONG sequence;
    uint32_t titleSize, artistSize;
    volatile LONG pauseStatus;
    char title[192], artist[192];
};
constexpr uint32_t kMagic = 0x53505231;

struct Now {
    bool running = false, heard = false;
    std::string title, artist;
};
Now readNow() {
    Now n;
    const std::wstring name = L"Local\\LarpSpotifyRadio-" + std::to_wstring(GetCurrentProcessId());
    const HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str());
    if (!map) return n;
    if (auto* s = static_cast<const Shared*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(Shared)))) {
        if (s->magic == kMagic) {
            n.running = true;
            n.heard = s->active != 0;
            const LONG seq = s->sequence;
            if (seq && !(seq & 1) && s->titleSize < sizeof(s->title) && s->artistSize < sizeof(s->artist)) {
                n.title.assign(s->title, s->titleSize);
                n.artist.assign(s->artist, s->artistSize);
                if (s->sequence != seq) n.title.clear(), n.artist.clear();  // being written
            }
        }
        UnmapViewOfFile(s);
    }
    CloseHandle(map);
    return n;
}

// ---- The sound program in the Windows volume mixer. COM, so on a thread of its own; it keeps this file loaded until
// it's done (a hot reload may come at any time).
std::atomic<bool> g_busy{false};
std::atomic<int> g_told{-1};  // what the mixer was last told (see wanted()); -1: nothing yet

template <typename T> void drop(T*& p) { if (p) p->Release(); p = nullptr; }

bool isHelper(DWORD pid) {
    const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t image[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    const bool ok = QueryFullProcessImageNameW(h, 0, image, &size) != FALSE;
    CloseHandle(h);
    const wchar_t* slash = ok ? wcsrchr(image, L'\\') : nullptr;
    return slash && _wcsicmp(slash + 1, kHelper) == 0;
}

int setMixer(bool mute, float volume) {
    int set = 0;
    IMMDeviceEnumerator* devices = nullptr;
    IMMDeviceCollection* list = nullptr;
    UINT count = 0;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) &&
        SUCCEEDED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list)))
        list->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* device = nullptr;
        IAudioSessionManager2* manager = nullptr;
        IAudioSessionEnumerator* sessions = nullptr;
        int n = 0;
        if (SUCCEEDED(list->Item(i, &device)) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) &&
            SUCCEEDED(manager->GetSessionEnumerator(&sessions)))
            sessions->GetCount(&n);
        for (int k = 0; k < n; ++k) {
            IAudioSessionControl* control = nullptr;
            IAudioSessionControl2* control2 = nullptr;
            ISimpleAudioVolume* level = nullptr;
            DWORD pid = 0;
            if (SUCCEEDED(sessions->GetSession(k, &control)) && SUCCEEDED(control->QueryInterface(IID_PPV_ARGS(&control2))) &&
                SUCCEEDED(control2->GetProcessId(&pid)) && pid && isHelper(pid) &&
                SUCCEEDED(control->QueryInterface(IID_PPV_ARGS(&level)))) {
                if (SUCCEEDED(level->SetMute(mute, nullptr)) && SUCCEEDED(level->SetMasterVolume(volume, nullptr))) ++set;
            }
            drop(level); drop(control2); drop(control);
        }
        drop(sessions); drop(manager); drop(device);
    }
    drop(list); drop(devices);
    return set;
}

// Mute and volume as one number, so a thread that finishes late can't pass for the newest wish.
int wanted() { return (g_on ? 0 : 1000) + int(std::clamp(g_volume, 0.f, 100.f) + 0.5f); }

struct Ask { HMODULE self; int want; };
DWORD WINAPI mixerThread(void* p) {
    const Ask ask = *static_cast<Ask*>(p);
    delete static_cast<Ask*>(p);
    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
        if (setMixer(ask.want >= 1000, float(ask.want % 1000) / 100.f) > 0) g_told = ask.want;
        CoUninitialize();
    }
    g_busy = false;
    FreeLibraryAndExitThread(ask.self, 0);
}

void tellMixer() {
    if (g_busy.exchange(true)) return;
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&mixerThread), &self)) { g_busy = false; return; }
    Ask* ask = new Ask{self, wanted()};
    const HANDLE t = CreateThread(nullptr, 0, mixerThread, ask, 0, nullptr);
    if (t) { CloseHandle(t); return; }
    delete ask;
    g_busy = false;
    FreeLibrary(self);
}

void mediaKey(WORD vk) {
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = vk;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

std::string status() {
    if (!installed()) return "not installed";
    const bool running = readNow().running;
    if (g_on) return running ? "on" : "on at the next game start";
    return running ? "off (muted)" : "off";
}

void switched() {
    if (!installed()) {
        g_on = false;
        return util::notify("Spotify Radio isn't installed: its files go in the mods folder");
    }
    const std::wstring from = path(g_on ? kPluginOff : kPlugin), to = path(g_on ? kPlugin : kPluginOff);
    if (util::fileExists(from) && !MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        util::log("spotify: renaming the plugin failed (%lu)", GetLastError());
        g_on = !g_on;
        return util::notify("Spotify Radio couldn't be switched: its file is in use");
    }
    const Now n = readNow();
    if (!g_on && n.heard) { mediaKey(VK_MEDIA_PLAY_PAUSE); g_pausedByUs = true; }
    else if (g_on && g_pausedByUs) { mediaKey(VK_MEDIA_PLAY_PAUSE); g_pausedByUs = false; }
    g_next = 0;
    util::log("spotify: switched %s (plugin %s)", g_on ? "on" : "off", n.running ? "running" : "not running");
    if (g_on) util::notify(n.running ? "Spotify Radio on: tune to WKTT" : "Spotify Radio on from the next game start");
    else util::notify(n.running ? "Spotify Radio off: muted now, WKTT is back at the next game start" : "Spotify Radio off");
}

}  // namespace

// Every frame; looks once a second, and starts a thread only while the mixer hasn't been told the newest wish. Off is
// told again every few seconds: the sound program opens a new mixer entry when the output changes.
void tick(double now) {
    if (now < g_next) return;
    g_next = now + (g_on ? 1.0 : 5.0);
    if ((g_on && g_told == wanted()) || !installed() || !readNow().running) return;
    tellMixer();
}

int buildMenu() {
    g_on = pluginOn();
    const int id = ui::create("Spotify Radio", "spotify");
    ui::Menu& m = ui::get(id);
    m.toggle("Spotify Radio", &g_on, "Your Spotify on the WKTT station (the separate Spotify Radio mod). Off mutes it at once, and "
             "WKTT comes back at the next game start.", [] { switched(); });
    m.info("Status", "The station is put in when the game starts, so a switch from off to on may need a restart.", [] { return status(); });
    m.info("Song", "The song Spotify is on. The radio wheel shows it too.", [] {
        const Now n = readNow();
        return n.title.empty() ? std::string("-") : n.artist.empty() ? n.title : n.title + " - " + n.artist;
    });
    m.action("Play / Pause", "The Play key of your keyboard, for Spotify.", [] { mediaKey(VK_MEDIA_PLAY_PAUSE); });
    m.action("Next Song", "Skips to the next song.", [] { mediaKey(VK_MEDIA_NEXT_TRACK); });
    m.action("Previous Song", "Back to the start of the song, or the one before.", [] { mediaKey(VK_MEDIA_PREV_TRACK); });
    m.real("Volume", &g_volume, 0.f, 100.f, 5.f, "%.0f%%", "How loud the station is (its entry in the Windows volume mixer).",
           [] { g_next = 0; });
    return id;
}
}  // namespace spotify
