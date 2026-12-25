// Riptide - the laser eyes' beams (1.20.6): light of Riptide's own inside the game's picture. Nothing is laid over the
// screen and nothing is put into the world: right after the game's upscaler (DLSS or Ray Reconstruction) has made the
// frame, before the game's bloom, exposure and colours, a shader of Riptide's (laser_hlsl.h) adds the beams to it as light
// in three dimensions. It reads the scene's own depth, so your head, people and walls hide what is behind them, and the
// surfaces round the beams are lit. The game's glow, frame generation and screenshots then treat them as its own.
//
// How: the layer runs the upscaler through NVSDK_NGX_D3D12_EvaluateFeature, whose parameters name the picture it made
// ("Output", where a compute shader may write) and the depth ("Depth", where it may read). Riptide calls it as it was and
// records its two dispatches on the same command list after it; a caller has to set its own state again after an
// upscaler anyway. The camera is the frame the game draws with (camfov.cpp: matrix, field of view, near and far planes).
// Without DLSS there is no such place: the lights, sparks and burns are still there, and the menu says so.
#include "kerosene.h"
#include "laser_hlsl.h"

#include <d3d12.h>
#include <d3dcommon.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace laser {
namespace {
Look g_look;

Vector3 v3(float x, float y, float z) { return game::vec(x, y, z); }
Vector3 add(Vector3 a, Vector3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 sub(Vector3 a, Vector3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
Vector3 mul(Vector3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float len(Vector3 a) { return std::sqrt(dot(a, a)); }

// ---- the shader's numbers (laser_hlsl.h's cbuffer) ----
struct F4 { float x = 0, y = 0, z = 0, w = 0; };
constexpr int kTrail = 64;
struct Numbers {
    F4 right, up, fwd, size, grid, eye[2], hit, normal, look, cloud, count, ring, ringSize, ringMore, boom, boomWay, area, trail[kTrail];
};
F4 f4(Vector3 v, float w) { return {v.x, v.y, v.z, w}; }

std::mutex g_lock;
Numbers g_now;               // what the next frame draws
bool g_show = false;
ULONGLONG g_shown = 0;       // when the script said so last: nothing is drawn once it stops (paused, loading)
std::atomic<ULONGLONG> g_drawn{0};
std::atomic<bool> g_failed{false};
std::atomic<int> g_said{0};

template <class... A> void say(const char* f, A... a) {
    if (g_said.fetch_add(1) < 24) util::log(f, a...);
}

// ---- the upscaler's parameters (NVIDIA's nvsdk_ngx_params.h: the order is the layout) ----
struct NgxParams {
    virtual void Set(const char*, unsigned long long) = 0;
    virtual void Set(const char*, float) = 0;
    virtual void Set(const char*, double) = 0;
    virtual void Set(const char*, unsigned int) = 0;
    virtual void Set(const char*, int) = 0;
    virtual void Set(const char*, struct ID3D11Resource*) = 0;
    virtual void Set(const char*, ID3D12Resource*) = 0;
    virtual void Set(const char*, void*) = 0;
    virtual unsigned Get(const char*, unsigned long long*) const = 0;
    virtual unsigned Get(const char*, float*) const = 0;
    virtual unsigned Get(const char*, double*) const = 0;
    virtual unsigned Get(const char*, unsigned int*) const = 0;
    virtual unsigned Get(const char*, int*) const = 0;
    virtual unsigned Get(const char*, struct ID3D11Resource**) const = 0;
    virtual unsigned Get(const char*, ID3D12Resource**) const = 0;
    virtual unsigned Get(const char*, void**) const = 0;
    virtual void Reset() = 0;
};
bool good(unsigned r) { return (r & 0xFFF00000u) != 0xBAD00000u; }

// ---- the drawing ----
constexpr int kRing = 16;            // more frames than are ever on their way at once
constexpr UINT64 kSlot = 2048;
static_assert(sizeof(Numbers) <= kSlot, "a slot holds the shader's numbers");
struct Pipe {
    ID3D12Device* dev = nullptr;
    ID3D12RootSignature* root = nullptr;
    ID3D12PipelineState *measure = nullptr, *draw = nullptr;
    ID3D12DescriptorHeap* heap = nullptr;
    ID3D12Resource *numbers = nullptr, *mean = nullptr;
    uint8_t* map = nullptr;
#ifdef KEROSENE_LAB
    ID3D12Resource* back = nullptr;
    float* seen = nullptr;  // the brightness the shader measured, for the lab
#endif
    UINT step = 0, at = 0;
} g_pipe;  // kept for as long as the game runs: a frame on its way may still use it

ID3DBlob* compile(const char* entry) {
    using Fn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
    static const HMODULE dll = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto fn = dll ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(dll, "D3DCompile"))) : nullptr;
    if (!fn) return say("laser eyes: no d3dcompiler_47.dll"), nullptr;
    ID3DBlob *code = nullptr, *err = nullptr;
    const HRESULT hr = fn(kLaserHlsl, sizeof kLaserHlsl - 1, "laser", nullptr, nullptr, entry, "cs_5_1", 1u << 15, 0, &code, &err);
    if (FAILED(hr)) say("laser eyes: shader %s: %08lX %s", entry, (unsigned long)hr, err ? static_cast<const char*>(err->GetBufferPointer()) : "");
    if (err) err->Release();
    return SUCCEEDED(hr) ? code : nullptr;
}
bool buffer(ID3D12Device* d, D3D12_HEAP_TYPE type, UINT64 size, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, ID3D12Resource** out) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = type;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, rd.Width = size, rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1, rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR, rd.Flags = flags;
    return SUCCEEDED(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(out)));
}
// The shaders and the memory they need, once; on a thread of its own, so no frame waits for the compiler.
std::atomic<int> g_built{0};  // 1 being made, 2 ready
bool build(ID3D12Device* d) {
    ID3DBlob *m = compile("Measure"), *w = compile("Draw");
    if (!m || !w) return false;
    D3D12_DESCRIPTOR_RANGE range[2]{};
    range[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV, range[0].NumDescriptors = 1;
    range[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV, range[1].NumDescriptors = 1, range[1].OffsetInDescriptorsFromTableStart = 1;
    D3D12_ROOT_PARAMETER p[3]{};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, p[1].DescriptorTable.NumDescriptorRanges = 2, p[1].DescriptorTable.pDescriptorRanges = range;
    p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV, p[2].Descriptor.ShaderRegister = 1;
    D3D12_ROOT_SIGNATURE_DESC rd{};
    rd.NumParameters = 3, rd.pParameters = p;
    const HMODULE dll = GetModuleHandleW(L"d3d12.dll");
    const auto serialize = dll ? reinterpret_cast<HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**)>(
                                     reinterpret_cast<void*>(GetProcAddress(dll, "D3D12SerializeRootSignature"))) : nullptr;
    ID3DBlob *sig = nullptr, *err = nullptr;
    if (!serialize || FAILED(serialize(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) return false;
    if (FAILED(d->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&g_pipe.root)))) return false;
    sig->Release();
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
    cd.pRootSignature = g_pipe.root;
    cd.CS = {m->GetBufferPointer(), m->GetBufferSize()};
    if (FAILED(d->CreateComputePipelineState(&cd, __uuidof(ID3D12PipelineState), reinterpret_cast<void**>(&g_pipe.measure)))) return false;
    cd.CS = {w->GetBufferPointer(), w->GetBufferSize()};
    if (FAILED(d->CreateComputePipelineState(&cd, __uuidof(ID3D12PipelineState), reinterpret_cast<void**>(&g_pipe.draw)))) return false;
    m->Release(), w->Release();
    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, hd.NumDescriptors = kRing * 2, hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(d->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&g_pipe.heap)))) return false;
    if (!buffer(d, D3D12_HEAP_TYPE_UPLOAD, kRing * kSlot, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, &g_pipe.numbers)) return false;
    if (!buffer(d, D3D12_HEAP_TYPE_DEFAULT, 256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON, &g_pipe.mean)) return false;
    if (FAILED(g_pipe.numbers->Map(0, nullptr, reinterpret_cast<void**>(&g_pipe.map)))) return false;
