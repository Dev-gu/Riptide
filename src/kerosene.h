// Kerosene - shared declarations for modules that still use the hook directly (core.h + the hook + game).
//
// Layout
//   util.cpp       strings, hashing (joaat, 64-bit model keys), paths, ini files, logging, notifications
//   game.cpp       the game: player, entities, 64-bit model natives, deletion, nearby scan, projection
//   jobs.cpp       a second script fiber that runs slow work (spawning, model loads) off the UI fiber
//   models.cpp     vehicle / ped model lists (data\vehicles.txt, data\peds.txt), validated in game
//   ui.cpp         theme, drawing, menu engine, input, text entry
//   player.cpp     Player
//   vehicles.cpp   Vehicle spawner + Vehicle options
//   peds.cpp       Peds: spawner, model changer, story characters (clothing is wardrobe.cpp)
//   npc.cpp        NPC inspector (director mode)
//   world.cpp      World, Time & Weather, Mission
//   freecam.cpp    Detached freecam, Ghost observer
//   noclip.cpp     Noclip (on foot and in vehicles)
//   firstperson.cpp First Person: the game's own first-person view (build 1.0.2.1)
//   weapons.cpp    Weapons: loadouts (presets, your own, a builder), give one, ammo, gun modes
//   carry.cpp      Weapon carry classes and limits (build 1.0.2.1)
//   bookmarks.cpp  Coordinate bookmarks, waypoint, undo last teleport
//   locations.cpp  1,400+ named places to teleport to (locations.txt)
//   bodyguards.cpp Bodyguards (on the engine: core.h + engine.h, no hook code)
//   speedometer.cpp Speedometer (on the engine)
//   visuals.cpp    Visuals: ESP, waypoint marker, crosshair, radar, info panel (on the engine)
//   engine_vicehook.cpp  engine.h on ViceHook; builds/ holds per-build numbers (see ENGINE.md)
//   settings.cpp   Menu settings, diagnostics, about
//   main.cpp       DllMain, the two script fibers, the frame loop
#pragma once

#include "core.h"
#include "natives.h"  // ViceHook SDK: includes main.h, types.h, nativecaller.h

// Between the hook's types and the engine's: the same bytes, so a straight copy.
static_assert(sizeof(engine::Handle) == sizeof(Entity), "engine::Handle mirrors the hook's entity reference");
inline engine::Handle toHandle(const Entity& e) { return engine::Handle{e.a, e.b}; }
inline Entity toEntity(const engine::Handle& h) {
    Entity e;
    e.a = h.a;
    e.b = h.b;
    return e;
}
inline engine::Vec3 toVec3(const Vector3& v) { return engine::Vec3{v.x, v.y, v.z}; }
inline Vector3 toVector3(const engine::Vec3& v) {
    Vector3 r;
    r.x = v.x;
    r.y = v.y;
    r.z = v.z;
    return r;
}

