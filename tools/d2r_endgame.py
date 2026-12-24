#!/usr/bin/env python3
"""Builds the full d2resurrected mod: Mods/d2resurrected plus D2R's Heralds, Terror Zone treasure, Worldstone Shard
drops and crafted Sunder Charms.

    python3 tools/resurrected_tables.py --d2r D2R_EXCEL --base TABLES_114D --out FULL --desecrated DESECRATEDZONES_JSON
    python3 tools/d2r_endgame.py FULL TABLES_114D OUT/d2resurrected

It takes only the rows these systems need out of FULL and joins them to a copy of Mods/d2resurrected's, whose shards
(ws1-ws5), Sunder Charms and heraldtier stat they use. OUT holds Blizzard's rows: never commit it (docs/RESURRECTED.md).
"""
import json, os, re, shutil, sys

full, base114, out = sys.argv[1:4]
REPO = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
MOD = os.path.join(REPO, 'Mods', 'd2resurrected')
CHARMS = {'Cold Rupture': 'Gelid', 'Flame Rift': 'Incendiary', 'Crack of the Heavens': 'Magnetic',
          'Rotting Fissure': 'Virulent', 'Bone Break': 'Breaching', 'Black Cleft': 'Mystical'}


def load(path):
    with open(path, encoding='latin-1', newline='') as f:
        rows = [line.rstrip('\r\n').split('\t') for line in f if line.strip('\r\n')]
    return rows[0], [dict(zip(rows[0], r)) for r in rows[1:]]


def patch(stage, table):
    return load(os.path.join(full, 'patches', stage, table + '.patch.txt'))


def write(path, columns, rows):
    path = os.path.join(out, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='latin-1', newline='') as f:
        f.write('\r\n'.join('\t'.join(r) for r in [columns] + [[r.get(c, '') for c in columns] for r in rows]) + '\r\n')
    print('%-50s %3d rows' % (os.path.relpath(path, out), len(rows)))


def write_patch(stage, table, columns, rows):
    """Joins the rows to the mod's own patch of the table: its rows first, a row both have (by the key column) as one."""
    path = 'patches/%s/%s.patch.txt' % (stage, table)
    if os.path.exists(os.path.join(MOD, path)):
        header, mine = load(os.path.join(MOD, path))
        names = {c.lower(): c for c in header}
        rows = [{names.get(c.lower(), c): v for c, v in r.items()} for r in rows]
        key, extra = header[0], [c for c in columns if c.lower() not in names]
        at = {r[key]: r for r in mine}
        for r in rows:
            if r[key] not in at:
                mine.append(r)
                continue
            assert stage == 'update', (path, r[key])   # a blank cell there leaves the table's value alone
            at[r[key]].update({c: v for c, v in r.items() if v})
        columns, rows = header + extra, mine
    write(path, columns, rows)


def ours(value):
    """D2R's shard codes and drop charms, by the names Mods/d2resurrected gives them."""
    return re.sub(r'^xa([1-5])$', r'ws\1', re.sub(r'^PreCrafted ', '', value))


def slots(row):
    return [(ours(row['Item%d' % n]), row['Prob%d' % n]) for n in range(1, 11) if row.get('Item%d' % n)]


def class_name(item):
    return item.strip('"').split(',')[0].strip()


real = os.path.realpath(out)
assert os.path.basename(real) == 'd2resurrected' and not real.startswith(REPO + os.sep), 'OUT must be a d2resurrected folder outside the repo'
if os.path.isdir(out):
    assert os.path.exists(os.path.join(out, 'strings', 'endgame.json')), '%s was not built by this tool' % out
    shutil.rmtree(out)
shutil.copytree(MOD, out)

# Treasure: what monsters and superuniques name in a Terror Zone, and 1.14d's Hell classes that lead to a shard
zone_columns = lambda h: [c for c in h if 'Desecrated' in c or 'TreasureClassHerald' in c]
mh, monsters = patch('update', 'monstats')
flags = ['CannotHerald', 'CannotDesecrate']
mcols = zone_columns(mh)
monsters = [r for r in monsters if any(r.get(c) for c in mcols + flags)]
write_patch('update', 'monstats', ['*row'] + [c for c in flags if c in mh and c not in mcols] + mcols, monsters)
sh, supers = patch('update', 'superuniques')
scols = zone_columns(sh)
supers = [r for r in supers if any(r.get(c) for c in scols)]
write_patch('update', 'superuniques', ['*row'] + scols, supers)

th, changed = patch('update', 'treasureclassex')
changed = [r for r in changed if any('Worldstone Shard' in i for i, _ in slots(r))]
nh, added = patch('base', 'treasureclassex')
classes = {r['Treasure Class']: r for r in added}
stack = [class_name(r[c]) for r in monsters for c in mcols if r.get(c)] + [class_name(r[c]) for r in supers for c in scols if r.get(c)]
stack += [class_name(i) for r in changed for i, _ in slots(r)]
need = set()
while stack:
    n = stack.pop()
    # the Colossal Summit's statues aren't in this mod
    if n in need or n not in classes or n.startswith('Ancient Statue'):
        continue
    need.add(n)
    stack += [class_name(i) for i, _ in slots(classes[n])]


def treasure(row):
    kept = [(i, p) for i, p in slots(row) if not re.match(r'^(ua[1-5]|Ancient Statue.*)$', class_name(i))]
    row = dict(row)
    for n in range(1, 11):
        row['Item%d' % n], row['Prob%d' % n] = kept[n - 1] if n <= len(kept) else ('', '')
    return row


# an update patch leaves a blank cell alone: every entry the row had is still named in it
write_patch('update', 'treasureclassex', th, [treasure(r) for r in changed])
write_patch('base', 'treasureclassex', nh, [treasure(r) for r in added if r['Treasure Class'] in need])

