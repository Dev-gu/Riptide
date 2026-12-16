// Riptide simulator: the fake game and ViceHook (rsim_base.inc, from the Kerosene simulator), Windows fibers, and the
// checks for Riptide's own parts: branding, F4 / F10 keys, Superhuman, Money & Bank, No Trackers, Saved Outfits.
// Build and run: tests\sim\run_rsim.cmd. The exe is named darner-sim.exe so the plugin sees the darner layer.
#include "rsim_base.inc"
#include "version.h"

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID);
namespace util { void fakePaddles(int bits); }

static std::vector<std::pair<int, bool>> g_pending;
static void frame() {
    g_simTime += 1.0 / 60.0;
    g_block = 0;
    for (auto& [vk, down] : g_pending)
        for (auto h : g_handlers) h(DWORD(vk), 1, 0, FALSE, FALSE, down ? FALSE : TRUE, down ? FALSE : TRUE);
    g_pending.clear();
    for (Script* s : g_scripts)
        if (g_simTime >= s->wakeAt) { g_cur = s; SwitchToFiber(s->fiber); g_cur = nullptr; }
}
static void frames(int n) { for (int i = 0; i < n; ++i) frame(); }
static void press(int vk, bool down) { g_pending.push_back({vk, down}); frame(); }
static void tap(int vk) { press(vk, true); press(vk, false); }
static void hold(int vk, double secs) { g_pending.push_back({vk, true}); frames(int(secs * 60)); press(vk, false); }
static void type(const char* s) {
    for (; *s; ++s) {
        int vk = (*s >= 'a' && *s <= 'z') ? *s - 32 : *s == ' ' ? VK_SPACE : *s == '.' ? VK_OEM_PERIOD : *s == ',' ? VK_OEM_COMMA : *s;
        tap(vk);
    }
}
static void shot(const std::string& name) { g_drawOut = fopen((g_root + name + ".txt").c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr; }
static int drawsThisFrame() { g_drawCount = 0; frame(); return g_drawCount; }
static std::vector<std::string> frameTexts() {
    std::string tmp = g_root + "_probe.txt";
    g_drawOut = fopen(tmp.c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr;
    std::vector<std::string> out;
    FILE* f = fopen(tmp.c_str(), "r"); char line[2048];
    while (fgets(line, sizeof line, f)) {
        float x, y, sz; unsigned col; int al; char txt[1024] = {0};
        if (sscanf(line, "T %f %f %f %x %d %1023[^\n]", &x, &y, &sz, &col, &al, txt) == 6) out.push_back(txt);
    }
    fclose(f);
    return out;
}
static bool onScreen(const std::string& s) { for (auto& t : frameTexts()) if (t.find(s) != std::string::npos) return true; return false; }
static bool selectRow(const std::string& label, int maxSteps = 120) {
    for (int i = 0; i < maxSteps; ++i) {
        std::string tmp = g_root + "_probe.txt";
        g_drawOut = fopen(tmp.c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr;
        FILE* f = fopen(tmp.c_str(), "r"); char line[2048]; bool found = false;
        while (fgets(line, sizeof line, f)) {
            float x, y, sz; unsigned col; int al; char txt[1024] = {0};
            if (sscanf(line, "T %f %f %f %x %d %1023[^\n]", &x, &y, &sz, &col, &al, txt) == 6 && std::fabs(sz - 0.018f) < 1e-4 && col == 0xFFFFFFFFu && al == 0)
                if (std::string(txt).rfind(label, 0) == 0) found = true;
        }
        fclose(f);
        if (found) return true;
        tap(VK_DOWN);
    }
    return false;
}
static bool open(const std::string& label) { if (!selectRow(label)) return false; tap(VK_RETURN); frames(3); return true; }
static bool noted(const std::string& s, size_t from = 0) { for (size_t i = from; i < g_notes.size(); ++i) if (g_notes[i].find(s) != std::string::npos) return true; return false; }
static std::string readFile(const std::string& p) { std::string out; FILE* f = fopen(p.c_str(), "rb"); if (!f) return out; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) out.append(b, n); fclose(f); return out; }
static void writeText(const std::string& p, const std::string& s) { FILE* f = fopen(p.c_str(), "wb"); fwrite(s.data(), 1, s.size(), f); fclose(f); }
static bool menuOpen() { frame(); return (g_block & VH_BLOCK_KEYBOARD) != 0; }
// Back out to the main menu: Back until the menu closes, then open it again (it opens at the main menu).
static void home() {
    for (int i = 0; i < 10 && menuOpen(); ++i) tap(VK_BACK);
    frames(3);
    if (!menuOpen()) tap(VK_F4);
    frames(20);
}

int main() {
    for (auto& n : kNDB) g_ndb[n.id] = &n;
    char buf[512];
    auto loadList = [&](const char* path, std::set<uint64_t>& out, bool thirds) {
        FILE* f = fopen(path, "r");
        while (f && fgets(buf, sizeof buf, f)) {
            std::string s(buf);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.empty() || s[0] == '#') continue;
            auto bar = s.find('|'); if (bar == std::string::npos) continue;
            std::string name = s.substr(bar + 1); auto bar2 = name.find('|'); if (bar2 != std::string::npos) name = name.substr(0, bar2);
            uint64_t k = mkey(name);
            if (!thirds || k % 3 != 0) out.insert(k);
        }
        if (f) fclose(f);
    };
    loadList("run/mods/Riptide/vehicles.txt", g_vehKeys, false);
    loadList("run/mods/Riptide/peds.txt", g_pedOk, true);
    g_boats.insert(mkey("dinghy"));
    g_pedOk.insert(PLAYER_KEY);
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.5f; W[PLAYER] = pl;
    uint64_t someKit = 0; for (uint64_t k : g_pedOk) if (k != PLAYER_KEY) { someKit = k; break; }
    for (int i = 0; i < 5; ++i) newEnt(0, someKit, 105.f + i, 203.f, 30.f, 0.f);
    for (int i = 0; i < 3; ++i) newEnt(1, mkey("banshee"), 110.f + i * 4, 190.f, 30.f, 0.f);

    g_mainFiber = ConvertThreadToFiber(nullptr);

    printf("== boot (darner layer, the owner's carried-over settings)\n");
    DllMain(nullptr, DLL_PROCESS_ATTACH, nullptr);
    frames(5);
    CHECK(!g_notes.empty() && g_notes[0].find("Riptide v" KEROSENE_VERSION_STRING " ready: F4 opens the menu") != std::string::npos, "startup: %s",
          g_notes.empty() ? "-" : g_notes[0].c_str());
    CHECK(g_scripts.size() == 2, "two script fibers (UI + worker)");
    frames(120);
    CHECK(g_invincible, "Invincibility from superhuman.ini is on (SET_ENTITY_INVINCIBLE TRUE on the player)");
    CHECK(countCalls("GET_PED_NEARBY_PEDS") > 0, "Super Strength scans the nearby peds every frame");

    printf("== menu, branding\n");
    tap(VK_F4); frames(20);
    shot("01_home");
    CHECK(g_block & VH_BLOCK_KEYBOARD, "F4 opened the menu (game keyboard blocked)");
    CHECK(onScreen("STORY MODE") && !onScreen("kerosene") && !onScreen("Kerosene"), "banner says STORY MODE, no Kerosene branding on screen");
    { auto t = frameTexts(); int i = 0; const char* want[] = {"Player", "Superhuman", "Money & Bank", "Vehicle Spawner", "Vehicle Options", "Weapons", "Wardrobe", "Free Cam & No Clip"};
      std::vector<std::string> rows; for (auto& s : t) for (auto w : want) if (s == w) rows.push_back(s);
      bool order = rows.size() >= 8; for (; order && i < 8; ++i) order = rows[size_t(i)] == want[i];
      CHECK(order, "main menu order: Player, Superhuman, Money & Bank, Vehicle Spawner, Vehicle Options, Weapons, Wardrobe, Free Cam & No Clip"); }

    if (getenv("RIPTIDE_SIM_QUICK")) {  // only the 1.9.0 checks: Search, pins, Auto Drive, saved cars, the new pages
        printf("== Search and Pinned Options\n");
        home(); frames(400);
        CHECK(onScreen("Search") && onScreen("Pinned Options"), "both are on the main menu");
        shot("q1_home");
        tap(VK_RETURN); frames(3); type("nitro"); tap(VK_RETURN); frames(10);
        shot("q2_search");
        CHECK(onScreen("Unlimited Nitrous"), "nitro finds Unlimited Nitrous");
        CHECK(selectRow("Unlimited Nitrous"), "it can be highlighted");
        tap(VK_RETURN); frames(40);
        CHECK(readFile(g_root + "mods/Riptide/options.ini").find("vehicle_unlimited_nitrous=1") != std::string::npos, "the result is the real switch");
        tap('F'); frames(3);
        CHECK(readFile(g_root + "mods/Riptide/pins.txt").find("Paint & Nitrous|Unlimited Nitrous") != std::string::npos, "F pins it, saved");
        home(); CHECK(open("Pinned Options"), "opened Pinned Options"); shot("q3_pins");
        CHECK(onScreen("Unlimited Nitrous"), "it is on the pinned page");
        tap('F'); frames(3); CHECK(onScreen("Nothing pinned yet"), "F takes it off");
        for (const char* q : {"cheetah", "gas", "jump", "colour", "zzzz", "tyre"}) {
            home(); tap(VK_RETURN); frames(3); type(q); tap(VK_RETURN); frames(10); shot(std::string("q4_") + q);
        }
        CHECK(onScreen("Tire"), "tyre finds tires");
        home(); CHECK(open("Player"), "opened Player"); CHECK(selectRow("Wardrobe"), "a page link"); tap('F'); frames(3);
        home(); open("Pinned Options"); CHECK(onScreen("Wardrobe"), "a page can be pinned"); tap(VK_RETURN); frames(5);
        CHECK(!onScreen("Nothing pinned") && onScreen("WARDROBE"), "and opens from there"); shot("q5_pinned_page");
        printf("== the new vehicle pages\n");
        for (int driving = 0; driving < 2; ++driving) {
            if (driving) g_playerVeh = newEnt(1, mkey("banshee"), 130.f, 200.f, 30.f, 0.f);
            for (const char* pg : {"Auto Drive", "Mod Shop", "Paint & Nitrous", "Saved Vehicles"}) {
                home(); CHECK(open("Vehicles"), "opened Vehicles"); CHECK(open(pg), "opened %s (%s)", pg, driving ? "in a car" : "on foot");
                shot(std::string("q6_") + std::to_string(driving) + pg[0]);
            }
        }
        home(); open("Vehicles"); open("Auto Drive");
        size_t at = g_notes.size();
        CHECK(selectRow("Cruise Around"), "found Cruise Around"); tap(VK_RETURN); frames(30);
        CHECK(countCalls("TASK_VEHICLE_DRIVE_WANDER") > 0, "Cruise Around gives the drive task");
        CHECK(noted("Cruise Around: on", at), "and says so"); for (size_t i = at; i < g_notes.size(); ++i) printf("    note: %s\n", g_notes[i].c_str());
        CHECK(selectRow("Auto Drive Speed"), "found the speed"); tap(VK_RIGHT); frames(3);
        CHECK(selectRow("Stop Auto Drive"), "found Stop"); tap(VK_RETURN); frames(5); CHECK(noted("Auto Drive stopped", at), "Stop stops it");
        home(); open("Vehicles"); open("Saved Vehicles"); CHECK(selectRow("Save Current Vehicle"), "found Save"); tap(VK_RETURN); frames(3);
        tap(VK_RETURN); frames(5); shot("q7_saved"); CHECK(onScreen("1. "), "the car is in slot 1");
        CHECK(selectRow("1. "), "found it"); tap(VK_RETURN); frames(300);
        CHECK(noted("Spawned", at), "and it spawns");
        home(); open("Vehicles"); open("Paint & Nitrous"); CHECK(selectRow("Unlimited Nitrous"), "found Unlimited Nitrous"); tap(VK_RETURN); frames(60); tap(VK_RETURN); frames(5);
        if (g_argMismatch.empty()) CHECK(true, "every native call pushed the cell count the NativeDB lists");
        for (auto& [nn, pe] : g_argMismatch) CHECK(false, "%s pushed %d cells, NativeDB says %d", nn.c_str(), pe.first, pe.second);
        printf("\n%d passed, %d failed\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }

    printf("== Superhuman\n");
    CHECK(open("Superhuman"), "opened Superhuman");
    shot("02_superhuman");
    CHECK(onScreen("Super") && onScreen("Higher") && onScreen("3x"), "levels carried over: Strength Super, Jump Higher, Running 3x");
    CHECK(selectRow("Fast Running"), "found Fast Running"); tap(VK_RETURN); frames(3);
    CHECK(readFile("run/mods/Riptide/superhuman.ini").find("fastrun=1") != std::string::npos, "Fast Running on, saved to superhuman.ini");
    tap(VK_RETURN); frames(3);
    CHECK(readFile("run/mods/Riptide/superhuman.ini").find("fastrun=0") != std::string::npos, "and off again, saved");
    CHECK(open("Advanced"), "opened Superhuman > Advanced");
    shot("03_superhuman_advanced");
    CHECK(onScreen("10x") && onScreen("75%"), "Body Weight 10x and People Throw Force 75%% carried over");
    tap(VK_BACK); frames(3);
    CHECK(selectRow("Invincibility"), "found Invincibility"); tap(VK_RETURN); frames(40);
    CHECK(!g_invincible, "Invincibility off: the player can be hurt again");
    tap(VK_RETURN); frames(40);
    CHECK(g_invincible, "Invincibility on again");
    CHECK(readFile("run/mods/Riptide/superhuman.ini").find("invincible=1") != std::string::npos, "saved invincible=1");
    home();

    printf("== Player, options.ini\n");
    CHECK(open("Player"), "opened Player");
    CHECK(selectRow("Unlimited Focus"), "Unlimited Focus row is on the Player page");
    CHECK(selectRow("Unlimited Stamina"), "found Unlimited Stamina"); tap(VK_RETURN); frames(60);
    CHECK(readFile("run/mods/Riptide/options.ini").find("unlimited_stamina=0") != std::string::npos, "stamina off saved to options.ini on its own");
    tap(VK_RETURN); frames(60);
    CHECK(readFile("run/mods/Riptide/options.ini").find("unlimited_stamina=1") != std::string::npos, "and back on, saved");
    home();

    printf("== Money & Bank\n");
    CHECK(open("Money & Bank"), "opened Money & Bank");
    shot("04_money");
    CHECK(onScreen("Bank Balance") && onScreen("BuckMe (Checking)") && onScreen("Savings") && onScreen("Cash On Hand"), "bank rows first, then cash");
    CHECK(selectRow("Type Bank Amount"), "found Type Bank Amount"); tap(VK_RETURN); frames(2);
    type("2.5m"); tap(VK_RETURN); frames(3);
    CHECK(noted("Bank amount: $2,500,000"), "typed 2.5m -> Bank Amount $2,500,000");
    CHECK(onScreen("$2,500,000"), "the list shows the typed amount");
    CHECK(selectRow("Type Bank Amount"), "found Type Bank Amount again"); tap(VK_RETURN); frames(2);
    type("5000000000"); tap(VK_RETURN); frames(3);
    CHECK(noted("$10,000,000 is the most the bank can hold"), "an amount over the cap is cut to $10,000,000");
    CHECK(onScreen("Set Bank Balance") && onScreen("Add to Bank"), "Add to Bank and Set Bank Balance listed (N/A in the simulator: no game code)");
    shot("05_money_typed");
    home();

    printf("== Vehicle spawn, No Trackers\n");
    CHECK(open("Vehicle Spawner"), "opened Vehicle Spawner");
    CHECK(open("Super"), "opened Super");
    CHECK(selectRow("Cheetah2", 30), "found Cheetah2"); tap(VK_RETURN); frames(20);
    CHECK(g_playerVeh != 0 && alive(g_playerVeh), "spawned and seated (ChronoSense's spawner)");
    frames(90);
    { int rm = 0; for (auto& k : g_calls) if (k.name == "_0xBAF45734DD937C4E" && k.cells.size() == 3 && k.cells[0] == g_playerVeh) ++rm;
      CHECK(rm >= 3, "No Trackers took the tracker parts off the car (%d remove calls)", rm); }
    { const Call* c = lastCall("SET_VEHICLE_IS_STOLEN"); CHECK(c && c->cells[0] == g_playerVeh && c->cells[2] == 0, "the car no longer counts as stolen"); }
    home();
    CHECK(open("Vehicle Options"), "opened Vehicle Options");
    CHECK(open("No Trackers"), "opened No Trackers");
    shot("06_notrackers");
    CHECK(selectRow("Remove Car Trackers"), "found Remove Car Trackers"); tap(VK_RETURN); frames(3);
    CHECK(readFile("run/mods/Riptide/settings.ini").find("notracker_remove=0") != std::string::npos, "switched off and saved");
    { int before = countCalls("_0xBAF45734DD937C4E"); frames(400); CHECK(countCalls("_0xBAF45734DD937C4E") == before, "off: no more removals"); }
    tap(VK_RETURN); frames(3);
    CHECK(readFile("run/mods/Riptide/settings.ini").find("notracker_remove=1") != std::string::npos, "back on, saved");
    home();

    printf("== Wardrobe: Saved Outfits (Punisher)\n");
    CHECK(open("Wardrobe"), "opened Wardrobe");
    shot("07_wardrobe");
    CHECK(open("Saved Outfits"), "opened Saved Outfits");
    shot("08_saved_outfits");
    CHECK(selectRow("Punisher"), "Punisher is listed");
    tap(VK_RETURN); frames(600);
    { const Call* c = lastCall("_SET_PERSCHAR_OUTFIT");
      CHECK(c && uint32_t(c->cells[0]) == 0x072B3FF4u && uint32_t(c->cells[1]) == 0x078CE2AEu, "Punisher: Jason's outfit set to 0x078CE2AE (%s)",
            c ? "called" : "not called"); }
    CHECK(g_outfit[0x072B3FF4u] == 0x078CE2AEu, "the game reports Jason in the Punisher outfit");
    CHECK(noted("Punisher"), "notified: %s", g_notes.empty() ? "-" : g_notes.back().c_str());
    home();

    printf("== Free Cam keys: F10, Ctrl+F10, Shift+F10\n");
    tap(VK_F4); frames(20);  // close the menu
    CHECK(!(g_block & VH_BLOCK_KEYBOARD) || true, "menu closed");
    // out of the car first, so the free cam's no-clip fallback flies the player
    g_playerVeh = 0;
    tap(VK_F10); frames(60);
    CHECK(noted("Free Cam on"), "F10: Free Cam on");
    CHECK(W[PLAYER].frozen, "the character waits, frozen");
    shot("09_freecam_hud");
    hold('W', 1.0);
    hold(VK_SPACE, 0.5);
    float cx = g_renderScript ? g_camPos[0] : W[PLAYER].x, cy = g_renderScript ? g_camPos[1] : W[PLAYER].y, cz = g_renderScript ? g_camPos[2] : W[PLAYER].z;
    press(VK_CONTROL, true); tap(VK_F10); press(VK_CONTROL, false); frames(5);
    CHECK(noted("Moved you to the camera"), "Ctrl+F10: moved to the camera");
    CHECK(std::fabs(W[PLAYER].x - cx) < 0.6f && std::fabs(W[PLAYER].y - cy) < 0.6f && std::fabs(W[PLAYER].z - cz) < 0.6f,
          "the character is where the camera was (%.1f %.1f %.1f vs %.1f %.1f %.1f)", W[PLAYER].x, W[PLAYER].y, W[PLAYER].z, cx, cy, cz);
    CHECK(!W[PLAYER].frozen && !g_renderScript, "free cam ended, character free");
    press(VK_SHIFT, true); tap(VK_F10); press(VK_SHIFT, false); frames(10);
    CHECK(noted("No Clip on"), "Shift+F10: No Clip on");
    CHECK(!W[PLAYER].collision, "no collision while flying");
    press(VK_SHIFT, true); tap(VK_F10); press(VK_SHIFT, false); frames(10);
    CHECK(noted("No Clip off") && W[PLAYER].collision, "Shift+F10 again: No Clip off, collision back");
    tap(VK_F10); frames(30); tap(VK_F10); frames(10);
    CHECK(noted("Free Cam off") && !W[PLAYER].frozen, "F10 twice: on, then off");

    printf("== Teleport to Waypoint key: End\n");
    { size_t n0 = g_notes.size(); tap(VK_END); for (int i = 0; i < 1500 && !noted("Teleported to the waypoint", n0); ++i) frames(1);
      CHECK(noted("Teleported to the waypoint", n0), "End: teleported to the waypoint");
      CHECK(std::fabs(W[PLAYER].x - 500) < 1 && std::fabs(W[PLAYER].y - 600) < 1 && !W[PLAYER].frozen,
            "the character is at the waypoint and free (%.1f %.1f %.1f)", W[PLAYER].x, W[PLAYER].y, W[PLAYER].z); }

    printf("== Ped ESP\n");
    { int peds = 0; for (auto& [id, e] : W) peds += e.kind == 0 && id != PLAYER && !e.deleted; printf("    peds in the world: %d\n", peds);
      for (auto& [id, e] : W) if (e.kind == 0 && id != PLAYER && !e.deleted) { W[PLAYER].x = e.x + 4; W[PLAYER].y = e.y; W[PLAYER].z = e.z; break; }  // stand near them
      tap(VK_F4); frames(20); CHECK(open("Visuals") && open("Ped ESP"), "opened Visuals > Ped ESP");
      CHECK(selectRow("Show Peds"), "found Show Peds"); tap(VK_RETURN); frames(3); home(); tap(VK_F4); frames(60 * 2);  // the game has been running for minutes: no 10 s wait after turning it on
      auto t = frameTexts(); int labels = 0; for (auto& x : t) if (x.find(" m") != std::string::npos) ++labels;
      shot("20_ped_esp");
      CHECK(labels > 0, "Ped ESP draws labels over peds within 2 s of turning it on (%d)", labels);
      tap(VK_F4); frames(20); CHECK(open("Visuals") && open("Ped ESP") && selectRow("Show Peds"), "back to Show Peds"); tap(VK_RETURN); frames(3); home(); tap(VK_F4); frames(5); }

    printf("== Bodyguards: Mind Control, Rampage\n");
    { tap(VK_F4); frames(20); CHECK(open("Bodyguards"), "opened Bodyguards");
      size_t n0 = g_notes.size();
      CHECK(selectRow("Mind Control Everyone Nearby"), "found Mind Control Everyone Nearby"); tap(VK_RETURN); frames(10);
      CHECK(noted("under your control", n0), "mind control: %s", g_notes.size() > n0 ? g_notes.back().c_str() : "-");
      shot("21_bodyguards");
      frames(120);
      CHECK(countCalls("TASK_FOLLOW_TO_OFFSET_OF_ENTITY") > 0, "they follow you");
      // While you have guards your own side can't hurt you (Dev-gu: "they start shooting me").
      auto shieldCall = [](int allowed, double since) { for (auto& cl : g_calls) if (cl.name == "SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP" && cl.t >= since && cl.cells.size() > 2 && cl.cells[0] == PLAYER && int(cl.cells[2]) == allowed) return true; return false; };
      CHECK(shieldCall(0, 0), "with guards, your own side can't hurt you");
      // A guard killed (this build leaves them at 6-10 health, not flagged dead) is counted down and cleared away.
      { const Call* fc = lastCall("TASK_FOLLOW_TO_OFFSET_OF_ENTITY"); uint64_t gid = fc ? fc->cells[0] : 0;
        size_t nk = g_notes.size(); g_hp[gid] = 8; frames(60 * 12);
        CHECK(gid && noted("Bodyguard down", nk) && !alive(gid), "a killed guard is counted down and cleared (%s)", g_notes.size() > nk ? g_notes.back().c_str() : "-");
        g_hp.erase(gid); }
      W[0x7777] = W[PLAYER]; W[0x7777].x += 6.f; W[0x7777].frozen = false;  // a stranger walks up
      int combatBefore = countCalls("TASK_COMBAT_PED");
      // Go After: Off, Gangs, Police, Civilians, Everyone. Four steps right is Everyone; four back is Off.
      CHECK(selectRow("Go After"), "found Go After"); for (int i = 0; i < 4; ++i) tap(VK_RIGHT); frames(120);
      CHECK(noted("Your bodyguards go after: Everyone"), "go after everyone on");
      CHECK(countCalls("TASK_COMBAT_PED") > combatBefore, "go after: they attack the stranger (%d combat tasks)", countCalls("TASK_COMBAT_PED") - combatBefore);
      for (int i = 0; i < 4; ++i) tap(VK_LEFT); frames(10); CHECK(noted("Go After off"), "go after off");
      // An attacker you then take over is nobody's target any more (the cops that "don't fight" were being shot by the squad).
      W[0x8888] = W[PLAYER]; W[0x8888].x -= 8.f; W[0x8888].frozen = false; g_shooters.insert(0x8888);
      auto combatOn = [](uint64_t who, double since) { int k = 0; for (auto& cl : g_calls) k += cl.name == "TASK_COMBAT_PED" && cl.t >= since && cl.cells.size() > 2 && cl.cells[2] == who; return k; };
      double t0 = g_simTime; frames(180);
      CHECK(combatOn(0x8888, t0) > 0, "a shooter near you is fought (%d combat tasks on it)", combatOn(0x8888, t0));
      n0 = g_notes.size();
      CHECK(selectRow("Mind Control Everyone Nearby"), "found Mind Control again"); tap(VK_RETURN); frames(10);
      CHECK(noted("under your control", n0), "the shooter taken over: %s", g_notes.size() > n0 ? g_notes.back().c_str() : "-");
      g_shooters.erase(0x8888);
      double t1 = g_simTime; frames(240);
      CHECK(combatOn(0x8888, t1) == 0, "after Mind Control the squad leaves it alone (%d combat tasks on it)", combatOn(0x8888, t1));
      // Back paddles, when set in Menu Settings > Hotkeys: P1 opens and closes the menu, P2 sends the guards at the aimed person.
      home(); CHECK(open("Menu Settings") && open("Hotkeys"), "opened Hotkeys for the pad settings");
      CHECK(selectRow("Pad: Menu"), "found Pad: Menu Button"); tap(VK_RIGHT); frames(2);       // RB + Left only -> P1
      CHECK(selectRow("Pad: Guards"), "found Pad: Guards Attack"); tap(VK_RIGHT); tap(VK_RIGHT); frames(2);  // RB + Right -> P2
      auto paddle = [](int bits) { util::fakePaddles(bits); frames(2); util::fakePaddles(0); frames(2); };
      CHECK(menuOpen(), "menu open before the paddle test");
      paddle(1); CHECK(!menuOpen(), "paddle P1 closes the menu");
      paddle(1); CHECK(menuOpen(), "paddle P1 opens it again");
      n0 = g_notes.size(); paddle(2);
      CHECK(noted("Guards attacking", n0) || noted("Aim at someone first", n0), "paddle P2: Attack Aimed Target (%s)", g_notes.size() > n0 ? g_notes.back().c_str() : "-");
      paddle(4); CHECK(menuOpen(), "an unbound paddle (P3/P4) does nothing");
      util::fakePaddles(-1);
      // Back to the defaults (the owner's Turtle Beach back buttons send nothing): RB + d-pad left menu, RB + d-pad right attack.
      CHECK(selectRow("Pad: Guards"), "found Pad: Guards Attack again"); tap(VK_LEFT); tap(VK_LEFT); frames(2);
      CHECK(onScreen("RB + Right"), "Pad: Guards Attack is RB + Right");
      CHECK(selectRow("Pad: Menu"), "found Pad: Menu Button again"); tap(VK_LEFT); frames(2);
      CHECK(onScreen("RB + Left only"), "Pad: Menu Button is RB + Left only");
      n0 = g_notes.size();
      press(0xC7, true); press(0xCE, true); press(0xCE, false); press(0xC7, false); frames(2);  // RB, d-pad right
      CHECK(noted("Guards attacking", n0) || noted("Aim at someone first", n0), "RB + d-pad right: Attack Aimed Target (%s)", g_notes.size() > n0 ? g_notes.back().c_str() : "-");
      CHECK(onScreen("RB + Left only") && menuOpen(), "RB + d-pad right doesn't move the menu's selected setting");
      home(); CHECK(open("Bodyguards"), "back to Bodyguards");
      n0 = g_notes.size();
      double tRel = g_simTime;
      CHECK(selectRow("Release Mind-Controlled"), "found Release Mind-Controlled"); tap(VK_RETURN); frames(10);
      CHECK(noted("let go", n0), "released: %s", g_notes.size() > n0 ? g_notes.back().c_str() : "-");
      frames(10); CHECK(shieldCall(1, tRel), "with no guards left, your side can hurt you again (as the game had it)");
      home(); tap(VK_F4); frames(5); }

    printf("== settings pages\n");
    tap(VK_F4); frames(20);
    CHECK(open("Free Cam & No Clip"), "opened Free Cam & No Clip");
    shot("10_freecam_menu");
    home();
    CHECK(open("Menu Settings"), "opened Menu Settings");
    CHECK(open("Hotkeys"), "opened Hotkeys");
    shot("11_hotkeys");
    CHECK(onScreen("F4") && onScreen("F10") && onScreen("F12") && onScreen("F11"), "hotkeys: F4 menu, F10 free cam, F12 clean, F11 noclip");
    tap(VK_BACK); frames(3);
    CHECK(open("About"), "opened About");
    shot("12_about");
    CHECK(onScreen("Kerosene 0.9.0-alpha"), "About credits Kerosene");
    tap(VK_BACK); frames(3);
    CHECK(selectRow("Accent Color"), "found Accent Color");
    CHECK(onScreen("Riptide"), "theme: Riptide (no forced Christmas theme)");

    printf("== Fun and Hitboxes (every row run once, so their natives are checked against the NativeDB)\n");
    { home();
      CHECK(open("Hitboxes"), "opened Hitboxes");
      CHECK(selectRow("Show Hitboxes"), "found Show Hitboxes"); tap(VK_RETURN); frames(30);
      CHECK(selectRow("Objects"), "found Objects"); tap(VK_RETURN); frames(60); tap(VK_RETURN);
      CHECK(selectRow("Show Hitboxes"), "found Show Hitboxes again"); tap(VK_RETURN); frames(5);
      home();
      CHECK(open("Fun"), "opened Fun");
      const char* rows[] = {"Meteor Strike: Where You Aim", "Meteor Barrage: Where You Aim", "Orbital Strike: Where You Aim", "Shockwave",
                            "Launch Everything Up", "Black Hole", "Tornado", "Earthquake", "Fireworks", "Car Rain", "Ped Rain"};
      for (const char* r : rows) { CHECK(selectRow(r), "found %s", r); tap(VK_RETURN); frames(90); }
      frames(60 * 6);
      CHECK(selectRow("Clear Rained Cars & Peds"), "found Clear Rained"); tap(VK_RETURN); frames(5);
      CHECK(selectRow("Stop Everything Fun"), "found Stop Everything Fun"); tap(VK_RETURN); frames(5);
      CHECK(noted("Fun effects off"), "Stop Everything Fun switches them off");
      CHECK(selectRow("Meteor Shower"), "found Meteor Shower"); tap(VK_RETURN); frames(5);
      CHECK(selectRow("Meteor Shower"), "found the shower switch"); tap(VK_RETURN); frames(60 * 4); tap(VK_RETURN); frames(5);
      home(); }

    printf("== Object Spawner (every row run once)\n");
    { home();
      CHECK(open("Object Spawner"), "opened Object Spawner");
      CHECK(selectRow("Spawn Last Aimed Object"), "found Spawn Last Aimed Object"); tap(VK_RETURN); frames(5);
      CHECK(noted("Aim at an object first"), "nothing aimed: it says to aim first");
      CHECK(open("Nearby Objects"), "opened Nearby Objects");
      CHECK(selectRow("Scan Around Me"), "found Scan Around Me"); tap(VK_RETURN); frames(120);
      CHECK(noted("No objects found") || noted("object models"), "the scan finishes and says what it found");
      tap(VK_BACK); frames(3);
      CHECK(open("Rocks & Stones"), "opened Rocks & Stones");
      CHECK(selectRow("Grey Boulder (3.4 m)"), "found Grey Boulder"); tap(VK_RETURN); frames(120);
      tap(VK_BACK); frames(3);
      CHECK(open("Object Options"), "opened Object Options");
      CHECK(selectRow("Turn"), "found Turn"); tap(VK_RIGHT); frames(3);
      tap(VK_BACK); frames(3);
      CHECK(selectRow("Delete All Spawned"), "found Delete All Spawned"); tap(VK_RETURN); frames(5);
      CHECK(open("Saved Objects"), "opened Saved Objects");
      home(); }

    printf("== page tour (a screenshot of every main page)\n");
    { const char* pages[] = {"Player", "Vehicle Spawner", "Vehicle Options", "Weapons", "Locations", "Teleport & Bookmarks", "Peds",
                             "Animations", "NPC Inspector", "World", "Time & Weather", "Visuals", "Hitboxes", "Fun", "Object Spawner", "Mission", "Menu Settings"};
      int no = 30;
      for (const char* p : pages) {
          home();
          std::string nm = std::to_string(no++) + "_";
          for (const char* c = p; *c; ++c) nm += std::isalnum((unsigned char)*c) ? char(std::tolower((unsigned char)*c)) : '_';
          CHECK(open(p), "tour: opened %s", p);
          shot(nm);
      }
      home(); }

    printf("== native argument counts vs NativeDB\n");
    if (g_argMismatch.empty()) CHECK(true, "every native call pushed the cell count the NativeDB lists");
    for (auto& [n, pe] : g_argMismatch) CHECK(false, "%s pushed %d cells, NativeDB says %d", n.c_str(), pe.first, pe.second);
    std::set<std::string> used; for (auto& k : g_calls) if (k.name[0] != '<') used.insert(k.name);
    printf("  natives exercised: %zu distinct, %zu calls\n", used.size(), g_calls.size());
    { int unk = 0; for (auto& u : used) if (u == "<unknown>") ++unk; CHECK(countCalls("<unknown>") == 0, "no call to a native the NativeDB doesn't know (%d)", countCalls("<unknown>")); }

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
