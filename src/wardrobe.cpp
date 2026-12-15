// Riptide - wardrobe: the story characters' clothing, hair and cosmetics through the game's own inventory.
//
// GTA VI keeps Jason's and Lucia's clothes as inventory items (the same item database the shops sell from):
//   root ─ character (item 0x4F31C2D3, one per story character) ─ wardrobe (0x350BCC77 in slot 0x3DABBFA7)
//        ─ every clothing / cosmetic item the character owns, in its category slot, flag byte +0x28 = worn.
// Reading that tree tells exactly what the character has on; _INVENTORY_EQUIP_ITEM_WITH_GUID puts an owned item
// on, and VI_GIVE_ITEM_TO_PED_ASYNC adds one the character doesn't own yet.
#include "kerosene.h"
#include "persist.h"
#include <set>

namespace wardrobe {
namespace {
struct CatCategory { const char* name; int group; };  // group 0 clothing, 1 hair & body
struct CatItem { uint32_t id; uint16_t cat; uint16_t name, variant; uint8_t gender; };  // gender 0 any, 1 male, 2 female
#include "wardrobe_catalog.inc"
}  // namespace
}  // namespace wardrobe

namespace wardrobe {
namespace {
constexpr uint64_t kGetInventoryId = 0x5C09919CEC2DCB5Dull;  // (Ped) -> int
constexpr uint64_t kGuidFromItem = 0xE7A37576779202C1ull;    // (inv, parent*, item, slot, out*) -> BOOL
constexpr uint64_t kGetItem = 0x3B546F7668FF1710ull;         // (inv, guid*, out*) -> BOOL
constexpr uint64_t kGetChild = 0xD4C7C4BB3265B7A0ull;        // (inv, guid*, index, out*) -> BOOL
constexpr uint64_t kEquip = 0x7AD89F2F8CBCEE1Dull;           // (inv, guid*, BOOL on, Hash reason) -> int
constexpr uint32_t kCharacterItem = 0x4F31C2D3u, kWardrobeItem = 0x350BCC77u, kWardrobeSlot = 0x3DABBFA7u;
constexpr uint32_t kMale = 0x28B9713Fu, kFemale = 0xF31883A7u;  // the body item every wardrobe holds

// INVENTORY_GET_INVENTORY_ITEM's record: +0x00 GUID, +0x10 item, +0x14 parent GUID, +0x24 slot, +0x28 worn,
// +0x30 quantity, +0x38 child count.
struct Rec {
    alignas(16) uint8_t b[128] = {};
    const uint64_t* guid() const { return reinterpret_cast<const uint64_t*>(b); }
    uint32_t u32(int o) const { uint32_t v; memcpy(&v, b + o, 4); return v; }
    uint32_t item() const { return u32(0x10); }
    uint32_t slot() const { return u32(0x24); }
    bool worn() const { return b[0x28] != 0; }
    uint32_t kids() const { return u32(0x38); }
    bool hasParent() const { return u32(0x14) | u32(0x18) | u32(0x1C) | u32(0x20); }
};

bool get(int inv, const uint64_t* guid, Rec* r) {
    *r = Rec{};
    return vh::invoke<BOOL>(kGetItem, inv, guid, r->b, FALSE) != FALSE;
}
bool child(int inv, const uint64_t* guid, int i, Rec* r) {
    *r = Rec{};
    return vh::invoke<BOOL>(kGetChild, inv, guid, i, r->b) != FALSE;
}
}  // namespace

int inventoryOf(const Ped& p) { return game::exists(p) ? vh::invoke<int>(kGetInventoryId, p) : -1; }

bool load(const Ped& p, Contents* out, std::string* why, int want) {
    *out = Contents{};
    const int inv = inventoryOf(p);
    out->inv = inv;
    if (inv == -1) {
        if (why) *why = "this ped has no wardrobe (only the story characters do)";
        return false;
    }
    // Any wardrobe, then up to the root.
    alignas(16) uint64_t zero[4] = {}, g[4] = {};
    if (!vh::invoke<BOOL>(kGuidFromItem, inv, zero, kWardrobeItem, kWardrobeSlot, g)) {
        if (why) *why = "no wardrobe in this character's inventory";
        return false;
    }
    Rec r;
    for (int up = 0; up < 8 && get(inv, g, &r) && r.hasParent(); ++up) memcpy(g, r.b + 0x14, 16);
    // Which story character: asked for (1 Jason, 0 Lucia), else the ped's own persistent character.
    int male = want;
    if (male < 0) {
        const uint32_t ch = uint32_t(vh::invoke<int>(0xE14D40F7F7B2B95Dull, p));
        male = ch == 0xD058819Fu ? 0 : 1;  // Lucia, else Jason
    }
    // Each character under the root: pick the one whose body item matches the ped.
    Rec root;
    if (!get(inv, g, &root)) {
        if (why) *why = "inventory root unreadable";
        return false;
    }
    std::vector<Contents> found;
    for (uint32_t i = 0; i < root.kids() && i < 64; ++i) {
        Rec c;
        if (!child(inv, g, int(i), &c) || c.item() != kCharacterItem) continue;
        for (uint32_t j = 0; j < c.kids() && j < 256; ++j) {
            Rec w;
            if (!child(inv, c.guid(), int(j), &w) || w.item() != kWardrobeItem) continue;
            Contents k;
            k.inv = inv;
            k.characterSlot = c.slot();
            memcpy(k.wardrobe, w.b, 16);
            for (uint32_t n = 0; n < w.kids() && n < 8192; ++n) {
                Rec e;
                if (!child(inv, w.guid(), int(n), &e)) continue;
                if (e.item() == kMale) k.male = 1;
                if (e.item() == kFemale) k.male = 0;
                Owned o;
                o.item = e.item();
                o.slot = e.slot();
                o.worn = e.worn();
                memcpy(o.guid, e.b, 16);
                k.items.push_back(o);
            }
            found.push_back(std::move(k));
        }
    }
    if (found.empty()) {
        if (why) *why = "no character wardrobe found";
        return false;
    }
    size_t best = 0;
    for (size_t i = 0; i < found.size(); ++i)
        if (found[i].male == male) { best = i; break; }
    *out = std::move(found[best]);
    return true;
}

int equip(int inv, const uint64_t guid[2], bool on, uint32_t reason) {
    alignas(16) uint64_t g[4] = {guid[0], guid[1], 0, 0};
    return vh::invoke<int>(kEquip, inv, g, on ? TRUE : FALSE, reason);
}

// ============================================================================================
//  Menu
// ============================================================================================
namespace {
constexpr uint32_t kJason = 0x072B3FF4u, kLucia = 0xD058819Fu;
int g_who = 0;                 // 0 automatic (the character you are), 1 Jason, 2 Lucia
bool g_ownedOnly = true, g_allGenders = false;
int g_catMenu = -1, g_cat = 0, g_wearingMenu = -1, g_outfitsMenu = -1;
Contents g_c;                  // the last wardrobe read
bool g_cOk = false;
int g_male = 1;                // whoMale() as of the last reload()
std::string g_cWhy;
const int kCatCount = int(sizeof(kCats) / sizeof(kCats[0]));
const int kItemCount = int(sizeof(kItems) / sizeof(kItems[0]));

const CatItem* catalog(uint32_t id) {
    // kItems is sorted by category then name; a linear scan of 6k entries is fast enough for menu building,
    // but lookups happen per owned item, so keep an index.
    static std::vector<std::pair<uint32_t, int>> idx;
    if (idx.empty()) {
        idx.reserve(size_t(kItemCount));
        for (int i = 0; i < kItemCount; ++i) idx.emplace_back(kItems[i].id, i);
        std::sort(idx.begin(), idx.end());
    }
    auto it = std::lower_bound(idx.begin(), idx.end(), std::make_pair(id, -1));
    return it != idx.end() && it->first == id ? &kItems[it->second] : nullptr;
}

std::string label(const CatItem& c) {
    std::string n = kStr[c.name];
    if (n.empty()) n = util::fmt(std::string(kCats[c.cat].name) == "Outfits & Uniforms" ? "Outfit %08X" : "Item %08X", c.id);
    if (c.variant && kStr[c.variant][0]) n += " (" + std::string(kStr[c.variant]) + ")";
    return n;
}

// 1 Jason, 0 Lucia, for the character the menu works on.
int whoMale() {
    if (g_who == 1) return 1;
    if (g_who == 2) return 0;
    // The story character whose ped you are (or were before a model change).
    const Ped base = game::basePed();
    for (uint32_t h : {kLucia, kJason}) {
        Ped sp = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(h));
        if (game::exists(sp) && sp == base) return h == kJason ? 1 : 0;
    }
    return game::originalCharacter() == kLucia ? 0 : 1;
}
const char* whoName() { return whoMale() ? "Jason" : "Lucia"; }

Ped storyPed() {
    Entity pc = PERSCHAR::VI_GET_PERSISTENT_CHARACTER(whoMale() ? kJason : kLucia);
    Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
    return game::exists(p) ? p : game::basePed();
}

bool reload() {
    g_cWhy.clear();
    g_male = whoMale();
    g_cOk = load(storyPed(), &g_c, &g_cWhy, g_male);
    return g_cOk;
}

const Owned* owned(uint32_t id) {
    for (const Owned& o : g_c.items)
        if (o.item == id) return &o;
    return nullptr;
}

bool fits(const CatItem& c) {
    if (g_allGenders || c.gender == 0) return true;
    return (c.gender == 1) == (g_male == 1);
}

std::string wornIn(int cat) {
    std::string out;
    for (const Owned& o : g_c.items) {
        if (!o.worn) continue;
        const CatItem* c = catalog(o.item);
        if (c && c->cat == cat) out += (out.empty() ? "" : ", ") + label(*c);
    }
    return out;
}

// Outfits: lists of worn item ids per character, in Kerosene\outfits.ini.
std::wstring outfitsPath() { return util::dataDir() + L"outfits.ini"; }
void saveOutfits(const util::Ini& ini) {
    util::Ini clean;  // only jason_* / lucia_* keys (an early 0.4.0 build wrote its header without a newline)
    for (const auto& kv : ini.kv) {
        const std::string& k = kv.first;
        if ((k.rfind("jason_", 0) == 0 || k.rfind("lucia_", 0) == 0) && k.find(' ') == std::string::npos) clean.set(k, kv.second);
    }
    clean.save(outfitsPath(), "# Riptide saved outfits: saved looks and the item ids each character wears (Wardrobe > Saved Outfits)\n");
}
void clearStoryOutfit();
uint32_t charHash();
Ped livePed();
std::vector<metaped::Worn> everyPiece(const Ped& p);
std::string exactTokens(const std::vector<metaped::Worn>& v);
std::string wornList() {
    std::string s;
    for (const Owned& o : g_c.items)
        if (o.worn) s += util::fmt("%s%08X", s.empty() ? "" : ",", o.item);
    return s;
}
void ownClothes(const std::vector<uint32_t>& listed);  // below: the game's own shirt and pants back on
void applyList(const std::string& list, std::string what) {
    jobs::post(("Changing into " + what).c_str(), [list, what] {
        if (!reload()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
        int n = 0;
        std::vector<uint32_t> want;
        for (const std::string& h : util::split(list, ','))
            if (uint32_t id = uint32_t(strtoul(h.c_str(), nullptr, 16))) want.push_back(id);
        // Take off what the outfit doesn't have (a hat, glasses...), then put on what it does.
        const std::vector<Owned> before = g_c.items;
        for (const Owned& o : before) {
            if (!o.worn || std::find(want.begin(), want.end(), o.item) != want.end() || !catalog(o.item)) continue;
            const uint64_t g[2] = {o.guid[0], o.guid[1]};
            equip(g_c.inv, g, false);
            ++n;
            WAIT(0);
        }
        for (uint32_t id : want) {
            const Owned* o = owned(id);
            if (!o || o->worn) continue;
            const uint64_t g[2] = {o->guid[0], o->guid[1]};
            equip(g_c.inv, g, true);
            ++n;
            WAIT(0);
        }
        clearStoryOutfit();
        const bool built = game::rebuildStoryCharacter(charHash());
        WAIT(200);
        ownClothes(want);
        reload();
        util::notify(built ? "%s: %s (%d item%s changed)" : "%s: %s saved in the wardrobe (%d) but the character didn't rebuild",
                     whoName(), what.c_str(), n, n == 1 ? "" : "s");
        ui::refresh();
    });
}
void rememberOriginal() {
    util::Ini ini;
    ini.load(outfitsPath());
    const std::string k = util::fmt("%s_original", whoMale() ? "jason" : "lucia");
    if (ini.get(k).empty() && g_cOk) {
        ini.set(k, wornList());
        ini.set(k + "_pieces", exactTokens(everyPiece(livePed())));
        saveOutfits(ini);
    }
}

// The equip native only flips the worn flag. A story outfit (prison jumpsuit and the like) keeps the
// old mesh until the character is spawned again, so every change clears that override and rebuilds.
constexpr uint64_t kGetOutfit = 0x8213FCAC2369AA2Bull;
constexpr uint64_t kSetOutfit = 0x12E2F421D207632Dull;
uint32_t charHash() { return whoMale() ? kJason : kLucia; }
uint32_t storyOutfit() { return uint32_t(vh::invoke<int>(kGetOutfit, charHash())); }
std::string storyKey() { return util::fmt("%s_story", whoMale() ? "jason" : "lucia"); }
bool isLookPreset(uint32_t outfit);
// You are playing the character this wardrobe is for, as yourself (not another ped): the live outfit path may be used.
bool playingAsTarget() {
    if (game::transformed()) return false;
    const Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(charHash()));
    return game::exists(p) && p == game::me();
}
void clearStoryOutfit() {
    const uint32_t cur = storyOutfit();
    if (!cur) return;
    util::Ini ini;
    ini.load(outfitsPath());
    if (ini.get(storyKey()).empty() && !isLookPreset(cur)) {
        ini.set(storyKey(), util::fmt("%08X", cur));
        saveOutfits(ini);
    }
    vh::invoke<void>(kSetOutfit, charHash(), 0u);
}
// ---- Every piece, 1:1 (1.6.0). The wardrobe's worn flags are only part of what you see: the game's own clothes (a
// mission's, or the ones Jason starts in) aren't in them, so a look saved from the flags alone was a watch, hair and a
// tattoo, and wearing it left the clothes to chance. A look now also keeps every piece on the live character with its
// key, and goes on piece by piece where you stand, with no respawn. After Kerosene 0.12.0's Outfits (MIT).
std::string exactTokens(const std::vector<metaped::Worn>& v) {
    std::string out;
    for (const metaped::Worn& x : v)
        out += (out.empty() ? "" : ",") + util::fmt("%08X:%08X", x.item, x.cat) +
               (x.keyAt >= 0 ? util::fmt(":%016llX:%08X:%d", (unsigned long long)x.key.lo, x.key.hi, x.key.gender) : std::string());
    return out;
}
std::vector<metaped::Worn> parseExact(const std::string& s) {
    std::vector<metaped::Worn> out;
    for (const std::string& t : util::split(s, ',')) {
        const std::vector<std::string> f = util::split(util::trim(t), ':');
        if (f.size() < 2) continue;
        metaped::Worn w;
        w.item = uint32_t(strtoul(f[0].c_str(), nullptr, 16));
        w.cat = uint32_t(strtoul(f[1].c_str(), nullptr, 16));
        if (f.size() >= 5) {
            w.key.lo = strtoull(f[2].c_str(), nullptr, 16);
            w.key.hi = uint32_t(strtoul(f[3].c_str(), nullptr, 16));
            w.key.gender = atoi(f[4].c_str());
            w.keyAt = w.key.lo ? 0 : -1;
        }
        if (w.item) out.push_back(w);
    }
    return out;
}
bool hasItem(const std::vector<metaped::Worn>& v, uint32_t item) {
    return std::any_of(v.begin(), v.end(), [item](const metaped::Worn& x) { return x.item == item; });
}
std::vector<metaped::Worn> everyPiece(const Ped& p) {
    std::vector<metaped::Worn> w, out;
    if (!game::exists(p) || !metaped::worn(p, &w, nullptr)) return out;
    for (const metaped::Worn& x : w)
        if (x.item && !hasItem(out, x.item)) out.push_back(x);
    return out;
}
std::string pieceList(const std::vector<metaped::Worn>& v) {
    std::string out;
    for (const metaped::Worn& x : v) out += (out.empty() ? "" : " ") + metaped::name(x.cat) + util::fmt(":%08X", x.item);
    return out.empty() ? "none" : out;
}
// Worker fiber: these pieces loaded (asked for again each second, at most `limit` s), then put on. How many went on.
int wearKeys(const Ped& p, std::vector<metaped::PieceKey> keys, std::vector<uint32_t>* didnt, double limit = 8.0) {
    for (metaped::PieceKey& k : keys) k.hi = (k.hi & ~0x00FF0000u) | 0x000F0000u;  // every level of detail
    std::vector<char> in(keys.size(), 0), refused(keys.size(), 0);
    const double t0 = util::now();
    for (double nextAsk = 0;;) {
        bool all = true;
        for (size_t i = 0; i < keys.size(); ++i) {
            if (in[i] || refused[i]) continue;
            if (metaped::pieceLoaded(keys[i]) == 1) in[i] = 1;
            else all = false;
        }
        if (all || util::now() - t0 >= limit || !game::exists(p)) break;
        if (util::now() >= nextAsk) {
            for (size_t i = 0; i < keys.size(); ++i)
                if (!in[i] && !refused[i] && !metaped::requestPiece(keys[i], nullptr)) refused[i] = 1;
            nextAsk = util::now() + 1.0;
        }
        WAIT(50);
    }
    int on = 0;
    for (size_t i = 0; i < keys.size() && game::exists(p); ++i) {
        if (in[i] && metaped::wearPiece(p, keys[i])) { ++on; WAIT(0); }
        else if (didnt) didnt->push_back(uint32_t(keys[i].lo));
    }
    return on;
}
// Worker fiber: p made to wear exactly `want`. What isn't in it comes off (never the body), what p lacks goes on; hair
// only comes off once the saved hair is on. Up to 4 passes; *left gets what still differs.
bool exactly(const Ped& p, const std::vector<metaped::Worn>& want, std::vector<metaped::Worn>* left) {
    std::vector<uint32_t> tried;
    for (int pass = 1; pass <= 4; ++pass) {
        const std::vector<metaped::Worn> on = everyPiece(p);
        if (on.empty()) break;
        std::vector<metaped::Worn> extra, missing;
        std::vector<uint32_t> stuckHair;
        bool stuckClothes = false;  // a saved shirt or pants can't go on: what's worn stays, never undressed
        for (const metaped::Worn& x : want) {
            if (hasItem(on, x.item)) continue;
            metaped::Worn y = x;
            const int tries = int(std::count(tried.begin(), tried.end(), x.item));
            if (tries < 2 && (y.keyAt >= 0 || metaped::pieceKey(p, y.item, &y.key, nullptr))) missing.push_back(y);
            else if (metaped::hair(x.cat)) stuckHair.push_back(x.cat);
            else if (metaped::covers(x.cat)) stuckClothes = true;
        }
        for (const metaped::Worn& x : on) {
            if (hasItem(want, x.item) || metaped::bodyPart(x.cat) || !(metaped::listable(x.cat) || catalog(x.item))) continue;
            if (metaped::hair(x.cat) && std::find(stuckHair.begin(), stuckHair.end(), x.cat) != stuckHair.end()) continue;
            if (stuckClothes && metaped::covers(x.cat)) continue;
            extra.push_back(x);
        }
        if (extra.empty() && missing.empty()) break;
        util::log("wardrobe: %s, 1:1 (pass %d): off %s; on %s", whoName(), pass, pieceList(extra).c_str(), pieceList(missing).c_str());
        std::vector<metaped::PieceKey> keys;
        for (const metaped::Worn& x : missing) keys.push_back(x.key), tried.push_back(x.item);
        std::vector<uint32_t> didnt;
        if (!keys.empty()) wearKeys(p, keys, &didnt);
        for (const metaped::Worn& x : extra) {
            if (metaped::hair(x.cat) && std::any_of(missing.begin(), missing.end(), [&](const metaped::Worn& y) {
                    return y.cat == x.cat && std::find(didnt.begin(), didnt.end(), uint32_t(y.key.lo)) != didnt.end(); }))
                continue;
            metaped::removeItem(p, x.item, nullptr);
        }
        WAIT(300);
    }
    std::vector<metaped::Worn> diff;
    const std::vector<metaped::Worn> on = everyPiece(p);
    for (const metaped::Worn& x : want) if (!hasItem(on, x.item)) diff.push_back(x);
    for (const metaped::Worn& x : on) if (!hasItem(want, x.item)) diff.push_back(x);
    util::log("wardrobe: %s: %zu saved pieces, %zu different%s%s", whoName(), want.size(), diff.size(), diff.empty() ? "" : ": ",
              diff.empty() ? "" : pieceList(diff).c_str());
    if (left) *left = diff;
    return diff.empty();
}
// Saved clothes that aren't on p and that the game gives no key for: the shirt and pants of the character's own default
// look. Only the game can put those on, with the whole look they belong to.
bool lacksOwnClothes(const Ped& p, const std::vector<metaped::Worn>& want) {
    const std::vector<metaped::Worn> on = everyPiece(p);
    for (const metaped::Worn& x : want) {
        metaped::PieceKey k;
        if (x.keyAt < 0 && !hasItem(on, x.item) && metaped::covers(x.cat) && !metaped::pieceKey(p, x.item, &k, nullptr)) return true;
    }
    return false;
}
// After a respawn with a list of wardrobe items (an original outfit saved before 1.6.0 has only those): the game's own
// look for the character, its default shirt and pants included, without catalog clothes that aren't on the list (in game
// a respawn kept the last look's hat and left out the shirt).
void ownClothes(const std::vector<uint32_t>& listed) {
    const Ped p = livePed();
    if (!p.valid()) return;
    std::vector<metaped::Component> before, now;
    if (metaped::look(p, &before, nullptr) && metaped::dress(p, {}, nullptr))
        for (int i = 0; i < 40; ++i) {
            WAIT(50);
            if (metaped::look(p, &now, nullptr) && metaped::differs(before, now)) { WAIT(400); break; }
        }
    std::vector<metaped::Worn> want = everyPiece(p);
    const size_t had = want.size();
    want.erase(std::remove_if(want.begin(), want.end(), [&](const metaped::Worn& x) {
                   return catalog(x.item) && !metaped::hair(x.cat) && !metaped::bodyPart(x.cat) && x.cat != util::joaat("boots") &&
                          std::find(listed.begin(), listed.end(), x.item) == listed.end(); }), want.end());
    const int off = int(had - want.size());
    // Jason's record gives no top back once another has been on (in game, 2026-12-15): his default black T-shirt and
    // boots, read off him in a game where nothing had been changed.
    int added = 0;
    if (whoMale()) {
        auto wearsAny = [&](std::initializer_list<const char*> cats) {
            for (const metaped::Worn& x : want)
                for (const char* c : cats)
                    if (x.cat == util::joaat(c)) return true;
            return false;
        };
        auto add = [&](uint32_t cat, uint32_t item) { metaped::Worn w; w.cat = cat; w.item = item; want.push_back(w); ++added; };
        if (!wearsAny({"tshirts", "shirts", "tops", "jackets", "coats", "hoodies", "vests", "tanktops"})) add(util::joaat("tshirts"), 0xDD10F442u);
        if (!wearsAny({"boots", "shoes", "sneakers", "sandals", "footwear"})) add(util::joaat("boots"), 0x659CEB3Eu);
    }
    util::log("wardrobe: %s in the game's own clothes: %d pieces, %d not on the list, %d default ones added", whoName(), int(had), off, added);
    if (off || added) exactly(p, want, nullptr);
}
// The story character's own ped when its clothes can be changed where it stands.
Ped livePed() {
    const Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(charHash()));
    return game::exists(p) && metaped::canWear(nullptr) && metaped::canDress(nullptr) ? p : Ped{};
}
// The categories of the live look a wardrobe category fills: a new piece takes the place of what's in them.
std::vector<uint32_t> partsOf(uint32_t item) {
    static const struct { const char* cat; const char* parts; } kParts[] = {
        {"T-Shirts & Tops", "tshirts tanktops shirts sweatshirts hoodies dress"}, {"Shirts", "tshirts tanktops shirts sweatshirts hoodies dress"},
        {"Sweatshirts", "tshirts tanktops shirts sweatshirts hoodies dress"}, {"Hoodies", "tshirts tanktops shirts sweatshirts hoodies dress"},
        {"Jackets & Coats", "jackets coats"}, {"Vests & Gilets", "vests gilets"}, {"Bras & Bikini Tops", "bras tshirts tanktops shirts"},
        {"Bodysuits & Swimsuits", "swimsuit lingerie dress"}, {"Dresses & Jumpsuits", "dress tshirts tanktops shirts pants shorts skirts"},
        {"Coveralls & Unitards", "costume cycling"}, {"Pants", "pants shorts skirts cycling dress"}, {"Shorts", "pants shorts skirts cycling dress"},
        {"Skirts", "pants shorts skirts cycling dress"}, {"Bikini Bottoms & Leggings", "undies"}, {"Leggings", "pants shorts skirts cycling"},
        {"Shoes", "shoes boots"}, {"Socks", "socks"}, {"Hats & Caps", "hats helmets"}, {"Helmets", "hats helmets"}, {"Masks", "masks bandanas"},
        {"Glasses", "shades goggles"}, {"Headphones & Earbuds", "headphones"}, {"Necklaces & Chains", "necklaces neckwear"},
        {"Watches", "watches"}, {"Bracelets", "bracelets"}, {"Rings", "rings"}, {"Gloves", "gloves"},
        {"Bags", "backpacks handbags dufflebags bagstraps slings"}, {"Body Armor", "armortorso armorarm armorleg"},
        {"Piercings & Earrings", "piercings"}, {"Hairstyles", "hair hairstrands"}, {"Facial Hair", "beard"}};
    std::vector<uint32_t> v;
    const CatItem* c = catalog(item);
    if (!c) return v;
    if (strcmp(kCats[c->cat].name, "Facial Hair & Brow Color") == 0) return {0x435C1AA9u};  // its live category, read in game
    if (strcmp(kCats[c->cat].name, "Hair Color") == 0) return {util::joaat("haircolor")};
    for (const auto& k : kParts)
        if (strcmp(k.cat, kCats[c->cat].name) == 0)
            for (const std::string& n : util::split(k.parts, ' '))
                for (const char* pre : {"", "alt", "proxy"}) v.push_back(util::joaat((pre + n).c_str()));
    return v;
}
// What p wears now with `add` (catalog items) put on over it: each takes the place of what it covers.
std::vector<metaped::Worn> withPieces(const Ped& p, const std::vector<uint32_t>& add) {
    std::vector<metaped::Worn> out = everyPiece(p);
    for (uint32_t id : add) {
        if (hasItem(out, id) || !catalog(id)) continue;
        metaped::Worn w;
        w.item = id;
        if (!metaped::pieceKey(p, id, &w.key, nullptr)) continue;
        w.keyAt = 0;
        const std::vector<uint32_t> parts = partsOf(id);
        out.erase(std::remove_if(out.begin(), out.end(), [&](const metaped::Worn& x) {
                      return std::find(add.begin(), add.end(), x.item) == add.end() && std::find(parts.begin(), parts.end(), x.cat) != parts.end(); }), out.end());
        if (!parts.empty()) w.cat = parts[0];
        out.push_back(w);
    }
    return out;
}
// The wardrobe's worn flags set to `want` (what's owned of it), so the game's own dressing agrees. Returns the changes.
int flagsTo(const std::vector<uint32_t>& want) {
    int n = 0;
    const std::vector<Owned> before = g_c.items;
    for (const Owned& o : before) {
        if (!catalog(o.item) || o.item == kMale || o.item == kFemale) continue;
        const bool on = std::find(want.begin(), want.end(), o.item) != want.end();
        if (on == o.worn) continue;
        const uint64_t g[2] = {o.guid[0], o.guid[1]};
        equip(g_c.inv, g, on);
        ++n;
        WAIT(0);
    }
    return n;
}
bool ensureOwned(uint32_t id) {
    if (owned(id)) return true;
    std::string why;
    const bool ok = vspawn::giveItem(storyPed(), id, 1, &why);
    for (int i = 0; i < 20; ++i) {
        WAIT(i ? 50 : 0);
        reload();
        if (owned(id)) return true;
    }
    util::log("wardrobe: give %08X -> %d %s", id, ok ? 1 : 0, why.c_str());
    return false;
}
bool waitWorn(uint32_t id, bool on) {
    for (int i = 0; i < 30; ++i) {
        WAIT(50);
        reload();
        const Owned* n = owned(id);
        if (on ? (n && n->worn) : (!n || !n->worn)) return true;
    }
    const Owned* n = owned(id);
    return on ? (n && n->worn) : (!n || !n->worn);
}
void unequipCategory(int cat, uint32_t keep) {
    if (cat < 0) return;
    const std::vector<Owned> before = g_c.items;
    for (const Owned& o : before) {
        if (!o.worn || o.item == keep) continue;
        const CatItem* c = catalog(o.item);
        if (!c || c->cat != cat) continue;
        const uint64_t g[2] = {o.guid[0], o.guid[1]};
        equip(g_c.inv, g, false);
        WAIT(0);
    }
}
bool finishLook(uint32_t on = 0, uint32_t off = 0) {
    // 1.6.0: one piece on or off goes on the live character where it stands; the respawn is only the fallback.
    const Ped p = livePed();
    if (p.valid() && (on || off)) {
        std::vector<metaped::Worn> want = on ? withPieces(p, {on}) : everyPiece(p);
        if (off) want.erase(std::remove_if(want.begin(), want.end(), [off](const metaped::Worn& x) { return x.item == off; }), want.end());
        clearStoryOutfit();
        exactly(p, want, nullptr);
        WAIT(900);
        if (game::exists(p)) exactly(p, want, nullptr);
        reload();
        const bool there = hasItem(everyPiece(p), on ? on : off);
        if (there == (on != 0)) return true;
        util::log("wardrobe: %08X didn't change in place: respawning", on ? on : off);
    }
    clearStoryOutfit();
    const bool built = game::rebuildStoryCharacter(charHash());
    reload();
    if (!built) util::log("wardrobe: %s's ped did not rebuild", whoName());
    return built;
}
// on: put it on, adding it to the wardrobe first when it isn't owned yet. Worker fiber.
void setPiece(uint32_t id, std::string name, bool on) {
    jobs::post((on ? "Wearing " + name : "Taking off " + name).c_str(), [id, name, on] {
        if (!reload()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
        if (on) {
            static std::set<uint32_t> s_refused;  // asked for once a session (the wait is 1 s)
            if (s_refused.count(id) || !ensureOwned(id)) {
                // 1.6.0: the game keeps most unbought clothes out of the wardrobe. They go on the live character instead
                // (and are kept by a saved outfit); a respawn or a mission dresses them without.
                s_refused.insert(id);
                const Ped p = livePed();
                if (!p.valid()) return util::notify("%s: the game wouldn't add %s", whoName(), name.c_str());
                const std::vector<metaped::Worn> want = withPieces(p, {id});
                exactly(p, want, nullptr);
                WAIT(600);
                if (game::exists(p)) exactly(p, want, nullptr);
                const bool worn = hasItem(everyPiece(p), id);
                util::log("wardrobe: %08X on %s as a live piece: %s", id, whoName(), worn ? "on" : "didn't go on");
                util::notify(worn ? "%s: %s (save an outfit to keep it)" : "%s: %s didn't go on", whoName(), name.c_str());
                return ui::refresh();
            }
            const CatItem* c = catalog(id);
            unequipCategory(c ? c->cat : -1, id);
            reload();
            const Owned* o = owned(id);
            if (!o) return util::notify("%s: %s left the wardrobe", whoName(), name.c_str());
            if (!o->worn) {
                const uint64_t g[2] = {o->guid[0], o->guid[1]};
                equip(g_c.inv, g, true);
                waitWorn(id, true);
            }
        } else {
            const Owned* o = owned(id);
            if (!o || !o->worn) return util::notify("%s isn't wearing %s", whoName(), name.c_str());
            const uint64_t g[2] = {o->guid[0], o->guid[1]};
            equip(g_c.inv, g, false);
            waitWorn(id, false);
        }
        const bool built = on ? finishLook(id) : finishLook(0, id);
        const Owned* n = owned(id);
        const bool now = n && n->worn;
        if (!built) util::notify("%s: the wardrobe changed, but the character didn't rebuild", whoName());
        else if (on && now) util::notify("%s: %s", whoName(), name.c_str());
        else if (!on && !now) util::notify("%s took off %s", whoName(), name.c_str());
        else if (on) util::notify("%s: the game didn't put on %s", whoName(), name.c_str());
        else util::notify("%s can't go without %s (that slot stays filled)", whoName(), name.c_str());
        ui::refresh();
    });
}
void takeAll() {
    jobs::post("Removing clothes", [] {
        if (!reload()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
        int n = 0;
        if (const Ped p = livePed(); p.valid()) {  // 1.6.0: off the live character, no respawn
            const metaped::StripResult r = metaped::strip(p, true);
            if (r.ok) {
                util::notify("%s: %d removed, %d came back", whoName(), int(r.removed.size()), int(r.returned.size()));
                return ui::refresh();
            }
            util::log("wardrobe: strip failed: %s", r.why.c_str());
        }
        const std::vector<Owned> before = g_c.items;
        for (const Owned& o : before) {
            if (!o.worn || !catalog(o.item)) continue;  // the body item has no catalog entry and stays
            const uint64_t g[2] = {o.guid[0], o.guid[1]};
            equip(g_c.inv, g, false);
            ++n;
            WAIT(0);
        }
        const bool built = finishLook();
        int still = 0;
        for (const Owned& o : g_c.items)
            if (o.worn && catalog(o.item)) ++still;
        util::notify(built ? "%s: %d removed, %d still on" : "%s: %d removed in the wardrobe, but the character didn't rebuild",
                     whoName(), n, still);
        ui::refresh();
    });
}
void restoreStoryOutfit() {
    jobs::post("Restoring the story outfit", [] {
        util::Ini ini;
        ini.load(outfitsPath());
        const std::string saved = ini.get(storyKey());
        if (saved.empty()) return util::notify("No story outfit was replaced yet");
        const uint32_t outfit = uint32_t(strtoul(saved.c_str(), nullptr, 16));
        vh::invoke<void>(kSetOutfit, charHash(), outfit);
        const bool built = (outfit && playingAsTarget() && outfitlive::apply(outfit)) || game::rebuildStoryCharacter(charHash());
        util::notify(built ? "%s is back in the story outfit" : "%s: the story outfit was set, but the character didn't rebuild", whoName());
        ui::refresh();
    });
}

// ---- Saved Outfits (Riptide): named looks, each a story-outfit preset (as Menyoo saves them) and/or the pieces worn.
// outfits.ini: <who>_look_<n>=<name>|<preset hex, 0 for none>|<worn item ids>. The old numbered slots (<who>_1..5)
// are listed too, as "Outfit <n>".
struct Look { std::string key, name; uint32_t preset = 0; std::string items, exact; };  // exact: every piece on the character (1.6.0)
std::string who() { return whoMale() ? "jason" : "lucia"; }
std::vector<Look> looks(const std::string& w) {
    util::Ini ini;
    ini.load(outfitsPath());
    std::vector<Look> out;
    for (const auto& kv : ini.kv) {
        if (kv.first.rfind(w + "_look_", 0) == 0) {
            const std::vector<std::string> f = util::split(kv.second, '|');
            Look l;
            l.key = kv.first;
            l.name = f.size() > 0 ? util::trim(f[0]) : "";
            l.preset = f.size() > 1 ? uint32_t(strtoul(util::trim(f[1]).c_str(), nullptr, 16)) : 0;
            l.items = f.size() > 2 ? util::trim(f[2]) : "";
            l.exact = f.size() > 3 ? util::trim(f[3]) : "";
            if (l.name.empty()) l.name = "Unnamed";
            if (l.preset || !l.items.empty() || !l.exact.empty()) out.push_back(l);
        } else if (kv.first.size() == w.size() + 2 && kv.first.rfind(w + "_", 0) == 0 && isdigit(uint8_t(kv.first.back())) &&
                   !util::trim(kv.second).empty()) {
            out.push_back(Look{kv.first, util::fmt("Outfit %c", kv.first.back()), 0, util::trim(kv.second), ""});
        }
    }
    return out;
}
bool isLookPreset(uint32_t outfit) {
    for (const char* w : {"jason", "lucia"})
        for (const Look& l : looks(w))
            if (l.preset && l.preset == outfit) return true;
    return false;
}
void writeLooks(const std::string& w, const std::vector<Look>& ls) {
    util::Ini ini, keep;
    ini.load(outfitsPath());
    for (const auto& kv : ini.kv)
        if (kv.first.rfind(w + "_look_", 0) != 0 && !(kv.first.size() == w.size() + 2 && kv.first.rfind(w + "_", 0) == 0 && isdigit(uint8_t(kv.first.back()))))
            keep.set(kv.first, kv.second);
    int n = 0;
    for (const Look& l : ls) keep.set(util::fmt("%s_look_%d", w.c_str(), ++n), util::fmt("%s|%08X|", l.name.c_str(), l.preset) + l.items + "|" + l.exact);
    saveOutfits(keep);
}
// Worker fiber: the pieces first (as Outfits always did), then the preset on top, then one rebuild.
int g_lookPress = 0;  // only the newest outfit picked goes on: several presses used to queue and go on one after another
void applyLook(Look l) {
    const int press = ++g_lookPress;
    jobs::post(("Changing into " + l.name).c_str(), [l, press] {
        if (press != g_lookPress) return util::log("wardrobe: \"%s\" skipped: another outfit was picked after it", l.name.c_str());
        // 1.6.0: in place, piece by piece (see exactly). A look saved before 1.6.0 has no clothes list: its full outfit
        // goes on as before, and a list of pieces goes on over what you wear.
        Ped p = livePed();
        const std::vector<metaped::Worn> saved = parseExact(l.exact);
        if (p.valid() && (!saved.empty() || (!l.preset && !l.items.empty()))) {
            const double t0 = util::now();
            std::vector<uint32_t> items;
            for (const std::string& h : util::split(l.items, ','))
                if (uint32_t id = uint32_t(strtoul(h.c_str(), nullptr, 16))) items.push_back(id);
            const std::vector<metaped::Worn> want = saved.empty() ? withPieces(p, items) : saved;
            int n = 0;
            if (!saved.empty()) {
                if (reload()) n = flagsTo(items);
                if (storyOutfit() != l.preset) {
                    if (l.preset) vh::invoke<void>(kSetOutfit, charHash(), l.preset);
                    else clearStoryOutfit();
                }
                // One build of the whole look first (the game hides the body under the clothes); then the pieces are checked.
                std::vector<uint32_t> build;
                bool known = true;
                for (const metaped::Worn& x : want) {
                    if (metaped::bodyPart(x.cat)) continue;
                    if (catalog(x.item)) build.push_back(x.item);
                    else known = false;
                }
                std::vector<metaped::Component> before, now;
                if (known && !build.empty() && metaped::look(p, &before, nullptr) && metaped::dress(p, build, nullptr))
                    for (int i = 0; i < 30; ++i) {
                        WAIT(50);
                        if (!metaped::look(p, &now, nullptr) || metaped::differs(before, now)) break;
                    }
                else WAIT(n ? 300 : 0);  // the wardrobe's flags can dress the character by themselves a moment later
            }
            if (lacksOwnClothes(p, want)) {
                std::vector<metaped::Component> before, now;
                std::string how = "the game's record";
                if (metaped::look(p, &before, nullptr) && metaped::dress(p, {}, nullptr))
                    for (int i = 0; i < 50; ++i) {
                        WAIT(50);
                        if (metaped::look(p, &now, nullptr) && metaped::differs(before, now)) { WAIT(400); break; }
                    }
                if (lacksOwnClothes(p, want)) {
                    how = "a respawn";
                    game::rebuildStoryCharacter(charHash());
                    p = livePed();
                    if (!p.valid()) return util::notify("%s: %s couldn't be put on", whoName(), l.name.c_str());
                }
                util::log("wardrobe: the character's own clothes back through %s: %s", how.c_str(), lacksOwnClothes(p, want) ? "still missing" : "ok");
            }
            std::vector<metaped::Worn> differ;
            bool same = exactly(p, want, &differ);
            // Whatever the game still had on its way has landed by now: looked at once more, and put right.
            WAIT(1200);
            if (game::exists(p)) same = exactly(p, want, &differ);
            // Only what can be seen and changed counts for the message (clothes, accessories, hair), not the body's own layers.
            // A beard of the game's own has no key: another one in its place counts as it.
            const std::vector<metaped::Worn> onNow = everyPiece(p);
            auto filled = [](const std::vector<metaped::Worn>& v, uint32_t cat) {
                return std::any_of(v.begin(), v.end(), [cat](const metaped::Worn& x) { return x.cat == cat; }); };
            differ.erase(std::remove_if(differ.begin(), differ.end(), [&](const metaped::Worn& x) {
                             return !(catalog(x.item) || metaped::listable(x.cat)) ||
                                    (x.keyAt < 0 && metaped::hair(x.cat) && filled(onNow, x.cat) && filled(want, x.cat)); }), differ.end());
            same = same || differ.empty();
            reload();
            util::log("wardrobe: look \"%s\" on %s in place: %zu pieces, %zu different, %.1f s", l.name.c_str(), whoName(), want.size(),
                      differ.size(), util::now() - t0);
            if (same) util::notify(saved.empty() ? "%s: %s (saved by an older version: save it again to keep the clothes too)" : "%s: %s", whoName(), l.name.c_str());
            else util::notify("%s: %s, except %d piece%s the game wouldn't change", whoName(), l.name.c_str(), int(differ.size()), differ.size() == 1 ? "" : "s");
            return ui::refresh();
        }
        // A full outfit alone (Punisher) doesn't need the wardrobe's contents; pieces do.
        if (!reload() && !l.items.empty()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
        int n = 0;
        if (!l.items.empty()) {
            std::vector<uint32_t> want;
            for (const std::string& h : util::split(l.items, ','))
                if (uint32_t id = uint32_t(strtoul(h.c_str(), nullptr, 16))) want.push_back(id);
            const std::vector<Owned> before = g_c.items;
            for (const Owned& o : before) {
                if (!o.worn || std::find(want.begin(), want.end(), o.item) != want.end() || !catalog(o.item)) continue;
                const uint64_t g[2] = {o.guid[0], o.guid[1]};
                equip(g_c.inv, g, false);
                ++n;
                WAIT(0);
            }
            for (uint32_t id : want) {
                if (!owned(id)) ensureOwned(id);
                const Owned* o = owned(id);
                if (!o || o->worn) continue;
                const uint64_t g[2] = {o->guid[0], o->guid[1]};
                equip(g_c.inv, g, true);
                ++n;
                WAIT(0);
            }
        }
        if (l.preset) {
            const uint32_t cur = storyOutfit();
            if (cur && cur != l.preset && !isLookPreset(cur)) {  // a mission outfit: kept for Restore Story Outfit
                util::Ini ini;
                ini.load(outfitsPath());
                if (ini.get(storyKey()).empty()) {
                    ini.set(storyKey(), util::fmt("%08X", cur));
                    saveOutfits(ini);
                }
            }
            vh::invoke<void>(kSetOutfit, charHash(), l.preset);  // the story character keeps it (saves, respawns)
        } else {
            clearStoryOutfit();
        }
        // A whole outfit goes on live through the game's outfit code (as Menyoo did it): no respawn, so you stay where
        // you are. Pieces, or no live path, still need the rebuild.
        bool live = false;
        std::string why;
        if (l.preset && n == 0 && playingAsTarget()) live = outfitlive::apply(l.preset, &why);
        const bool built = live || game::rebuildStoryCharacter(charHash());
        WAIT(live ? 600 : 200);
        reload();
        const uint32_t now = storyOutfit();
        util::log("wardrobe: look \"%s\" on %s: preset %08X (now %08X), %d piece(s) changed, %s%s%s", l.name.c_str(), whoName(), l.preset,
                  now, n, live ? "worn live" : built ? "rebuilt" : "not rebuilt", why.empty() ? "" : "; live: ", why.c_str());
        if (l.preset && now != l.preset && !live) util::notify("%s: the game didn't take the %s outfit", whoName(), l.name.c_str());
        else if (!built) util::notify("%s: %s is set, but the character didn't rebuild (change area or reload to see it)", whoName(), l.name.c_str());
        else util::notify("%s: %s", whoName(), l.name.c_str());
        ui::refresh();
    });
}

void search(int menuId) {
    ui::textInput("Search (part of a name or colour):", ui::get(menuId).filter, [menuId](const std::string& s) {
        ui::get(menuId).filter = s;
        ui::refresh();
    });
}

void header(ui::Menu& m) {
    if (!g_cOk) {
        m.info("Wardrobe", g_cWhy.empty() ? "Not read yet." : g_cWhy, [] { return std::string("unavailable"); });
    }
}

void addCategories(ui::Menu& m, int group) {
    for (int c = 0; c < kCatCount; ++c) {
        if (kCats[c].group != group) continue;
        int n = 0, own = 0;
        for (int i = 0; i < kItemCount; ++i)
            if (kItems[i].cat == c && fits(kItems[i])) { ++n; own += owned(kItems[i].id) ? 1 : 0; }
        if (!n || (g_ownedOnly && !own)) continue;
        // Merge categories with the same name (two "Other" types).
        bool dup = false;
        for (int d = 0; d < c; ++d) dup |= kCats[d].group == group && std::string(kCats[d].name) == kCats[c].name;
        if (dup) continue;
        const int ci = c;
        std::string worn = wornIn(c);
        m.link(kCats[c].name, g_catMenu,
               util::fmt("%d items, %d in the wardrobe. Wearing: %s", n, own, worn.empty() ? "nothing" : worn.c_str()),
               [ci] { g_cat = ci; ui::get(g_catMenu).filter.clear(); })
            .val([n, own] { return g_ownedOnly ? util::fmt("%d", own) : util::fmt("%d", n); });
    }
}
}  // namespace

int buildMenu() {
    int id = ui::create("Wardrobe", "wardrobe");
    int clothing = ui::create("Clothing", "wardrobe_clothing");
    int body = ui::create("Hair & Body", "wardrobe_body");
    g_catMenu = ui::create("Category", "wardrobe_category");
    g_wearingMenu = ui::create("Wearing Now", "wardrobe_wearing");
    g_outfitsMenu = ui::create("Saved Outfits", "wardrobe_outfits");
    const int deleteMenu = ui::create("Delete a Saved Outfit");

    ui::get(id).rebuild = [clothing, body](ui::Menu& m) {
        // Riptide: Saved Outfits first, it's what you come here for most.
        m.link("Saved Outfits", g_outfitsMenu, "Your named looks (Punisher and the rest): wear one, save what you have on, or delete one.")
            .val([] { return util::fmt("%zu", looks(who()).size()); });
        reload();
        if (g_cOk) rememberOriginal();
        header(m);
        static const std::vector<std::string> kWho = {"Automatic", "Jason", "Lucia"};
        m.list("Character", &g_who, kWho, "Whose wardrobe: automatic is the story character you are (or were before a model change).",
               [] { ui::refresh(); })
            .val([] { return std::string(whoName()); });
        m.link("Wearing Now", g_wearingMenu, "Everything the character has on. Select an item to take it off.")
            .val([] { int n = 0; for (auto& o : g_c.items) n += o.worn; return util::fmt("%d", n); });
        m.action("Take Off Everything", "Remove every clothing, hair and cosmetic piece. The body stays. Required slots may fill themselves back in.",
                 [] { takeAll(); });
        m.link("Clothing", clothing, "Every top, jacket, pair of pants, shoes, hat, glasses, jewellery... Select any piece to put it on, owned or not.");
        m.link("Hair & Body", body, "Hairstyles, hair colour, facial hair, makeup, nails, tattoos, piercings, grills. Select any one to put it on.");
        m.toggle("Wardrobe Items Only", &g_ownedOnly, "On: list what the character owns. Off: the whole catalog. Selecting a piece adds it if needed, then puts it on or takes it off.",
                 [] {});
        m.toggle("Both Genders", &g_allGenders, "Also list items tagged for the other gender (they may not fit).", [] {});
        m.info("Items Owned", "Clothing and cosmetic items in the character's wardrobe.",
               [] { return g_cOk ? util::fmt("%zu", g_c.items.size()) : std::string("-"); });
        m.info("Note", "Putting a piece on or taking it off updates the wardrobe, drops a mission outfit that would hide the change, "
               "and respawns the character so the new clothes show. The first mission outfit is kept for Restore Story Outfit.",
               [] { return std::string("EXP"); });
        m.info("Catalog", "Clothing and cosmetics the game sells, with names from its own text tables.",
               [] { return util::fmt("%d items", kItemCount); });
    };
    ui::get(clothing).rebuild = [](ui::Menu& m) { reload(); header(m); addCategories(m, 0); };
    ui::get(body).rebuild = [](ui::Menu& m) { reload(); header(m); addCategories(m, 1); };

    ui::get(g_catMenu).rebuild = [](ui::Menu& m) {
        if (g_cat < 0 || g_cat >= kCatCount) return;
        reload();
        m.title = kCats[g_cat].name;
        m.action("Search in " + m.title, "Filter by name or colour.", [] { search(ui::currentMenu()); });
        if (!m.filter.empty()) m.action("Clear Search", "Show the whole category.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
        const std::string f = util::lower(m.filter);
        const std::string catName = kCats[g_cat].name;
        for (int i = 0; i < kItemCount; ++i) {
            const CatItem& c = kItems[i];
            if (std::string(kCats[c.cat].name) != catName || kCats[c.cat].group != kCats[g_cat].group) continue;
            if (!fits(c)) continue;
            const Owned* o = owned(c.id);
            if (g_ownedOnly && !o) continue;
            std::string l = label(c);
            if (!f.empty() && util::lower(l).find(f) == std::string::npos) continue;
            const uint32_t idv = c.id;
            const bool worn = o && o->worn;
            const bool has = o != nullptr;
            m.action(l,
                     util::fmt("%s. Item 0x%08X.%s", worn ? "Wearing it now (select to take it off)" : has ? "Select to put it on"
                                                                                                          : "Not in the wardrobe yet: select to add it and put it on",
                               idv, c.gender == 1 ? " Men's." : c.gender == 2 ? " Women's." : ""),
                     [idv, l, worn] { setPiece(idv, l, !worn); })
                .val([worn, has] { return std::string(worn ? "Wearing" : has ? "Owned" : "Add"); });
        }
    };

    ui::get(g_wearingMenu).rebuild = [](ui::Menu& m) {
        reload();
        header(m);
        for (const Owned& o : g_c.items) {
            if (!o.worn) continue;
            const CatItem* c = catalog(o.item);
            if (!c) continue;
            std::string l = label(*c);
            const uint32_t idv = o.item;
            m.action(l, util::fmt("%s. Select to take it off. Item 0x%08X.", kCats[c->cat].name, idv), [idv, l] { setPiece(idv, l, false); })
                .val([c] { return std::string(kCats[c->cat].name); });
        }
    };

    ui::get(g_outfitsMenu).rebuild = [deleteMenu](ui::Menu& m) {
        reload();
        header(m);
        const std::string w = who();
        for (const Look& l : looks(w)) {
            int pieces = 0;
            for (const std::string& h : util::split(l.items, ',')) pieces += strtoul(h.c_str(), nullptr, 16) ? 1 : 0;
            const int all = int(parseExact(l.exact).size());
            const std::string what = all ? util::fmt("everything that was on, %d pieces", all)
                                   : l.preset ? (pieces ? util::fmt("a full outfit plus %d piece%s", pieces, pieces == 1 ? "" : "s")
                                                        : std::string("a full outfit"))
                                              : util::fmt("%d piece%s", pieces, pieces == 1 ? "" : "s");
            m.action(l.name, util::fmt("Change into %s (%s). It goes on where you stand.", l.name.c_str(), what.c_str()),
                     [l] { applyLook(l); })
                .val([l] { return std::string(l.preset && storyOutfit() == l.preset ? "Wearing" : "Wear"); });
        }
        m.action("Save Current Look", "Type a name, and everything the character has on now (and any full outfit) is saved under it.", [] {
            ui::textInput("Name for this look:", "", [](const std::string& raw) {
                std::string name;
                for (char c : util::trim(raw))
                    if (c != '|' && c != '=') name += c;
                if (name.empty()) return;
                if (!reload()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
                const std::string w2 = who();
                std::vector<Look> ls = looks(w2);
                Look l{"", name, storyOutfit(), wornList(), exactTokens(everyPiece(livePed()))};
                util::log("wardrobe: saved \"%s\": outfit %08X, pieces %s", name.c_str(), l.preset, pieceList(parseExact(l.exact)).c_str());
                bool replaced = false;
                for (Look& o : ls)
                    if (util::lower(o.name) == util::lower(name)) o = l, replaced = true;
                if (!replaced) ls.push_back(l);
                writeLooks(w2, ls);
                util::notify("%s \"%s\" for %s", replaced ? "Updated" : "Saved", name.c_str(), whoName());
                ui::refresh();
            });
        });
        m.link("Delete a Saved Outfit", deleteMenu, "Pick one to delete (press twice to confirm).");
        util::Ini ini;
        ini.load(outfitsPath());
        const std::string orig = ini.get(w + "_original");
        m.action("Original Outfit", "What the character wore when you first opened the Wardrobe.", [orig] {
            if (orig.empty()) return util::notify("No original outfit saved yet");
            util::Ini now;
            now.load(outfitsPath());
            const std::string pieces = now.get(who() + "_original_pieces");
            if (!pieces.empty()) return applyLook(Look{"", "the original outfit", 0, orig, pieces});
            applyList(orig, "the original outfit");
        });
        m.action("Restore Story Outfit", "Put back the mission outfit that was on before the first wardrobe change (the prison jumpsuit, for example).",
                 [] { restoreStoryOutfit(); });
    };
    ui::get(deleteMenu).rebuild = [](ui::Menu& m) {
        static std::string s_armed;
        static double s_armedAt = 0;
        header(m);
        const std::string w = who();
        const std::vector<Look> all = looks(w);
        if (all.empty()) m.info("Nothing Saved", "No saved outfits for this character yet.");
        for (const Look& l : all) {
            const std::string name = l.name;
            m.action(name, "Press twice within 3 seconds to delete this saved outfit.", [name] {
                const double t = util::now();
                if (s_armed != name || t - s_armedAt > 3.0) {
                    s_armed = name;
                    s_armedAt = t;
                    return util::notify("Press again to delete \"%s\"", name.c_str());
                }
                s_armed.clear();
                const std::string w2 = who();
                std::vector<Look> ls = looks(w2), keep;
                for (const Look& o : ls)
                    if (o.name != name) keep.push_back(o);
                writeLooks(w2, keep);
                util::notify("Deleted \"%s\"", name.c_str());
                ui::refresh();
            });
        }
    };
    return id;
}

void tick(double) {}

// lab: "save NAME" keeps the current look, "wear NAME" puts one on, "list" logs what's on the character
void labLook(const std::string& act, const std::string& name) {
    if (act == "list") return util::log("lab: look: outfit %08X, flags %s, pieces %s", storyOutfit(), (reload(), wornList()).c_str(), pieceList(everyPiece(livePed())).c_str());
    std::vector<Look> ls = looks(who());
    if (act == "wear") {
        for (const Look& l : ls) if (util::lower(l.name) == util::lower(name)) return applyLook(l);
        return util::log("lab: look: no \"%s\"", name.c_str());
    }
    reload();
    const Look n{"", name, storyOutfit(), wornList(), exactTokens(everyPiece(livePed()))};
    bool replaced = false;
    for (Look& o : ls) if (util::lower(o.name) == util::lower(name)) o = n, replaced = true;
    if (!replaced) ls.push_back(n);
    writeLooks(who(), ls);
    util::log("lab: look: saved \"%s\": %s", name.c_str(), pieceList(parseExact(n.exact)).c_str());
}

void testWear(uint32_t id) {
    const CatItem* c = catalog(id);
    setPiece(id, c ? label(*c) : util::fmt("%08X", id), true);
}

// Saved and loaded by themselves (persist.h): the options, not the momentary effects.
const persist::Reg kPrefs([] {
    persist::addBool("wardrobe_owned_only", &g_ownedOnly);
    persist::addBool("wardrobe_both_genders", &g_allGenders);
});

}  // namespace wardrobe
