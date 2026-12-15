// Kerosene - Peds: spawn any ped beside you, or become one. Story characters. Outfits.
//
// The spawner and the model changer share the ped list (peds.txt, every category). Spawning uses the same
// creation path as bodyguards (game::createPed). Clothing for Jason and Lucia is the Wardrobe.
//
// * Model changer: creates a ped with the model where you stand and moves your control into it
//   (CHANGE_PLAYER_PED, confirmed in game 2026-12-02); your story character is hidden and kept (game.cpp).
// * Story characters: the game's persistent characters (_CREATE_PERSISTENT_CHARACTER, _FORCE_SPAWN_PERSCHAR,
//   _GET_PERSCHAR_PED_INDEX). ScriptHook VI confirmed that path in game for player_jason (run 39).
// * Live preview: while a spawner list is open, the highlighted ped stands hovering a few metres in front of you,
//   see-through, slowly turning, with its hitbox drawn round it (hitbox.cpp). Frozen, no collision, invincible,
//   deaf to events, alpha 190: all checked in game 2026-12-08 (lab: create, freeze, collide, alpha, place).
//   Selecting the row spawns the ped right under it, with the Spawn Options (count, behaviour, weapon, invincible).
// Clothing, hair and cosmetics for Jason and Lucia are the Wardrobe (wardrobe.cpp). Numbered outfit
// variants of any other ped (a_m_..._00 -> _01) are outfitVariant(), used by the NPC Inspector.
#include "kerosene.h"

#include <algorithm>
#include "persist.h"
#include "place.h"