# States and missiles the engine finds by row number (engine/patches/0142, 0143): the rows before them are fillers
for table, key, names, first in (('states', 'state', {'desecrated': 189, 'herald': 228}, None),
                                 ('missiles', 'Missile', {'heraldspawner': 737}, 'heraldorb')):
    header, rows = patch('base', table)
    before = len(load(os.path.join(base114, table + '.txt'))[1])
    assert not os.path.exists(os.path.join(MOD, 'patches', 'base', table + '.patch.txt')), 'd2resurrected adds %s rows now' % table
    index = {r[key]: before + n for n, r in enumerate(rows)}
    assert all(index[n] == at for n, at in names.items()), (table, index)
    blank = next((r for r in rows if r[key] == first), {})
    kept = []
    for r in rows[:max(names.values()) - before + 1]:
        kept.append(r if r[key] in names else dict(blank, **{key: 'iblis_unused_%d' % index[r[key]]}))
        for c in ('Id', 'id'):
            if c in header and c != key:
                kept[-1][c] = str(index[r[key]])
    if table == 'missiles':   # D2R's client effect and sound for the spawner aren't ported
        kept[-1].update(pCltDoFunc='1', CltSubMissile1='', CltSubMissile2='', CltSubMissile3='', OnDiedSound='')
    write_patch('base', table, header, kept)
header, rows = patch('base', 'overlay')
write_patch('base', 'overlay', header, [r for r in rows if r['overlay'] == 'herald'])

# Sunder Charms: d2resurrected's six take D2R's numbers and are what Heralds drop; the cube crafts them further
header, rows = patch('base', 'uniqueitems')
rows = {r['index']: r for r in rows}
names = {'light': 'ltng', 'poison': 'pois', 'damage': 'dmg', 'magic': 'mag'}
for r in rows.values():
    r['prop1'] = re.sub(r'^pierce-immunity-(\w+)$', lambda m: 'pierce-immunity-' + names.get(m[1], m[1]), r['prop1'])
drops = [dict(rows['PreCrafted ' + n], index=n) for n in CHARMS]
write_patch('update', 'uniqueitems', ['index', 'lvl', 'lvl req', 'prop1', 'min1', 'max1', 'prop2', 'min2', 'max2',
                                      'chrtransform', 'invtransform', 'spawnable', 'DropConditionCalc'], drops)
write_patch('base', 'uniqueitems', header, [rows['Crafted ' + n] for n in CHARMS])
header, rows = patch('base', 'cubemain')
recipes = [dict(r) for r in rows if r['output'].startswith('Crafted ')]
assert len(recipes) == 6
for r in recipes:
    r['description'] = r['description'].strip()
    for c in header:
        if c.startswith('input '):
            r[c] = ours(r[c])
write_patch('base', 'cubemain', header, recipes)
for table, key, wanted in (('misc', 'code', 'cs2'), ('itemtypes', 'Code', 'csch')):
    header, rows = patch('base', table)
    write_patch('base', table, header, [r for r in rows if r[key] == wanted])
header, rows = patch('base', 'properties')
write_patch('base', 'properties', header, [r for r in rows if r['code'] in ('pierce-mag', 'extra-mag') or
                                           re.match(r'^(%s)-affix' % '|'.join(CHARMS.values()), r['code'], re.I)])
header, rows = load(os.path.join(full, 'data', 'global', 'excel', 'propertygroups.txt'))
for r in rows:
    # shortcut: no physical pierce, stat 366 is item_corrupted in d2resurrected; restore it once the engine finds it by name
    if r.get('Prop2') == 'pierce-dmg':
        r.update(Prop2='', ModMin2='', ModMax2='', Chance2='')
write('data/global/excel/propertygroups.txt', header, rows)
header, rows = patch('update', 'itemstatcost')
write_patch('update', 'itemstatcost', ['*row', 'descpriority', 'descfunc', 'descstrpos', 'descstrneg', 'advdisplay'],
            [r for r in rows if r['*row'] in ('358', '359')])

shutil.copytree(os.path.join(full, 'data', 'hd'), os.path.join(out, 'data', 'hd'), dirs_exist_ok=True)
strings = {'Crafted ' + n: '%s %s' % (prefix, n) for n, prefix in CHARMS.items()}
strings.update({'ModStrMagMastery': 'to Magic Skill Damage', 'ModStrMagPierce': 'to Enemy Magic Resistance',
                'DesecratedZoneUniqueTokenGained': 'You draw the ire of a Herald!'})
with open(os.path.join(out, 'strings', 'endgame.json'), 'w') as f:
    json.dump(strings, f, indent=2)
path = os.path.join(out, 'manifest.json')
with open(path, encoding='utf-8', newline='') as f:
    text = f.read()
was = json.loads(text)['description']
assert text.count(was) == 1
with open(path, 'w', encoding='utf-8', newline='') as f:
    f.write(text.replace(was, was + " With Heralds, Terror Zone treasure, Shard drops and crafted Sunder Charms from D2R 3.4's tables."))

# every class and item a class names must exist
known = {r['Treasure Class'].lower() for r in load(os.path.join(base114, 'treasureclassex.txt'))[1] if 'Treasure Class' in r} | {n.lower() for n in need}
known |= {n.lower() for n in CHARMS} | {'gld'} | {'ws%d' % n for n in range(1, 6)}
for t in ('weapons', 'armor', 'misc'):
    known |= {r.get('code', '').lower() for r in load(os.path.join(base114, t + '.txt'))[1]}
bad = {i for r in changed + [classes[n] for n in need] for i, _ in slots(treasure(r))
       if class_name(i).lower() not in known and not re.match(r'^(weap|armo|mele|bow)\d+$', class_name(i))}
assert not bad, bad