// ============================================================================================
//  game
// ============================================================================================
namespace game {
Ped me();
int player();
Vehicle vehicle();         // the vehicle the player is using, or none
Entity mover();            // the vehicle when driving, else the player
bool exists(const Entity& e);
bool isPed(const Entity& e);
Vector3 coords(const Entity& e);
float heading(const Entity& e);               // radians in GTA VI
Vector3 offset(const Entity& e, float x, float y, float z);
void teleport(const Entity& e, Vector3 p);
float dist(Vector3 a, Vector3 b);
Vector3 vec(float x, float y, float z);

uint64_t modelOf(const Entity& e);            // full 64-bit key (the SDK wrapper drops the high half)
bool modelIsPed(uint64_t key);
bool modelIsVehicle(uint64_t key);
bool modelIsBoat(uint64_t key);
bool modelValid(uint64_t key);
bool loadModel(uint64_t key, int timeoutMs);  // waits: worker fiber only
void releaseModel(uint64_t key);
bool setPlayerModel(uint64_t key);            // waits: worker fiber only (creates the ped, takes control)
bool restoreOriginal();                       // waits: back to your story character
// Despawn and spawn a story character again so the ped is built from the wardrobe.
// If you are that character, control, position and seat come back to the new ped.
// Waits: worker fiber only.
bool rebuildStoryCharacter(uint32_t charHash);
bool transformed();                           // you're controlling a ped Kerosene made
Ped basePed();                                // your story character, even while you're another ped
uint32_t originalCharacter();                 // its persistent-character hash when known (0 if not)
void transformTick(double now);               // UI fiber, every frame: visibility, hidden original, death

bool deleteEntity(Entity& e);                 // mission entity + DELETE_*; true if it is gone
bool spawnedByKerosene(const Entity& e);      // made by createPed / createVehicle this session (World's Clear Area clears these)
bool createVehicle(uint64_t key, Vector3 pos, float heading, Vehicle* out);  // worker fiber only (waits)
bool createPed(uint64_t key, Vector3 pos, float heading, Ped* out);          // worker fiber only (waits)
bool groundZ(Vector3 at, float* z);
// One synchronous ray (flags: 1 map, 2 vehicles, 4 peds, 8 ped capsules, 16 objects); what it hit, where, the surface normal.
bool rayHit(Vector3 from, Vector3 to, int flags, const Entity& ignore, Entity* hitEnt, Vector3* hitAt, Vector3* normal);
// Every walkable surface straight down at x, y from `top` (roof, upper floors, ground), highest first.
std::vector<float> floorsAt(float x, float y, float top);
bool teleportToGround(Entity e, float x, float y, float hintZ, float* landedZ = nullptr);  // worker fiber (waits up to 10 s): true when it found the real ground
Entity aimedEntity();                          // what the player is free-aiming at
void trackAim(double now);                     // every frame: remembers the last live ped you aimed at
Ped recentAimedPed(double maxAge);             // the ped you're aiming at, or aimed at within maxAge seconds, else lookedAtPed(4)
Ped lookedAtPed(float maxDeg);                 // the live ped nearest the middle of the screen, within maxDeg of it (LT with no gun)
std::vector<Ped> nearbyPeds(float radius, int max);
std::vector<Vehicle> nearbyVehicles(float radius, int max);
std::vector<Ped> pedsNear(const Ped& who, int max);           // that ped's own nearby list (not you, no players)
std::vector<Vehicle> vehiclesNear(const Ped& who, int max);   // the vehicles in that ped's nearby list (not yours)

// Camera maths. Rotation units of the camera natives are found out in game (see game.cpp).
bool worldToScreen(Vector3 w, float* sx, float* sy);
bool rotIsDegrees();                           // best current knowledge
void learnRotationUnits();                     // call each frame while the gameplay camera renders
Vector3 rotToDir(Vector3 rot);                 // forward vector of a camera rotation (order 2)

bool nativeOk(uint64_t id);                    // nativeExists, cached
void giveWeaponSet(const Ped& p, int index);   // the game's cheat loadouts (synchronous)
extern const char* const kWeaponSetNames[];
extern const int kWeaponSetCount;
}  // namespace game

