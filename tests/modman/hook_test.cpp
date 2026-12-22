// The pause menu's two hooks, tried on stand-ins that start with the game's own bytes: the menu goes in, the rows work on
// real files, everything else passes through, and unloading puts the bytes back.
// hook_test.exe <pause_menu_main.rbf>, run in <scratch>\ with a mods\ folder. Linked with /FORCE:UNRESOLVED: the menu
// page's calls are never made here.
#include "../../src/modman.cpp"

#include <fstream>
#include <iterator>

#include "../../src/rbf.h"

static uint8_t* g_image;
static struct { const uint8_t* data; uint64_t size; } g_got;
void* getGameBase() { return g_image; }
uint32_t getGameVersion() { return KEROSENE_GAME_BUILD; }
namespace util {
void log(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
void notify(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
std::wstring moduleDir() { return L"mods\\"; }
std::string utf8Prefix(const std::string& s, size_t n) { return s.substr(0, n); }
}  // namespace util

static int bad = 0;
static void check(bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static bool there(const wchar_t* p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

int wmain(int, wchar_t** av) {
    g_image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1C00000, MEM_RESERVE, PAGE_NOACCESS));
    for (uintptr_t at : {modman::kReadDocument, modman::kPostEvent}) VirtualAlloc(g_image + at, 0x100, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    uint8_t* r = g_image + modman::kReadDocument;
    memcpy(r, modman::kReadSig, 19);
    // mov rax,&g_got; mov [rax],r8; mov [rax+8],r9; add rsp,138h; pop rbx,rdi,rsi,r14; ret
    const uint8_t rb[] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0x4C, 0x89, 0x00, 0x4C, 0x89, 0x48, 0x08, 0x48, 0x81, 0xC4, 0x38, 0x01, 0, 0, 0x5B, 0x5F, 0x5E, 0x41, 0x5E, 0xC3};
    memcpy(r + 19, rb, sizeof rb);
    void* got = &g_got;
    memcpy(r + 21, &got, 8);
    uint8_t* p = g_image + modman::kPostEvent;
    memcpy(p, modman::kPostSig, 19);
    // mov al,7; add rsp,178h; pop rbx,rbp,rdi,rsi,r12,r13,r14,r15; ret
    const uint8_t pb[] = {0xB0, 0x07, 0x48, 0x81, 0xC4, 0x78, 0x01, 0, 0, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC3};
    memcpy(p + 19, pb, sizeof pb);
    std::vector<uint8_t> before(r, r + 64), before2(p, p + 64);
    const auto read = reinterpret_cast<modman::ReadFn>(r);
    const auto post = reinterpret_cast<modman::PostFn>(p);

    std::ifstream in(av[1], std::ios::binary);
    const std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), {});
    modman::tick();
    check(modman::g_state == "Ready", "both hooks go in");
    read(nullptr, nullptr, raw.data(), int(raw.size()), "rbf", nullptr);
    modsdk::rbf::Document doc;
    check(g_got.data != raw.data() && modsdk::rbf::parse(g_got.data, size_t(uint32_t(g_got.size)), doc, nullptr) &&
              modsdk::rbf::find_named(doc.root, "SS_Modsdk_Page_0"), "the game gets its pause menu with the mod in it");
    const uint8_t other[16] = "RBF0 other doc";
    read(nullptr, nullptr, other, 16, "rbf", nullptr);
    check(g_got.data == other && uint32_t(g_got.size) == 16, "another layout passes through untouched");
    uint32_t e[3] = {0xBB5C7348, 1, pm::name_hash(pm::event_name(0, 0))};
    check(post(nullptr, pm::kChannel, e) == 1 && there(L"mods\\One.asi.disabled"), "Enabled turns the mod off");
    post(nullptr, pm::kChannel, e);
    check(there(L"mods\\One.asi"), "and on");
    uint32_t del[3] = {0xB841988C, 0, pm::name_hash(pm::event_name(0, 2))}, sure[3] = {0xBB5C7348, 1, pm::name_hash(pm::event_name(0, 1))};
    post(nullptr, pm::kChannel, del);
    check(there(L"mods\\One.asi"), "Delete without Allow Delete does nothing");
    post(nullptr, pm::kChannel, sure);
    post(nullptr, pm::kChannel, del);
    check(!there(L"mods\\One.asi") && there(L"mods\\Deleted Mods"), "Delete after Allow Delete deletes");
    uint32_t game[3] = {0xB841988C, 0, 99};
    check(post(nullptr, pm::kChannel, game) == 7 && post(nullptr, 5, e) == 7, "the game's own events reach the game");
    read(nullptr, nullptr, raw.data(), int(raw.size()), "rbf", nullptr);
    check(modman::g_rows.empty() && g_got.data != raw.data(), "with no mods left the menu still builds");
    modman::tick();
    modman::shutdown(false);
    check(memcmp(r, before.data(), 64) == 0 && memcmp(p, before2.data(), 64) == 0, "unloading puts the game's bytes back");
    read(nullptr, nullptr, raw.data(), int(raw.size()), "rbf", nullptr);
    check(g_got.data == raw.data(), "and its own pause menu");
    printf("%s\n", bad ? "FAILED" : "ALL PASS");
    fflush(stdout);
    return bad != 0;
}
