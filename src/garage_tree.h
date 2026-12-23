// Garage Delivery's reading of the save's garages (1.21.0): pure logic, no natives, so it can be tested
// offline.
//
// The inventory is a tree of records: item, slot, GUID, children. A garage is a record in the garage slot (E99F1E83); under
// it a node, a storage (slotid_garage) and the cars. Vehicle Storage (slotid_vehicle_storage) holds more storages. A car is
// any record whose item is one of the catalog's 388 vehicle items, wherever it is; its children are the paint and parts
// it has on, each by its item id. The mod natives want the part's own hash, which garage_items.inc gives.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace garage {
struct CarItem { uint32_t id, kit; const char* model; const char* name; };
struct GarageItem { uint32_t id; const char* name; };
struct ModItem { uint32_t id, part; };
#include "garage_items.inc"

template <class T, size_t N> const T* byId(const T (&list)[N], uint32_t id) {
    const T* it = std::lower_bound(std::begin(list), std::end(list), id, [](const T& a, uint32_t b) { return a.id < b; });
    return it != std::end(list) && it->id == id ? it : nullptr;
}
inline const CarItem* carItem(uint32_t id) { return byId(kCarItems, id); }
inline const GarageItem* garageItem(uint32_t id) { return byId(kGarageItems, id); }
inline uint32_t partOf(uint32_t id) { const ModItem* m = byId(kModItems, id); return m ? m->part : 0; }
inline bool isRestore(uint32_t id) { return std::binary_search(std::begin(kRestoreItems), std::end(kRestoreItems), id); }

inline bool isPreset(uint32_t id) { return std::binary_search(std::begin(kPresetItems), std::end(kPresetItems), id); }

constexpr uint32_t kGarageSlot = 0xE99F1E83u;
constexpr uint32_t kStorageSlot = 0x48C26615u;         // slotid_garage: the record that holds a garage's cars
constexpr uint32_t kVehicleStorageSlot = 0x54952067u;  // slotid_vehicle_storage
constexpr uint32_t kWardrobe = 0x350BCC77u;            // a character's clothes, hundreds of records: no cars in there

struct Rec { uint32_t item = 0, slot = 0, kids = 0; uint64_t guid[2] = {}; };

// Preset: the car's base version (the game files' preset record names this very item and the car's own kit): `part` is the
// preset's hash. NotAPart: keys and the like, or an item this build's catalog doesn't have.
enum class Kind { Part, Preset, Repair, NotAPart };
struct Entry { uint32_t item = 0, slot = 0, part = 0; Kind kind = Kind::NotAPart; };
inline Entry entryOf(const Rec& r) {
    Entry e{r.item, r.slot, partOf(r.item), Kind::NotAPart};
    if (isRestore(r.item)) e.kind = Kind::Repair;
    else if (e.part) e.kind = isPreset(r.item) ? Kind::Preset : Kind::Part;
    return e;
}

struct Car {
    uint32_t item = 0, slot = 0;
    uint64_t guid[2] = {};
    const CarItem* info = nullptr;
    int place = -1;  // index in Tree::places
    std::vector<Entry> entries;
    // The preset its record names, 0 when it names none.
    uint32_t preset() const {
        for (const Entry& e : entries) if (e.kind == Kind::Preset) return e.part;
        return 0;
    }
};
struct Place {
    uint32_t item = 0;
    uint64_t guid[2] = {};
    enum Type { Garage, Storage, Other } type = Other;
    std::string name;  // unique on the page
    int cars = 0;
    bool holds = false;  // it has a storage record (an owned garage's empty one too)
};
struct Tree {
    std::vector<Place> places;  // garages by name, then storages, then Other Storage
    std::vector<Car> cars;      // in the order of the places, then as the save has them
    std::string log;            // the branches with garages and cars, one record per line (no parts)
    int records = 0;
    bool whole = true;          // false: stopped at the limit, or a record couldn't be read
};

// The walk, a few records at a time so no frame pays for all of it. Child: bool(const uint64_t guid[2], uint32_t i, Rec*).
class Walker {
    struct Node { Rec r; uint32_t next = 0; int place = -1, car = -1, depth = 0; bool inStorage = false; };
    std::vector<Node> stack;
    Tree t;
    int other = -1;
    static constexpr int kMost = 60000, kDeep = 24;