namespace peds {
namespace {
int g_favMenu = -1, g_catMenu = -1, g_searchMenu = -1, g_charMenu = -1, g_spawnMenu = -1;
int g_cat = 0;
// The Animals page (peds.txt's "Animals/<class>/<habitat>", Kerosene 0.12): a list picked there is shown by the category
// page with g_cat = -2.
std::vector<int> g_customItems;
std::string g_customTitle;
int g_animalMenu = -1;
int g_animalControls = -1;
bool g_showRejected = false, g_spawnHere = false, g_despawnPrev = false;
std::vector<Ped> g_spawned;
Ped g_last;
std::string g_lastName;

// Spawn options
int g_count = 1, g_behaviour = 0, g_weapon = 0;  // g_weapon: 0 their own, then the game's weapon sets
bool g_invincible = false, g_preview = true;
int g_previewDist = 5;
const std::vector<std::string> kBehaviours = {"Their Own", "Wander", "Stand Still", "Attack You", "Fight Anyone Nearby",
                                              "Run From You", "Join Your Bodyguards"};

// Live preview
Ped g_prev;
uint64_t g_prevKey = 0;     // the model of g_prev
uint64_t g_want = 0;        // the highlighted row's model (0: no preview wanted)
std::string g_wantName;
double g_wantSince = 0;
bool g_prevJob = false;     // a preview is being created on the worker fiber
uint64_t g_prevFailed = 0;  // the game wouldn't make this one: don't keep trying
Vector3 g_prevSpot{};       // where it hovers (its feet's ground point)
place::Adjust g_adj;        // moved and turned from where it would stand (peds don't tip over)
float g_viewHdg = 0.f;      // the way you look (radians): the frame g_adj moves in
int g_placeMenu = -1;
double g_prevGroundAt = 0, g_prevBorn = 0;
float g_prevGround = 0;
bool g_prevGroundOk = false;

constexpr const char* kPrevVar = "RIPTIDE_PED_PREVIEW";
void dropPreview() {
    if (game::exists(g_prev)) game::deleteEntity(g_prev);
    g_prev = Ped{};
    g_prevKey = 0;
    place::notePreview(kPrevVar, g_prev, 0);
}
bool previewFor(uint64_t key) { return game::exists(g_prev) && g_prevKey == key; }

struct Character { uint32_t hash; const char* name; };
// joaat hashes the shipped scripts pass to the persistent-character natives (ScriptHook VI's
// trainer_data.inc); names recovered by hashing the public GTA VI name list. Unnamed ones keep their hash.
const Character kCharacters[] = {
    {0x072B3FF4u, "Jason"}, {0xD058819Fu, "Lucia"}, {0x89F3B0F2u, "Chester"}, {0xBF1039AFu, "Shanese"},
    {0xE71C90BBu, "Vicki"}, {0x48AF935Au, "Vinny"}, {0x0862229Au, "dj_bd"}, {0x7793429Du, "dj_tipdollaz"},
    {0x262B0CC1u, nullptr}, {0x30758620u, nullptr}, {0x3C9CB639u, nullptr}, {0x02E1BBB1u, nullptr},
    {0x0DAA44C8u, nullptr}, {0x3B767561u, nullptr}, {0x5DB8F15Eu, nullptr}, {0x7E6527FFu, nullptr},
    {0xD22B5422u, nullptr}, {0x032E1164u, nullptr}, {0x187E483Au, nullptr}, {0x275465E6u, nullptr},
    {0x507456D5u, nullptr}, {0x72516FA9u, nullptr},
};
std::string charName(const Character& c) { return c.name ? std::string(c.name) : util::fmt("Character 0x%08X", c.hash); }

bool shown(const models::Model& m) { return m.state >= 0 || g_showRejected; }

void become(uint64_t key, const std::string& label) {
    jobs::post(("Changing model to " + label).c_str(), [key, label] {
        if (!game::modelIsPed(key)) return util::notify("%s is not a ped model in this game build", label.c_str());
        if (game::setPlayerModel(key)) {
            animals::becameAnimal(game::me());
            util::notify("You are now %s", label.c_str());
        }
        else util::notify("The game didn't switch to %s (ViceHook.log)", label.c_str());
    });
}

void pruneSpawned() {
    g_spawned.erase(std::remove_if(g_spawned.begin(), g_spawned.end(), [](const Ped& p) { return !game::exists(p); }), g_spawned.end());
}

// What a new ped does (Spawn Options > Behaviour), on the worker fiber right after it is made.
void applyOptions(const Ped& p, int behaviour, int weapon, bool invincible) {
    const engine::Handle h = toHandle(p);
    if (invincible) ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
    if (weapon > 0 && weapon <= engine::ped::weaponSetCount()) {
        std::string why;
        if (!engine::ped::armGun(h, weapon - 1, &why)) util::log("ped spawn: no gun given (%s)", why.c_str());
    }
    const Ped me = game::me();
    switch (behaviour) {
        case 1: TASK::TASK_WANDER_STANDARD(p, 10.f, 10); break;
        case 2:
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);
            PED::SET_PED_KEEP_TASK(p, TRUE);
            TASK::TASK_STAND_STILL(p, -1);
            break;
        case 3:
            PED::SET_PED_KEEP_TASK(p, TRUE);
            TASK::TASK_COMBAT_PED(p, me, 0, 0, 0, 0);
            break;
        case 4: {
            // The nearest person who isn't you, yours, or another spawn of this batch.
            Ped best;
            float bd = 1e9f;
            const Vector3 at = game::coords(p);
            for (const Ped& o : game::nearbyPeds(60.f, 40)) {
                if (o == p || o == me || bodyguards::isBodyguard(o) || PED::IS_PED_DEAD_OR_DYING(o, TRUE)) continue;
                if (std::find(g_spawned.begin(), g_spawned.end(), o) != g_spawned.end()) continue;
                const float d = game::dist(game::coords(o), at);
                if (d < bd) bd = d, best = o;
            }
            PED::SET_PED_KEEP_TASK(p, TRUE);
            if (game::exists(best)) TASK::TASK_COMBAT_PED(p, best, 0, 0, 0, 0);
            else TASK::TASK_COMBAT_HATED_TARGETS(p, at, 60.f, 0, 0, 0, 0, 0.f);
            break;
        }
        case 5: TASK::TASK_FLEE_PED(p, me, 0, 0); break;
        case 6:
            if (!bodyguards::adopt(h)) util::notify("Your bodyguards are full (30 at most)");
            break;
        default: break;
    }
}

// Peds of this model, kept as mission entities so they don't stream out. With the preview up for this model
// they land right under it (the first exactly there, the rest in a ring), else 3 m in front of you.
void spawnBeside(uint64_t key, const std::string& label) {
    const bool dropPrev = g_despawnPrev;
    const int count = std::clamp(g_count, 1, 10), behaviour = g_behaviour, weapon = g_weapon;
    const bool invincible = g_invincible;
    const bool atPreview = previewFor(key);
    const Vector3 spot = g_prevSpot;
    const int turn = g_adj.turn;
    jobs::post(("Spawning " + label).c_str(), [key, label, dropPrev, count, behaviour, weapon, invincible, atPreview, spot, turn] {
        const bool loaded = game::loadModel(key, 6000);
        util::log("ped spawn \"%s\": key 0x%016llX loaded %d ped %d", label.c_str(), (unsigned long long)key, loaded, game::modelIsPed(key));
        if (!game::modelIsPed(key)) {
            game::releaseModel(key);
            return util::notify("%s is not a ped model in this game build", label.c_str());
        }
        Ped me = game::me();
        if (!game::exists(me)) { game::releaseModel(key); return; }
        Vector3 base = atPreview ? spot : game::offset(me, 0.f, 3.0f, 0.f);
        if (!atPreview) {
            float z = 0;
            if (game::groundZ(base, &z) && std::fabs(z - base.z) < 4.f) base.z = z;
        }
        const Vector3 mine = game::coords(me);
        const float heading = std::atan2(-(mine.x - base.x), mine.y - base.y) + float(turn) * 0.01745329252f;  // facing you, plus Turn (radians)
        Ped old = g_last;
        int made = 0;
        for (int i = 0; i < count; ++i) {
            Vector3 pos = base;
            if (i > 0) {  // a ring round the first
                const float a = float(i - 1) * 6.2831853f / float(std::max(1, count - 1)), r = 1.4f + 0.15f * float(count);
                pos.x += std::cos(a) * r;
                pos.y += std::sin(a) * r;
                float z = 0;
                if (game::groundZ(game::vec(pos.x, pos.y, base.z + 3.f), &z) && std::fabs(z - base.z) < 4.f) pos.z = z;
            }
            Ped p;
            bool ok = game::createPed(key, pos, heading, &p);
            if (!ok) {
                util::log("ped spawn \"%s\": attempt failed, retrying once", label.c_str());
                WAIT(250);
                game::loadModel(key, 2000);
                ok = game::createPed(key, pos, heading, &p);
            }
            if (!ok || !game::exists(p)) continue;
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
            ENTITY::SET_ENTITY_HEADING(p, heading);
            pruneSpawned();
            g_spawned.push_back(p);
            g_last = p;
            ++made;
            applyOptions(p, behaviour, weapon, invincible);
        }
        game::releaseModel(key);
        if (!made) return util::notify("Couldn't spawn %s (ViceHook.log)", label.c_str());
        if (dropPrev && game::exists(old) && old != g_last && old != game::me() && !bodyguards::isBodyguard(old)) {
            game::deleteEntity(old);
            g_spawned.erase(std::remove(g_spawned.begin(), g_spawned.end(), old), g_spawned.end());
        }
        g_lastName = label;
        if (made == 1) util::notify("Spawned %s", label.c_str());
        else util::notify("Spawned %d x %s", made, label.c_str());
    });
}

void deleteSpawned(Ped p) {
    if (!game::exists(p) || p == game::me() || bodyguards::isBodyguard(p)) return;
    game::deleteEntity(p);
}

// Story character: spawn (or find) the persistent character, return its ped.
Ped characterPed(const Character& c) {
    Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(c.hash);
    if (!pc.valid() || !PERSCHAR::_IS_PERSISTENT_CHARACTER_VALID(pc)) return Ped{};
    Ped ped = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
    if (game::exists(ped)) return ped;
    PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
    for (int i = 0; i < 60; ++i) {  // up to ~3 s
        ped = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
        if (game::exists(ped)) return ped;
        WAIT(50);
    }
    return Ped{};
}

void addModelItems(ui::Menu& menu, const std::vector<int>& idx, const std::string& filter) {
    auto& all = models::list(models::PEDS);
    std::string f = util::lower(filter);
    std::vector<uint64_t> seen;
    for (int i : idx) {
        const models::Model& m = all[size_t(i)];
        if (!shown(m)) continue;
        if (!f.empty() && util::lower(m.name).find(f) == std::string::npos) continue;
        if (std::find(seen.begin(), seen.end(), m.key) != seen.end()) continue;
        seen.push_back(m.key);
        uint64_t key = m.key;
        std::string pretty = models::prettyName(m.name);
        const char* st = m.state > 0 ? "accepted by the game" : m.state < 0 ? "REJECTED by this game build" : "not checked yet";
        const bool spawn = g_spawnHere;
        menu.action(pretty, util::fmt("%s this ped%s. Model \"%s\", key 0x%016llX, %s.", spawn ? "Spawn" : "Become", spawn && g_preview ? " where its preview hovers" : "", m.name.c_str(), (unsigned long long)key, st),
                    [key, pretty, spawn] { if (spawn) spawnBeside(key, pretty); else become(key, pretty); });
        if (spawn) menu.tag(key);
        favs::star(menu, favs::kPed, key, pretty);
        if (m.state < 0) menu.na();
    }
}

void search(int menuId) {
    ui::textInput("Search peds (part of a model name):", ui::get(menuId).filter, [menuId](const std::string& s) {
        ui::get(menuId).filter = s;
        ui::refresh();
    });
}

}  // namespace

