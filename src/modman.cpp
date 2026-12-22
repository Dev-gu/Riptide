// Riptide - the mod manager (1.18.0): the mods in the mods folder, each with on, off and delete, in two places:
//   - the game's own pause menu (Pause > Mods), built into its layout as the game reads it (pause_menu.h, mod-sdk);
//   - Riptide's Main Menu > Mod Manager, which lists every mod.
// Plugins don't tick while the game is paused, so the pause menu's rows are answered on the game's interface thread:
// only files are touched there, and messages wait for the next tick. A change takes effect when the plugins reload
// (Insert) or at the next start.
#include "kerosene.h"
#include "modman.h"
#include "pause_menu.h"

#include <intrin.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

#include <atomic>
#include <mutex>

namespace pm = modsdk::pause_menu;

namespace modman {
namespace {
constexpr uintptr_t kReadDocument = 0x9DF920;  // reads a layout held in memory (mod-sdk's find, build 1.0.2.1)
constexpr uintptr_t kPostEvent = 0x1B96760;    // posts an interface event
constexpr size_t kCopied = 19;                 // whole instructions at the start of both, none position dependent
const uint8_t kReadSig[kCopied] = {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x38, 0x01, 0x00, 0x00, 0x41, 0x81, 0x38, 0x50, 0x53, 0x49, 0x4E};
const uint8_t kPostSig[kCopied] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x78, 0x01, 0x00, 0x00};
// The pause menu's pages don't scroll: the newest mods get a row there, Riptide's page has them all.
constexpr size_t kPauseMods = 7;

using ReadFn = void(__fastcall*)(void*, void*, const uint8_t*, int, const char*, void*);
using PostFn = uint8_t(__fastcall*)(void*, uint32_t, const uint32_t*);

struct Hook {
    uintptr_t at = 0;
    uint8_t* stub = nullptr;  // the copied start, then a jump back; never freed (a game thread may be in it)
    uint8_t was[16] = {}, now[16] = {};
    bool in = false;
};
Hook g_read, g_post;
std::atomic<int> g_inside{0};
std::atomic<bool> g_show{true};  // Show in Pause Menu
std::string g_state = "Not yet";
bool g_tried = false;

std::mutex g_lock;  // everything below
struct Row { std::wstring stem, ext; bool on, armed; };
std::vector<pm::Page> g_pages;
std::vector<Row> g_rows;                // one per page of g_pages (none on the "No mods" page)
std::vector<uint8_t>* g_built[2] = {};  // kept for good: the game may still read the last one after a reload
int g_which = 0;
std::vector<std::string> g_say;         // for the next tick; "!" first: the log only

struct Inside {
    Inside() { ++g_inside; }
    ~Inside() { --g_inside; }
};

bool peek(uintptr_t a, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// 16 bytes of code changed at once, only if they're still what we expect.
bool swap16(uintptr_t at, const uint8_t* from, const uint8_t* to) {
    DWORD old = 0, tmp = 0;
    if ((at & 15) || !VirtualProtect(reinterpret_cast<void*>(at), 16, PAGE_EXECUTE_READWRITE, &old)) return false;
    alignas(16) long long cmp[2];
    long long want[2];
    memcpy(cmp, from, 16);
    memcpy(want, to, 16);
    const bool ok = _InterlockedCompareExchange128(reinterpret_cast<volatile long long*>(at), want[1], want[0], cmp) != 0;
    VirtualProtect(reinterpret_cast<void*>(at), 16, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), 16);
    return ok;
}
void jump(uint8_t* p, uint64_t to) {  // jmp [rip+0], 14 bytes
    const uint8_t j[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(p, j, 6);
    memcpy(p + 6, &to, 8);
}
bool prepare(Hook& h, uintptr_t at, const uint8_t* sig, uint64_t ours) {
    uint8_t code[kCopied];
    if (!peek(at, code, kCopied) || memcmp(code, sig, kCopied) != 0) return false;
    h.at = at;
    h.stub = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!h.stub) return false;
    memcpy(h.stub, code, kCopied);
    jump(h.stub + kCopied, at + kCopied);
    DWORD old = 0;
    if (!VirtualProtect(h.stub, 0x1000, PAGE_EXECUTE_READ, &old)) return false;
    FlushInstructionCache(GetCurrentProcess(), h.stub, 0x40);
    memcpy(h.was, code, 16);
    memcpy(h.now, code, 16);
    jump(h.now, ours);
    return true;
}
void put(Hook& h) { h.in = h.in || swap16(h.at, h.was, h.now); }
void takeOut(Hook& h) {
    if (h.in && swap16(h.at, h.now, h.was)) h.in = false;
}

std::string when(const std::wstring& ext) {
    return ext == L".dll" ? "Restart the game to apply it." : "Press Insert to reload the mods, or restart the game.";
}
void say(std::string s) { g_say.push_back(std::move(s)); }

// What the pause menu shows now. With g_lock held.
void makePages() {
    g_pages.clear();
    g_rows.clear();
    std::vector<Mod> mods = scan(util::moduleDir());
    if (mods.empty()) {
        pm::Page p;
        p.title = "No mods yet";
        pm::Entry e;
        e.label = "Put .asi mods in the mods folder";
        p.entries.push_back(e);
        g_pages.push_back(p);
        return;
    }
    if (mods.size() > kPauseMods) mods.resize(kPauseMods);
    for (const Mod& m : mods) {
        pm::Page p;
        p.title = util::utf8Prefix(m.name, 40);
        pm::Entry on, sure, del;
        on.kind = sure.kind = pm::Entry::Kind::Choice;
        on.label = "Enabled";
        on.choices = {"Off", "On"};
        on.index = m.on ? 1 : 0;
        sure.label = "Allow Delete";
        sure.choices = {"No", "Yes"};
        del.label = "Delete This Mod";
        p.entries = {on, sure, del};
        g_pages.push_back(std::move(p));
        g_rows.push_back({m.stem, m.ext, m.on, false});
    }
}

bool isPauseMenu(const uint8_t* d, int size) {
    if (!d || size < 8 || size > (4 << 20) || memcmp(d, "RBF0", 4) != 0) return false;
    const std::string_view s(reinterpret_cast<const char*>(d), size_t(size));
    return s.find("SCRN_PauseMenu") != s.npos && s.find("PREFAB_List_Item_Settings") != s.npos && s.find("SS_SaveGame_Index_Open") != s.npos;
}
void __fastcall readDocument(void* ctx, void* out, const uint8_t* data, int size, const char* ext, void* x) {
    Inside in;
    const auto real = reinterpret_cast<ReadFn>(g_read.stub);
    if (g_show && isPauseMenu(data, size)) {
        const std::vector<uint8_t>* use = nullptr;
        try {
            std::lock_guard<std::mutex> hold(g_lock);
            const int next = g_which ^ 1;
            std::string why;
            makePages();
            if (pm::build(data, size_t(size), g_pages, *g_built[next], &why)) {
                g_which = next;
                use = g_built[next];
                say("!mods: pause menu built with " + std::to_string(g_rows.size()) + " mod(s)");
            } else {
                g_pages.clear();
                g_rows.clear();
                say("!mods: not in the pause menu: " + why);
            }
        } catch (...) {
            use = nullptr;  // the game's own menu, untouched
        }
        if (use) return real(ctx, out, use->data(), int(use->size()), ext, x);
    }
    real(ctx, out, data, size, ext, x);
}
void act(const pm::Event& e) {  // with g_lock held
    if (e.page >= g_rows.size()) return;
    Row& r = g_rows[e.page];
    const std::string name = g_pages[e.page].title;
    if (e.entry == 0 && e.kind == pm::Event::Kind::Adjust) {
        r.on = !r.on;  // two choices that wrap: every step flips it
        const std::string why = setOn(util::moduleDir(), r.stem, r.ext, r.on);
        say(why.empty() ? name + (r.on ? " is on. " : " is off. ") + when(r.ext) : name + ": " + why);
    } else if (e.entry == 1 && e.kind == pm::Event::Kind::Adjust) {
        r.armed = !r.armed;
    } else if (e.entry == 2 && e.kind == pm::Event::Kind::Select) {
        if (!r.armed) return say(name + " was not deleted: set Allow Delete to Yes first");
        const std::string why = remove(util::moduleDir(), r.stem, r.ext);
        say(why.empty() ? name + " is deleted. " + when(r.ext) : name + ": " + why);
    }
}
uint8_t __fastcall postEvent(void* manager, uint32_t channel, const uint32_t* payload) {
    Inside in;
    if (payload && channel == pm::kChannel) {
        try {
            std::lock_guard<std::mutex> hold(g_lock);
            const pm::Event e = pm::decode(channel, payload, g_pages);
            if (e.kind != pm::Event::Kind::None) {
                act(e);
                return 1;
            }
        } catch (...) {
        }
    }
    return reinterpret_cast<PostFn>(g_post.stub)(manager, channel, payload);
}

void install() {
    g_tried = true;
    if (getGameVersion() != KEROSENE_GAME_BUILD) {
        g_state = "Not for this game version";
    } else {
        const auto base = reinterpret_cast<uintptr_t>(getGameBase());
        for (auto& b : g_built) b = new std::vector<uint8_t>;
        if (!base || !prepare(g_read, base + kReadDocument, kReadSig, reinterpret_cast<uint64_t>(&readDocument)) ||
            !prepare(g_post, base + kPostEvent, kPostSig, reinterpret_cast<uint64_t>(&postEvent))) {
            g_state = "Another mod uses it";
        } else {
            put(g_post);  // the rows' answers first, then the rows
            if (g_post.in) put(g_read);
            if (!g_read.in) takeOut(g_post);
            g_state = g_read.in ? "Ready" : "Couldn't be added";
        }
    }
    util::log("mods: pause menu: %s; %d mod(s) in the mods folder", g_state.c_str(), int(scan(util::moduleDir()).size()));
}

// ---- Riptide's own page ------------------------------------------------------------------------------------------------
int g_list = -1, g_detail = -1, g_bin = -1;
Mod g_sel;
bool g_showRow = true;
double g_deleteAsked = -1;

std::wstring iniPath() { return util::dataDir() + L"modman.ini"; }
void listRows(ui::Menu& m) {
    const std::vector<Mod> mods = scan(util::moduleDir());
    int on = 0;
    for (const Mod& mod : mods) on += mod.on ? 1 : 0;
    if (!mods.empty()) m.info("Mods", "Mods in the mods folder (Riptide and ViceHook aren't listed: they always load).",
                              [on, n = mods.size()] { return util::fmt("%d on of %zu", on, n); });
    for (const Mod& mod : mods)
        m.link(mod.name, g_detail, mod.desc.empty() ? "Turn it on or off, or delete it." : mod.desc, [mod] { g_sel = mod; g_deleteAsked = -1; })
            .val([on = mod.on] { return std::string(on ? "On" : "Off"); });
    if (mods.empty()) m.info("No mods yet", "Put .asi mods in the mods folder, next to Riptide.asi, then press Refresh.");
    m.action("Refresh", "Look in the mods folder again.", [] { ui::refresh(); });
    m.action("Open Mods Folder", "Opens the mods folder in File Explorer, to add mods (the game stays open).", [] {
        ShellExecuteW(nullptr, L"open", util::moduleDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    });
    const size_t gone = deleted(util::moduleDir()).size();
    m.link("Deleted Mods", g_bin, "Mods you deleted: put one back (it comes back switched off).")
        .val([gone] { return util::fmt("%zu", gone); });
    m.info("To Apply Changes", "Press Insert: every .asi mod is loaded again. A .dll mod needs a game restart.", [] { return std::string("Insert"); });
    m.toggle("Show in Pause Menu", &g_showRow, "The same list in the game's own pause menu, under Mods (the 7 newest mods).", [] {
         g_show = g_showRow;
         util::Ini ini;
         ini.seti("pause_menu", g_showRow ? 1 : 0);
         ini.save(iniPath(), "Riptide's mod manager");
     }).noSave();
    m.info("Pause Menu", "Whether Riptide could add Mods to the game's pause menu.", [] { return g_state; });
}
void binRows(ui::Menu& m) {
    const std::vector<Deleted> list = deleted(util::moduleDir());
    if (list.empty()) m.info("Nothing deleted", "Mods you delete here wait in mods\\Deleted Mods, to be put back.");
    for (const Deleted& d : list)
        m.action(d.name, "Put it back in the mods folder, switched off (turn it on in its page, then press Insert).", [d] {
            const std::string why = restore(util::moduleDir(), d);
            if (why.empty()) util::notify("%s is back (off): turn it on in Mod Manager", d.name.c_str());
            else util::notify("%s: %s", d.name.c_str(), why.c_str());
            ui::refresh();
        }).val([w = d.when] { return std::string("deleted ") + w; });
}
void detailRows(ui::Menu& m) {
    m.title = g_sel.name;
    m.toggle("Enabled", &g_sel.on, "Off keeps the file but stops it loading.", [] {
         const std::string why = setOn(util::moduleDir(), g_sel.stem, g_sel.ext, g_sel.on);
         if (!why.empty()) {
             g_sel.on = !g_sel.on;
             return util::notify("%s: %s", g_sel.name.c_str(), why.c_str());
         }
         util::notify("%s is %s. %s", g_sel.name.c_str(), g_sel.on ? "on" : "off", when(g_sel.ext).c_str());
     }).noSave();
    m.action("Delete", "Press twice. The mod and its folder move to mods\\Deleted Mods, so you can still get them back.", [] {
        const double now = util::now();
        if (g_deleteAsked < 0 || now - g_deleteAsked > 3.0) {
            g_deleteAsked = now;
            return util::notify("Press Delete again to delete %s", g_sel.name.c_str());
        }
        g_deleteAsked = -1;
        const std::string why = remove(util::moduleDir(), g_sel.stem, g_sel.ext);
        if (why.empty()) util::notify("%s is deleted. %s", g_sel.name.c_str(), when(g_sel.ext).c_str());
        else util::notify("%s: %s", g_sel.name.c_str(), why.c_str());
        ui::pop();
        ui::refresh();
    });
    if (!g_sel.version.empty()) m.info("Version", "From its mod.txt.", [] { return g_sel.version; });
}
}  // namespace

int buildMenu() {
    util::Ini ini;
    ini.load(iniPath());
    g_showRow = ini.geti("pause_menu", 1) != 0;
    g_show = g_showRow;
    g_list = ui::create("Mod Manager");
    g_detail = ui::create("Mod");
    g_bin = ui::create("Deleted Mods");
    for (int id : {g_list, g_detail, g_bin}) {
        ui::get(id).remember = false;
        ui::get(id).noSearch = true;
    }
    ui::get(g_list).rebuild = listRows;
    ui::get(g_detail).rebuild = detailRows;
    ui::get(g_bin).rebuild = binRows;
    return g_list;
}

void tick() {
    if (!g_tried) install();
    std::vector<std::string> said;
    {
        std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
        if (!hold || g_say.empty()) return;
        said.swap(g_say);
    }
    for (const std::string& s : said)
        if (s[0] == '!') util::log("%s", s.c_str() + 1);
        else util::notify("%s", s.c_str());
}

void shutdown(bool exiting) {
    if (exiting) return;  // the game is closing: nothing of it runs again
    takeOut(g_read);
    takeOut(g_post);
    for (int i = 0; i < 2000 && g_inside > 0; ++i) Sleep(1);
    Sleep(20);  // the last one out of our code
}
}  // namespace modman