#ifdef KEROSENE_LAB
    if (buffer(d, D3D12_HEAP_TYPE_READBACK, 256, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, &g_pipe.back)) g_pipe.back->Map(0, nullptr, reinterpret_cast<void**>(&g_pipe.seen));
#endif
    g_pipe.step = d->GetDescriptorHandleIncrementSize(hd.Type);
    g_pipe.dev = d;
    return true;
}
DWORD WINAPI buildThread(void* d) {
    const bool ok = build(static_cast<ID3D12Device*>(d));
    util::log("laser eyes: %s", ok ? "the beams' shader is ready" : "the beams' shader could not be made");
    if (!ok) g_failed = true;
    g_built = ok ? 2 : 3;
    return 0;
}

DXGI_FORMAT depthAs(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
        case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
        default: return f;
    }
}
DXGI_FORMAT pictureAs(DXGI_FORMAT f) { return f == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : f; }

bool wanted(Numbers* out) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_show || GetTickCount64() - g_shown > 250) return false;
    *out = g_now;
    return true;
}
void draw(ID3D12GraphicsCommandList* list, const NgxParams* params) {
    if (g_failed.load() || !list || !params) return;
    ID3D12Resource *out = nullptr, *depth = nullptr;
    if (!good(params->Get("Output", &out)) || !good(params->Get("Depth", &depth)) || !out || !depth) return;
    const D3D12_RESOURCE_DESC od = out->GetDesc(), dd = depth->GetDesc();
    if (od.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || od.Width < 640 || !(od.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)) return;
    if (!g_built.load()) {
        ID3D12Device* d = nullptr;
        if (FAILED(list->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&d)))) return;
        g_built = 1;
        CloseHandle(CreateThread(nullptr, 0, buildThread, d, 0, nullptr));
        say("laser eyes: the game's picture: %llux%u format %d, depth %llux%u format %d", od.Width, od.Height, int(od.Format), dd.Width, dd.Height, int(dd.Format));
        return;
    }
    static Numbers n;  // one thread records at a time (g_drawLock)
    if (g_built.load() != 2 || !wanted(&n)) return;
    unsigned gw = 0, gh = 0, hw = 1;
    if (!good(params->Get("DLSS.Render.Subrect.Dimensions.Width", &gw)) || !gw || gw > dd.Width) gw = unsigned(dd.Width);
    if (!good(params->Get("DLSS.Render.Subrect.Dimensions.Height", &gh)) || !gh || gh > dd.Height) gh = unsigned(dd.Height);
    if (!good(params->Get("DLSS.Use.HW.Depth", &hw))) hw = 1;
    static bool told = false;
    if (!told) {
        told = true;
        float pre = 0;
        params->Get("DLSS.Pre.Exposure", &pre);
        say("laser eyes: drawing: depth %ux%u in use, %s, pre-exposure %.3f, near %.3f far %.0f", gw, gh, hw ? "hardware" : "linear", pre, n.fwd.w, n.size.z);
    }
    n.size.x = float(od.Width), n.size.y = float(od.Height), n.size.w = (g_look.linear < 0 ? hw != 0 : g_look.linear == 0) ? 1.f : 0.f;
    n.grid.x = float(gw), n.grid.y = float(gh);
    n.right.w = n.up.w * n.size.x / n.size.y;
    // Only a ring: just the part of the picture it is on, instead of every pixel of it.
    UINT x0 = 0, y0 = 0, x1 = UINT(od.Width), y1 = od.Height;
    n.area = {0, 0, 1, 0};
    if (!(n.normal.w > 0.f) && !(n.count.x > 0.f) && !(n.grid.z > .5f)) {
        n.area.z = 0.f;
        if (!(n.boom.w > .002f)) {
            const auto on = [&](const F4& a) { return n.ring.x * a.x + n.ring.y * a.y + n.ring.z * a.z; };
            const float deep = on(n.fwd);
            if (!(deep > .2f)) return;
            const float px = 2.f * n.up.w / n.size.y, more = 24.f * std::max(.017f, deep * px * 1.9f);  // (how far its glow goes: laser_hlsl.h)
            const float cx = (on(n.right) / (deep * n.right.w) + 1.f) * .5f * n.size.x, cy = (1.f - on(n.up) / (deep * n.up.w)) * .5f * n.size.y;
            const float hx = (n.ringSize.x + more) / (deep * n.right.w) * .5f * n.size.x + 2.f, hy = (n.ringSize.y + more) / (deep * n.up.w) * .5f * n.size.y + 2.f;
            const float l = std::max(cx - hx, 0.f), t = std::max(cy - hy, 0.f), r = std::min(cx + hx, n.size.x), b = std::min(cy + hy, n.size.y);
            if (!(r > l) || !(b > t)) return;
            x0 = UINT(l), y0 = UINT(t), x1 = UINT(std::ceil(r)), y1 = UINT(std::ceil(b));
            n.area.x = float(x0), n.area.y = float(y0);
        }
    }
    const UINT at = g_pipe.at++ % kRing;
    std::memcpy(g_pipe.map + at * kSlot, &n, sizeof n);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = g_pipe.heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = g_pipe.heap->GetGPUDescriptorHandleForHeapStart();
    cpu.ptr += SIZE_T(at) * 2 * g_pipe.step, gpu.ptr += UINT64(at) * 2 * g_pipe.step;
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = depthAs(dd.Format), sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    g_pipe.dev->CreateShaderResourceView(depth, &sd, cpu);
    cpu.ptr += g_pipe.step;
    D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = pictureAs(od.Format), ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    g_pipe.dev->CreateUnorderedAccessView(out, nullptr, &ud, cpu);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;  // everything written so far is there before it is read
    list->ResourceBarrier(1, &b);
    list->SetDescriptorHeaps(1, &g_pipe.heap);
    list->SetComputeRootSignature(g_pipe.root);
    list->SetComputeRootConstantBufferView(0, g_pipe.numbers->GetGPUVirtualAddress() + at * kSlot);
    list->SetComputeRootDescriptorTable(1, gpu);
    list->SetComputeRootUnorderedAccessView(2, g_pipe.mean->GetGPUVirtualAddress());
    list->SetPipelineState(g_pipe.measure);
    list->Dispatch(1, 1, 1);
    list->ResourceBarrier(1, &b);
    list->SetPipelineState(g_pipe.draw);
    list->Dispatch((x1 - x0 + 7) / 8, (y1 - y0 + 7) / 8, 1);
    list->ResourceBarrier(1, &b);
