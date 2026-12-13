"""Слияние оружейного пака Gunslinger с конфигами мода (ТЧ + Kitsune X-Ray Engine)."""
import os, re, shutil, sys, glob
sys.path.insert(0, os.path.dirname(__file__))
from ltx import parse

G = '/tmp/gs_out/config'
V = '/mnt/user-data/uploads/STALKER Shadow of Chernobyl/gamedata/config'
OUT = '/home/claude/gsm/out/config'
shutil.rmtree(OUT, ignore_errors=True)


def rd(p):
    return open(p, 'rb').read().decode('cp1251', 'surrogateescape')


def wr(rel, text):
    p = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    text = text.replace('\r\n', '\n').replace('\n', '\r\n')
    open(p, 'wb').write(text.encode('cp1251', 'surrogateescape'))


SEC_RE = re.compile(r'^\s*\[([^\]]+)\]')


def blocks(text):
    """[(name|None, lines)] — None для текста до первой секции"""
    out = [(None, [])]
    for line in text.replace('\r\n', '\n').split('\n'):
        m = SEC_RE.match(line)
        if m:
            out.append((m.group(1).strip().lower(), [line]))
        else:
            out[-1][1].append(line)
    return out


def join(bl):
    return '\n'.join('\n'.join(l) for _, l in bl)


def set_key(lines, key, value, after_header=True):
    """заменить key в секции или вставить после заголовка"""
    rx = re.compile(r'^\s*' + re.escape(key) + r'\s*=', re.I)
    for i, l in enumerate(lines):
        if rx.match(l.split(';')[0]):
            lines[i] = f'{key} = {value}'
            return
    lines.insert(1, f'{key} = {value}')


def del_key(lines, key):
    rx = re.compile(r'^\s*' + re.escape(key) + r'\s*=', re.I)
    lines[:] = [l for l in lines if not rx.match(l.split(';')[0])]


# ------------------------------------------------------------------ 1. оружие Gunslinger
gsec = parse(G, 'weapons/weapons.ltx')
gd = {s[0]: s for s in gsec}
gdef = {s[0]: s for s in parse(G, 'defines.ltx')}
allg = dict(gdef)
allg.update(gd)


def resolve(d, n, k, depth=0):
    s = d.get(n)
    if not s or depth > 20:
        return None
    if k in s[2]:
        return s[2][k]
    for p in reversed(s[1]):  # в X-Ray побеждает последний родитель
        r = resolve(d, p, k, depth + 1)
        if r is not None:
            return r
    return None


DUP = {'wpn_ak74_arena', 'wpn_ak74u_arena', 'wpn_groza_arena', 'wpn_val_arena', 'wpn_mp5_arena',
       'wpn_bm16_arena', 'hunters_toz', 'wpn_toz34_arena', 'wpn_pm_arena'}
PRT = {'1935\\explosion_03a': 'explosions\\explosion_03', '1935\\explosion_04b': 'explosions\\explosion_04',
       'a_ufp_particles\\atom_blow': 'explosions\\explosion_04', 'explosions\\expl_bullet_02': 'explosions\\expl_bullet_01',
       'explosions\\expl_bullet_03': 'explosions\\expl_bullet_00', 'nc\\grenade_full': 'explosions\\explosion_04',
       'weapons\\generic_weapon09': 'weapons\\generic_weapon03'}
AMMO_ADD = {'wpn_bm16': ['ammo_12x70_buck', 'ammo_12x76_dart'], 'wpn_toz34': ['ammo_12x70_buck', 'ammo_12x76_dart'],
            'wpn_groza': ['ammo_9x39_sp5'], 'wpn_val': ['ammo_9x39_sp5'], 'wpn_vintorez': ['ammo_9x39_sp5']}

