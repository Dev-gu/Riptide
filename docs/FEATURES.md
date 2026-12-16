# Kerosene features

Status of every requested feature. Badges: no badge = checked in game, **EXP** = native exists but arguments unconfirmed, **N/A** = no native in 1.0.2.1. See the [README](../README.md) for install and controls.

| # | Feature | Status |
|---|---|---|
| 1 | Vehicle model names from .rpf | Done. 327 names ship in `vehicles.txt`; all 327 hash to the 64-bit keys of the game's vehicle model table. `tools\extract_models.py` rebuilds the list, with exact archive categories, from **your** files |
| 2 | Ped / character model names from .rpf | Done. 2,319 ped names in `peds.txt`; each is checked in game and the ones the game rejects are hidden. Same tool rebuilds it |
| 3 | Multi-page menu, submenus, back | Done |
| 4 | Categorized spawner (Super, Sports, Muscle, Emergency, Helicopters, Planes, Boats, Unreleased...) | **Works in game** (own creation path through the game's TLS slot; see CHANGELOG 0.3.0). Default categories are a best guess from names; run the tool for exact ones |
| 5 | Spawn inside toggle | Done |
| 6 | Despawn previous toggle | **Works in game** |
| 7 | Custom RGB primary / secondary paint | **N/A**: no GTA V-style colour setter exists in 1.0.2.1; paint is an item the mod shop's own script fits, and calls from a plugin outside the shop do nothing (traced and tested 0.8.0) |
| 8 | Performance upgrades, instant repair | Repair, auto repair, indestructible, engine power x1-x50, top speed boost, max performance: **work in game** (0.8.0, top speed checked with the speedometer). Part upgrades: **N/A** (only the mod shop's own script can fit them) |
| 9 | Player model changer (story, police, gangs, animals) | **Works in game, checked on screen** (0.3.1): you become the ped with control and camera, it is visible, you keep your seat in a vehicle; your story character is kept hidden and restorable, and comes back by itself if the borrowed ped dies |
| 10 | Player clothing & hair components | **Wardrobe (0.4.0, EXP)** for Jason and Lucia through the game's own wardrobe items. It shows what they are wearing by name, switches between every owned clothing, hair and cosmetic item in 43 categories, lets you take items off, and saves outfits. You can browse the full 6,311-item catalog, but items the character doesn't own yet can't be added. Changes are saved in the game's wardrobe; the on-screen look didn't update in the first test. Other peds: NPC Inspector > Next / Previous Outfit. |
| 11 | Nearby NPC scanner | **Works in game** (reads the game's own array) |
| 12 | 3D marker above the selected NPC | Done on ViceHook's overlay (GTA VI has no 3D draw natives) |
| 13 | NPC clothing & appearance | Outfit swap **works in game**; component editing **N/A** |
| 14 | Give weapons to NPC | Weapon sets: done (the game's cheat loadouts). For you: **Weapons menu (0.4.0)**: every weapon by name and category, **Loadouts** (0.9.0: presets, your own and a builder for the 2 long guns, 2 handguns, melee and throwable you carry, swapped without drops), ammo, infinite ammo, no reload, explosive / incendiary rounds, teleport, delete and force guns, one-hit kills |
| 15 | Freeze, unfreeze, clone, delete NPC | **All work in game** |
| 16 | NPC flee, attack, animations, scenarios | Flee / attack / hands up: **work in game**. **Animations menu (0.4.0)**: 1,424 scenario animations, named and grouped, on you, the nearest ped or everyone nearby. Playing a single clip on its own: **N/A** |
| 17 | Mass world: freeze traffic/peds, riot, clear area | Freeze and riot: **work in game** (built on the confirmed scan, freeze and combat). Clear Area (0.9.0): clears peds and vehicles itself with the tested deletion (also what you spawned), spares story-mission characters (EXP, by population type), optional Keep Area Clear; the game's own `CLEAR_AREA` (fires, debris) runs too with Experimental Options on. Densities, peds flee, no police and gravity: EXP (not checked in game yet) |
| 18 | One-click Ghost Observer | Done (F9, changeable): freeze + invisible + everyone & police ignore + freecam |
| 19 | Detached freecam, WASD + mouse | Script camera: EXP, checked in game and remembered. If none renders: no-clip fallback (tested natives) |
| 20 | Freecam speed & FOV | Done (FOV applies in script-camera mode) |
| 21 | Hide menu HUD for OBS | Done: Clean Recording Mode (F8, changeable) hides every Kerosene drawing and notification. The game's own HUD can't be hidden (no natives) |
| 22 | Coordinate bookmarks | Done: `bookmarks.txt`, name / rename / overwrite / delete, waypoint, coordinates |
| 23 | Game speed presets 0.1 / 0.25 / 0.5 / 1.0 | Done, plus a fine slider |
| 24 | Time-of-day scrubber, weather presets | Done (11 weathers tested in game by ViceMenu) |
| 25 | Abort mission / checkpoint fail-skip | Force Mission Fail (EXP): gets you wasted so the game's own fail screen runs. Direct abort / checkpoint skip: **N/A** |

Since then: **Bodyguards** (0.6.0, no longer flee from a fight as of 0.6.6), **Undo Last Teleport** (0.6.0),
**Ped Spawner** (0.6.2, on the Peds page: every ped in the list, spawned in front of you), the **Speedometer**
(0.8.0, Vehicle Options: speed on screen in mph, km/h or m/s, peak speed, and a check against how far you actually moved), **Noclip** (0.8.0, Player: fly through everything on foot or in a vehicle, see-through, F11), **First Person** (0.9.0, Player: the game's own built-in first-person view, F5, optional in vehicles), **Loadouts** (0.9.0, Weapons: presets, your own and a builder for what you carry, swapped without drops), **Locations** (0.8.0: teleport to 1,414 named places, with search, nearest, regions, categories and interiors), **Custom themes** (0.8.0: a `.ini` file in `themes\` themes the whole menu, colours, sizes, images, frame and effects; picked in Menu Settings > Accent Color), a **Cash** display (0.8.0, Player, EXP) and **Add Cash / Set Cash / Add BuckMe / Set BuckMe** (0.9.0, Player, EXP: cash up to the game's $20,000 pocket-cash limit, BuckMe up to $999,999,999, needs at least $1 in the wallet, the game's own display catches up after your next purchase), **Visuals** (0.8.0: ped and vehicle ESP filtered by type, distance and count, waypoint marker, crosshair, radar, info panel, colours by type, 0.9.0: **Game Minimap Blips** (EXP), the peds and vehicles around you as the game's own blips on its minimap, and Hide From Capture to keep it all off recordings), **larp (CNF) support** (0.8.1: a loader for larp's `bin` folder, larp's hotkeys, and PlayStation pads through larp's SDL), **larp-amd and Ocean Drive** (0.9.0, verified with the existing downloads), and a working **Clear Area** (0.9.0, World: with Clear What and Keep Area Clear). The old Ped & Clothing page is now **Peds**.

Riptide 1.1.0 (all checked in game): **Ped spawner live preview** and **Spawn Options** (Peds > Ped Spawner), **Hitboxes**
(main menu: oriented model boxes for peds, vehicles and objects, ped body parts and skeleton, aim inspector), and the
**Fun** page (meteor shower and strikes, orbital strike, shockwave, launch, black hole, tornado, earthquake, fireworks,
car and ped rain, Keep Me Safe).

Riptide 1.5.0 (all checked in game): **Hulk Mode** (Player > Hulk Mode: become Kyle's monster and back; kick, grab and
throw people and cars, stomp, super stomp, Hulk super jump, every power with its own setting and rebindable keys),
the **Camera** page (third and first person field of view), and Super Jump landing standing from any height.

Riptide 1.7.0 (checked in game under VODKA): the new menu look, Super Strength following up every swing, and the
vehicle list without the police and taxi entries that only spawned the plain car.

Riptide 1.5.1: the fisheye was taken off the Camera page; it keeps the two field of view settings.

Riptide 1.11.0 brings Kerosene 0.9.1 to 0.13.0 in: the Spooner, Item Spawner, Spawn by Hash, Customize Weapons, Body Shape, Wear Their Look,
Saved NPCs, Training Levels, Heat, Key Bindings, Search All, Favorites, Remember Options, addons and nine translations. Kerosene tested
these in its own releases; Riptide checked that the menu and its pages open with them in. The full list is in the changelog.