#ifdef KEROSENE_LAB
    if (g_pipe.seen) {
        D3D12_RESOURCE_BARRIER c{};
        c.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, c.Transition.pResource = g_pipe.mean;
        c.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, c.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1, &c);
        list->CopyBufferRegion(g_pipe.back, 0, g_pipe.mean, 0, 4);
        std::swap(c.Transition.StateBefore, c.Transition.StateAfter);
        list->ResourceBarrier(1, &c);
    }
#endif
    g_drawn = GetTickCount64();
}
CRITICAL_SECTION g_drawLock;
void guarded(ID3D12GraphicsCommandList* list, const NgxParams* params) {
    EnterCriticalSection(&g_drawLock);
    __try {
        draw(list, params);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_failed = true;  // never again this session
    }
    LeaveCriticalSection(&g_drawLock);
}

// ---- the upscaler's call: NVIDIA's own library, and the DLSS ones it hands on to (whichever the layer calls) ----
using Evaluate = unsigned(__cdecl*)(ID3D12GraphicsCommandList*, const void*, const NgxParams*, void*);
Evaluate g_was[3] = {};
int g_hook[3] = {};
void* g_at[3] = {};
thread_local int t_deep = 0;
template <int N> unsigned __cdecl evaluate(ID3D12GraphicsCommandList* list, const void* feature, const NgxParams* params, void* progress) {
    ++t_deep;
    const unsigned r = g_was[N](list, feature, params, progress);
    if (--t_deep == 0 && good(r)) guarded(list, params);  // the outermost call: once a frame
    return r;
}
void hook(double now) {
    static double next = 0;
    if (now < next || g_failed.load()) return;
    next = now + 2.0;
    static bool lock = false;
    if (!lock) lock = true, InitializeCriticalSection(&g_drawLock);
    static const wchar_t* const kDll[3] = {L"_nvngx.dll", L"nvngx_dlssd.dll", L"nvngx_dlss.dll"};
    void* const mine[3] = {reinterpret_cast<void*>(&evaluate<0>), reinterpret_cast<void*>(&evaluate<1>), reinterpret_cast<void*>(&evaluate<2>)};
    for (int i = 0; i < 3; ++i) {
        const HMODULE m = GetModuleHandleW(kDll[i]);
        void* const f = m ? reinterpret_cast<void*>(GetProcAddress(m, "NVSDK_NGX_D3D12_EvaluateFeature")) : nullptr;
        if (!f || f == g_at[i]) continue;
        g_at[i] = f;
        HMODULE me = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&g_look), &me);
        g_hook[i] = hookInstall(me, f, mine[i], reinterpret_cast<void**>(&g_was[i]), nullptr, 0);
        util::log("laser eyes: %ls: %s", kDll[i], g_hook[i] > 0 ? "after its upscaling" : "could not be followed");
    }
}

