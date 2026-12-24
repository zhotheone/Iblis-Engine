# Iblis: Resurrected

Iblis: Resurrected is D2R and Reign of the Warlock carried back to 1.14d: the first mod in the release order and the
base the other Iblis mods stack on (Iblis Engine, then Resurrected, then Equilibrium). This page is its plan: what the
mod is, how it is built, and its steps. The Warlock's own port has its page, docs/WARLOCK_PORT.md.

## What it is (the owner's rulings)

- **Baseline:** D2R 3.3's code (build 93847) with every table at 3.4 (2026-12-03). Where the tables and the patch
  notes disagree, the tables win.
- **Game rules:** Warlock-mode tables only: with the mod on, everything plays as D2R 3.4's Reign of the Warlock mode
  ("rotw everything", owner, 2026-12-08), through its manifest's `"d2rMode": "rotw"` (docs/MODDING.md, "D2R's game
  mode"); wherever D2R's data or code has a Reign of the Warlock version and an expansion one, the mod takes the first. Terror Zones work offline. Diablo's clone stays the classic event.
  Ladder-only runewords are available everywhere, except on a realm server, where ladder exclusivity is a toggle
  (default season 0). The Chronicle is saved per profile.
- **Bugs:** a bug that is a tradition stays (the ethereal socket bug, the strength trick, slowing Baal, teleporting
  behind walls, the Andariel and Duriel quest bugs); a bug that hurts the player goes; a bug that helps becomes real
  code; an exploit is patched. The Gloam bug is fixed (Equilibrium keeps Gloams dangerous).
- **Conveniences:** auto gold, a gem/rune/material tab, an advanced stats screen, item level and socket display, a
  ground-label toggle, controller support, stash tabs and a loot filter.
- **Balance:** D2R's numbers come with its tables. Equilibrium, the next mod in the stack, is where the project's own
  balance goes.

## How it is built