std::string nameOf(uint64_t key) {
    const models::Model* m = models::find(models::PEDS, key);
    return m ? m->name : util::fmt("0x%016llX", (unsigned long long)key);
}

// Outfits of the same ped: first the numbered siblings (x_00, x_01...), else the same character family
// (the first five name parts: a_m_m_aa_bigshot_* holds every "bigshot" outfit). Only accepted models.
bool outfitVariant(uint64_t key, int dir, uint64_t* out, std::string* outName) {
    const models::Model* cur = models::find(models::PEDS, key);
    if (!cur) return false;
    const std::string& n = cur->name;
    auto collect = [&](auto match) {
        std::vector<const models::Model*> v;
        for (const models::Model& m : models::list(models::PEDS))
            if (m.state >= 0 && match(m.name) && std::find_if(v.begin(), v.end(), [&](const models::Model* o) { return o->key == m.key; }) == v.end())
                v.push_back(&m);
        std::sort(v.begin(), v.end(), [](const models::Model* x, const models::Model* y) { return x->name < y->name; });
        return v;
    };
    size_t d = n.size();
    while (d > 0 && n[d - 1] >= '0' && n[d - 1] <= '9') --d;
    std::vector<const models::Model*> fam;
    if (d < n.size() && d > 0) {
        const std::string base = n.substr(0, d);
        fam = collect([&](const std::string& m) {
            if (m.size() <= base.size() || m.compare(0, base.size(), base) != 0) return false;
            for (size_t i = base.size(); i < m.size(); ++i) if (m[i] < '0' || m[i] > '9') return false;
            return true;
        });
    }
    if (fam.size() < 2) {
        size_t cut = 0;
        int parts = 0;
        for (size_t i = 0; i < n.size() && parts < 5; ++i) if (n[i] == '_') { ++parts; cut = i + 1; }
        if (parts == 5) {
            const std::string prefix = n.substr(0, cut);
            fam = collect([&](const std::string& m) { return m.compare(0, prefix.size(), prefix) == 0; });
        }
    }
    if (fam.size() < 2) return false;
    size_t i = 0;
    while (i < fam.size() && fam[i]->key != key) ++i;
    if (i == fam.size()) i = 0;
    const models::Model* pick = fam[(i + fam.size() + size_t(dir > 0 ? 1 : fam.size() - 1)) % fam.size()];
    *out = pick->key;
    if (outName) *outName = pick->name;
    return true;
}