// ---- the camera the game draws with (camfov.cpp found it) ----
struct Frame { float m[16]; float pad[4]; float fov, near_, far_; };
bool frame(Frame* f) {
    static int state = 0;
    static const uint8_t* at = nullptr;
    if (!state) {
        state = -1;
        const auto* base = static_cast<const uint8_t*>(getGameBase());
        uint32_t pe = 0, stamp = 0;
        const uint8_t* g = base + 0x053D3CD0;  // vmovss xmm0, [rip + its field of view]; ret
        uint8_t code[9] = {};
        if (base && memRead(base + 0x3C, &pe, 4) && pe < 0x1000 && memRead(base + pe + 8, &stamp, 4) && stamp == KEROSENE_GAME_BUILD && memRead(g, code, 9) &&
            code[0] == 0xC5 && code[1] == 0xFA && code[2] == 0x10 && code[3] == 0x05 && code[8] == 0xC3) {
            int32_t d = 0;
            std::memcpy(&d, code + 4, 4);
            at = g + 8 + d - 0x50, state = 1;
        } else util::log("laser eyes: no beams: this isn't game build 1.0.2.1");
    }
    if (state < 0 || !memRead(at, f, sizeof *f) || !std::isfinite(f->fov) || f->fov < 1.f || f->fov > 170.f || !(f->near_ > 0.f) || !(f->far_ > f->near_)) return false;
    int16_t cell[2];  // the position counts from the corner of a 32 m square of the map; which one is in the matrix's last number
    std::memcpy(cell, &f->m[15], 4);
    f->m[12] += 32.f * cell[0], f->m[13] += 32.f * cell[1];
    return true;
}

