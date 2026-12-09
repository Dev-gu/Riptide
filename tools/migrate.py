"""Carry Aiden's settings over into Riptide's data folder.

  python migrate.py <out Riptide folder> [--kerosene DIR] [--modsdk DIR] [--menyoo-outfits DIR] [--vicex DIR]

- Kerosene (ChronoSense) folder: settings.ini (menu key, visuals, freecam camera type), locations_fixes.txt,
  bookmarks.txt, outfits.ini (original outfit, saved outfits).
- modsdk folder: Superhuman's settings (mods/superhuman*/settings.toml) -> superhuman.ini, No Trackers'
  (mods/notracker/settings.toml) and Free Cam's camera type -> settings.ini.
- ViceX folder: its player, weapon and vehicle switches that Riptide has (never wanted, unlimited stamina and
  special ability, infinite ammo, spawn inside...) -> options.ini.
- Menyoo's Outfits folder: every saved outfit -> a Saved Outfit for Jason (base outfit hash and items).
Existing files in the output are merged: keys already there win over nothing, migrated keys are added.
"""
import argparse, json, os, re, shutil

def read_ini(path):
    out = {}
    if os.path.exists(path):
        for line in open(path, encoding='utf-8', errors='replace'):
            line = line.strip()
            if not line or line.startswith('#') or line.startswith('[') or '=' not in line:
                continue
            k, v = line.split('=', 1)
            out[k.strip()] = v.strip()
    return out

def write_ini(path, kv, header):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(header)
        for k, v in kv.items():
            f.write(f'{k}={v}\n')

