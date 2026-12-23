// Riptide - options that save and load by themselves (see persist.h).
#include "kerosene.h"
#include "persist.h"

#include <cmath>
#include <cstdlib>
#include <vector>

namespace persist {
namespace {
enum class Kind { Bool, Int, Float };
struct Item {
    std::string key;
    Kind kind;
    void* p;
    float mn, mx;
};
std::vector<std::function<void()>>& regs() {
    static std::vector<std::function<void()>> v;  // filled during static initialisation, any order
    return v;
}
std::vector<Item> g_items;
std::string g_saved;  // the file's values as last read or written
bool g_loaded = false, g_held = false;
double g_next = 0;

std::wstring path() { return util::dataDir() + L"options.ini"; }

std::string value(const Item& it) {
    switch (it.kind) {
        case Kind::Bool: return *static_cast<bool*>(it.p) ? "1" : "0";
        case Kind::Int: return std::to_string(*static_cast<int*>(it.p));
        case Kind::Float: return util::fmt("%.3f", *static_cast<float*>(it.p));
    }
    return "";
}

std::string snapshot() {
    std::string s;
    for (const Item& it : g_items) s += it.key + "=" + value(it) + "\n";
    return s;
}

std::vector<std::string> g_last;  // each option's value as last read or written
void mark() {
    g_saved = snapshot();
    g_last.clear();
    for (const Item& it : g_items) g_last.push_back(value(it));
}

void read(const Item& it, const std::string& v) {
    const std::string t = util::lower(util::trim(v));
    switch (it.kind) {
        case Kind::Bool:
            *static_cast<bool*>(it.p) = t == "1" || t == "true" || t == "on" || t == "yes";
            break;
        case Kind::Int: {
            char* end = nullptr;
            const long n = strtol(t.c_str(), &end, 10);
            if (end == t.c_str()) return;
            *static_cast<int*>(it.p) = int(std::max<long>(long(it.mn), std::min<long>(long(it.mx), n)));
            break;
        }
        case Kind::Float: {
            char* end = nullptr;
            const float f = strtof(t.c_str(), &end);
            if (end == t.c_str() || !std::isfinite(f)) return;
            *static_cast<float*>(it.p) = std::max(it.mn, std::min(it.mx, f));
            break;
        }
    }
}

void add(const char* key, Kind k, void* p, float mn, float mx) {
    for (const Item& it : g_items)
        if (it.key == key) return util::log("options: %s listed twice (kept the first)", key);
    g_items.push_back({key, k, p, mn, mx});
}

void save() {
    util::Ini ini;
    ini.load(path());  // keeps anything else written there
    const std::string none = "\x01";
    for (size_t i = 0; i < g_items.size(); ++i) {  // what changed since the last save, and what's kept already
        const std::string v = value(g_items[i]);
        if ((i < g_last.size() && g_last[i] != v) || ini.get(g_items[i].key, none) != none) ini.set(g_items[i].key, v);
    }
    if (ini.save(path(), "# " PRODUCT " options: saved by the menu as you change them and loaded when the game starts.\n"
                         "# Safe to edit while the game is closed. 1 = on, 0 = off; lists are the row's position from 0.\n"))
        mark();
    else
        util::log("options: couldn't write options.ini");
}
}  // namespace

Reg::Reg(std::function<void()> f) { regs().push_back(std::move(f)); }

void addBool(const char* key, bool* v) { add(key, Kind::Bool, v, 0, 1); }
void addInt(const char* key, int* v, int mn, int mx) { add(key, Kind::Int, v, float(mn), float(mx)); }
void addFloat(const char* key, float* v, float mn, float mx) { add(key, Kind::Float, v, mn, mx); }

void load() {
    if (g_loaded) return;
    g_loaded = true;
    for (auto& r : regs()) r();
    util::Ini ini, menu;
    int n = 0;
    menu.load(util::dataDir() + L"settings.ini");
    const bool wanted = menu.geti("remember_options", 1) != 0;  // Settings > Remember Options covers these too
    if (wanted && ini.load(path())) {
        const std::string none = "\x01";
        for (const Item& it : g_items) {
            const std::string v = ini.get(it.key, none);
            if (v == none) continue;
            read(it, v);
            ++n;
        }
    }
    mark();
    util::log("options: %d of %zu loaded from options.ini", n, g_items.size());
}

void tick(double now) {
    if (!g_loaded || g_held || now < g_next || !remember::enabled()) return;
    g_next = now + 0.5;
    if (snapshot() != g_saved) save();
}

void forget() {  // Forget Remembered Options: what's on stays on until the game closes, only later changes are kept
    util::Ini ini, keep;
    ini.load(path());
    for (const auto& kv : ini.kv)
        if (std::none_of(g_items.begin(), g_items.end(), [&](const Item& it) { return it.key == kv.first; })) keep.set(kv.first, kv.second);
    keep.save(path(), "# " PRODUCT " options: saved by the menu as you change them and loaded when the game starts.\n");
    mark();
}

void hold() { g_held = true; }
int count() { return int(g_items.size()); }

}  // namespace persist