// ---- the script's side ----
float g_power = 0, g_reach = 0;
int g_sparks = 0;
struct Spot { Vector3 p; double at; bool first; };
std::vector<Spot> g_line;  // where they burned, oldest first
Vector3 g_burnAt{}, g_markAt{};
double g_burnLast = -10;
constexpr double kCools = 5.;
Vector3 g_eyes[3][2], g_hits[3];  // the last ticks' eyes, and what they burnt, newest first
int g_seen = 0;
Ring g_ring, g_rings[3];                      // the target's ring: the next tick's, and the last ones'
Ring g_asked;                                 // the one asked for a frame at a time
bool g_askedNow = false;
struct Boom { Vector3 at{}, way{}; float age = 0, seen = 0; } g_boom, g_booms[3];  // the sound barrier's cone of cloud
}  // namespace

Look& look() { return g_look; }
void ring(const Ring& r) { g_ring = r; }
void ring(const Vector3& at, float radius, float fill, float ground) {
    if (g_asked.seen <= 0.f) g_asked.flash = 1.f;  // a new one snaps on
    g_asked.at = at, g_asked.wide = g_asked.high = radius, g_asked.room = radius * 1.05f, g_asked.ground = ground, g_asked.heat = std::max(0.f, std::min(1.f, fill)), g_askedNow = true;
}