def read_toml(path):
    out = {}
    if os.path.exists(path):
        for line in open(path, encoding='utf-8', errors='replace'):
            m = re.match(r'\s*([A-Za-z0-9_]+)\s*=\s*(.+?)\s*$', line)
            if not m:
                continue
            v = m.group(2)
            if v.startswith('"') and v.endswith('"'):
                v = v[1:-1]
            elif v in ('true', 'false'):
                v = '1' if v == 'true' else '0'
            out[m.group(1)] = v
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--kerosene')
    ap.add_argument('--modsdk')
    ap.add_argument('--menyoo-outfits')
    ap.add_argument('--vicex')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    report = []

    # ---- settings.ini
    settings = read_ini(os.path.join(a.out, 'settings.ini'))
    if a.kerosene:
        old = read_ini(os.path.join(a.kerosene, 'settings.ini'))
        for k, v in old.items():
            if k in ('holiday_2026', 'accent', 'theme_file'):  # Riptide starts in its own theme
                continue
            settings.setdefault(k, v)
        report.append(f'settings.ini: {len(old)} ChronoSense settings (menu_key={old.get("menu_key", "auto")})')
        for name in ('locations_fixes.txt', 'bookmarks.txt'):
            src = os.path.join(a.kerosene, name)
            if os.path.exists(src):
                shutil.copyfile(src, os.path.join(a.out, name))
                report.append(f'{name}: copied')
    if a.modsdk:
        nt = read_toml(os.path.join(a.modsdk, 'mods', 'notracker', 'settings.toml'))
        settings.setdefault('notracker_remove', nt.get('remove', '1'))
        settings.setdefault('notracker_unstolen', nt.get('unstolen', '1'))
        settings.setdefault('notracker_skip_missions', nt.get('skip_missions', '0'))
        cam = read_ini(os.path.join(a.modsdk, 'mods', 'freecam', 'freecam.ini')).get('camera_type')
        if cam:
            settings.setdefault('freecam_cam_hash', cam)
        report.append(f'No Trackers: remove={settings["notracker_remove"]} unstolen={settings["notracker_unstolen"]} '
                      f'skip_missions={settings["notracker_skip_missions"]}; free cam camera type {cam or "-"}')
    write_ini(os.path.join(a.out, 'settings.ini'), settings,
              '# Riptide settings (written by the menu; safe to edit while the game is closed)\n')

    # ---- superhuman.ini
    if a.modsdk:
        sh = read_ini(os.path.join(a.out, 'superhuman.ini'))
        merged = {}
        for d in sorted(os.listdir(os.path.join(a.modsdk, 'mods'))):
            if d.startswith('superhuman'):
                merged.update(read_toml(os.path.join(a.modsdk, 'mods', d, 'settings.toml')))
        merged.pop('enabled', None)
        for k, v in merged.items():
            sh.setdefault(k, v)
        write_ini(os.path.join(a.out, 'superhuman.ini'), sh,
                  '# Riptide - Superhuman (written by the menu; safe to edit while the game is closed)\n'
                  '# Powers: 1 on, 0 off. Levels: strength_level Strong/Super/Hulk, jump_level High/Higher/Sky,\n'
                  '# fastrun_level 1.5x/2x/3x. invincible is also Player > God Mode.\n')
        report.append('superhuman.ini: ' + ', '.join(f'{k}={v}' for k, v in sh.items()))

    # ---- outfits.ini
    outfits = read_ini(os.path.join(a.out, 'outfits.ini'))
    if a.kerosene:
        for k, v in read_ini(os.path.join(a.kerosene, 'outfits.ini')).items():
            outfits.setdefault(k, v)
    if a.menyoo_outfits and os.path.isdir(a.menyoo_outfits):
        names = {outfits[k].split('|')[0].lower() for k in outfits if '_look_' in k}
        n = sum(1 for k in outfits if k.startswith('jason_look_'))
        for fn in sorted(os.listdir(a.menyoo_outfits)):
            if not fn.lower().endswith('.json'):
                continue
            j = json.load(open(os.path.join(a.menyoo_outfits, fn), encoding='utf-8'))
            name = str(j.get('name') or os.path.splitext(fn)[0]).replace('|', '').replace('=', '').strip()
            if name.lower() in names:
                continue
            preset = int(str(j.get('base_outfit_hash') or j.get('outfit_handle') or '0'), 16)
            items = []
            for it in j.get('items') or []:
                h = it.get('hash') if isinstance(it, dict) else it
                if h:
                    items.append(f'{int(str(h), 16) if isinstance(h, str) else int(h):08X}')
            n += 1
            outfits[f'jason_look_{n}'] = f'{name}|{preset:08X}|{",".join(items)}'
            names.add(name.lower())
            report.append(f'outfits.ini: Menyoo outfit "{name}" -> Saved Outfit (preset {preset:08X}, {len(items)} items)')
    write_ini(os.path.join(a.out, 'outfits.ini'), outfits,
              '# Riptide saved outfits: saved looks and the item ids each character wears (Wardrobe > Saved Outfits)\n')
    # ---- options.ini (ViceX's switches that Riptide has)
    if a.vicex:
        vx = read_ini(os.path.join(a.vicex, 'settings.ini'))
        opts = read_ini(os.path.join(a.out, 'options.ini'))
        pairs = [('player.never_wanted', 'player_never_wanted'), ('player.unlimited_stamina', 'player_unlimited_stamina'),
                 ('game.player.unlimited_special_ability', 'player_unlimited_special'), ('player.invisible', 'player_invisible'),
                 ('player.never_ragdoll', 'player_no_ragdoll'), ('game.police.police_ignore_you', 'player_police_ignore'),
                 ('game.npcs.everyone_ignores_you', 'player_everyone_ignores'), ('game.police.no_random_police', 'world_no_random_police'),
                 ('weapons.infinite_ammo', 'weapons_infinite_ammo'), ('game.weapons.no_reload', 'weapons_no_reload'),
                 ('weapons.one_hit_kill', 'weapons_one_hit_kills'), ('vehicles.spawn_inside', 'vehicle_spawn_inside'),
                 ('vehicles.invincible', 'vehicle_indestructible'), ('game.vehicles.auto_repair', 'vehicle_auto_repair')]
        moved = []
        for src, dst in pairs:
            if src in vx and dst not in opts:
                opts[dst] = '1' if vx[src].lower() in ('true', '1') else '0'
                if opts[dst] == '1':
                    moved.append(dst)
        write_ini(os.path.join(a.out, 'options.ini'), opts,
                  '# Riptide options: saved by the menu as you change them and loaded when the game starts.\n'
                  "# Safe to edit while the game is closed. 1 = on, 0 = off; lists are the row's position from 0.\n")
        report.append('options.ini: ViceX switches on: ' + (', '.join(moved) or 'none'))
    print('\n'.join(report))

if __name__ == '__main__':
    main()