The mod holds Blizzard's tables and art, so it is never committed: `tools/resurrected_tables.py` builds it on the
player's machine from the player's own D2R and 1.14d files (`--d2r` D2R's `data/global/excel` as text, `--base`
1.14d's tables: `-modlog` writes each table a profile's mods patch to `ModMerged\`, so a mod with a
patch of just `*row` / `1` for every table, and a game started, gives them all), and
`tools/resurrected_art.py` and `tools/resurrected_sounds.py` add its art and sounds (docs/WARLOCK_PORT.md has their
command lines). Every table goes in as patch tables (docs/MODDING.md "Tables"): D2R's new rows as base patches, its
changes to 1.14d's rows as update patches by row, so Equilibrium and other mods can patch over them field by field.
Its edits of its own new rows go in their base patch rows, by name (`tools/mod_fold_rows.py`, run at the end), so it
loads the same after other mods that add rows.

What can be carried depends on the engine: a row that names a function, a property, a skill or a column 1.14d's code
lacks needs that code first. The tool leaves such a field as 1.14d has it and lists it in its report, so nothing in
the mod points at code that isn't there.

## Steps

| Step | What | State |
|---|---|---|
| R0 | The Warlock and the systems Reign of the Warlock brought: the class, his skills and demons, his items, the Colossal Ancients, Terror Zones, Sunder charms, Worldstone Shards, the shared and 10x10 stash, offline Diablo Clone and Pandemonium | done in large part (docs/WARLOCK_PORT.md, engine/patches 0018-0115) |
| R1 | D2R's changes to 1.14d's item rows: runewords, uniques, sets, set items, base items, affixes, gems, item types | done: below |
| R2 | D2R's new item content: the runewords of patches 2.4 and 2.6 past 1.14d's rows, the set upgrade and other cube recipes, the new magic affixes and automods | done (below): every new row the game can carry, with the code they needed (0132, 0133, 0135, 0147); D2R's own switched-off rows stay out (2026-12-10) |
| R3 | D2R's skill changes on the seven classes (patch 2.4 and 2.5's skill rework: skills.txt's mechanics and numbers, skilldesc) | done (below): 132 player skills and 28 monster skills as D2R has them, none held, with the code 0177-0208 brought; skilldesc waits for D2R's strings (R6) (2026-12-10) |
| R4 | Mercenaries and monsters: D2R's hireling rework (2.4), monster changes, its new AI and monster columns | done (below): the tables, the hireling columns (0205) and AI params (0206); `aip4` inert |
| R5 | Conveniences: the gem/rune/material tab, the advanced stats screen, item level and socket display, the loot filter, the Chronicle | engine code; done: the shared stash, auto gold, item level and socket display (0209), the gem, material and rune tabs (0210, 0211), the Advanced Stats page (0212, 0213), the loot filter and its screen (0214, 0217), the Chronicle's record and screen (0215, 0216) |
| R6 | Strings and art for all of the above (D2R's legacy-mode item art and its text) | built on the owner's PC (below): every item, missile and overlay picture the tables name, the sounds (the Worldstone Shard's extracted), the strings (2026-12-10) |

## Heralds, Terror Zone treasure and shard drops

They are part of `d2resurrected`, but their rows are Blizzard's, so the copy in this repo (`Mods/d2resurrected`, written
by hand) doesn't have them. `tools/d2r_endgame.py` builds the full `d2resurrected` outside the repo: that copy joined
with the rows out of what `resurrected_tables.py` makes (its usage is at its top). Install the built one, and build it
again after a change to `Mods/d2resurrected`: copying the repo's over it takes these systems away.

- **Heralds:** in Hell, by D2R's chances, with their own treasure and the Sunder Charms.
- **Terror Zone treasure:** each monster's, champion's, unique's and superunique's, where D2R gives one.
- **Shards:** in Hell, outside the terrorized area, in a game whose quest record has Eve of Destruction done.
- **Sunder Charms:** d2resurrected's six take D2R's numbers, and the cube upgrades each to its crafted form.
- **Left out:** D2R's other changed treasure rows, the Colossal statues, the Herald spawner's D2R effect and sound, and
  Bone Break's physical pierce on its crafted form: the engine reads that from stat 366, which is d2resurrected's
  `item_corrupted`.

## D2R's gaps (docs/D2R_GAPS.md, 2026-12-10)

The owner asked for everything in docs/D2R_GAPS.md to be ported, in its order (2026-12-10). Each step's state is kept
there.

- **Hell area levels:** D2R renamed levels.txt's monster level columns (`MonLvl`, `MonLvl(N)`, `MonLvl(H)`, `MonLvlEx`,
  `MonLvlEx(N)`, `MonLvlEx(H)`). `resurrected_tables.py` reads them under 1.14d's names (`D2R_RENAMED_COLUMNS`), so the
  16 Hell areas D2R raised to 85 have it, and the Colossal Summit has D2R's levels.
- **Terror Zones on:** the mod's manifest says `"terrorZones": true` (written with `--desecrated`), so Terror Zones,
  Heralds and the Shards' drops need no `-terrorzones`; `-noterrorzones` turns them off.
- **Monster columns:** `nopreventmonsterheal`, `CannotHerald`, `CannotDesecrate` and `ShieldBlockOverride`, as engine
  columns the tool writes (`ENGINE_INT_COLUMNS`, engine/patches/0218).
- **difficultylevels:** D2R's new columns are 1.14d's fixed numbers made data, but for the Fire Enchanted explosion,
  now an engine column (engine/patches/0219).
- **Skill delays:** D2R's `globaldelay` is written as 1.14d's `delay`, its `localdelay` (a cooldown per skill) and
  charstats' `MinimumCastingDelay` as engine columns (engine/patches/0220). Meteor, Blizzard and the rest now cool down
  on their own instead of sharing one delay, as in D2R since 2.4.
- **Always-hit and charges:** skills.txt `alwayshit` (Impale) and `prgchargesconsumed` (finishers take one charge) as
  engine columns (engine/patches/0220).
- **Stop functions:** skills.txt `srvstopfunc` (Whirlwind) as an engine column (engine/patches/0222).
- **Potions by class:** charstats `HealthPotionPercent` and `ManaPotionPercent` as engine columns (engine/patches/0223):
  the Warlock gets 150% and 200%.
- **No Town Portal from the Colossal Summit:** levels `PreventTownPortal` as an engine column (engine/patches/0224).
- **Consume bonuses:** monpet.txt's consumestat/consumepar/consumecalc as monstats engine columns (engine/patches/0225).
- **Bind Demon's superuniques:** monpet's 22 superunique rows as superuniques engine columns; the gate reads the base
  level (engine/patches/0226).
- **Terror Zone schedule:** D2R's own (SHA-1 of the window's time and the file's seed, weighted so a zone never comes
  twice running), in place of the engine's shuffle.
- **Unique drop conditions:** uniqueitems `DropConditionCalc` (the PreCrafted Sunder charms in Hell only;
  engine/patches/0227).
- **Shard classes:** treasureclassex `QuestFlagEx` (as a condition) and `noAlwaysSpawn` (engine/patches/0229).
- **Summons' bodies:** monstats2 `SpawnUniqueMod hidedead` as the engine's `SpawnUniqueState`, and the state's
  `hidedead` flag as `hide` (engine/patches/0230).
- **Show Items toggle:** `-showitemstoggle` (engine/patches/0221), D2R's "Item Name Display: Toggle"; hold is the
  default, as in D2R.

## R6: the whole mod, built on the owner's PC (2026-12-10)

The mod was built on the owner's PC from his own files, in his build folder (`Diablo Mod\iblis-resurrected-build`).
It went to `D:\Diablo II\Mods\iblis-resurrected` with a profile of its own (`Profiles\resurrected.txt`) and the
engine of main at #463 as `IblisEngine64-resurrected.exe` (nothing of his replaced). The commands, with `E` the D2R
3.4 extract's `data` folder, `R` the IblisRoW mod's `data\global` and `FX` the rebuilt Warlock effects (below):

    python3 tools/resurrected_tables.py --d2r E/global/excel --base TABLES_114D --out OUT --token WK
        --strings E/local/lng/strings --armor R/excel/armor.txt --row-excel R/excel --row-excel FX/excel
        --legacy-ui E/global/ui --row-ui R/ui --desecrated E/hd/global/excel/desecratedzones.json
    python3 tools/resurrected_art.py --chars R/chars/wk --out OUT --ui R/ui --select WK_CREATE_SCREEN --items R/items
        --base TABLES_114D --legacy FX --legacy R --legacy E/global
    python3 tools/resurrected_sounds.py --sounds E/global/excel/sounds.txt --base TABLES_114D --mod OUT
        --sfx E/global/sfx --sfx E/hd/global/sfx --sfx E/local/sfx --voice warlock:necromancer
    python3 tools/mod_zip.py OUT Mods/iblis-resurrected.zip

- **One zip, the one exe (the owner, 2026-12-16):** the mod is installed as `Mods\iblis-resurrected.zip`, like the
  Darkening, and played with the game folder's own `IblisEngine64.exe`: its Mods screen picks the profile
  (`Profiles\resurrected.txt`, or any profile with `iblis-resurrected` in it). `tools/mod_zip.py` packs the folder (no
  Zip64; files whose names differ only in case are packed once when their bytes agree). The manifest gives the
  Mods screen its name, `engine` range, kind, author and description. The separate `IblisEngine64-resurrected.exe`
  and its launcher are retired (R18, moved to `_old`).

- **TABLES_114D:** 1.14d's tables, from `-modlog`.
- **WK_CREATE_SCREEN:** the Warlock's eight create-screen files, taken from the earlier Warlock build
  (`Mods\iblis-warlock.zip`).
- **What the tools gained for it (Claude, 2026-12-10):**
  - **`resurrected_art.py --legacy`:** the classic art the tables name that 1.14d's tables don't (items' inventory
    and drop art, missiles' CelFile, overlays' Filename), from D2R's own legacy files first, then IblisRoW's. It
    lists what none has.
  - **`resurrected_tables.py --row-excel`:** where D2R's rows name art its legacy files lack, IblisRoW's tables'
    art cells, by key, over D2R's:
    - `invbbb`, `invmsk` and `invdgr` for new uniques and set items (IblisRoW's `invarsaldiablolos` and the others);
    - Miasma Chains' `ChainLightning` (IblisRoW's `miasmachains`).
  - **`resurrected_sounds.py`:** items' dropsound and usesound.
  - **Later (Claude, 2026-12-11, on the owner's word that IblisRoW's Warlock effects are the baseline):**
    `--row-excel` also takes how IblisRoW draws its Warlock effects: missiles' frame counts, loops, directions, blend,
    light, show delay (`InitSteps`) and client-only `ExplosionMissile` (not `Size`, speed, range or params, which
    play); overlays' frames, offsets, heights, blend, light and directions (not `Trans` 8, which 1.14d's renderer
    hasn't); the skills' and states' `castoverlay` (the per-hex casts and enchants, the Cleave cast); and its seven
    overlay rows D2R hasn't. Before, the mod drew IblisRoW's art with D2R's rows: the sigils as 2 frames of 16,
    Miasma Bolt in 1 direction of 16, Eldritch Blast's nova as 32 directions of 1. And `--legacy R` goes before
    `--legacy E/global`, so where both have a file IblisRoW's own render is taken: nine of them, among them
    Apocalypse's overlay, the Hex Purge explosion, Surge's hex burst and Bind Demon's tether, were D2R's placeholder.
  - **Rebuilt Warlock effects (Claude, 2026-12-11, the owner's direction):** `FX` is the owner's folder of the
    Warlock's effects rebuilt from D2R's own particle files (simulated layer by layer, drawn in the classic camera),
    each approved by him before it goes in (`Diablo Mod\IBLIS_WARLOCK_RENDER\resurrected_fx`, private: the art is
    made from D2R's). It goes first to `--legacy` and last to `--row-excel`, which may now be given more than once (a
    later folder's cells win); its `excel/overlay.txt` holds only the key and the columns it changes. A row it has that
    neither D2R nor IblisRoW has is added as a new row, with its columns set and the rest empty (2026-12-17: Psychic
    Ward's own cast, `warlock_psychicward_cast`, which `excel/skills.txt` makes Psychic Ward's `castoverlay`). First: the fire
    cast (`warlock_fire_cast_1`), with the classic fire cast's light (radius 1 to 9, 255/178/64), as D2R's effect
    carries a light of its own.
- **What it gave:**
  - 109 art files, every one the tables name;
  - 49 item files and the Warlock's 4135 character files and 31 UI files;
  - 281 sound rows with 249 files converted, and 30 HD-only ones playing 1.14d's own;
  - 4597 files, 155 MB.
- **The Worldstone Shard's drop sound** (`item_worldstone_shard_hd`): its file is its own, shared with no other item's
  drop sound in D2R's sounds.txt, and the first extract hadn't taken it.
  - The owner's ruling (2026-12-10): "just extract and apply it".
  - It was extracted from his D2R 3.4.95032 with his `d2r_extract.py` (prefix
    `data/hd/global/sfx/item/item_worldstone_shard_hd.flac`) and converted as the sounds tool converts (16-bit,
    22,050 Hz, mono) to the mod's `data\global\sfx\item\item_worldstone_shard_hd.wav`, which its row names.
  - A later build takes it by extracting `data/hd/global/sfx/item/` and passing that extract's `data/hd/global/sfx`
    as another `--sfx`.
  - D2R's deliberate `none` stays silent.
- **Checked:** its tables, strings and UI art, brought to the test rig, load and play (Druida in town, the Chronicle
  and loot filter screens open).
  - Without the UI art, entering the game crashed drawing a skill icon. Druida's buttons hold Warlock skills, and the
    manifest names his icon file, so the mod is never used without its art.
  - With it, those buttons draw his icons.
  - The copy on D: matches the build (file count and bytes).
  - Not played on the owner's PC.

## R1: D2R's changes to 1.14d's item rows

`resurrected_tables.py` compares each 1.14d row of runes, uniqueitems, setitems, sets, gems, magicprefix,
magicsuffix, automagic, weapons, armor, misc, itemtypes and cubemain with D2R's row of the same key (by key and its
occurrence: magicprefix names "Sturdy" three times), and writes every field that differs as an update patch by row
(`*row`), merged with the tool's other update patches of that table.

- **Property slots** (a code with its parameter, minimum and maximum: uniques' prop1-12, runewords' T1Code1-7, sets'
  PCode and FCode, set items' prop and aprop, gems' mods, affixes' mod1-3) go whole: a slot whose new code is no
  property of the game (1.14d's or one the mod adds) or whose parameter names no skill keeps 1.14d's slot. D2R's
  property groups (`eternity-update`, Piercerib's `roguesbow-affix1`) are properties of the mod: see "Property groups".
- **Item types and items** a field names must be in the game; a field naming one that isn't keeps 1.14d's value.
- **Left as 1.14d has them**, until the code behind D2R's meaning is ported: `pSpell` (D2R numbers its item spells its
  own way: its 10 is a herb, 1.14d's a fireball), `quest` (the Soulstone's quest number), `special`; and presentation,
  which R6 takes: art (invfile, flippyfile, transforms), sounds, text keys and the item-spell descriptions; and
  `version`, which would make a classic item expansion-only.

What it carries with D2R's 3.4 tables: 21 runewords (new bases: Insight and Eternity on bows, Obedience, Infinity and Pride on spears; Eternity's
new numbers; the runewords D2R
completed in 1.14d's empty rows: Authority, Flickering Flame, Mist, Obsession, Pattern, Plague, Unbending Will, Void,
Wisdom), 30 uniques (patch 2.4's buffs: Griswold's Edge, Executioner's Justice, the Atlantian, ..., and Piercerib's bow skills), 7 set items and 15
sets (2.4's set bonuses), 36 weapons (throwing weapons' stacks, vendor lists, sockets), 54 armours (shield and boot
damage), 9 misc items and 6 item types (D2R's sword, knife, spear and polearm groups).

## R3: D2R's changes to 1.14d's skill rows (started 2026-12-09)

The owner's aim (2026-12-09): the mod carries D2R's balance changes up to 3.4, the skills' among them. 1.14d's player
skill rows differ from D2R 3.4's in 154 rows once blank-against-0, spacing and the client-only columns are set aside
(126 of the seven classes' skills, 28 monster and other rows; 274 rows differ in `leftskill`, 260 of them blank
against 0, which means the same). `resurrected_tables.py` takes them in steps:

1. **Numbers only** (`skill_changes`). A player skill row whose changes are all in columns the engine reads the same
   way for every skill is written as D2R has it, as an update patch by row:
   - mana;
   - damage, elemental damage and their synergies;
   - to-hit;
   - the passive and aura stats with their formulas;
   - the aura's length and range;
   - the AI's use;
   - the delay.

   A formula or stat naming what the game lacks keeps the row as 1.14d has it. With D2R's 3.4 tables this takes 23
   rows:
   - Amazon: Fire Arrow, Poison Javelin, Immolation Arrow, Freezing Arrow, Valkyrie;
   - Sorceress: Fire Bolt, Enchant, Meteor;
   - Necromancer: Clay Golem, Revive;
   - Paladin: Resist Fire, Thorns;
   - Barbarian: Bash, Taunt, Stun;
   - Druid: Arctic Blast, Fire Claws;
   - Assassin: Tiger Strike, Shadow Warrior, Blades of Ice, Death Sentry, Shadow Master, Royal Strike.

   The summons' new pierce bonuses (Valkyrie, Clay Golem, Revive, the shadows, Death Sentry) come with them.
2. **The rows whose params or calcs changed** (109 player skills): a param or calc means what the skill's own
   functions make of it, so each waits for its functions to be checked against 1.14d's, class by class. A checked
   row is listed in the tool's `SKILL_CHECKED` with the reason, and every change of it is taken, with D2R's
   Param9-Param20 and calc5-calc10 as engine columns. The client's functions (`cltstfunc`, `cltdofunc`) stay
   1.14d's: the client steps take them with their code.
   - **Amazon (2026-12-09): 11 of 15 taken.**
     - Inner Sight: param5 is the aura's range.
     - Power Strike, Charged Strike, Lightning Strike, Exploding Arrow and Plague Javelin: param8 is the synergy,
       and Lightning Fury leaves the lightning synergies.
     - Guided Arrow and Strafe: calc1 and calc2 are each skill's damage bonus in both games, with the new synergies
       added.
     - Dodge, Avoid and Fend: their changed params are read by no formula or function, so they do nothing, as in
       D2R's tables.
   - **Amazon held (3), for code:**
     - Multiple Shot: D2R's server do 8 (`0x140557840`) puts calc5, Guided Arrow's synergy, into the arrows it makes.
     - Slow Missiles: its new aura stat `skill_missile_damage_scale` has no engine code.
     - Impale: a new aura state with slows, and client start 55.
   - **Sorceress (2026-12-09): all 13 taken.**
     - In 10 of them every change is a number the existing code reads the same way: durations, ranges, synergies,
       the hydra limit, and params no formula or function reads.
     - Three carry values only D2R's code reads, so they do nothing in the engine until that code is ported:
       - Fire Ball's and Hydra's new calc1;
       - Blaze's movement speed (a passive stat, without the passive state the engine needs to apply it);
       - Energy Shield's petmax and itemeffect.
   - **Necromancer (2026-12-09): 9 of 11 taken.**
     - Bone Armor: absorption, with the new synergies.
     - Weaken: the same damage cut, now growing with the level.
     - Bone Wall: calc2 now names params 3 and 4; 1.14d's `par34` names none, so it was 0.
     - Bone Spear and Bone Spirit: synergies.
     - Raise Skeleton and Raise Skeletal Mage: the pets' pierce, and the mages' minimum.
     - Confuse: its aura filter.
     - Iron Golem: its aura is now `item_attackertakesdamage` with elemental damage, plus pierce in passive stats 5-10.
     - Raise Skeleton's and Confuse's new calcs are read by no 1.14d function, so they do nothing in the engine.
   - **Necromancer held (2), for code:**
     - Blood Golem: new calc1-3 and param7, whose 1.14d readers weren't found;
     - Fire Golem: a corpse-explosion missile and calc2-4;
   Checked rows now also carry D2R's passive stats 6-14 as engine columns.
   - **Paladin (2026-12-09): 11 of 12 taken.**
     - Sacrifice: the life it costs now falls from 8% to 1% with the level.
     - Holy Bolt, Holy Fire and the other auras: synergies and damage.
     - Conversion: its chance.
     - Smite: calc2 is only reordered.
     - Fist of the Heavens and Conviction: generic columns. Conviction no longer needs a melee weapon.
     - Inert in the engine:
       - Charge's, Blessed Hammer's and the elemental auras' new params and calcs, read by none of their 1.14d
         functions. Checked against D2R's code (2026-12-11): Blessed Hammer's calc1 (par1) is read by D2R's
         concentration bonus (0x14033AE70: damage percent times calc1 / 8), which is 1.14d's
         `SKILLS_GetConcentrationDamageBonus` with param1 read directly: the same number.
   - **Paladin held (1), for code:**
     - Sanctuary: D2R moves its undead bonuses from aura stats to passive stats. The engine applies passive stats
       only with a passive state, which Sanctuary has none of, so taking it would drop the bonuses.
     - Corrected 2026-12-09: 1.14d's do 66 (Holy Fire, Holy Shock, Sanctuary, Conviction) already gives the caster's
       aura state the row's first five passive stats (SKILLS_ApplyAuraToSelf), as D2R's do 66 gives all fourteen. So
       Sanctuary's bonuses are data, and it is taken. Its param7 (D2R's proximity damage, as for the other damage
       auras' param6) is read by no 1.14d function.
   - **Barbarian (2026-12-09): 13 of 18 taken.**
     - The four weapon masteries: their new bases.
     - Shout and Battle Command: their durations; Battle Command's bonus becomes par3.
     - War Cry: its mana and damage.
     - Double Throw, Find Item and Berserk: new bases and synergies.
     - Howl: calc1 is written as ln12-par1 and gives the same values. Its calc2 and calc3 are ln34 and ln56. 1.14d's
       hit 17 reads those directly; D2R's (0x14045E810) reads them as calcs. Both read param2 as the level margin, so
       Howl now affects monsters up to 2 levels above the caster plus the skill level, instead of 1 (2026-12-09, a
       correction to the Barbarian entry).
     - Leap: its knockback radius; lineofsight is a generic column.
     - Whirlwind: its damage, 30% plus 5 a level.
     - Inert in the engine:
       - Leap's calc2 and param5.
       - War Cry's calc4.
       - Whirlwind's param3.
       - None of their 1.14d functions reads these.
   - **Barbarian held (5), for code:**
     - Double Swing and Frenzy: D2R gives them start functions 68 and 67.
     - Leap Attack: its new missile leapattack comes with missiles.txt.
     - Grim Ward: D2R's slowing and damage-resist aura stats need code, because 1.14d's terror curse (Ai/AiUtil.cpp)
       applies no stats. (Corrected 2026-12-09: the ward missile's do 14 runs the skill's do 30, 1.14d's curse,
       which applies the row's aura stats to the monsters around it. So D2R's stats are data, and Grim Ward is
       taken.)
     - Throwing Mastery: passive_mastery_noconsume needed D2R's code (taken with 0202, below).
   - **Druid (2026-12-09): 19 of 20 taken.**
     - The summons:
       - Raven, Plague Poppy, Spirit Wolf, Fenris and Grizzly: their new damage, synergies and pierce passives.
         The engine's D2GAME_SetSummonPassiveStats gives the passives to the pets, and its Sunder code reads them.
       - Spirit Wolf now deals cold damage through its passive stats.
       - Oak Sage: calc1 gives the same values from par3 as 1.14d's did from par1.
     - Maul, Fury, Rabies, Molten Boulder, Volcano, Twister, Shock Wave and Armageddon: numbers and synergies.
       - Fury rewinds to frame 70 (do 13 reads param2).
       - Armageddon drops a meteor every 6 frames (do 124 reads param4).
     - Cyclone Armor and Hurricane: restrict, a generic column.
     - Werebear: its numbers.
     - Inert in the engine:
       - Raven's calc3 (ln56, read by D2R's raven AI at 0x1405CCA50 as its hit count, which 1.14d's
         `AITHINK_Fn107_Raven` takes as the summon level, the same ln56) and Shock Wave's calc4. (D2R's dmg 7, 0x140453E30, evaluates the skill's calc4, ln12 for Shock
         Wave and War Cry, which equals 1.14d's param-by-level stun: no change.) Twister's calc2 is read since
         engine/patches/0241 (2026-12-11): Arctic Blast's synergy to its stun.
       - The creepers' changed params.
       - Werebear's param12. Its skill_concentration is read since engine/patches/0239 (2026-12-11): the bear state's
         stat is rolled as D2R does, so Werebear's attacks aren't interrupted.
   - **Druid: Spirit of Barbs, held for code until 2026-12-09, corrected (Claude).** It needs no code.
     - D2R's Barbs Aura swaps thorns_percent for item_attackertakesdamage evaluated as edmn, the same change it makes to
       Thorns, which was already taken. 1.14d's edmn (skillcalc 17) is EMin plus the level steps, shifted up by
       HitShift 8 and back down, so the aura gives a flat amount.
     - Spirit of Barbs' cleared params 3, 4 and 7 were Barbs Aura's percent for the description. Its new mindam columns
       are read by no 1.14d function for a summon. Do 119 reads PetMax and calc2 only.
     - Checked in play (2026-12-09) with a level 10 Spirit of Barbs (skill 246) and a TEST ONLY build, now removed:
       the spirit came with Barbs Aura at level 10 and its barbscontrol state, and the Druid's
       item_attackertakesdamage was 131. That is 32 + 7 × 9 + 2 × 18, D2R's number.
   - **Assassin (2026-12-09): all 19 taken.**
     - The traps and Blade Sentinel get their pierce and mastery passives. SKILLS_SummonSkillMonster gives these to the
       summoned trap.
       - D2R's Blade Sentinel row has `stat('item_pierce_cold_immunity'.accr` without its closing bracket. It's carried
         as D2R ships it.
     - Synergies lose Death Sentry.
     - Numbers: Dragon Claw, Dragon Tail, Dragon Flight, Blade Shield, Venom and the charge-ups' to-hit.
     - Written as calcs, same values:
       - Cobra Strike's calc1 and Dragon Flight's calc1 are the ln12 that 1.14d reads directly.
     - Inert in the engine:
       - Fists of Fire's and Claws of Thunder's param5: the freeze divisor, read only for cold.
       - Dragon Talon's and Dragon Tail's param8: read since engine/patches/0240 (2026-12-11), with Dragon Claw's and
         Dragon Flight's, as D2R's always-hit-with-charges.
       - Inferno Sentry's param3.
       - Quickness's itemeffect.
       - Mind Blast's calc1 and calc2: read since 2026-12-10 (engine/patches/0208), as D2R's do 51 reads them (the
         conversion chance and the base duration). With 3.4's tables they give 1.14d's values: par8, the Psychic
         Hammer synergy, is empty.
   - **Monster skills (2026-12-09): 24 of 28 taken.** The tool now writes monster rows (no charclass) by the same rule.
     - Generic columns: Kick's restrict, Unsummon's stsuccessonly and Left Hand Swing's finishing.
     - Behaviour as D2R:
       - Bestow gets ZakarumHeal's heal: calc1 and calc2, which do 96 reads.
       - SerpentCharge gets calc1 (ln34), Charge's damage.
       - CorpseCycler heals ln12 percent: hit 29 reads calc1.
     - Same values written differently:
       - the monster fire walls' calc1 (do 24's wall limit, 0);
       - PrimePoisonball's, Vine Attack's, BoltSentry's and mon death sentry's calcs;
       - Catapult Charged Ball's calc4: hit 38 already treated 0 as 1.
     - Cleared params that no formula or 1.14d function reads: Fire Hit, ZakarumHeal, Wake Of Destruction Sentry,
       Imp Inferno, Baal Corpse Explode, Imp Fire Missile, sentry lightning, MephFrostNova and Trap Nova.
     - Inert: SpiderLay's srvmissilea and CorpseCycler's calc2.
   - **Monster skills held (4), for code:**
     - MonFrenzy and BloodLordFrenzy: start 67 and do 9.
     - VineCycler: D2R moves its mana from calc1, which 1.14d's do 33 reads, to calc2. (Taken with 0193.)
     - Barbs Aura: taken with Spirit of Barbs (above).
   - **D2R's start 67 and do 9 (2026-12-09, engine/patches/0177):** taken for Frenzy, MonFrenzy and BloodLordFrenzy.
     - In D2R's mode, each event frame of the swing is a hit, and a hit adds its Frenzy charge at once.
     - D2R's target filter (0x100003) isn't taken; 1.14d's 0x20003 is kept.
     - Checked in play (2026-12-09), with a Barbarian holding two hand axes (see DIFFERENCES.md):
       - two hits per swing, at frames 4 and 9;
       - a charge after a landed hit.
       - The monster Frenzies weren't seen in play.
   - **Double Swing takes start 68 (2026-12-09, engine/patches/0179).**
     - Start 68 is the start D2R also gives the Warlock's Cleave, already in the engine (0045). It applies calc3's attack
       rate to the swing.
     - 1.14d's client already sped Double Swing up through client start 27 and cltcalc1, but its server didn't.
     - 0179 adds D2R's step after the attack rate: the swing's events are timed again from frame 0
       (1.14d's D2GAME_SKILLS_RewindSkillEx), so the server's hits keep pace with the faster animation. This applies to
       Cleave too.
     - Checked in play (2026-12-09): attack rate 150 on each Double Swing.
   - **Multiple Shot (2026-12-09, engine/patches/0189):** do 8 now reads calc5, D2R's Guided Arrow synergy, as each
     arrow's damage percent. Checked in play: Guided Arrow at level 10 gives +120%.
   - **Solar Creeper's mana (2026-12-09, engine/patches/0193):** in D2R's mode the vine recycler reads calc2, as D2R's
     does. VineCycler is taken. CorpseCycler's calc2 is now its mana, which is 0 in D2R's table.
   - **Slow Missiles (2026-12-09, engine/patches/0196):** its new curse stat, skill_missile_damage_scale, now cuts the
     damage of the cursed unit's missiles, as in D2R.
   - **Impale (2026-12-09, engine/patches/0199):**
     - Its slow on the target is the row's auratargetstate. 1.14d's do 2 already applies that, and D2R's do 2 does
       the same.
     - What needed code was the attack rate D2R's start 7 gives the thrust (Param9, 30).
   - **Blood Golem (2026-12-09, engine/patches/0201): taken.** calc1 is do 56's life percent, so D2R's per-level life is
     data. calc2 and calc3 are the drain's percent and the owner's share, which D2R's event 23 evaluates; 0201 ports it,
     with its hostility test and LifeStealDivisor.
   - **Fire Golem (2026-12-09): taken.** Its mana, param5 and passive stat 4 are numbers 1.14d already reads. D2R adds
     calc2-4 and srvmissilea (monstercorpseexplode). No 1.14d function reads them for do 56. No D2R server reader was found
     either: not do 56 (0x14055C080), its pet setters (0x14055B040, 0x14055EF80, 0x14055FB50, 0x14055EC60), nor the event
     table. So they do nothing here; if a reader turns up later, it gets its own step.
   - **Throwing Mastery (2026-12-09, engine/patches/0202): taken.** Its masteries and pierce were already read on the
     thrown-weapon layer (0183). 0202 reads D2R's no-consume chance. Its replenish-on-crit (passivestat6) came with D2R's
     launch-time crits (2026-12-10, engine/patches/0207): a crit rolled as the throw leaves refills the stack.
   - **Leap Attack (2026-12-09, engine/patches/0203): taken.** D2R's start 41 and do 78. The player leaps at once, and the
     landing sends out the leapattack shock wave, which carries the skill's new damage. calc2 (par7) is read by no server
     function found. No R3 skill row is now held for code. Leap Attack's missile now comes with R5, but D2R rewrote its start 41 and do 78.
     - 12 rows remain held.
   - **R3 so far:**
     - 120 player and 24 monster rows taken.
     - 16 held for code: Multiple Shot, Slow Missiles, Impale, Blood Golem, Fire Golem, Sanctuary, Double Swing, Frenzy,
       Leap Attack, Grim Ward, Throwing Mastery, Spirit of Barbs, MonFrenzy, BloodLordFrenzy, VineCycler and Barbs
       Aura. (Frenzy and the two monster Frenzies were taken with 0177: 13 remain.)
3. **New function numbers on 1.14d skills**, each ported with its code:
   - Frenzy's server start 67 and D2R's server do 9;
   - Impale's client start 55 and its aura state;
   - the Inferno types' client start 54;
   - Holy Bolt's and Fist of the Heavens' damage 15;
   - Whirlwind's stop functions.
4. missiles.txt's 114 changed rows, the monster skills, and the descriptions (skilldesc, R6).
   - **R5, missiles.txt (2026-12-09):** 103 of 1.14d's rows differ in D2R. The tool now writes a changed row when every
     server-side column it changes is one any missile's code reads the same way (MISSILE_GENERIC: range, speed,
     damage, mastery and the like). 45 rows are written.
     - Ranges: D2R folds LevRange into a Range formula (`N + (lvl * M)`, equal to 1.14d's Range + LevRange times the
       level). The engine already compiles a Range formula (D2Common/DATATBLS/MissileTbls.cpp), and LevRange is cleared
       on those rows.
     - Client columns (the client functions and params, sounds, light) are left as 1.14d has them, as R3 does for
       skills. The client steps take them.
     - 44 rows were held for function checks. Their params, hit params or server functions change (param1 32
       times, param2 7, shitpar1/2 9, a damage function 2, a hit function 1, dparam 2).
     - **Checked (2026-12-09): 42 of the 44 taken** (MISSILE_CHECKED). 87 rows are now written.
       - Most cleared params belong to missiles no 1.14d server function reads params of: do 1 alone, and hits 8,
         18, 27 and 48.
       - The gas potions' param1: hit 2 reads the cloud's params, not the potion's.
       - The monster infernos: do 95 falls back to param2 only when calc1 is 0. Mon inferno sentry's calc1 isn't 0,
         and Horror Arctic Blast keeps its param2.
       - Same field in D2R: hits 1, 14 and 56 and do 32 / hit 25 read the same hit param or param in D2R
         (0x14045BC40, 0x14045E0B0, 0x140452CA0, 0x14045B530, 0x14045F4C0), so D2R's new values are data.
       - Magic Arrow's dparams are read by no 1.14d function. They're taken as inert, and D2R's use of them is a gap.
     - **Held (2):** holybolt and fistoftheheavensbolt. They take D2R's damage function 15 and a new hit param.
       Taken with engine/patches/0200 (2026-12-09): D2R's hit 7 and damage 15, so Holy Bolt and Fist of the Heavens
       hit demons as well as undead and pierce. All 89 of 1.14d's missile rows that D2R changes server-side are
       now written.

## R4 and the client columns: monsters, mercenaries, the world (2026-12-09, Claude)

The owner asked (2026-12-09) for every table change first, then one round of tests at the end. The tool's
`world_changes` and `client_changes` write the rest of D2R's changes to 1.14d's rows, as update patches by row. A cell
that names something the game lacks keeps 1.14d's value, and the tool lists it.

- **Monsters** (monstats: 41 rows):
  - the druid's summons' and the Spirit of Barbs' life and resistances;
  - the Blood Golem's damage;
  - the hirelings' AI params and `inventory`;
  - the sand leapers', Duriel's and the third ancient's own monster copies of Leap, Holy Freeze and Leap Attack
    (MonLeap, MonHolyFreeze, MonLeapAttack, D2R's new rows);
  - Baal's throne and tentacles not counted;
  - the minions' armour and experience.

  Name and description keys (`NameStr`, `DescStr`) are written only with D2R's string files (`--strings`), whose keys
  they are.
- **monstats2** (5), **monsounds** (25: their timings, and sounds the game has), **monumod** (3: constants for
  three mods, which 1.14d's handlers don't read), **superuniques** (2: the Dark Elder and the Cow King get their own
  monster rows, D2R's new ones).
- **The world**:
  - levels (19): Hell's unique packs, the Act 3 treasure levels emptied, the Worldstone Keep's temples at 120,
    and the Durance's quest flag 18;
  - lvlprest (4: Populate);
  - npc (6: the Act 5 vendors' quest prices);
  - states (6: curable and noclear; `skilldelay` keeps 1.14d's set and remove functions, which the skill delays
    still run on);
  - pettype (6; the hireable icon and the Shadow's name key are D2R's UI art and strings).
- **The mercenaries** (hireling.txt): D2R's whole table, 135 rows, in 1.14d's columns, in `data\global\excel`.
  - D2R's new rows are the Act 2 auras in every difficulty (Ids 30-35) and the Frenzy Barbarian (Ids 36-38).
  - Changes to existing rows: the Rogues' third arrow skill, the new prices and the stat changes.
  - `HireDesc` is 1.14d's hiredesc code: the row's own, else the one 1.14d gives that mercenary's aura or skill.
  - D2R's new columns (2026-12-09, engine/patches/0205):
    - its per-element resistances are all alike, and they become 1.14d's single `Resist` and `Resist/Lvl`;
    - the resurrect price columns equal 1.14d's fixed formula (15, 2, 50000), so they need nothing;
    - `HiringMaxLevelDifference` and `equivalentcharclass` are engine columns, which 0205 reads.
  - Their AI params (2026-12-10, engine/patches/0206): D2R's Hireable AI reads monstats `aip1` as the range type (1
    ranged, 2 melee, 3 hybrid), `aip2` as the monstats skill slot of the basic attack and `aip3` as the mode of the
    basic attack without a skill (D2R 0x1405BEAC0, 0x1405BF6E0, 0x1405BF070), where 1.14d tests the class and only
    tells `aip1` 0 from not 0. Without 0206, D2R's tables would have sent the Rogue (`aip1` 1) into melee.
    A row with neither `aip2` nor `aip3` (1.14d's table) keeps 1.14d's rules (engine/patches/0411).
    `aip4` (whether the hireling's bonus damage applies to missiles) has no reader found yet, so it is inert.
  - The first version of this writer (#439) left 1.14d's SubType, Share, Resist, Resist/Lvl, weapon types and art
    columns empty. They now come from D2R's renamed columns or from 1.14d's row for that mercenary (fixed 2026-12-09).
- **The client columns** of the skill and missile rows the server passes took: 29 skill rows and 22 missile rows.
  These are client functions, missiles, sounds, overlays, `leftskill` and the client calcs and params.
  - Client starts 55 (Impale: its Param9 as the client's attack rate, matching the server's start 7) and 54 (the
    monster infernos) come with engine/patches/0204 (2026-12-09).
  - Held: missile client do 69 and 70 (corpseexplosion, vine beast death). These are D2R's timed versions of client do
    11, drawn on its own float clock (D2R 0x1401B69E0, 0x1401B6AD0), so 1.14d's do 11 stays until the client's visuals
    are ported.
- **Skill descriptions** (skilldesc, R6): written only with D2R's string files (`--strings`), since D2R's rows name
  its string keys. Without them, 1.14d's descriptions stay.
  - Run with the owner's D2R 3.4.95032 strings (2026-12-10, Claude): 219 of 1.14d's skilldesc rows written and 124 of
    D2R's description lines copied (`zz-d2r-lines.json`). D2R's line types 74-79 are the engine's since the Warlock's
    port. With the strings, 57 monstats rows are written in place of 41: the name and description keys come along.
  - A name key from D2R's other string files (`ui.json`, `mercenaries.json`, `levels.json`, `npcs.json`,
    `objects.json`) is looked up there too, and only that key is copied, into `zz-d2r-lines.json`. This brings the
    Desert Mercenary's and the Barbarians' D2R names (2026-12-10).
  - A description line's key must come from the copied files. The scrolls' and tomes' D2R line (`scrollbooktext`,
    "Quantity: %d of 20") stays out: 1.14d's line function 56 reads an item code there, so their 1.14d lines stay.
- **itemstatcost** (2026-12-10, Claude; `stat_changes`): 21 of 1.14d's rows.
  - Taken:
    - the description order (`descpriority`: the skill and aura lines move up two, the Sunder lines sit at 159);
    - `item_attackertakesdamage`'s event: being attacked in melee, not damaged, so thorns answer a blocked or missed
      swing too;
    - 16 send-param bits for skill_pierce and the masteries.
  - Kept as 1.14d has them, decided by Claude:
    - `descfunc` and `descval`. D2R writes nearly every line as function 19, its own string printed with the value,
      with the number inside the string ("%+d to Strength"). The engine keeps 1.14d's text for a stock key whose
      arguments differ (engine/patches/0020), so function 19 would print such a line without its number. 1.14d's
      function gives the same line.
    - damageresist's function 29 and percent strings: 1.14d has no function 29, so the line would vanish.
    - damagepercent's new line: 1.14d already shows enhanced damage from the item's min and max percent.
    - the resistances' `Save Bits` and `Save Add` (9 and 200 in D2R, 8 and 50 in 1.14d): saves made before would
      load with the wrong values.
- **Left for later:**
  - gems' letters, overlays' art paths, sounds' files and objects' art (R6);
  - misc's `pSpell`, which keeps 1.14d's numbering;
  - the shrine with no name, and inventory's Big Bank, which `--legacy-ui` already sets.

## R5: item level and socket display (2026-12-10, Claude)

The tool's manifest sets `showItemLevel` and `showMaxSockets` (engine/patches/0209, docs/MODDING.md).
- **Item level:** every item's tooltip shows "Item Level: N" above the Strength requirement.
- **Sockets:** an item with no sockets yet shows "Max Sockets: N", the most its type and level allow. This is what the
  cube's socket recipes and Larzuk can give it.
- **Decided by Claude:** 1.14d already shows "Socketed (N)" on a socketed item, so "socket display" was read as this
  most-sockets line. The owner may want another reading.
- **Wording:** both lines are English text written by the engine, with no string key, until R6 gives them keys.

## R5: the gem, material and rune tabs (2026-12-10, Claude)

The art is the owner's: the classic stash tabs made for his IblisRoW mod (D2R's
`mods\IblisRoW\IblisRoW.mpq\data\global\ui`), whose layout (`layouts\bankexpansionlayout.json`) gives D2R's 91
slots (35 gems, 23 materials, 33 runes) and the cube cover. `resurrected_tables.py --row-ui` copies the art into the
mod and writes the slots as the manifest's `advancedStash` (engine/patches/0210, docs/MODDING.md "Advanced stash").
The limit is 99, D2RLoader's `set_materials_limit`.
- **The Horadric Cube on these pages** (engine/patches/0211, 2026-12-10): it works as in D2R's Reign of the Warlock.
  The tool copies D2R's legacy `miniconvert` (from `--legacy-ui`) for its Transmute button.
- **The Withdraw button:** D2R's takes items from the previous season's stash, so it is left out.

## R5: the Advanced Stats page (2026-12-10)

D2R lists on it the stats its itemstatcost.txt marks with `advdisplay` (97 of them). The tool writes the column, an
engine column, and engine/patches/0212 adds the page.
- **Where it opens:** D2R has the page in HD only, and neither its legacy files nor the owner's IblisRoW mod have art
  for it. The owner chose a button on the classic sheet (2026-12-10). It sits at the sheet's foot, and the page is the
  classic font on a dark box.
- **What it lists:** each stat the player has, as the item line its description function writes.
- **Left out:** stats kept per layer (chance to cast, auras, reanimate).
- **Since 0213** (the owner, 2026-12-10, after a look at how other mods and games show such a page: PlugY's extra
  sheet pages, Project Diablo 2's and BH's 8 key, Diablo III's details list):
  - The **8 key** opens the page (and the sheet), turns it, and closes it after its last page, when the player has
    bound nothing else to 8.
  - The page opens **beside the sheet** when the right half of the screen is free; with the inventory, a store, the
    stash or the skill tree open it covers the sheet's middle, as before.
  - Lines come under **headings**: Speed, Offense, Defense, Recovery, Find and Other, by stat (strings
    `IblisAdvStatsSpeed` and the like, else English).
  - With the **mercenary's inventory** open, the key shows the mercenary's stats.
- **Since 0445** (the owner, 2026-12-22: as Project Diablo 2 does it) the first page is a summary, and D2R's lines
  follow it on the next pages:
  - each element's resistance and cap, absorption, bonus skill damage, pierce and added attack damage, in its color;
  - defense, attack rating, weapon damage, damage taken off, crushing blow and the other chances, leech, life and mana
    a kill, magic and gold find, gold;
  - cast, attack, hit recovery and block: the bonus, the frames the action takes and the breakpoints, the one reached
    in green. They are worked out from the game's own animation data and speed code, so a mod's changes count.

## R5: the loot filter (2026-12-10)

D2R's loot filter is ported from its client: profiles of show and hide rules that decide which items the Show
Items key labels (`LootFilter.cpp`, 0x1401C1120 and 0x1401BFE30; `LootFilterParser.cpp` for the profile code).
- **The rules:**
  - A quest item is always labelled.
  - An item an enabled show rule matches is labelled; otherwise one a hide rule matches is not; otherwise it is.
  - A rule tests rarity (with the ethereal/socketed box for low, normal and superior items) and quality (only in
    the categories whose QualityFilter is set). It matches the item's category or that category's parent, or its
    item code. A rule for gold piles shows those above its value, or hides those below it.
- **The data:** `tools/resurrected_tables.py` writes the manifest's `lootFilter` from D2R's itemuicategories.txt,
  itemtypes.txt's UICategory and the items' UICatOverride (47 categories, 67 types, 33 items).
- **Profiles:** D2R's own profile codes, so a code exported from D2R, or from a filter builder for D2R, works
  unchanged. They are kept in `LootFilter.json` beside the saves and chosen in chat (`/lootfilter`, docs/MODDING.md).
- **The screen (0217; Claude, 2026-12-10):** D2R's editor (lootfilterprofilepanelhd, its rule details and item
  panel), in the classic look as the Chronicle screen. **Since 0247 (the owner's ask, 2026-12-11):** the Chronicle's
  new look: its stone and gold edge, Font24 title and Font16 headings, the profiles and rules as rows, buttons as
  boxes, LoD's check boxes, the search box as the Chronicle's. The mouse wheel scrolls the profiles and rules here, and
  the Chronicle's categories and entries.
  - **Opening it:** the L key, when the player has bound nothing to L (free in 1.14d's default keys).
  - **Profiles:** listed, with New, Delete (asked twice, for D2R's delete prompt) and Off. The profile in use is the
    one edited. **Presets (0248; the owner asked for ready-made profiles, 2026-12-11; their rules are Claude's):**
    "Iblis: Hide Junk" (shows socketed/ethereal bases and jewelry, hides inferior gear and gold under 100),
    "Iblis: Midgame" (also shows rares, sets and uniques, hides plain gear and gold under 1,000) and "Iblis: Endgame"
    (shows elite socketed/ethereal bases, magic-or-better jewelry, sets and uniques; hides other gear, potions,
    scrolls, ammunition and gold under 5,000). A player with no LootFilter.json starts with them, none selected.
  - **Rules:** each enabled or not, Show or Hide, in order, with New, Delete, Up and Down.
  - **The chosen rule's tests:** D2R's rarity boxes (with ethereal/socketed), quality boxes, the equipment
    categories by parent, the other items' categories (not D2R's "dns"), and gold piles with steps of 100 and 1000.
  - **Saving:** each edit rewrites the profile's code in D2R's names and saves LootFilter.json.
  - **Left out, as the classic screen has no text box:**
    - Names: a new profile is "Profile N", renamed with `/lootfilter rename`; a rule is "Rule N".
    - D2R's item list for single item codes: a rule's codes are kept and counted, and come with an imported profile.
    - D2R's copy-rule button and the item pictures.
- **Unclear in D2R:** the items whose type has no UICategory (elixirs, ears, herbs, body parts, the torch) are left
  in no category, so only quest and gold rules reach them and they are always labelled. D2R's category for an empty
  cell is not shown by the code read.

## R5: the Chronicle (2026-12-10)

D2R's Chronicle lists the uniques, set items and runewords an account has found. The record is ported from D2R's
code (0215), and its screen in the classic look (0216).
- **Recording:**
  - A dropped set item or unique carries "Chronicle Data": the players in the game when it dropped (at most 8) and
    the monster that dropped it (`Chronicle.cpp`; the tooltip's 0x1402C23C0 shows "Eligible for Chronicle" on an
    unidentified one).
  - When an eligible player identifies it, it is recorded (0x1404247D0), and D2R's server tells the client (its
    message 0x87; here event 0x5A type 115).
  - A runeword is recorded when made.
  - The marks are not saved, so an item identified in a later game counts for no one.
  - A player on D2R's forum suspected as much: it "has to happen in the game it was found in".
- **Left out:** D2R's `disableChronicle` rows, through the manifest (5 set items, 24 uniques).
- **Totals:** the uniques the tables enable, every set item, and the runewords the tables complete, less those left
  out (408, 135 and 99 with D2R 3.4's tables). D2R's own totals come from code not yet read (0x1403D8FC0), so they
  may differ a little.
- **The record:** `Chronicle.json` beside the saves, one for the save folder (D2R keeps one per account). D2R's
  binary record (magic 0xC0EAEDC0, version 1, then per entry its id, monster and time) is not used: an entry here
  is kept by index name, so it survives the tables' rows moving.
- **Rewards (0243; the owner asked for all three, 2026-12-11):** D2R's are HD effects, so each is made from classic
  art: the Backlight (all uniques) is the Valkyrie's glow behind the player; the Footsteps (all set items) the game's
  unused footprint missile, coloured green with the poison colour shift; the Town Portal (all runewords) the player's
  own portals in gold (Claude's choices of glow and colours, 2026-12-11; the portal's colour is one constant,
  `IBLIS_PORTAL_SHIFT` in PalShift.cpp, and red, green, blue and pink rows were tried). The screen's top left line
  turns each off or on once earned, as D2R's Rewards page lets the player choose. They are drawn by each player's own
  client for himself: another player doesn't see them (D2R shows them to the party).
- **The screen (0216; Claude, 2026-12-10):** D2R has it in HD only, so it was the classic font on a dark box, as the
  Advanced Stats page. **Since 0244 (the owner's choice, 2026-12-11, of a mock-up):** D2R's layout built from LoD's own
  art (the quest log's stone, the front end's buttons, check boxes, text box and scroll arrows, the panels' close
  button), the text in LoD's Font24, Font16 and Font8 (0245: Exocet capitals at first, which the owner found rough), each entry with its picture shrunk to the row, View Rewards as a page of its
  own. D2R's Remaining box replaces the filter text; Discovered and Newest to Oldest went with it, as D2R's current
  screen has them no longer.
  - **Opening it:** the J key, when the player has bound nothing to J. J is free in 1.14d's default keys, and D2R's
    own Chronicle key is not in its strings.
  - **The layout follows D2R's:** the three lists (Uniques, Sets, Runewords) with their completion; categories on the
    left; the category's entries on the right, a found one by name with when, by whom and from what, one not found
    as D2R's "???".
  - **Kept from D2R:** the filter (All, Discovered, Remaining, Newest to Oldest) and the quality boxes (Normal,
    Exceptional, Elite).
  - **The groups:** the Uniques list by the loot filter's item categories (Armor > Helms and so on, D2R's
    item-names strings); the Sets list by set; the Runewords list by runeworduicategories.txt. A runeword takes its
    item types' own categories (itemtypes.txt's RunewordCategory1 and 2). A type with none takes the categories of
    the types under it: D2R's data puts Voodoo Heads under Body Armor, so taking every type under a shield runeword's
    "shld" would list Ancients' Pledge there.
  - **Left out at first:** the search box, the item pictures and the rewards button (since added: 0231, 0232, 0243). The box is translucent: D2GFX_DrawBox's
    modes 4 and 5 both darken rather than cover.
- **The pickup case is not ported:** 0x1404260B0 records an identified marked item a player picks up (one another
  player identified). Here, only identifying records.

## R2: D2R's new item rows

`resurrected_tables.py` adds D2R's rows that 1.14d's runes, sets, setitems, magicprefix, magicsuffix, automagic and
cubemain lack, each checked against what the game will have (1.14d's rows and the mod's own): a row naming a
property, a skill or state, a rune, an item, an item type or a set the game lacks is left out whole and listed, as are
the rows D2R itself switched off (disabled recipes, unspawnable affixes, an incomplete runeword). The skills a new row
may name are 1.14d's and the Warlock's, whose code is ported; D2R's other new skills (Mark of the Bear, of the Wolf)
are rows without code yet.

- **Keys:** D2R names an affix's levels alike (Chaotic for a charm and for a weapon), and a patch adds rows by key, so
  the second and later get a key of their own (`Chaotic#2`) with a string naming it as D2R does. cubemain's new rows
  are D2R's rows after 1.14d's 151 (D2R keeps 1.14d's first, reworded, so they are matched by place, not description).
- **Names:** sets', set items' and affixes' keys are their English names and the runewords' are `Runeword171` and
  on, so the mod's strings name them (`strings/00-names.json`); D2R's own string files (`--strings`) win where given.

What it adds with D2R 3.4's tables:
- 12 runewords: Hustle (armour and weapon), Mosaic, Metamorphosis, Ground, Temper, Hearth, Cure, Bulwark, Coven, Vigilance, Ritual.
- 3 sets and their 13 items: Warlord's Glory, Bane's Garments, Horazon's Splendor.
- 16 prefixes, 8 suffixes and 8 automods: the Warlock's skill-tab and class affixes (Chaotic, Sullied, Fiendish,
  Devil's, of Miasma Bolt, of Lethargy, ...) and D2R's magic and fire automods (of Shadows to of Nightmares, of Ember
  to of Inferno).
- 4 cube recipes: set items upgraded from normal to exceptional and from exceptional to elite.

Mosaic stays in the mod, though D2R retired it from ladder (the owner, 2026-12-10). Mosaic came in with its code (engine/patches/0132: D2R's item_charge_noconsume, finishing moves that may keep their
charges), and Metamorphosis with engine/patches/0133 (D2R's ItemUseRestrict: its Marks land only in their own form).
The six crafted Sunder charm recipes, their PreCrafted and Crafted charms and the Crafted charms' Grand Charm (cs2)
came in with the Herald treasure (engine/patches/0147, docs/HERALDS.md): the PreCrafted charms drop from Heralds, and
the cube finishes them. uniqueitems' `enabled` now follows D2R's `disabled`, and D2R's `spawnable` is the engine's
column of that name: a unique it leaves blank (the season-2 Sunder charms, the Colossal Jewels, the Crafted charms)
comes only from a treasure class or a recipe that names it.

## Property groups (2026-12-08)

D2R names a group of properties by one code (its propertygroups.txt: up to eight entries, each a property with a
parameter range, a value range and a weight, and a pick mode: 0 every entry, 1 N entries without repeats, 2 N entries
with repeats, N rolled from the slot's min and max). `resurrected_tables.py` copies the table into the mod and makes
each group whose entries name properties the game has a properties.txt row of its own (function 25, the group's row
as val1): 34 of D2R's groups. The engine's property function 25 (engine/patches/0135-property-groups.patch, read
from the mod's propertygroups.txt by `engine/platform/Mods.cpp`) expands the group on the item when it is made,
rolling each entry's parameter and value, modelled on D2R's own expansion (0x1403D4DB0 and the mode functions it calls); a skill name
as parameter is resolved to the skill. Decided by Claude (2026-12-08): the groups stay one code in the tables, as D2R
has them, rather than being written out into their entries, so a group that rolls (Piercerib's Fire or Cold Arrow)
keeps rolling. This carries Eternity's D2R numbers (`eternity-update`), Piercerib's bow skills, Wraithstep's Warlock
skill tab and Opalvein's random magic damage.

## Maps (2.1, 2026-12-23; not D2R's)

The owner asked for a longer endgame with Diablo II's own items for loot. The engine's side is docs/MODDING.md, "Maps".

| Map | Act | Tier | Level | Boss | Nothing immune to |
|---|---|---|---|---|---|
| Restless Crypt | I | 1 | 86 | Gravewarden Morvane | magic |
| Drowned Tomb | II | 1 | 86 | Nahkaret the Blood Vizier | poison |
| Forsaken Moor | I | 1 | 86 | Gorehoof the Untamed | cold |
| Sunscorched Canyon | II | 1 | 86 | Sekhara the Dune Queen | fire |
| Desolate Steppes | IV | 1 | 86 | Varoth the Forsworn | lightning |
| Durance of Spite | III | 2 | 88 | Sankekur the Last Heretic | cold |
| River of Cinders | IV | 2 | 88 | Brazen Tyrant | physical |
| Frozen Abyss | V | 3 | 91 | Glacierheart | fire |
| Shattered Keep | V | 3 | 91 | Keeper of the Last Seal | cold |
| Throne of Ash | V | last | 95 | Izual Reborn | none named; the boss alone |

- **Keys and essences** (2.2): each map's boss can drop a Pandemonium key and an act boss's essence, one or the other.
  Key and essence in a hundred kills, alone in the game: tier 1, 10 and 20; tier 2, 17 and 28; tier 3, 25 and 25; the
  Throne of Ash, 30 and 20. Act I maps give the Key of Terror and the Twisted Essence, act II the Key of Hate and the
  Twisted, the Durance of Spite the Key of Hate and the Charged, act IV the Key of Terror and the Burning, act V the Key
  of Destruction and the Festering; the Throne any of them. A kill drops six items at most, so when everything comes the
  plain item is the one left out.
- **Endless depths** (2.2): the Throne of Ash's boss always leaves the same map, one depth on, or at half the character's
  deepest when that is more. A depth is 15% more life, 8% more damage, 2 off your resistances and 10% of a further drop;
  every fifth, to the fifteenth, gives the boss another unique mod. The first Throne (4 tier 3 maps) keeps its two sure
  uniques; from depth 1 one of the same uniques comes in about one roll in five (`Map Depths`). A Throne lost is used up. Four
  open in a game.
- Tier 3 and the Throne of Ash let no town portal open. Each boss has a treasure class of its own (`Map Boss ...`) with
  some of the game's uniques and set items likelier.
- **Cube**: a magic map and Io, or a rare map and 3 perfect gems, a new rare map; 3 maps of a tier, one of the next;
  4 of tier 3, the Throne of Ash.
- **Crafting**: a magic item, an act boss's essence and a perfect gem, a rare with one sure property; a rare, Pul and a
  perfect skull, a new rare; a set, unique or crafted item, Lem and 3 perfect skulls, a socket.
- **Corruption**: a finished item and Vex. One of four strong properties (36 to 40 in a hundred), a rare instead of it
  (25), or nothing; the cube refuses it from then on.
- The Moor, the Canyon and the Steppes are open country, laid out as the Moo Moo Farm, the Canyon of the Magi and the
  Outer Steppes are. The tiers drop as often as before: tier 1's share is split among its five maps.
- About 110 to 140 monsters in tier 1 (180 with a density roll), 100 to 280 in tier 2 and 180 in tier 3, with the rolls
  tried. Each map but the last names one element nothing there is
  immune to (the table, and the item's text), so a character of one element can clear it without a Sunder charm; tiers 1
  to 3 each have one for cold. The other immunities stay. Izual Reborn is a monster
  of the mod's own (`mapizual`), after Uber Izual with less life, damage and resistance; the Pandemonium's is untouched.
- **Balance** (2026-12-23): a bot played a copy of a level 73 cold Sorceress (677 life, Blizzard 24) in the Linux game,
  with her gear, mana, casting speed and mercenary, a death costing ten seconds. Deaths in ten minutes, at 1 player: the
  Pit 6, Ancient Tunnels 6, Worldstone Keep 9, Chaos Sanctuary 1; Restless Crypt 9, Drowned Tomb 13, Durance of Spite 15,
  River of Cinders 1. With 1,197 life and 8 more levels in her cold skills: Durance 5, River 4, Frozen Abyss 13, Shattered Keep 1,
  Throne of Ash 6. One run each, so a few deaths either way mean nothing. All this was before `noImmune` and the
  three open maps.
  With 2.2's depths, one run each and 1,197 life: she beat the first Throne with one death, and at depths 5, 10 and 20
  she lost (the boss's cold resistance could then reach 80; it stops at 75 since).