void boom(const Vector3& at, const Vector3& way, float age) { g_boom = {at, way, age, 1.f}; }

void clear() {
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_show = false;
    }
    pfx::stop(g_sparks);
    g_line.clear();
    g_power = g_reach = 0, g_seen = 0;
    for (Ring& r : g_rings) r = Ring{};
    g_ring = g_asked = Ring{};
    for (Boom& b : g_booms) b = Boom{};
    g_boom = Boom{};
}

// Every frame. on: they burn now, from the two eyes to `hit` (`solid`: something is there, facing `normal`).
void tick(bool on, Vector3 eyeL, Vector3 eyeR, Vector3 hit, Vector3 normal, bool solid, double now, float dt, bool along) {
    hook(now);
    for (int i = 2; i > 0; --i) g_eyes[i][0] = g_eyes[i - 1][0], g_eyes[i][1] = g_eyes[i - 1][1], g_hits[i] = g_hits[i - 1], g_rings[i] = g_rings[i - 1], g_booms[i] = g_booms[i - 1];
    g_eyes[0][0] = eyeL, g_eyes[0][1] = eyeR, g_hits[0] = hit, g_rings[0] = g_ring, g_booms[0] = g_boom, g_boom.seen = 0;
    g_asked.seen = g_askedNow ? 1.f - (1.f - g_asked.seen) * std::exp(-25.f * dt) : g_asked.seen < .01f ? 0.f : g_asked.seen * std::exp(-9.f * dt);
    g_asked.flash *= std::exp(-7.f * dt), g_askedNow = false;
    if (g_asked.seen > g_ring.seen) g_rings[0] = g_asked, g_rings[0].wide *= 1.f + .6f * g_asked.flash * g_asked.flash, g_rings[0].high = g_rings[0].wide;
    g_seen = std::min(g_seen + 1, 3);
    while (!g_line.empty() && now - g_line.front().at > kCools) g_line.erase(g_line.begin());
    const bool was = g_power > 0.f;
    g_power += ((on ? 1.f : 0.f) - g_power) * (1.f - std::exp(-(on ? 45.f : 20.f) * dt));
    if (!on && g_power < .02f) g_power = g_reach = 0.f;
    if (on && !was) g_reach = 0.f;
    g_reach += 900.f * dt;  // out of the eyes at 900 m/s
    const Vector3 mid = mul(add(eyeL, eyeR), .5f), way = sub(hit, mid);
    const float whole = std::max(len(way), .05f), got = std::min(1.f, g_reach / whole);
    const Vector3 dir = mul(way, 1.f / whole);

    // For the shader: everything round the camera of the frame the game is drawing.
    Frame f{};
    const bool any = g_power > 0.f || !g_line.empty() || g_look.debug || g_rings[0].seen > .002f || g_rings[1].seen > .002f || g_booms[0].seen > 0.f || g_booms[1].seen > 0.f;
    if (any && frame(&f)) {
        const Vector3 cam = v3(f.m[12], f.m[13], f.m[14]);
        const int then = std::max(0, std::min({g_look.lag, g_seen - 1, 2}));
        const auto& eyes = g_eyes[then];
        const Vector3 end = along ? g_hits[then] : hit;
        Numbers n;
        n.right = f4(v3(f.m[0], f.m[1], f.m[2]), 0), n.fwd = f4(v3(f.m[4], f.m[5], f.m[6]), f.near_), n.up = f4(v3(f.m[8], f.m[9], f.m[10]), std::tan(f.fov * .5f * .01745329252f));
        n.size.z = f.far_, n.grid.z = g_look.debug ? 1.f : 0.f, n.grid.w = float(std::fmod(now, 600.));
        n.eye[0] = f4(sub(eyes[0], cam), got), n.eye[1] = f4(sub(eyes[1], cam), got);
        n.hit = f4(sub(end, cam), solid ? 1.f : 0.f), n.normal = f4(normal, g_power);
        n.look = {.0055f * float(g_look.width) / 100.f, 24.f * g_look.bright, float(g_look.glow) / 100.f, 14.f * float(g_look.light) / 100.f / 2.f};
        const Ring& r = g_rings[then];  // it goes with the target, which is drawn where it was then
        n.ring = f4(sub(r.at, cam), r.seen), n.ringSize = {std::max(r.wide, .05f), std::max(r.high, .05f), r.room, r.heat}, n.ringMore.x = r.flash, n.ringMore.y = r.ground - cam.z;
        const Boom& b = g_booms[then];
        n.boom = f4(sub(b.at, cam), b.seen), n.boomWay = f4(b.way, b.age);
        n.count.y = std::fmod(cam.x, 1.f), n.count.z = std::fmod(cam.y, 1.f), n.count.w = std::fmod(cam.z, 1.f);
        const size_t from = g_line.size() > size_t(kTrail) ? g_line.size() - kTrail : 0;
        Vector3 lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
        int c = 0;
        for (size_t i = from; i < g_line.size(); ++i) {
            const Vector3 p = sub(g_line[i].p, cam);
            const float heat = std::exp(-.4f * float(now - g_line[i].at)) * float(1. - (now - g_line[i].at) / kCools);
            n.trail[c++] = f4(p, g_line[i].first || i == from ? -std::max(heat, 1e-3f) : std::max(heat, 1e-3f));
            lo = v3(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)), hi = v3(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z));
        }
        if (c) n.cloud = f4(mul(add(lo, hi), .5f), len(sub(hi, lo)) * .5f + .3f);
        n.count.x = float(c);
        std::lock_guard<std::mutex> hold(g_lock);
        g_now = n, g_show = true, g_shown = GetTickCount64();
    } else {
        std::lock_guard<std::mutex> hold(g_lock);
        g_show = false;
    }

    // The game's own light and sparks go with it.
    const float t = float(now), fire = g_power * (1.f + .07f * std::sin(t * 61.f) + .05f * std::sin(t * 97.f + 1.3f)) * float(g_look.light) / 100.f;
    if (fire < .01f) return pfx::release(g_sparks);
    GRAPHICS::DRAW_LIGHT_WITH_RANGE(add(mid, mul(dir, .16f)), 255, 24, 10, 1.3f, 4.f * fire);
    for (float at : {2.5f, 7.f, 14.f})
        if (at < whole * got - 1.f) GRAPHICS::DRAW_LIGHT_WITH_RANGE(add(mid, mul(dir, at)), 255, 20, 8, 5.f, (at < 3.f ? 12.f : 28.f) * fire);
    if (!on || !solid || got < 1.f) return pfx::release(g_sparks);
    const Vector3 out = add(hit, mul(normal, .12f));
    GRAPHICS::DRAW_LIGHT_WITH_RANGE(add(hit, mul(normal, .35f)), 255, 60, 18, 7.f, 170.f * fire);
    static const uint32_t kSparks = util::joaat("ent_amb_scrape_sparks_loop");
    if (!g_look.sparks) return pfx::release(g_sparks);
    if (g_sparks <= 0) g_sparks = pfx::start(kSparks, out, 1.1f);
    else GRAPHICS::SET_PARTICLE_FX_LOOPED_OFFSETS(g_sparks, out, v3(0, 0, 0));
}