int buildMenu() {
    int id = ui::create("Peds", "ped_clothing");
    int changer = ui::create("Model Changer", "model_changer");
    g_spawnMenu = ui::create("Ped Spawner", "ped_spawner");
    g_catMenu = ui::create("Category", "ped_category");
    g_searchMenu = ui::create("Search Peds", "ped_search");
    g_charMenu = ui::create("Story Characters", "story_characters");
    g_animalMenu = ui::create("Animals", "ped_animals");
    g_animalControls = animals::buildMenu();

    ui::get(id)
        .link("Ped Spawner", g_spawnMenu, "Spawn any ped in front of you: every category in the list, from story characters to animals.")
        .link("Model Changer", changer, "Become any ped the game accepts: story characters, police, gangs, animals and more.")
        .link("Story Characters", g_charMenu, "Jason, Lucia and the other persistent story characters.")
        .action("Restore Original Character", "Back to your own story character, where you're standing now.", [] {
            jobs::post("Restoring your character", [] {
                if (!game::transformed()) return util::notify("You're already your own character");
                util::notify(game::restoreOriginal() ? "You're yourself again" : "Couldn't switch back (ViceHook.log)");
            });
        })
        .info("Current Model", "The model you're playing as.", [] { return nameOf(game::modelOf(game::me())); });

    g_favMenu = ui::create("Favorite Peds", "ped_favorites");
    ui::get(g_favMenu).rebuild = [](ui::Menu& m) {
        const bool spawn = g_spawnHere;
        for (const favs::Fav f : favs::list(favs::kPed)) {
            m.action(f.name, util::fmt("%s this ped. Model \"%s\".", spawn ? "Spawn" : "Become", nameOf(f.key).c_str()),
                     [f, spawn] { if (spawn) spawnBeside(f.key, f.name); else become(f.key, f.name); });
            if (spawn) m.tag(f.key);
            favs::star(m, favs::kPed, f.key, f.name);
        }
        if (favs::list(favs::kPed).empty())
            m.info("No Favorites Yet", "Highlight any ped or animal in a list and press F, or hold A on a controller.");
    };

    auto fillCategories = [](ui::Menu& m, bool spawn) {
        m.link("Favorites", g_favMenu, "Your favorite peds and animals. Press F on any of them in a list to add it, or hold A on a controller.",
               [spawn] { g_spawnHere = spawn; })
            .val([] { return favs::list(favs::kPed).empty() ? std::string() : util::fmt("%d", int(favs::list(favs::kPed).size())); });
        m.link("Search All Peds", g_searchMenu, spawn ? "Find a ped by name and spawn it." : "Find a ped model by name.", [spawn] {
             g_spawnHere = spawn;
         });
        auto& cats = models::categories(models::PEDS);
        auto& all = models::list(models::PEDS);
        bool animalsListed = false;
        for (size_t c = 0; c < cats.size(); ++c) {
            int n = 0;
            for (int i : cats[c].items) n += shown(all[size_t(i)]) ? 1 : 0;
            if (n == 0) continue;
            if (models::isAnimalCategory(cats[c].name)) {  // one Animals row: by class on its own page
                if (animalsListed) continue;
                animalsListed = true;
                int na = 0;
                for (const auto& cc : cats)
                    if (models::isAnimalCategory(cc.name))
                        for (int i : cc.items) na += shown(all[size_t(i)]) ? 1 : 0;
                m.link("Animals", g_animalMenu, util::fmt(spawn ? "%d animals by kind: mammals, birds, reptiles, fish and more." :
                                                                  "%d animals by kind. Animal Controls let you attack, jump and call as one.", na),
                       [spawn] { g_spawnHere = spawn; })
                    .val([na] { return util::fmt("%d", na); });
                continue;
            }
            int ci = int(c);
            m.link(cats[c].name, g_catMenu, util::fmt(spawn ? "%d peds. Select one to spawn it in front of you." : "%d models.", n), [ci, spawn] {
                 g_cat = ci;
                 g_spawnHere = spawn;
                 ui::get(g_catMenu).filter.clear();
             })
                .val([n] { return util::fmt("%d", n); });
        }
        m.toggle("Show Rejected Models", &g_showRejected, "Also list names the game rejected (they can't be used).", [] { ui::refresh(); })
            .info("Models Checked", "Every name is checked against the running game in the background; rejected ones are hidden.",
                  [] { return util::fmt("%d accepted / %d checked / %zu listed", models::accepted(models::PEDS), models::checked(models::PEDS),
                                        models::list(models::PEDS).size()); });
    };

    const int optsM = ui::create("Spawn Options", "ped_spawn_options");
    const char* const* sets = engine::ped::weaponSetNames();
    std::vector<std::string> weaponsL = {"Their Own"};
    for (int i = 0; i < engine::ped::weaponSetCount(); ++i) weaponsL.push_back(sets[i]);
    ui::get(optsM)
        .toggle("Live Preview", &g_preview, "The highlighted ped hovers in front of you, see-through and turning, with its "
                "hitbox, before you spawn it.", [] { if (!g_preview) reset(); })
        .integer("Preview Distance", &g_previewDist, 3, 12, 1, "%d m", "How far in front of you the preview hovers (and the ped lands).")
        .integer("How Many", &g_count, 1, 10, 1, "%d", "Peds made each time you select one (the rest stand in a ring round the first).")
        .list("Behaviour", &g_behaviour, kBehaviours, "What they do once spawned. Their Own: whatever the game has them do. "
              "Join Your Bodyguards: they follow and fight for you, like Mind Control.")
        .list("Weapon", &g_weapon, weaponsL, "A gun from this set, drawn (Their Own: none given).")
        .toggle("Invincible", &g_invincible, "Nothing can kill them.");

    g_placeMenu = ui::create("Position & Turn", "ped_place");
    ui::get(g_placeMenu).rebuild = [](ui::Menu& m) {
        m.info("Placing", "The last ped you highlighted keeps hovering while you adjust it here: go back to the list and select "
               "it to spawn it there.", [] { return g_wantName.empty() ? std::string("highlight one in a list first") : g_wantName; });
        place::addRows(m, &g_adj, place::kMove | place::kTurn, "ped");
    };
    ui::get(optsM).link("Position & Turn", g_placeMenu, "Move where it lands left, right, nearer, further, up onto something, "
                        "and turn which way it faces. The preview shows it.");

    ui::get(g_spawnMenu).rebuild = [fillCategories, optsM](ui::Menu& m) {
        m.link("Spawn Options", optsM, "Live preview, how many, behaviour, weapon, invincible.")
            .val([] { return g_count > 1 ? util::fmt("x%d, %s", g_count, kBehaviours[size_t(g_behaviour)].c_str()) : kBehaviours[size_t(g_behaviour)]; });
        m.toggle("Despawn Previous", &g_despawnPrev, "Delete the last ped this spawner made when you spawn the next one.")
            .action("Delete Last Spawned", "Remove the last ped this spawner made.", [] {
                pruneSpawned();
                if (!game::exists(g_last)) return util::notify("Nothing to delete");
                if (bodyguards::isBodyguard(g_last)) return util::notify("%s is one of your bodyguards: dismiss them on the Bodyguards page", g_lastName.c_str());
                const std::string name = g_lastName;
                deleteSpawned(g_last);
                pruneSpawned();
                util::notify("Deleted %s", name.c_str());
            })
            .val([] {
                pruneSpawned();
                return game::exists(g_last) ? g_lastName : std::string();
            })
            .action("Delete All Spawned", "Remove every ped this spawner made that is still in the world.", [] {
                pruneSpawned();
                int n = 0, guards = 0;
                std::vector<Ped> kept;
                for (Ped p : g_spawned) {
                    if (bodyguards::isBodyguard(p)) { ++guards; kept.push_back(p); continue; }  // dismissed on their own page
                    deleteSpawned(p);
                    ++n;
                }
                g_spawned = kept;
                g_last = Ped{};
                if (guards) util::notify("Deleted %d spawned peds. %d joined your bodyguards: Bodyguards > Dismiss All removes them", n, guards);
                else util::notify(n ? "Deleted %d spawned peds" : "No spawned peds to delete", n);
            })
            .val([] {
                pruneSpawned();
                return g_spawned.empty() ? std::string() : util::fmt("%d", int(g_spawned.size()));
            })
            .action("Spawn by Model Name...",
                    "Type an internal model name (e.g. a_c_shark), or a 64-bit key (0x...).", [] {
                        ui::textInput("Model name or 0x key:", "", [](const std::string& typed) {
                            std::string s = util::trim(typed);
                            if (s.empty()) return;
                            bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
                            spawnBeside(hex ? strtoull(s.c_str() + 2, nullptr, 16) : util::modelKey(s), s);
                        });
                    });
        fillCategories(m, true);
    };

    ui::get(changer).rebuild = [fillCategories](ui::Menu& m) {
        fillCategories(m, false);
    };
    ui::get(g_animalMenu).rebuild = [](ui::Menu& m) {
        auto& cats = models::categories(models::PEDS);
        auto& all = models::list(models::PEDS);
        // class (the part after "Animals/") -> every model of it, whatever the habitat
        std::vector<std::pair<std::string, std::vector<int>>> classes;
        std::vector<int> every;
        for (const auto& c : cats) {
            if (!models::isAnimalCategory(c.name)) continue;
            std::string cls = c.name.size() > 8 ? c.name.substr(8) : std::string("Other");
            const size_t slash = cls.find('/');
            if (slash != std::string::npos) cls = cls.substr(0, slash);
            auto it = std::find_if(classes.begin(), classes.end(), [&](const auto& p) { return p.first == cls; });
            if (it == classes.end()) classes.push_back({cls, {}}), it = classes.end() - 1;
            for (int i : c.items) it->second.push_back(i), every.push_back(i);
        }
        auto row = [&m, &all](const std::string& title, std::vector<int> items, const char* help) {
            std::sort(items.begin(), items.end(), [&all](int a, int b) { return models::prettyName(all[size_t(a)].name) < models::prettyName(all[size_t(b)].name); });
            int n = 0;
            for (int i : items) n += shown(all[size_t(i)]) ? 1 : 0;
            if (!n) return;
            m.link(title, g_catMenu, util::fmt(help, n), [title, items] {
                 g_cat = -2;
                 g_customTitle = title;
                 g_customItems = items;
                 ui::get(g_catMenu).filter.clear();
             })
                .val([n] { return util::fmt("%d", n); });
        };
        if (g_animalControls >= 0)
            m.link("Animal Controls", g_animalControls, "Playing as an animal: attack, jump, call and fly, on the keys and pad.");
        row("All Animals", every, "%d animals, A to Z.");
        for (const auto& c : classes) row(c.first, c.second, "%d animals of this kind.");
    };
    ui::get(g_catMenu).rebuild = [](ui::Menu& m) {
        if (g_cat == -2) {
            m.title = g_customTitle;
            m.action("Search in " + m.title, "Filter this list by name.", [] { search(ui::currentMenu()); });
            if (!m.filter.empty()) m.action("Clear Search", "Show the whole list.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
            addModelItems(m, g_customItems, m.filter);
            return;
        }
        auto& cats = models::categories(models::PEDS);
        if (g_cat < 0 || g_cat >= int(cats.size())) return;
        m.title = cats[size_t(g_cat)].name;
        m.action("Search in " + m.title, "Filter this category by name.", [] { search(ui::currentMenu()); });
        if (!m.filter.empty()) m.action("Clear Search", "Show the whole category.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
        addModelItems(m, cats[size_t(g_cat)].items, m.filter);
    };
    ui::get(g_searchMenu).rebuild = [](ui::Menu& m) {
        m.action("Search...", "Type part of a model name, e.g. \"police\" or \"shark\".", [] { search(g_searchMenu); })
            .val([] { return ui::get(g_searchMenu).filter.empty() ? std::string("(type)") : "\"" + ui::get(g_searchMenu).filter + "\""; });
        if (ui::get(g_searchMenu).filter.empty()) return;
        std::vector<int> all(models::list(models::PEDS).size());
        for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
        addModelItems(m, all, m.filter);
    };

    ui::Menu& ch = ui::get(g_charMenu);
    for (const Character& c : kCharacters) {
        const Character cc = c;
        const std::string nm = charName(c);
        ch.action("Spawn " + nm, "Spawn this story character next to you (only while the game has the character loaded).", [cc, nm] {
              jobs::post(("Spawning " + nm).c_str(), [cc, nm] {
                  Ped p = characterPed(cc);
                  if (!game::exists(p)) return util::notify("%s isn't available at this point of the story", nm.c_str());
                  game::teleport(p, game::offset(game::me(), 0.f, 2.5f, 0.f));
                  util::notify("%s is here", nm.c_str());
              });
          }).exp();
        ch.action("Become " + nm, "Switch your model to this character's model.", [cc, nm] {
              jobs::post(("Becoming " + nm).c_str(), [cc, nm] {
                  Ped p = characterPed(cc);
                  uint64_t key = game::exists(p) ? game::modelOf(p) : 0;
                  if (!key) return util::notify("%s isn't available at this point of the story", nm.c_str());
                  if (game::setPlayerModel(key)) util::notify("You are now %s", nm.c_str());
                  else util::notify("The game didn't switch to %s", nm.c_str());
              });
          }).exp();
    }

    return id;
}

// ---- live preview -----------------------------------------------------------------------------------------
namespace {
bool onSpawnList() {
    if (!g_spawnHere || !g_preview || !ui::isOpen()) return false;
    const int cur = ui::currentMenu();
    return cur == g_catMenu || cur == g_searchMenu || cur == g_favMenu;
}

// Where the preview hovers: g_previewDist m out along the camera's flat forward from you.
Vector3 previewGround(double now) {
    const Vector3 me = game::coords(game::me());
    const Vector3 fwd = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    float fx = fwd.x, fy = fwd.y;
    const float l = std::sqrt(fx * fx + fy * fy);
    if (l < 0.05f) { const float h = game::heading(game::me()); fx = -std::sin(h); fy = std::cos(h); }
    else fx /= l, fy /= l;
    g_viewHdg = std::atan2(-fx, fy);
    const float d = float(g_previewDist);
    Vector3 at = game::vec(me.x + fx * d, me.y + fy * d, me.z);
    if (now >= g_prevGroundAt) {  // the ground under it, 5 times a second
        g_prevGroundAt = now + 0.2;
        float z = 0;
        g_prevGroundOk = game::groundZ(game::vec(at.x, at.y, me.z + 4.f), &z) && std::fabs(z - me.z) < 8.f;
        if (g_prevGroundOk) g_prevGround = z;
    }
    at.z = g_prevGroundOk ? g_prevGround : me.z - 1.0f;
    return at;
}

void makePreview(uint64_t key) {
    g_prevJob = true;
    jobs::post("Preview", [key] {
        struct Done { ~Done() { g_prevJob = false; } } done;
        if (g_want != key) return;
        if (!game::loadModel(key, 4000) || !game::modelIsPed(key)) {
            game::releaseModel(key);
            g_prevFailed = key;
            return;
        }
        if (g_want != key || !game::exists(game::me())) { game::releaseModel(key); return; }
        const Vector3 g = previewGround(util::now());
        Ped p;
        const bool ok = game::createPed(key, game::vec(g.x, g.y, g.z + 1.6f), 0.f, &p);
        game::releaseModel(key);
        if (!ok || !game::exists(p)) { g_prevFailed = key; return; }
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
        ENTITY::SET_ENTITY_COLLISION(p, FALSE, FALSE, FALSE);
        ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
        ENTITY::SET_ENTITY_ALPHA(p, 190, FALSE);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);
        PED::SET_PED_CAN_RAGDOLL(p, FALSE);
        TASK::TASK_STAND_STILL(p, -1);
        if (g_want != key || game::exists(g_prev)) {  // the highlight moved on while it was made
            Entity e = p;
            game::deleteEntity(e);
            return;
        }
        g_prev = p;
        g_prevKey = key;
        g_prevBorn = util::now();
        place::notePreview(kPrevVar, g_prev, key);
    });
}
}  // namespace

bool isPreview(const Entity& e) { return game::exists(g_prev) && e == g_prev; }

void tick(double now) {
    static bool recovered = false;
    if (!recovered) { recovered = true; place::recoverPreview(kPrevVar); }
    uint64_t want = 0;
    if (onSpawnList() && game::exists(game::me())) {
        const ui::Item* it = ui::currentItem();
        if (it && it->tag) want = it->tag;
    }
    static uint64_t picked = 0;  // the last one highlighted in a list: what Position & Turn places
    if (want) picked = want;
    if (g_preview && ui::isOpen() && ui::currentMenu() == g_placeMenu) want = picked;  // adjusting it: it stays up
    if (want != g_want) {
        g_want = want;
        g_wantSince = now;
        const models::Model* m = want ? models::find(models::PEDS, want) : nullptr;
        g_wantName = m ? models::prettyName(m->name) : std::string();
    }
    if (game::exists(g_prev) && g_prevKey != g_want) dropPreview();
    if (!game::exists(g_prev)) g_prev = Ped{};
    if (g_want && !g_prev.valid() && !g_prevJob && g_want != g_prevFailed && now - g_wantSince > 0.22 && !jobs::busy())
        makePreview(g_want);
    if (!game::exists(g_prev)) return;
    // Hover with a gentle bob, turning slowly. Feet 0.45 m off the ground.
    Vector3 g = place::moved(previewGround(now), g_viewHdg, g_adj);
    if (g_adj.right != 0.f || g_adj.fwd != 0.f) {  // moved: the ground at the new spot
        float gz = 0;
        if (game::groundZ(game::vec(g.x, g.y, g.z + 3.f), &gz) && std::fabs(gz - (g.z - g_adj.up)) < 6.f) g.z = gz + g_adj.up;
    }
    g_prevSpot = g;
    engine::Vec3 mn{}, mx{};
    const float feet = hitbox::bounds(g_prevKey, &mn, &mx) ? -mn.z : 1.0f;
    const float t = float(now - g_prevBorn);
    const float z = g.z + feet + 0.45f + 0.08f * std::sin(t * 2.2f);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_prev, game::vec(g.x, g.y, z), FALSE, FALSE, FALSE, 0.f);
    if (g_adj.turn) {  // turned by hand: it stands still the way it will spawn
        const Vector3 mine = game::coords(game::me());
        ENTITY::SET_ENTITY_HEADING(g_prev, std::atan2(-(mine.x - g.x), mine.y - g.y) + float(g_adj.turn) * 0.01745329252f);
    } else {
        ENTITY::SET_ENTITY_HEADING(g_prev, std::fmod(t * 0.9f, 6.2831853f));
    }
}