icon3 = []
for f in glob.glob(G + '/weapons/**/*.ltx', recursive=True):
    rel = os.path.relpath(f, G)
    bl = blocks(rd(f))
    nb = []
    for name, lines in bl:
        if name in DUP:
            continue
        if name:
            # частицы, которых нет в particles.xr ТЧ
            for i, l in enumerate(lines):
                for a, b in PRT.items():
                    if a in l.lower():
                        l = re.sub(re.escape(a), b.replace('\\', '\\\\'), l, flags=re.I)
                lines[i] = l
            if name in AMMO_ADD:
                cur = resolve(allg, name, 'ammo_class')
                if cur:
                    items = [x.strip() for x in cur.split(';')[0].split(',') if x.strip()]
                    items += [a for a in AMMO_ADD[name] if a not in items]
                    set_key(lines, 'ammo_class', ', '.join(items))
            # иконки: основной атлас Gunslinger подключён как группа 3
            own = gd.get(name)
            if own and 'inv_grid_x' in own[2] and int((resolve(allg, name, 'icon_group') or '0').split(';')[0].strip() or 0) == 0:
                set_key(lines, 'icon_group', '3')
                icon3.append(name)
        nb.append((name, lines))
    text = join(nb)
    if rel.replace('\\', '/') == 'weapons/weapons.ltx':
        text += '\n\n;;;;; Kitsune: ванильные стволы и патроны, которых нет в Gunslinger ;;;;;\n#include "kxr_vanilla_weapons.ltx"\n'
    wr(rel, text)
print('icon_group=3:', len(icon3))

# ------------------------------------------------------------------ 2. ванильные секции, которых нет в Gunslinger
VANILLA_ONLY = ['ammo_12x70_buck', 'ammo_12x76_dart', 'ammo_12x76_zhekan_heli', 'ammo_5.7x28_ap', 'ammo_5.7x28_fmj',
                'ammo_9x18_pbp', 'ammo_9x39_sp5', 'wpn_addon_silencer', 'grenade_gd-05_hud', 'mounted_weapon',
                'wpn_shotgun_hud', 'wpn_fn2000_hud', 'wpn_fn2000', 'wpn_g36_hud', 'wpn_g36', 'wpn_lr300_hud', 'wpn_lr300',
                'wpn_rg-6_hud', 'wpn_rg-6', 'wpn_spas12_hud', 'wpn_spas12', 'wpn_winchester1300_hud', 'wpn_wincheaster1300']
vsrc = {}
for f in glob.glob(V + '/weapons/*.ltx'):
    for name, lines in blocks(rd(f)):
        if name in VANILLA_ONLY and name not in vsrc:
            vsrc[name] = lines
missing = [n for n in VANILLA_ONLY if n not in vsrc]
assert not missing, missing
out = ['; Kitsune X-Ray: секции оригинальной игры, которых нет в оружейном паке Gunslinger.',
       '; Нужны, потому что на них ссылаются спавн, торговцы и снаряжение NPC.', '']
for n in VANILLA_ONLY:
    out += vsrc[n] + ['']
wr('weapons/kxr_vanilla_weapons.ltx', '\n'.join(out))

# ------------------------------------------------------------------ 3. defines.ltx
vdef = blocks(rd(V + '/defines.ltx'))
have = {n for n, _ in vdef}
gdb = {n: l for n, l in blocks(rd(G + '/defines.ltx')) if n}
add = [n for n in ('hud_base', 'weapon_hud_base', 'base_wpn_zoom') if n not in have]
text = join(vdef).rstrip() + '\n\n; ---- Kitsune: базовые секции оружейного пака Gunslinger ----\n'
for n in add:
    text += '\n'.join(gdb[n]).rstrip() + '\n\n'
wr('defines.ltx', text)

# ------------------------------------------------------------------ 4. 3D КПК
gpda = {n: l for n, l in blocks(rd(G + '/misc/hud_items/pda.ltx')) if n}
items = blocks(rd(V + '/misc/items.ltx'))
nb = []
for name, lines in items:
    if name == 'device_pda':
        old = {k.strip().lower(): v for k, v in (l.split('=', 1) for l in lines[1:] if '=' in l.split(';')[0])}
        lines = list(gpda['device_pda'])
        set_key(lines, 'icon_group', '3')
        lines = [l for l in lines]
        lines.append('')
    nb.append((name, lines))