// Every frame, on what doesn't move: a line that glows as it cools, and stays dark on the ground for a while.
void burn(Vector3 hit, Vector3 normal, double now) {
    if (!g_look.scorch) return;
    const float moved = len(sub(hit, g_burnAt));
    const bool first = g_line.empty() || now - g_burnLast > .15 || moved > 4.f;
    g_burnLast = now;
    if (first || moved > .06f) {
        g_line.push_back({add(hit, mul(normal, .005f)), now, first}), g_burnAt = hit;
        if (g_line.size() > size_t(kTrail) * 2) g_line.erase(g_line.begin());
    } else g_line.back().at = now;
    // The dark burn under it: marks laid along the way, close enough to be one line; a few a frame, however fast it goes.
    const Vector3 went = sub(hit, g_markAt);
    const float far_ = len(went);
    if (!first && far_ < .13f) return;
    const int marks = first ? 1 : std::min(6, int(far_ / .13f));
    const Vector3 along = first ? (std::fabs(normal.z) > .7f ? v3(0, 1, 0) : v3(0, 0, 1)) : mul(went, 1.f / far_);
    for (int i = 0; i < marks; ++i) flightfx::scorch(sub(hit, mul(went, float(i) / marks)), normal, along, .28f, 20.f);
    g_markAt = hit;
}