void draw() {
    if (ui::hidden() || !game::exists(g_prev)) return;
    const engine::Handle h = toHandle(g_prev);
    hitbox::drawEntity(h, 0x3EE0F0FF, 3, 2.f);
    // A ring on the ground where it will stand, sized to its footprint (a crab gets a small one, a horse a big one).
    engine::Vec3 mn{}, mx{};
    const bool sized = hitbox::bounds(g_prevKey, &mn, &mx) && mx.z - mn.z < 2.4f;  // some story models report ~6 m
    const float ring = sized ? std::clamp(0.6f * std::max(mx.x - mn.x, mx.y - mn.y) + 0.15f, 0.25f, 2.5f) : 0.8f;
    const Vector3 c = g_prevSpot;
    for (int i = 0; i < 32; ++i) {
        const float a0 = float(i) * 6.2831853f / 32.f, a1 = float(i + 1) * 6.2831853f / 32.f;
        hitbox::drawLine3(engine::Vec3{c.x + std::cos(a0) * ring, c.y + std::sin(a0) * ring, c.z + 0.05f},
                          engine::Vec3{c.x + std::cos(a1) * ring, c.y + std::sin(a1) * ring, c.z + 0.05f}, 0x3EE0F0B0, 2.f);
    }
    // Name and size over its head.
    const Vector3 top = game::offset(g_prev, 0.f, 0.f, sized ? mx.z + 0.3f : 1.3f);
    float x, y;
    if (!hitbox::projectPoint(engine::Vec3{top.x, top.y, top.z}, &x, &y)) return;
    const std::string name = g_wantName.empty() ? peds::nameOf(g_prevKey) : g_wantName;
    const std::string sub = sized ? util::fmt("%.2f m tall  |  select to spawn%s", mx.z - mn.z, g_count > 1 ? util::fmt(" %d", g_count).c_str() : "")
                                  : std::string("select to spawn");
    ui::text(name, x + ui::PX(1), y + ui::PY(1), 0.016f, 0x000000C0, 1);
    ui::text(name, x, y, 0.016f, 0xFFFFFFFF, 1);
    ui::text(sub, x + ui::PX(1), y + ui::PY(19), 0.0115f, 0x000000C0, 1);
    ui::text(sub, x, y + ui::PY(18), 0.0115f, 0x9FE8F0FF, 1);
}

void reset() {
    g_want = 0;
    dropPreview();
}

void spawnNamed(const std::string& nameOrKey) {
    std::string s = util::trim(nameOrKey);
    if (s.empty()) return;
    const bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    spawnBeside(hex ? strtoull(s.c_str() + 2, nullptr, 16) : util::modelKey(s), s);
}

// Saved and loaded by themselves (persist.h): the options, not the momentary effects.
const persist::Reg kPrefs([] {
    persist::addBool("peds_despawn_previous", &g_despawnPrev);
    persist::addBool("peds_preview", &g_preview);
    persist::addInt("peds_preview_distance", &g_previewDist, 3, 12);
    persist::addInt("peds_spawn_count", &g_count, 1, 10);
    persist::addInt("peds_spawn_behaviour", &g_behaviour, 0, 6);
    persist::addInt("peds_spawn_weapon", &g_weapon, 0, 32);
    persist::addBool("peds_spawn_invincible", &g_invincible);
});

}  // namespace peds