    int addPlace(const Rec& r, Place::Type type) {
        Place p;
        p.item = r.item, p.guid[0] = r.guid[0], p.guid[1] = r.guid[1], p.type = type;
        t.places.push_back(p);
        return int(t.places.size()) - 1;
    }
    void line(const Node& n) {
        char b[128];
        std::snprintf(b, sizeof b, "%*s%08X in %08X, %u inside, %016llX%016llX\n", n.depth * 2, "", n.r.item, n.r.slot, n.r.kids,
                      (unsigned long long)n.r.guid[1], (unsigned long long)n.r.guid[0]);
        t.log += b;
    }

  public:
    void start(const Rec& root) {
        *this = Walker{};
        Node n;
        n.r = root;
        stack.push_back(n);
    }
    bool running() const { return !stack.empty(); }
    // True when the walk is done (finish() has the result).
    template <class Child> bool step(Child child, int budget) {
        while (!stack.empty() && budget > 0) {
            Node& at = stack.back();
            if (at.next >= at.r.kids) { stack.pop_back(); continue; }
            Rec r;
            const bool ok = child(at.r.guid, at.next++, &r);
            --budget;
            if (!ok) { t.whole = false; continue; }
            if (++t.records >= kMost) { t.whole = false; stack.clear(); break; }
            if (at.car >= 0) {  // a car's own children: what's on it
                t.cars[size_t(at.car)].entries.push_back(entryOf(r));
                continue;
            }
            Node n;
            n.r = r, n.place = at.place, n.depth = at.depth + 1, n.inStorage = at.inStorage;
            if (at.r.slot == kVehicleStorageSlot) n.place = addPlace(r, Place::Storage);
            else if (r.slot == kGarageSlot) n.place = addPlace(r, Place::Garage);
            if (r.slot == kStorageSlot && n.place >= 0) t.places[size_t(n.place)].holds = true;
            if (const CarItem* c = carItem(r.item)) {
                if (n.place < 0) {
                    if (other < 0) other = addPlace(Rec{}, Place::Other);
                    n.place = other;
                }
                Car car;
                car.item = r.item, car.slot = r.slot, car.guid[0] = r.guid[0], car.guid[1] = r.guid[1];
                car.info = c, car.place = n.place;
                ++t.places[size_t(n.place)].cars;
                n.car = int(t.cars.size());
                t.cars.push_back(car);
            }
            if (n.place >= 0 || r.slot == kVehicleStorageSlot) line(n);
            if (!r.kids || r.item == kWardrobe) continue;
            if (n.depth >= kDeep) { t.whole = false; continue; }
            stack.push_back(n);  // `at` is no longer valid
        }
        return stack.empty();
    }

    // Names the places, drops the ones that are neither a garage of yours nor hold a car, and sorts.
    Tree finish() {
        std::vector<size_t> order;
        for (size_t i = 0; i < t.places.size(); ++i) {
            Place& p = t.places[i];
            const GarageItem* g = p.type == Place::Garage ? garageItem(p.item) : nullptr;
            if (!p.cars && !g) continue;  // the garage slot also has a dozen places that aren't garages (mod shops...)
            if (p.type == Place::Garage && !g) p.type = Place::Other;
            p.name = g ? (*g->name ? g->name : "Garage") : p.type == Place::Storage ? "Storage" : "Other Storage";
            order.push_back(i);
        }
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const Place &x = t.places[a], &y = t.places[b];
            if (x.type != y.type) return x.type < y.type;
            const bool ux = x.name == "Garage", uy = y.name == "Garage";  // the ones without a name of their own last
            return ux != uy ? uy : x.name < y.name;
        });
        std::vector<int> to(t.places.size(), -1);
        std::vector<Place> places;
        for (size_t i : order) {
            to[i] = int(places.size());
            places.push_back(t.places[i]);
        }
        for (size_t i = 0; i < places.size();) {  // "Garage 1", "Garage 2"
            size_t j = i + 1;
            while (j < places.size() && places[j].name == places[i].name) ++j;
            if (j - i > 1)
                for (size_t k = i; k < j; ++k) places[k].name += " " + std::to_string(k - i + 1);
            i = j;
        }
        for (Car& c : t.cars) c.place = to[size_t(c.place)];
        std::stable_sort(t.cars.begin(), t.cars.end(), [](const Car& a, const Car& b) { return a.place < b.place; });
        t.places = std::move(places);
        Tree out = std::move(t);
        *this = Walker{};
        return out;
    }
};