// ============================================================================================
//  feature modules: each builds its menu and runs per-frame work
// ============================================================================================
namespace player {
struct State {
    bool god = false, invisible = false, freeze = false, policeIgnore = false, everyoneIgnore = false;
    bool neverWanted = false, noRagdoll = false, stamina = false, special = false, professional = false;
    float runSpeed = 1.0f;
    int wanted = 0;
};
void runBoost(const Ped& p, float mult);  // Run Speed, every frame
State& state();
void applyOffs(const State& before);  // switch off, once, what was on in `before` but is off now
bool walletRecord(uint64_t guid[2], uint32_t* qty);  // story wallet (read only): its GUID and the cash it holds
int buildMenu();
void tick(double now);
void reset();
}  // namespace player
// Story-mode cash through the game's own inventory code (wallet.cpp). Build 1.0.2.1 only: every call is
// signature-checked and guarded, and a fault switches it off for the session.
namespace wallet {
enum class Result { Ok, Unsupported, NoPlayer, NotReady, NoCashItem, Invalid, AtLimit, Faulted };
enum class Bucket { Wallet, Bank, Stash };  // the game's three money containers; BuckMe is one of Bank / Stash (research\cash\NOTES.md)
constexpr int64_t kBuckMeCap = 10000000;  // the most Riptide puts in BuckMe. Was 999,999,999 (VISE's cap), but in play that broke the game's bank
                                          // app (2026-12-08: balance shown negative, deposits refused), likely an overflow in its own maths.
constexpr int64_t kWalletCap = 20000;       // pocket cash is capped by the game at $20,000 per character; above it, shops reject purchases
const char* text(Result r);
bool supported(std::string* why = nullptr);
Result readBucket(Bucket bucket, int64_t* quantity, int* stacks = nullptr);  // the first stack's quantity (BuckMe = the first Bank stack) and how many stacks there are
Result stacks(Bucket bucket, int64_t* out, int max, int* count);   // every stack's quantity, in the game's order (Bank: BuckMe, then savings)
Result balances(int64_t out[4]);  // the game's own getters: cash, bank, stash, total (for diagnosis)
Result read(int64_t* cash);                                              // the game's own cash getter
// Wallet: capped at kWalletCap (a larger amount is cut to it). Bank (BuckMe): the game's whole bank balance, up to kBuckMeCap; Set lowers other bank stacks (savings) if needed.
// Stash: the item's own quantity.
Result add(int64_t amount, int64_t* before = nullptr, int64_t* after = nullptr, Bucket bucket = Bucket::Wallet);  // amount > 0
Result set(int64_t value, int64_t* before = nullptr, int64_t* after = nullptr, Bucket bucket = Bucket::Wallet);   // value >= 1 (an emptied item may be removed)
}  // namespace wallet
// A whole story outfit put on the local player through the game's own outfit code, no respawn (outfitlive.cpp).
// Clothes on a live ped, piece by piece, through the game's own MetaPed code (metaped.cpp, from Kerosene 0.12.0, MIT).
namespace metaped {
struct StripResult {
    bool ok = false;                  // the removal ran (or there was nothing to remove)
    bool base = false;                // the ped has both body layers (basetops, basebottoms): clothing can come off
    bool baseKept = true;             // and they're still there afterwards
    bool bodyAssumed = false;         // no body layers listed, but the caller knows the body is there (a story character)
    std::vector<uint32_t> seen;       // every category the ped had before (for the log)
    std::vector<uint32_t> requested;  // the categories sent for removal
    std::vector<uint32_t> removed;    // gone at the last look (about 4 s later)
    std::vector<uint32_t> returned;   // back again at the last look
    std::vector<uint32_t> leftOn;     // clothing left on a ped with no body under it
    std::string why;                  // when !ok
};
struct Component { uint32_t cat = 0; uint64_t def = 0; };  // a category, and which piece fills it (its definition)
bool supported(std::string* why = nullptr);
bool read(const Ped& p, std::vector<uint32_t>* categories, std::string* why = nullptr);  // the ped's component categories now
bool look(const Ped& p, std::vector<Component>* components, std::string* why = nullptr);  // and which piece is in each
bool differs(const std::vector<Component>& a, const std::vector<Component>& b);          // a piece came, went or changed
std::vector<uint32_t> cats(const std::vector<Component>& components);
int clothing(const std::vector<uint32_t>& categories);  // clothing and accessory categories in it (what Take Off Everything takes)
bool canDress(std::string* why = nullptr);
// The game dresses p in these items, in place, as one look (none: in its own record of its look); asynchronous.
bool dress(const Ped& p, const std::vector<uint32_t>& items, std::string* why = nullptr);
bool remove(const Ped& p, const std::vector<uint32_t>& categories, std::string* why = nullptr);
StripResult plan(const std::vector<uint32_t>& categories, bool bodyKnown = false);  // what would come off (requested, base, leftOn): no game calls
StripResult strip(const Ped& p, bool bodyKnown = false);              // worker fiber (waits ~4 s): every clothing category off, then checked
// One piece onto any ped (0.10.0, GitHub issue #1): the game's 12-byte item key for that ped's body, loaded, then put on.
struct PieceKey { uint64_t lo = 0; uint32_t hi = 0; int gender = -1; };
bool canWear(std::string* why = nullptr);
// pack 0: the item's default pack (0x44E21C90); another pack keeps a piece from the game's own packs.
bool pieceKey(const Ped& p, uint32_t item, PieceKey* out, std::string* why = nullptr, uint32_t pack = 0);  // false: no such piece for this body
// Every piece on the ped: its item and category, and its key when the game's record of it holds a valid one (keyAt >= 0).
struct Worn { uint32_t item = 0, cat = 0; uint64_t def = 0; PieceKey key; int keyAt = -1; };
bool worn(const Ped& p, std::vector<Worn>* out, std::string* why = nullptr);
bool removeItem(const Ped& p, uint32_t item, std::string* why = nullptr);  // one piece off by its item (RemoveMetaPedItem), any ped
int bodyGender(const Ped& p);              // the gender value the game builds this body's item keys with (-1 unknown)
uint64_t pedObject(const Ped& p);          // the ped's object (CPed*) from its reference; 0 when unknown (Body Shape)
bool buildPart(uint32_t category);         // of the body parts, the ones only a fresh build changes: head, body layers, full body (0.11.1)
bool bodyPart(uint32_t category);          // body layers, head, eyes, teeth, lashes, nails, a story model's skin tone and make-up: never listed or taken off
bool hair(uint32_t category);              // hair and beards (a ped's own hair may have no key: only replaced, never just taken off)
bool listable(uint32_t category);          // clothing, accessories, hair and beards: a piece in it can be listed and taken off without baring the body
bool covers(uint32_t category);            // clothing that covers the body (only taken off a ped with a body under it)
int itemFits(uint32_t item, int gender);   // 1: the item has a version for that body (the game's key builder), 0 no, -1 unknown
int pieceLoaded(const PieceKey& k);                                  // 1 loaded, 0 not yet, -1 unavailable
bool requestPiece(const PieceKey& k, std::string* why = nullptr);    // ask the game to load it (nothing waits in the game)
bool wearPiece(const Ped& p, const PieceKey& k);                     // a loaded piece on, through the game's script command
void removePiece(const Ped& p, uint32_t item);                       // an item off, through the game's script command
bool hasBody(const std::vector<uint32_t>& categories);               // both body layers (basetops + basebottoms, or a story model's bodyuppers + bodylowers)
std::string name(uint32_t category);          // "tshirts", or the hash
std::string list(const std::vector<uint32_t>& categories);
}  // namespace metaped
namespace outfitlive {
bool supported(std::string* why = nullptr);
bool apply(uint32_t outfitHash, std::string* why = nullptr);  // asks the game to stream and wear it; false: why says
namespace special {
bool supported(std::string* why = nullptr);
float amount();  // what's in the bar now (-1: unknown)
bool refill();  // fills your special ability (Focus) bar now
}  // namespace special
}  // namespace outfitlive
// Vehicle mod parts read through the game's own code (vehmods.cpp): research for the lab command `vmod`.
namespace vmods {
struct Info { uint64_t entity = 0, vehicle = 0; uint32_t ecs = 0; uint64_t comp = 0, compC1E = 0; };
bool inspect(const Entity& veh, Info* out);                       // false off build 1.0.2.1
bool slot(const Info& info, uint32_t slotHash, uint32_t* out);    // the item fitted in a slot (0: none); false without a mod component
uint32_t kit(const Info& info);                                   // its mod kit (fittedModKitHash), 0 if unknown
struct Part { uint64_t def = 0; uint32_t hash = 0; };             // a fitted item: the game's item def and its hash
bool parts(const Info& info, std::vector<Part>* out);             // the parts fitted now (false: can't be read)
bool addPart(const Info& info, uint64_t def);                     // the game's own add, no kit check (1.0.2.1 only)
bool slotList(const Info& info, std::vector<uint32_t>* out);      // the slots a car has: the game's own list
bool slotParts(const Info& info, uint32_t slotHash, std::vector<uint32_t>* out);  // and the parts each accepts
struct CatalogItem { uint32_t hash = 0, slot = 0; uint64_t def = 0; };
bool catalog(std::vector<CatalogItem>* out);                      // every mod item of the game
void simReset(bool on, uint32_t kit);                             // the simulator's stand-in for a car's mod component
void simSlot(uint32_t slot, const std::vector<uint32_t>& parts);
bool simListed(uint32_t item);
void simCatalogItem(uint32_t hash, uint32_t slot);
void simHooks(void (*add)(uint64_t car, uint32_t item), std::vector<uint32_t> (*fitted)(uint64_t car));
bool findItems(const uint32_t* hashes, int n, uint64_t* out);     // item definitions by hash (0 where none)
struct PaintItem { uint32_t item = 0, slot = 0; uint8_t r = 0, g = 0, b = 0; };
const std::vector<PaintItem>& paints();                           // the game's paints, with their colours
const PaintItem* nearestPaint(uint32_t slotHash, int r, int g, int b);
bool itemColour(uint32_t item, uint8_t* r, uint8_t* g, uint8_t* b);
}  // namespace vmods
// Auto Drive, Paint & Nitrous, Mod Shop, Saved Vehicles and vehicle presets: ported from Kerosene 0.12 (MIT).
namespace vautodrive {
void labWander();
void labSet(int kmh, int style);
void labLane(float x, float y, float toX, float toY, float speed);
int buildMenu();
void tick(double now);
void start(); void stop(); void toggle();
void reset();                 // Turn Everything Off / Unload: quietly
bool active();
std::string labState();
void labGo(float x, float y, bool place);  // lab: drive there, or put the car on the road nearest it
}  // namespace vautodrive
namespace vcustom {
int buildMenu();
void tick(double now);
void reset();                 // takes back the nitrous Unlimited Nitrous gave
}  // namespace vcustom
namespace vshop {
int buildMenu();
int wheelsMenu();
void tick(double now);
std::string slotName(uint32_t slot);
std::string partName(uint32_t item);
struct Kit { uint32_t kit = 0; std::string name; std::vector<uint32_t> presets; };
const std::vector<Kit>& kitsOf(const std::string& model);
std::vector<uint32_t> knownSlots();
int64_t readSlot(const Vehicle& v, uint32_t slot);         // the item in a slot (0 empty, -1 unknown)
void fit(const Vehicle& v, uint32_t slot, uint32_t item, bool anyPart);
void beginBatch(const std::string& what);
void endBatch();
void forgetCar();
int applyParts(const Vehicle& v, const std::vector<uint32_t>& want);  // worker fiber: exactly these parts; how many still differ
void labParts(const std::string& act, const std::string& a, const std::string& b);
}  // namespace vshop
namespace vsaved {
int buildMenu();
std::string usedText();       // "3 / 10"
}  // namespace vsaved
namespace vpresets {
bool supported();
std::vector<uint32_t> possible(const Vehicle& v);
std::vector<uint32_t> items(const Vehicle& v);
bool apply(const Vehicle& v, uint32_t preset);
bool bodyless(uint32_t preset);
bool applyKeepingBody(const Vehicle& v, uint32_t preset);  // worker fiber (waits a few frames)
}  // namespace vpresets
namespace vehicles  {
int buildSpawner(); int buildOptions(); void tick(double now);
void draw();   // the spawner's live preview: its box and name
void reset();  // preview removed (Turn Everything Off, Unload)
bool isPreview(const Entity& e);
void spawnKey(uint64_t key, const std::string& label);  // the spawner's way, with its options
void spawnWith(uint64_t key, const std::string& label, std::function<void(const Vehicle&)> then);  // then: worker fiber
void claim(const Vehicle& v);  // yours: owned by you, not stolen, unlocked, alarm off (Builder's cars)
}
namespace peds {
int buildMenu();
void tick(double now);  // the spawner's live preview follows the highlighted row
void draw();            // the preview's hitbox and name
void reset();           // preview removed (Turn Everything Off, Unload)
bool isPreview(const Entity& e);  // the spawner's hovering preview (effects leave it alone)
void spawnNamed(const std::string& nameOrKey);  // the Ped Spawner path: model name or 0x key
// The same ped in another outfit: the model whose name differs only in its trailing number
// (a_m_m_beach_00 -> a_m_m_beach_01). dir +1 / -1. Only models the game accepts are returned.
bool outfitVariant(uint64_t key, int dir, uint64_t* out, std::string* outName);
std::string nameOf(uint64_t key);  // model name if it's in the lists, else "0x..."
}  // namespace peds
// Animal controls from Kerosene 0.12: attack, jump, calls and bird flight when using an animal model.
namespace sandbox { int buildMenu(); void tick(double now); void reset(); void recoverAfterReload(); }  // Kerosene 0.12's Sandbox (MIT)
namespace spotify { int buildMenu(); void tick(double now); }  // the separate Spotify Radio mod's switches
namespace animals {
bool controlling();
void becameAnimal(const Ped& me);  // worker fiber, immediately after a successful model change
void tick(double now);
int buildMenu();
}  // namespace animals
namespace npc       { int buildMenu(); void tick(double now); void drawHud(); void reset(); }
namespace world     { int buildWorld(); int buildTime(); int buildMission(); void tick(double now); void reset(); void labArea(float r, uint32_t flags); }
namespace freecam {
int buildMenu();
void ghostRow(ui::Menu& m);   // Ghost Observer Mode (after the No Clip rows in Free Cam & No Clip)
void tick(double now, float dt);
void drawHud();
bool active();
void setActive(bool on);
void ghost(bool on);
bool ghostOn();
bool position(Vector3* out);  // camera position while active
void builderInput(bool on);   // Builder Mode is flying it: arrows, Q/E and Z/X are Builder's keys
void recoverAfterReload();
}  // namespace freecam
// Fun's helpers that Hulk Mode uses (fun.cpp).
// The game's particle effects (fun.cpp). The SDK has no START_PARTICLE_FX_*: these are the unnamed natives Kerosene
// 0.12 found (research/sandbox/NOTES.md there, MIT). Names are joaat hashes in the `core` asset, always loaded.
namespace pfx {
bool ready();
int start(uint32_t fx, Vector3 at, float scale, Vector3 rot = Vector3{});  // looped, at a point: a handle (0: not ready)
void once(uint32_t fx, Vector3 at, float scale, Vector3 rot = Vector3{});  // one-shot, at a point
void release(int& h);  // stops making particles; the ones made fade by themselves
void stop(int& h);     // stops and removes them at once
void tick(double now); // releases the timed ones
void timed(uint32_t fx, Vector3 at, float scale, double secs, Vector3 rot = Vector3{});  // looped for `secs`, then released
void stopAll();
}  // namespace pfx
namespace fun {
void dustRing(Vector3 at, bool big, float shake);   // a low cloud of dust rolling out from `at` on the ground
void dustPuff(Vector3 at, float scale);             // a small scuff of dust
bool fairTarget(const Entity& e);                   // not you, your ride, your guards or the spawner's preview
}  // namespace fun
// Hulk Mode: become Kyle's monster and kick, grab, throw, stomp and super jump (hulk.cpp).
namespace hulk {
int buildMenu();
void tick(double now);
void draw();
bool active();      // you're the Hulk right now (or Powers For Any Character is on)
void reset();       // Unload / Turn Everything Off: drop what you hold, powers off (you stay who you are)
void labState();    // lab: Hulk Mode's state
void labAct(const std::string& action);  // lab: kick, grab, stomp, become, normal
void labHold(const Entity& e);           // lab: grab this car or person
}  // namespace hulk
// Camera: field of view for third and first person, and a fisheye lens (camfov.cpp).
namespace camfov {
int buildMenu();
void tick(double now);
void draw();
void shutdown();    // DLL unload: the game's code back as it was (no natives)
void labState();
}  // namespace camfov
// Builder Mode: a free cam placer for objects, vehicles and peds; pick up and move what's there (builder.cpp).
namespace builder {
int buildMenu();
void tick(double now, float dt);
void draw();
bool active();
void setActive(bool on);
std::string keyText(int vk);  // a key, mouse or controller button's name ("K", "Middle Click", "R3")
bool keyHeld(int vk);         // that key, mouse or controller button is down (mouse buttons only with the game in front)
void reset();       // Unload / Turn Everything Off: out of Builder Mode, its ghost gone
void labState();    // lab: what Builder holds
void labAct(const std::string& action);  // lab: press a Builder control by its ini name (place, mode, next...)
}  // namespace builder
// Noclip: fly you (or the vehicle you're in) through everything; really moves you (noclip.cpp).
namespace noclip {
void toggleRow(ui::Menu& m);  // Noclip, Noclip Speed, Noclip Transparency rows (Player menu)
void tick(double now, float dt);
void drawHud();
bool active();
void setActive(bool on);
void off();                   // switch off at once
void recoverAfterReload();
}  // namespace noclip
// First Person: the game's own first-person view (firstperson.cpp). Build 1.0.2.1 only, checked and guarded.
namespace firstperson {
bool supported(std::string* why = nullptr);
bool on();
void set(bool want);
int mode();                     // the game's current view: 0 third person, 2 first person, -1 unknown
std::string status();
void rows(ui::Menu& m);         // First Person, First Person In Vehicles, First Person View (Player menu)
void tick(double now);
void off();                     // switch off and put the game's camera back
void shutdown();                // DllMain detach: put the game back, nothing else
void lab(const std::string& sub);
}  // namespace firstperson
// Named places in Leonida from locations.txt: search, region, category, nearest; teleport, fix and calibrate (locations.cpp).
namespace locations {
void load();
int buildMenu();
int menuId();
struct Place { std::string name; Vector3 pos; int id = -1; };
std::vector<Place> find(const std::string& query, const Vector3& from, size_t max);  // nearest first
void go(int id);  // teleport there
}  // namespace locations
namespace bookmarks {
int buildMenu();
void load();
void rememberSpot();  // call right before a teleport of the player: Undo Last Teleport comes back here
void undo();          // Undo Last Teleport
void toWaypoint();    // Teleport to Waypoint (its hotkey: End unless changed)
void teleportToLook();  // Teleport to Where You Look (its hotkey, when switched on)
bool lookTeleportOn();
std::vector<locations::Place> list();  // your saved spots, in order
}  // namespace bookmarks
// Hook-side callers (game.cpp, peds.cpp) pass the hook's entity type.
namespace bodyguards {
inline bool isBodyguard(const Entity& e) { return isBodyguard(toHandle(e)); }
}  // namespace bodyguards
namespace settingsm { int buildMenu(); void load(); void save(); }
namespace selftest  { void tick(double now); }
namespace lab       { void tick(double now); }
namespace anims     { int buildMenu(); }  // scenario animations (animations.cpp)
namespace weapons  {
int buildMenu();
void tick(double now);
std::string inventory(const Ped& p);
void testImpact(int mode);
std::string giveWithFit(uint32_t weapon, int mode);  // lab wfit: one give with an explicit landing mode (0 keep, 1 swap, 2 store)
std::string loadoutState();                         // lab loadout: what you carry, by kind and carry class
std::string carryState(const std::string& arg);     // lab carry [on|off]
uint32_t armPed(const Ped& p, int set, std::string* why, bool upgrade);  // a gun drawn for a bodyguard; worker fiber only (waits)
}
// Weapon carry limits and classes (carry.cpp): the game's 2 long guns / 2 handguns / 1 melee. Raising the limits is lab research only.
namespace carry {
constexpr int kMost = 50;  // the game's own ceiling for long guns and handguns
struct Limits { int inventory = 0, longGuns = 0, handguns = 0, third = 0; };
bool supported(std::string* why = nullptr);
bool read(const Ped& p, Limits* out);        // false: not build 1.0.2.1, not a character inventory, or no player
int weaponClass(uint32_t weapon);            // the game's carry class: 3 long gun, 2 handgun, 1 one-of-a-kind (melee), 0 not limited; -1 unknown
bool raise(const Ped& p, int to = kMost);    // only ever raises; true when all three are at least `to`
bool restore(const Ped& p);                  // back to 2 / 2 / 1 with plain writes (nothing carried is taken away)
}  // developer command file (lab.cpp)
// Clothing, hair and cosmetics of the story characters, through their inventory (wardrobe.cpp).
namespace wardrobe {
struct Owned { uint32_t item = 0, slot = 0; bool worn = false; uint64_t guid[2] = {}; };
struct Contents { int inv = -1; uint32_t characterSlot = 0; int male = -1; uint64_t wardrobe[2] = {}; std::vector<Owned> items; };
int inventoryOf(const Ped& p);                                        // -1: not a story character
bool load(const Ped& p, Contents* out, std::string* why, int who = -1); // what a story character owns and wears (who: 1 Jason, 0 Lucia)
int equip(int inv, const uint64_t guid[2], bool on, uint32_t reason = 0);                  // put on / take off an owned item
int buildMenu();
void tick(double now);
void testWear(uint32_t id);
void labLook(const std::string& act, const std::string& name);  // lab: the menu's wear path
}
// Entity creation: Kerosene's own path (finds the game's TLS slot itself), then ViceHook's spawn* as fallback.
namespace vspawn {
bool vehicle(uint64_t key, Vector3 pos, float heading, Vehicle* out, std::string* why);
bool ped(uint64_t key, Vector3 pos, float heading, Ped* out, std::string* why);
bool giveItem(const Ped& p, uint32_t item, int count, std::string* why);
bool giveItemRaw(const Ped& p, uint32_t item, uint64_t c3, uint64_t c4, uint64_t c5, std::string* why);              // waits: worker fiber only
int slot();
}