text = join(nb).rstrip() + '\n\n; ---- Kitsune: 3D КПК из Gunslinger ----\n' + '\n'.join(gpda['pda_hud']).rstrip() + '\n'
wr('misc/items.ltx', text)

# ------------------------------------------------------------------ 5. руки (actor_hud_*)
gact = [(n, l) for n, l in blocks(rd(G + '/creatures/actor.ltx')) if n and n.startswith('actor_hud')]
vact = rd(V + '/creatures/actor.ltx')
assert '[actor_hud' not in vact.lower()
text = vact.rstrip() + '\n\n; ---- Kitsune: руки для оружия Gunslinger (зависят от костюма) ----\n'
for n, l in gact:
    text += '\n'.join(x for x in l if x.strip()) + '\n'
wr('creatures/actor.ltx', text)

# ------------------------------------------------------------------ 6. костюмы -> руки
gout = {s[0]: s for s in parse(G, 'misc/outfit.ltx')}
vblocks = blocks(rd(V + '/misc/outfit.ltx'))
nb, mapped = [], []
for name, lines in vblocks:
    if name and name in gout:
        h = resolve(gout, name, 'player_hud_section')
        if h:
            set_key(lines, 'player_hud_section', h)
            mapped.append((name, h))
    nb.append((name, lines))
wr('misc/outfit.ltx', join(nb))
print('outfits mapped:', mapped)

# ------------------------------------------------------------------ 7. уникальные стволы: иконки как у базового ствола Gunslinger
ub = blocks(rd(V + '/misc/unique_items.ltx'))
vparents = {s[0]: s[1] for s in parse(V, 'misc/unique_items.ltx')}
nb, uni = [], []
for name, lines in ub:
    if name and name in vparents and vparents[name] and vparents[name][0] in gd and vparents[name][0] not in VANILLA_ONLY:
        if any(re.match(r'^\s*inv_grid_[xy]\s*=', l) for l in lines):
            for k in ('inv_grid_x', 'inv_grid_y', 'inv_grid_width', 'inv_grid_height'):
                del_key(lines, k)
            uni.append(name)
    nb.append((name, lines))
wr('misc/unique_items.ltx', join(nb))
print('unique icons reset:', uni)

# ------------------------------------------------------------------ 8. system.ltx: возможности движка для оружия Gunslinger
sysv = rd(V + '/system.ltx')
assert '[features]' not in sysv.lower()
sysv = sysv.rstrip() + '''

; ---- Kitsune: возможности движка, на которые рассчитан оружейный пак Gunslinger ----
[features]
ogse_wpn_zoom_system      = true   ; кратность прицелов как в Gunslinger
wpn_cost_include_addons   = true   ; цена ствола с учётом обвесов
scope_textures_autoresize = true   ; сетки прицелов под широкий экран
show_inv_item_condition   = true
'''
wr('system.ltx', sysv)

# ------------------------------------------------------------------ 9. строки
ids = set()
for s in gsec + list(parse(G, 'misc/hud_items/pda.ltx')):
    for k in ('inv_name', 'inv_name_short', 'description'):
        if k in s[2]:
            ids.add(s[2][k].split(';')[0].strip().strip('"'))
defs = {}
for f in sorted(glob.glob(G + '/text/rus/*.xml')):
    t = rd(f)
    for m in re.finditer(r'<string\s+id="([^"]+)"\s*>(.*?)</string>', t, re.S):
        defs.setdefault(m.group(1), m.group(0))
body = [defs[i] for i in sorted(ids) if i in defs]
wr('text/rus/gunslinger_weapons.xml', '<?xml version="1.0" encoding="windows-1251" ?>\n<string_table>\n\t' + '\n\t'.join(body) + '\n</string_table>\n')
print('strings:', len(body))
