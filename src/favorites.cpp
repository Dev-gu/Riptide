// Riptide - favorites: the vehicles, peds and objects you marked, and the scenes you want at the top.
//
// One small list per kind, each in its own text file in the Riptide folder ("KEY name" a line), written as soon as it
// changes. Objects keep using objects.txt, the Saved Objects list from before 1.8. A row becomes markable with
// favs::star(): F on the keyboard or holding A on a controller flips it, and a marked row shows a star.
#include "kerosene.h"

namespace favs {
namespace {
struct Kept {
    const wchar_t* file;
    const char* what;
    std::vector<Fav> items;
    bool loaded = false;
};
Kept g_kept[kKinds] = {
    {L"objects.txt", "saved objects"}, {L"favorite_vehicles.txt", "favorite vehicles"},
    {L"favorite_peds.txt", "favorite peds"}, {L"favorite_scenes.txt", "favorite scenes"}};
int g_rev = 0;

std::string keyText(uint64_t k) { return util::fmt("0x%016llX", (unsigned long long)k); }

Kept& kept(int kind) {
    Kept& k = g_kept[std::clamp(kind, 0, int(kKinds) - 1)];
    if (k.loaded) return k;
    k.loaded = true;
    for (const std::string& raw : util::readLines(util::dataDir() + k.file)) {
        const std::string s = util::trim(raw);
        if (s.empty() || s[0] == '#') continue;
        const size_t sp = s.find(' ');
        const std::string head = s.substr(0, sp);
        const uint64_t key = strtoull(head.c_str(), nullptr, 16);  // with or without 0x
        if (!key) continue;
        const std::string name = sp == std::string::npos ? std::string() : util::trim(s.substr(sp + 1));
        k.items.push_back({key, name.empty() ? keyText(key) : name});
    }
    return k;
}

bool save(int kind) {
    Kept& k = kept(kind);
    std::string out = util::fmt("# Riptide %s: KEY name\n", k.what);
    for (const Fav& f : k.items) out += keyText(f.key) + " " + f.name + "\n";
    ++g_rev;
    if (util::writeFile(util::dataDir() + k.file, out)) return true;
    util::notify("Couldn't save your %s", k.what);
    return false;
}
}  // namespace

const std::vector<Fav>& list(int kind) { return kept(kind).items; }
int rev() { return g_rev; }

bool has(int kind, uint64_t key) {
    for (const Fav& f : kept(kind).items) if (f.key == key) return true;
    return false;
}

void add(int kind, uint64_t key, const std::string& name) {
    if (!key || has(kind, key)) return;
    kept(kind).items.push_back({key, name.empty() ? keyText(key) : name});
    save(kind);
}

void remove(int kind, uint64_t key) {
    auto& v = kept(kind).items;
    const size_t n = v.size();
    v.erase(std::remove_if(v.begin(), v.end(), [key](const Fav& f) { return f.key == key; }), v.end());
    if (v.size() != n) save(kind);
}

void toggle(int kind, uint64_t key, const std::string& name) {
    const bool was = has(kind, key);
    if (was) remove(kind, key);
    else add(kind, key, name);
    util::log("favorites: %s %s %s", name.c_str(), was ? "removed from" : "added to", g_kept[kind].what);
    util::notify(was ? "%s is off your favorites" : "%s is a favorite now", name.c_str());
}

void star(ui::Menu& m, int kind, uint64_t key, const std::string& name) {
    m.star([kind, key] { return has(kind, key); }, [kind, key, name] { toggle(kind, key, name); });
}
}  // namespace favs