std::string state() {
    if (g_failed.load()) return "switched off after a fault";
    if (GetTickCount64() - g_drawn.load() < 1000) return "on";
    return g_built.load() == 2 ? "ready" : g_hook[0] > 0 || g_hook[1] > 0 || g_hook[2] > 0 ? "ready to try" : "needs DLSS on";
}
void labDump() {
    Frame f{};
    const bool ok = frame(&f);
    util::log("lab: laser: %s, power %.2f, line %d, frame %d fov %.1f near %.3f far %.0f lag %d linear %d bright %.2f debug %d", state().c_str(), g_power, int(g_line.size()), int(ok), f.fov,
              f.near_, f.far_, g_look.lag, g_look.linear, g_look.bright, int(g_look.debug));
    util::log("lab: laser: right %.3f %.3f %.3f  ahead %.3f %.3f %.3f  up %.3f %.3f %.3f  at %.2f %.2f %.2f", f.m[0], f.m[1], f.m[2], f.m[4], f.m[5], f.m[6], f.m[8], f.m[9], f.m[10],
              f.m[12], f.m[13], f.m[14]);
#ifdef KEROSENE_LAB
    if (g_pipe.seen) util::log("lab: laser: picture brightness %.6f", *g_pipe.seen);
#endif
    const Vector3 w = CAM::GET_FINAL_RENDERED_CAM_COORD(), g = CAM::GET_GAMEPLAY_CAM_COORD();
    int32_t raw[27];
    std::memcpy(raw, &f, sizeof raw);
    util::log("lab: laser: world cam %.3f %.3f %.3f  gameplay %.3f %.3f %.3f  minus frame %.3f %.3f %.3f", w.x, w.y, w.z, g.x, g.y, g.z, w.x - f.m[12], w.y - f.m[13], w.z - f.m[14]);
    util::log("lab: laser: spare w %08X %08X %08X %08X pad %08X %08X %08X %08X", raw[3], raw[7], raw[11], raw[15], raw[16], raw[17], raw[18], raw[19]);
}
}  // namespace laser