// Factory paint and paint type are jobs, not parts: the game never keeps them in their own slot (its scripts leave these
// two slots out when they look for a part on a car, 973ba46b f_179d8f). A factory paint holds a respray, which holds the
// primary paint; a paint type holds the finish. That is how the game tells which one a car has (973ba46b f_233d1), so
// that's how they are checked here.
constexpr uint32_t kFactoryPaint = 0x45080836u, kPaintType = 0x1B060A0Cu;
constexpr uint32_t kPrimaryPaint = 0xFDB508CBu, kFinish = 0xC22B0BD3u;
inline uint32_t paintSlotOf(uint32_t slot) { return slot == kFactoryPaint ? kPrimaryPaint : slot == kPaintType ? kFinish : 0; }
// What the job leaves on the car. inside: the first item in an item (0: none, or the game doesn't say).
template <class Inside> uint32_t paintIn(uint32_t slot, uint32_t part, Inside inside) {
    const uint32_t first = inside(part);
    return slot == kFactoryPaint && first ? inside(first) : first;
}

// What to fit, in order: paint first (the game's f_19ae15 sets the colours before the parts), then wheels, then the
// rest. slotOf: the slot the game puts a part in (0: the game doesn't take it as a part).
struct Fit { uint32_t item = 0, part = 0, slot = 0; int rank = 0; bool covered = false; };  // covered: a later one has its slot
inline int rankOf(uint32_t slot, uint32_t part) {
    // The five stock factory colours (catalog type 4D3CD855) share the factory paint slot with the 315 named ones; a car
    // can have one of each on record. The named one goes on last, so it's the one you see.
    for (uint32_t base : {0x1F6D834Cu, 0xA4B34595u, 0xCA89AB45u, 0xDAD90526u, 0x18D0AACFu})
        if (part == base) return 0;
    switch (slot) {
        case 0x45080836u: return 1;                                                                          // factory paint
        case 0xFDB508CBu: case 0x96853611u: case 0x32A87BF6u: case 0xE2A9482Fu: case 0xCA4430C4u: return 2;  // colours
        case 0x1B060A0Cu: case 0x6111A819u: case 0x0EE0D415u: case 0xAF7C31ECu: return 3;                    // finish, premixes
        case 0x5A3D8325u: return 4;                                                                          // pearl
        case 0x5FBD8E4Du: case 0x9377C44Bu: case 0x70CC453Cu: case 0x011A656Du: case 0xF58F0E57u: case 0x39D5E253u:
        case 0xC603838Cu: case 0x8CBB1281u: case 0xE3BFB1ACu: case 0x69916BD7u: return 5;  // rims, sizes, rim paint
        default: return 6;
    }
}
template <class SlotOf> std::vector<Fit> plan(const Car& car, SlotOf slotOf, std::vector<Entry>* unmatched) {
    std::vector<Fit> out;
    for (const Entry& e : car.entries) {
        if (e.kind == Kind::Repair || e.kind == Kind::Preset) continue;
        const uint32_t slot = e.part ? slotOf(e.part) : 0;
        if (e.kind != Kind::Part || !slot || slot == e.part) { if (unmatched) unmatched->push_back(e); continue; }
        out.push_back({e.item, e.part, slot, rankOf(slot, e.part), false});
    }
    std::stable_sort(out.begin(), out.end(), [](const Fit& a, const Fit& b) { return a.rank < b.rank; });
    for (size_t i = 0; i < out.size(); ++i)
        for (size_t j = i + 1; j < out.size(); ++j) {
            const uint32_t paint = paintSlotOf(out[i].slot);
            out[i].covered = out[i].covered || out[j].slot == out[i].slot || (paint && out[j].slot == paint);
        }
    return out;
}
}  // namespace garage
