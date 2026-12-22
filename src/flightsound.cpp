// Riptide Flight's sounds (1.20.1): wind that grows with your speed, the roar of a boost, and the take-off, whoosh and
// landings. The same recordings as in the desktop app (src/sounds, made by tools/gen_flight_sounds.py), played by the same
// rules (its sound.js), through XAudio2 next to the game's own sound.
//
// The wind is handed over a tenth of a second at a time from tick(), kSlices ahead so a slow frame leaves no gap in it:
// when the game stops calling (paused, loading, or Riptide taken out), it runs dry by itself. The samples and the player are kept for as long as the game runs, so nothing
// still playing ever reads memory that is gone.
#include "kerosene.h"

#include <xaudio2.h>

#include <atomic>
#include <cmath>
#include <thread>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace flightsound {
namespace {
constexpr int kRate = 32000, kSlice = kRate / 10, kSlices = 8;
// Everything at once must stay under full scale, or it crackles (1.20.4): room on the output, the wind steps back while a
// whoosh or a landing plays, and sounds on top of each other are each a little quieter. The app has the same (sound.js).
constexpr float kRoom = .62f, kStepBack = .45f, kTogether = .6f;
constexpr int kFirst = 2001;  // Riptide.rc: 2001 wind, 2002 rush, the Sound list, then the laser
struct Clip { const int16_t* at = nullptr; uint32_t n = 0; };
Clip g_clip[3 + kSounds];  // wind, rush, the Sound list, the laser eyes' hum
IXAudio2* g_engine = nullptr;
struct Loop { IXAudio2SourceVoice* v = nullptr; uint32_t at = 0; float vol = 0, rate = 1; } g_loop[3];
IXAudio2SourceVoice* g_once[8] = {};
float g_back = 0;  // 1 as a sound starts, then fading: how far the wind has stepped back
std::atomic<int> g_state{0};  // 0 not asked for, 1 starting, 2 ready, 3 no sound here
double g_was = 0;

// The samples of a .wav: its data chunk, and nothing after it. A file can carry more (a content tag of 5.7 KB behind ours);
// until 1.20.5 that was played too, a tenth of a second of loud noise each time round: the crackling.
bool samples(const void* file, DWORD size, const void** at, DWORD* bytes) {
    const auto* p = static_cast<const char*>(file);
    if (size < 12 || std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) return false;
    for (uint64_t i = 12; i + 8 <= size;) {
        uint32_t n = 0;
        std::memcpy(&n, p + i + 4, 4);
        if (std::memcmp(p + i, "data", 4) == 0) {
            *at = p + i + 8, *bytes = DWORD(std::min<uint64_t>(n, size - i - 8)) & ~1u;
            return *bytes > 0;
        }
        i += 8 + uint64_t(n) + (n & 1);
    }
    return false;
}
bool load(int i) {
    const HMODULE me = reinterpret_cast<HMODULE>(&__ImageBase);
    const HRSRC r = FindResourceW(me, MAKEINTRESOURCEW(kFirst + i), MAKEINTRESOURCEW(10));
    const HGLOBAL h = r ? LoadResource(me, r) : nullptr;
    const DWORD size = r ? SizeofResource(me, r) : 0;
    const void* p = h ? LockResource(h) : nullptr;
    const void* at = nullptr;
    DWORD bytes = 0;
    if (!p || !samples(p, size, &at, &bytes)) return false;
    auto* copy = static_cast<int16_t*>(HeapAlloc(GetProcessHeap(), 0, bytes));
    if (!copy) return false;
    std::memcpy(copy, at, bytes);
    g_clip[i] = {copy, uint32_t(bytes / 2)};
    return true;
}
bool start() {
    for (int i = 0; i < 3 + kSounds; ++i)
        if (!load(i)) return false;
    using Create = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
    const HMODULE dll = LoadLibraryExW(L"xaudio2_9.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = dll ? reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(dll, "XAudio2Create"))) : nullptr;
    if (!create) return false;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // this thread is only for this
    IXAudio2MasteringVoice* out = nullptr;
    if (FAILED(create(&g_engine, 0, XAUDIO2_DEFAULT_PROCESSOR)) || FAILED(g_engine->CreateMasteringVoice(&out)) || FAILED(out->SetVolume(kRoom))) return false;
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_PCM, f.nChannels = 1, f.nSamplesPerSec = kRate, f.wBitsPerSample = 16, f.nBlockAlign = 2, f.nAvgBytesPerSec = kRate * 2;
    for (Loop& l : g_loop)
        if (FAILED(g_engine->CreateSourceVoice(&l.v, &f, 0, 4.f)) || FAILED(l.v->Start())) return false;
    for (auto& v : g_once)
        if (FAILED(g_engine->CreateSourceVoice(&v, &f, 0, 4.f))) return false;
    return true;
}
float ramp(float a, float b, float v) {
    const float t = std::fmax(0.f, std::fmin(1.f, (v - a) / (b - a)));
    return t * t * (3.f - 2.f * t);
}
// Flight Sounds, 0..2: over 100% it grows slower, so it stays clean.
float master(float v) { return v <= 1.f ? v : 1.f + (v - 1.f) * .4f; }
UINT32 queued(IXAudio2SourceVoice* v) {
    XAUDIO2_VOICE_STATE s{};
    v->GetState(&s, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    return s.BuffersQueued;
}
void feed(Loop& l, const Clip& c) {
    for (UINT32 q = queued(l.v); q < UINT32(kSlices); ++q) {
        XAUDIO2_BUFFER b{};
        const uint32_t n = std::min<uint32_t>(kSlice, c.n - l.at);
        b.AudioBytes = n * 2, b.pAudioData = reinterpret_cast<const BYTE*>(c.at + l.at);
        if (FAILED(l.v->SubmitSourceBuffer(&b))) return;
        l.at = (l.at + n) % c.n;
    }
}
}  // namespace

float g_volume = 1.f;

void ready() {
    int none = 0;
    if (!g_state.compare_exchange_strong(none, 1)) return;
    std::thread([] {
        const bool ok = start();
        util::log("flight sounds: %s", ok ? "ready" : "none (no sound output, or no XAudio2)");
        g_state.store(ok ? 2 : 3);
    }).detach();
}

void play(Sound which, float volume, float rate) {
    if (g_state.load() != 2 || g_volume <= 0.f || volume <= .01f) return;
    IXAudio2SourceVoice* v = nullptr;  // one that has finished: cutting a sound off is a click
    int others = 0;
    for (IXAudio2SourceVoice* o : g_once) {
        if (queued(o)) ++others;
        else if (!v) v = o;
    }
    if (!v) return;
    const Clip& c = g_clip[2 + int(which)];
    XAUDIO2_BUFFER b{};
    b.Flags = XAUDIO2_END_OF_STREAM, b.AudioBytes = c.n * 2, b.pAudioData = reinterpret_cast<const BYTE*>(c.at);
    v->SetVolume(std::fmin(volume, 1.f) * master(g_volume) / (1.f + kTogether * float(others)));
    v->SetFrequencyRatio(rate);
    if (SUCCEEDED(v->SubmitSourceBuffer(&b))) v->Start(), g_back = 1.f;
}

// speed: m/s. turn: deg/s. air: 1 flying, 0 on the ground.
void wind(float speed, float turn, float air, double now) {
    if (g_state.load() != 2) return;
    const float dt = std::fmin(.1f, std::fmax(0.f, float(now - g_was))), k = 1.f - std::exp(-6.f * dt), tight = std::fmin(1.f, std::fabs(turn) / 135.f);
    g_was = now;
    g_back *= std::exp(-1.8f * dt);
    const float vol[2] = {air * (.10f + .60f * ramp(3, 45, speed)) * (1.f - .35f * ramp(60, 160, speed)), air * (.85f * ramp(26, 130, speed) + .2f * tight * ramp(26, 60, speed))};
    const float rate[2] = {.75f + .6f * ramp(5, 120, speed) + .1f * tight, .85f + .45f * ramp(40, 165, speed) + .08f * tight};
    for (int i = 0; i < 2; ++i) {
        Loop& l = g_loop[i];
        l.vol += (vol[i] - l.vol) * k, l.rate += (rate[i] - l.rate) * k;
        if (l.vol < .002f && vol[i] <= 0.f) continue;  // silent: runs dry
        if (!queued(l.v)) l.vol = 0;  // it ran dry: back in softly
        l.v->SetVolume(l.vol * master(g_volume) * (1.f - kStepBack * g_back));
        l.v->SetFrequencyRatio(l.rate);
        feed(l, g_clip[i]);
    }
}
void laser(bool on, double now) {
    static double was = 0;
    if (g_state.load() != 2) return;
    const float dt = std::fmin(.1f, std::fmax(0.f, float(now - was)));
    was = now;
    Loop& l = g_loop[2];
    l.vol += ((on ? .55f : 0.f) - l.vol) * (1.f - std::exp(-(on ? 30.f : 12.f) * dt));
    if (l.vol < .002f && !on) return;  // silent: runs dry
    l.v->SetVolume(l.vol * master(g_volume));
    feed(l, g_clip[2 + kSounds]);
}
}  // namespace flightsound
