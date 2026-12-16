// Riptide - Search and Pinned Options: every option in the menu, found by typing, and the ones you use at the top.
//
// The menu is walked from the main page through its links, one page a frame while the menu is open, so there's a list of
// every row and where it is. Pages that only make sense after picking something (a category, a car's slot) are behind
// links that run code first; the walk stops there, and very long lists count as their own link only.
// A result or a pin is the real row: a switch flips the same switch, a slider moves the same value.
// Pins are kept by page title and row label (Riptide\pins.txt), so they survive updates that move pages around.
#include "kerosene.h"

#include <set>

namespace quick {
namespace {
struct Entry {
    int menu = -1;
    ui::Type type = ui::Type::Action;
    std::string label, page, where, desc;  // page: its title; where: "Player > Superhuman"
    std::string words;                     // label, where and desc, simplified for searching
};
std::vector<Entry> g_index, g_fresh;
std::vector<std::pair<int, std::string>> g_queue;  // pages to walk, and where they are
std::set<int> g_seen;
std::set<int> g_menus;                             // pages whose rows can be pinned
bool g_wasOpen = false, g_walking = false;
constexpr size_t kLongPage = 70;                   // longer pages are lists of things, not options
constexpr size_t kMaxResults = 40;

int g_searchMenu = -1, g_pinsMenu = -1;
std::string g_query;

struct Pin { std::string page, label; };
std::vector<Pin> g_pins;
bool g_pinsLoaded = false;

// Lower case, American and British spellings the same, punctuation as spaces.
std::string simple(const std::string& s) {
    std::string t = util::lower(s);
    for (char& c : t) if (!isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 0x80) c = ' ';
    const std::pair<const char*, const char*> same[] = {
        {"colour", "color"}, {"tyre", "tire"}, {"favourite", "favorite"}, {"grey", "gray"}, {"no clip", "noclip"},
        {"free cam", "freecam"}, {"nitrous", "nitro"}, {"auto drive", "autodrive"}, {"way point", "waypoint"}};
    for (const auto& p : same) {
        const std::string from = p.first, to = p.second;
        for (size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + to.size())) t.replace(at, from.size(), to);
    }
    return t;
}

std::wstring pinsPath() { return util::dataDir() + L"pins.txt"; }
void loadPins() {
    if (g_pinsLoaded) return;
    g_pinsLoaded = true;
    for (const std::string& raw : util::readLines(pinsPath())) {
        const std::string s = util::trim(raw);
        const size_t bar = s.find('|');
        if (s.empty() || s[0] == '#' || bar == std::string::npos) continue;
        g_pins.push_back({util::trim(s.substr(0, bar)), util::trim(s.substr(bar + 1))});
    }
}
void savePins() {
    std::string out = "# Riptide pinned options: page|option\n";
    for (const Pin& p : g_pins) out += p.page + "|" + p.label + "\n";
    if (!util::writeFile(pinsPath(), out)) util::notify("Couldn't save your pinned options");
}
int pinAt(const std::string& page, const std::string& label) {
    loadPins();
    for (size_t i = 0; i < g_pins.size(); ++i)
        if (g_pins[i].label == label && g_pins[i].page == page) return int(i);
    return -1;
}
void flip(const std::string& page, const std::string& label) {
    const int at = pinAt(page, label);
    if (at >= 0) g_pins.erase(g_pins.begin() + at);
    else g_pins.push_back({page, label});
    savePins();
    util::log("pins: %s > %s %s", page.c_str(), label.c_str(), at >= 0 ? "off" : "on");
    util::notify(at >= 0 ? "%s is off your pinned options" : "%s is pinned to the main menu", label.c_str());
}

// ---- the walk ---------------------------------------------------------------------------------------------
void startWalk() {
    g_fresh.clear();
    g_seen = {0, g_searchMenu, g_pinsMenu};
    g_queue = {{0, std::string()}};
    g_walking = true;
}
void walkOne() {
    const auto next = g_queue.front();
    g_queue.erase(g_queue.begin());
    const int id = next.first;
    ui::rebuildClosed(id);  // a page that fills itself in: as entering it would, unless it's open now
    const ui::Menu& m = ui::get(id);
    const bool rows = m.items.size() <= kLongPage && !m.noSearch;
    std::set<std::string> labels;  // a label twice on one page: the first is the one a pin or a result means
    for (const ui::Item& it : m.items) {
        if (rows && it.type != ui::Type::Info && it.target != g_searchMenu && it.target != g_pinsMenu && !it.label.empty() && labels.insert(it.label).second) {
            Entry e;
            e.menu = id;
            e.type = it.type;
            e.label = it.label;
            e.page = m.title;
            e.where = next.second.empty() ? std::string("Main Menu") : next.second;
            e.desc = it.desc;
            e.words = " " + simple(e.label) + " | " + simple(e.where + " " + e.desc) + " ";
            g_fresh.push_back(std::move(e));
        }
        if (it.type != ui::Type::Link || it.fn || it.target < 0 || m.noSearch || !g_seen.insert(it.target).second) continue;
        g_queue.emplace_back(it.target, next.second.empty() ? it.label : next.second + " > " + it.label);
    }
    if (!g_queue.empty()) return;
    g_walking = false;
    const bool first = g_index.empty();
    g_index.swap(g_fresh);
    g_fresh.clear();
    g_menus.clear();
    for (const Entry& e : g_index) g_menus.insert(e.menu);
    if (first) {
        util::log("search: %zu options on %zu pages", g_index.size(), g_menus.size());
        if (ui::isOpen() && (ui::currentMenu() == g_searchMenu || ui::currentMenu() == g_pinsMenu)) ui::refresh();
    }
}

// The real row behind an entry, copied onto a page of ours.
bool addRow(ui::Menu& to, const Entry& e) {
    if (!ui::inPath(e.menu)) ui::rebuildClosed(e.menu);
    for (const ui::Item& it : ui::get(e.menu).items) {
        if (it.label != e.label || it.type != e.type) continue;
        ui::Item copy = it;
        copy.desc = "In " + e.where + ". " + it.desc;
        const std::string page = e.page, label = e.label;
        copy.starred = [page, label] { return pinAt(page, label) >= 0; };
        copy.flipStar = [page, label] { flip(page, label); };
        to.items.push_back(std::move(copy));
        return true;
    }
    return false;
}

void ask() {
    ui::textInput("Search every option:", "", [](const std::string& s) {
        g_query = util::trim(s);
        ui::openAt({0, g_searchMenu});
        if (ui::get(g_searchMenu).items.size() > 1) ui::labMove(1);  // on the first result
    });
}

void buildSearch(ui::Menu& m) {
    m.action("Search Again", "Type a word or two: an option, a car or a place, e.g. \"jump\", \"paint\", \"cheetah\", \"gas station\".", [] { ask(); })
        .val([] { return g_query.empty() ? std::string("(type)") : "\"" + g_query + "\""; });
    if (g_query.empty()) return;
    if (g_index.empty()) { m.info("Getting every page ready...", "A moment, the first time."); return; }
    std::vector<std::string> words;
    for (const std::string& w : util::split(simple(g_query), ' ')) if (!w.empty()) words.push_back(w);
    if (words.empty()) return;
    const std::string whole = util::trim(simple(g_query));
    std::vector<std::pair<int, const Entry*>> hits;
    for (const Entry& e : g_index) {
        bool all = true;
        int score = 0;
        const size_t labelEnd = e.words.find(" | ");
        for (const std::string& w : words) {
            const size_t at = e.words.find(w);
            if (at == std::string::npos) { all = false; break; }
            const size_t start = e.words.find(" " + w);              // the start of a word beats its middle
            if (at < labelEnd) score += start != std::string::npos && start < labelEnd ? 30 : 12;
            else score += start != std::string::npos ? 6 : 1;
        }
        if (!all) continue;
        if (util::trim(e.words.substr(0, labelEnd)) == whole) score += 60;
        else if (e.words.compare(1, whole.size(), whole) == 0) score += 25;
        hits.push_back({score, &e});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    size_t shown = 0;
    for (const auto& h : hits) {
        if (shown >= kMaxResults) break;
        shown += addRow(m, *h.second) ? 1 : 0;
    }
    const size_t options = shown;
    size_t cars = 0;
    for (const models::Model& v : models::list(models::VEHICLES)) {
        if (cars >= 12 || whole.size() < 3) break;
        if (v.state < 0) continue;
        const std::string name = models::prettyName(v.name), hay = simple(name + " " + v.name);
        bool all = true;
        for (const std::string& w : words) all = all && hay.find(w) != std::string::npos;
        if (!all) continue;
        const uint64_t key = v.key;
        m.action("Spawn " + name, "A vehicle (" + v.category + "). Select to spawn it.", [key, name] { vehicles::spawnKey(key, name); });
        ++cars;
    }
    size_t spots = 0;
    if (whole.size() >= 3)
        for (const locations::Place& p : locations::find(g_query, game::coords(game::mover()), 12)) {
            const int id = p.id;
            m.action("Go to " + p.name, "A place, nearest first. Select to teleport there.", [id] { locations::go(id); })
                .val([at = p.pos] { return util::fmt("%.1f km", game::dist(game::coords(game::mover()), at) / 1000.f); });
            ++spots;
        }
    util::log("search \"%s\": %zu options, %zu vehicles, %zu places", g_query.c_str(), options, cars, spots);
    if (options + cars + spots == 0) m.info("Nothing found", "Try one short word, or part of it.");
}

void buildPins(ui::Menu& m) {
    loadPins();
    if (g_pins.empty()) {
        m.info("Nothing pinned yet", "On any option in the menu, press F (or hold A on a controller) to pin it here.");
        return;
    }
    if (g_index.empty()) { m.info("Getting every page ready...", "A moment, the first time."); return; }
    for (const Pin& p : g_pins) {
        bool found = false;
        for (const Entry& e : g_index)
            if (e.label == p.label && e.page == p.page) { found = addRow(m, e); break; }
        if (found) continue;
        const Pin gone = p;
        m.action(p.label, "This option isn't on " + p.page + " right now (some need a car or a saved item first). Select to unpin it.", [gone] {
            flip(gone.page, gone.label);
            ui::refresh();
        }).val([] { return std::string("not here now"); });
    }
}
}  // namespace

void rows(ui::Menu& home) {
    g_searchMenu = ui::create("Search", "search");
    g_pinsMenu = ui::create("Pinned Options", "pinned");
    ui::get(g_searchMenu).rebuild = buildSearch;
    ui::get(g_pinsMenu).rebuild = buildPins;
    home.action("Search", "Type what you want and get the option itself, wherever it is. Finds vehicles and places too.", [] { ask(); })
        .link("Pinned Options", g_pinsMenu, "Your own page of options. On any option, press F (or hold A on a controller) to pin it here.")
        .val([] { loadPins(); return g_pins.empty() ? std::string() : std::to_string(g_pins.size()); });
}

void tick() {
    const bool open = ui::isOpen();
    if (open && !g_wasOpen && !g_walking) startWalk();
    g_wasOpen = open;
    if (g_walking && open) walkOne();
}

bool owns(int menu) { return menu >= 0 && (menu == g_searchMenu || menu == g_pinsMenu); }
bool canPin(int menu, const ui::Item& it) {
    return it.type != ui::Type::Info && !it.flipStar && it.target != g_searchMenu && it.target != g_pinsMenu && g_menus.count(menu) > 0 &&
           !(menu == 0 && it.type == ui::Type::Action);
}
bool pinned(int menu, const ui::Item& it) {
    loadPins();
    return !g_pins.empty() && canPin(menu, it) && pinAt(ui::get(menu).title, it.label) >= 0;
}
void flipPin(int menu, const ui::Item& it) { flip(std::string(ui::get(menu).title), std::string(it.label)); }
void labSearch(const std::string& text) {
    g_query = util::trim(text);
    ui::openAt({0, g_searchMenu});
}
}  // namespace quick
