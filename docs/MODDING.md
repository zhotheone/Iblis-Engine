# Modding design

How mods are found, ordered, combined and saved (engine milestones E1 to E6, docs/ROADMAP.md). It builds on
docs/ARCHITECTURE.md: vanilla is data in the same load order as mods (§1), the server is deterministic (§3), native
mods use a versioned C interface (§4), and a multiplayer game locks every player to the same content (§5). Recorded
2026-12-03, before E1 is built.

## Built so far

- **E1, first step (mod folders):** `-profile NAME` loads `Profiles/NAME.txt` next to the exe. It holds one mod id
  per line, in load order; `#` starts a comment. Each id is a folder `Mods/<id>/`, laid out as in the MPQs. Every
  file the game opens through Storm (`SFileOpenFileEx`, and `SFileFileExistsEx` for existence checks) is looked up
  in those folders first, the last mod first, then in the MPQs as 1.14d does. Only opens that search every archive
  are redirected; one naming a single archive reads that archive. If the profile file or a listed mod is missing, the
  client warns once and starts without mods, using the vanilla save folder. It leaves the settings, profile and
  profile saves unchanged. In **Mods**, remove missing entries or choose another profile and select **Apply**.
  Restoring the missing files and restarting also works. A dedicated server stops on missing content.
  Invalid ids and duplicate entries still stop startup. `-modlog` writes `ModLog.txt` next to the exe: the mods in load order, then each file served from a
  mod, once, with the folder it came from (engine/platform/Mods.cpp; the Storm hook is in engine/patches/0001-mod-hooks.patch).
- **E1, second step (saves per profile):** with `-profile NAME`, characters are listed from, created in and saved
  to `Profiles\NAME\` inside 1.14d's save folder (`FOG_GetSavePath`, engine/patches/0001-mod-hooks.patch), created when first
  used. The registry keeps the base folder, so vanilla is unchanged.
- **E1, third step (packed mods):** a mod can also be `Mods/<id>.mpq` or `Mods/<id>.zip`, with the folder's layout
  inside (one of the three per id; two is an error naming the mod).
  - **An `.mpq` mod** is opened by Storm at the lowest priority on first use. A search across every archive still
    finds the game's files first, and the mod lookup asks the mod's archive directly, at its place in the load order.
  - **A `.zip` mod**'s directory is read at start-up; Zip64 and encrypted entries aren't read. Each file it serves is
    unpacked once, stored or deflated with Storm's zlib, into `%LOCALAPPDATA%\IblisEngine\ModCache\<id>-<size>-<time>\`
    and served from there as a loose file. A changed zip gets a new cache folder.
  - `-modlog` names the packed file, and for a zip the cache file too.
- **E2, first step (manifests and the load order):** each mod's `manifest.json` (in a folder, or inside the `.mpq`
  or `.zip`) is read and checked at start-up. The profile's mods are then put in an order that keeps every
  `requires`, `optional`, `loadAfter` and `loadBefore` rule, taking the profile's order where the rules leave a
  choice (a stable topological sort).
  - These stop the game with a message naming the mods: a missing or wrong-version requirement, two incompatible
    mods, a cycle, invalid JSON, an id that doesn't match the mod's name, a bad version or range, an engine
    interface the mod doesn't support.
  - `-modreport` writes `ModReport.txt` next to the exe: the load order with each mod's version, name and kind,
    the number of files each mod has, and every file in more than one mod with the winner. An `.mpq` mod's files
    are listed from its `(listfile)`.
  - A mod's `manifest.json` is never served as a game file.
- **E2, second step (characters record their mods):** saving a character under a profile writes `<name>.mods`
  beside its `.d2s` (`PLRSAVE_SaveToLocalFile`, engine/patches/0001-mod-hooks.patch): one `id version` line per mod in load order,
  `-` for a classic mod's version. Saving without a profile removes it. Loading a character
  (`D2GAME_SAVE_ReadFile`) whose record differs from the mods loaded now shows what's no longer loaded, newly loaded,
  in another load order (0416) or another version, and with a shared stash that the character will use this load
  order's. OK plays on; Cancel returns to the main menu without loading it. A character with no record loads without
  a word.
- **E3 (patch tables):** as described under "Tables" below (engine/platform/Mods.cpp, and DataTbls.cpp in
  engine/patches/0001-mod-hooks.patch).
  - `-modlog` writes each merged table to `ModMerged\<table>.txt` next to the exe, and names the mods and stages
    that patched it.
  - `-modreport` adds each patched table's fields that two mods set differently, with the winner, as the tables
    load at the first game.
  - These stop the game with a message naming the mod, its patch and the line: a key or column the table lacks, a
    key that more than one row has, a row number out of range, removing a row that isn't there.
- **Classes, first step (a class a mod adds is playable):** as described under "Classes" below (engine/platform/Mods.cpp,
  engine/patches/0002 and 0003). `tests/mods/test-class/` is a mod with one empty class, used to check it.
- **Strings:** as described under "Strings" below (engine/platform/Mods.cpp, engine/patches/0004).
- **E6, first step (the multiplayer lock):** with a profile, a client puts its lock in the join packet (0x68):
  1.14d's version (0xE) when it has no gameplay mods, another version when it has, and a token from the lock in
  `nKey2`, a constant 1.14d's server never reads. The host checks it where 1.14d checks the version
  (`CCMD_CanClientJoinGame`): a client whose gameplay mods differ is refused with its own message ("This game's
  gameplay mods differ from yours", with its lock), and 1.14d's clients get 1.14d's "different version" unless the
  host has no gameplay mods (engine/platform/Mods.cpp, engine/patches/0094-mod-lock.patch). `-modreport` lists the
  lock (each gameplay mod's id, version and content hash, and the token) and the mods exempt from it; `-modlog`
  logs every join with both locks and the answer. Without a profile the packet and the answers are 1.14d's.
  Checked in two games over TCP/IP: docs/DIFFERENCES.md, "Multiplayer lock". A single-player game's host is the
  client's own process, with the same mods, so its client sends a fixed token instead (`IBLIS_ModLockSameProcess`,
  engine/patches/0415): making the lock reads and hashes every file of every gameplay mod, which with big mods was most
  of entering a game. Only a host that is itself in a single-player game takes that token; any other refuses it.
- **The Mods screen** (2026-12-08): a Mods button on the main menu opens a screen to pick a profile, add mods to it,
  remove them and put them in order, with each mod's icon and details; Apply saves the profile and restarts the
  game with it. See "The Mods screen" below (engine/platform/Mods.cpp, engine/patches/0120-mod-menu.patch).
- Not yet: pins; deleting a character in the game leaves its `.mods` behind; naming each differing mod in the
  refusal (it needs the host's list: Crossroads' game list carries it, M6).

## What other games taught

| System | How it works | What we take | What we avoid |
|---|---|---|---|
| Morrowind / OpenMW | Data folders stacked in a load order; the engine reads them as one virtual tree, nothing copied into the install. Lua scripting | The virtual filesystem (E1), built into the engine | Nothing: it's the model |
| Skyrim / Fallout (Bethesda plugins) | A plugin changes records (one weapon, one NPC), not whole files; the later plugin in the load order wins each record | Changes by record (E3), with the base game as one more entry in the load order | Whole-record overrides. Two mods editing different fields of one record lose the earlier mod's edits, which the community fixes with Bashed Patch, xEdit and Synthesis. We merge by field |
| Mod Organizer 2 / Vortex | Tools on top of Bethesda games: a virtual folder per profile, which mod each file comes from, switching mod lists | Profiles, a per-file view of who wins, a clean game folder: in the engine (E2), not a separate tool | Hooking the game or hard-linking files into it |
| LOOT | Sorts the load order from rules (this mod after that one) | Order worked out from the manifests | A separate masterlist the mods don't carry themselves |
| Factorio | A manifest with dependencies and versions; data changes in three stages (data, updates, final fixes); multiplayer checks that the mod sets match | Dependencies and versions, load stages, the multiplayer check (E6) | Nothing: it's the closest model |
| Stardew Valley (SMAPI, Content Patcher) | Data edits as declarative patches; code mods separately | The tiers: data patches, Lua, native code | Nothing |
| D2R `-mod` | A folder with `modinfo.json`; characters saved separately per mod | Saves kept per profile | One mod at a time, whole tables replaced |
| Classic D2 (`-direct -txt`, PlugY, D2SE) | Loose `.txt` tables and art over the MPQs; mod managers swap whole installs | Classic mods still load, as whole-file mods | Exe patching (docs/ARCHITECTURE.md §6) |

## Mods and profiles

- **A mod** is a folder under `Mods/` next to the exe, named by its id (`Mods/iblis-unearthed/`). It holds
  `manifest.json` and files laid out as in the MPQs (`data/global/excel/…`, `data/global/ui/…`). For download it can
  be one `Mods/<id>.zip` or `Mods/<id>.mpq` with the same layout inside; it is read the same way.
- **The base game is the first entry** of every load order: the player's own MPQs, as 1.14d reads them.
- **A profile** is an ordered list of enabled mods plus its own save folder. Profiles are files under `Profiles/`;
  `-profile NAME` (on the command line, or in IblisEngine.ini: docs/ENGINE_SETTINGS.md) picks one. No profile is
  vanilla: no mods, and saves where 1.14d keeps them.

## The manifest

```json
{
  "id": "iblis-unearthed",
  "name": "Iblis: Unearthed",
  "version": "0.3.0",
  "engine": ">=0.1 <0.2",
  "requires": [ { "id": "iblis-resurrected", "version": ">=1.0" } ],
  "optional": [ "some-loot-filter" ],
  "loadAfter": [ "some-loot-filter" ],
  "loadBefore": [],
  "incompatible": [ "other-overhaul" ],
  "kind": "gameplay"
}
```

- `id` (required) is the name of the mod's folder or file in `Mods/`; `version` (required) is dotted numbers
  (`1.2.3`); `name` is for people.
- `engine` is the mod interface versions it works with (docs/ARCHITECTURE.md §4): a mismatch stops loading with a
  message naming the mod, never a silent break. The interface is 0.1.0 now.
- A version range is comparisons separated by spaces, all of which must hold: `>=1.0 <2.0`, `=1.2.3`, or `1.2`
  (the same as `=1.2`). A `requires` entry is a mod id, or `{ "id": ..., "version": range }`. A versioned
  requirement needs the other mod to have a manifest.
- `optional` mods load before this one when the profile has them; nothing happens when it doesn't.
- A mod with no `manifest.json` is a classic mod: no rules, and nothing can require a version of it.
- `kind` is `gameplay` (the default), `visual` (art, sound, UI only: no effect on the simulation) or `server`
  (server-side only). It decides what the multiplayer lock checks (below).
- `events` lists the D2R events the mod turns on (see "Events" below): so far `"pandemonium"`.
- `sharedStashPages` (0 to 16) gives the stash D2R's Personal and Shared tabs, with that many shared pages (see
  "Shared stash" under "Saves per profile"). The most any mod in the profile asks for wins.
- `stashPageTabs` (true or false) draws the stash in the mods' frame with a tab for each page (see "Framed stash" under
  "Saves per profile"; engine/patches/0661-better-diablo.patch, `Mods/better-diablo` has it).
- `stashCompendium` gives the framed stash side tabs with a slot for every unique and set item (see "Stash
  compendium" under "Saves per profile"; engine/patches/0661-better-diablo.patch, `Mods/better-diablo` has it).
- `advancedStash` gives the stash D2R's Gems, Materials and Runes tabs after its Shared one (see "Advanced stash"
  under "Saves per profile"; it needs `sharedStashPages`). It holds `slots`: per slot `[code, tab, x, y, width,
  height]`, where tab 0 is gems, 1 materials and 2 runes, and the square is on the stash panel. It also holds `limit`
  (the most a slot keeps, 99 if not given) and `cube` (`[x, y]`, where the cube cover goes). With `stashPageTabs`,
  `tabs` (1 to 8 names) replaces those three tabs with the mod's own. The first mod in the profile that has it wins.
- `charmInventory` (true or false) gives charms an inventory tab of their own (see "Charm inventory" under "Saves per
  profile").
- `advancedStats` (true or false) adds a stats panel beside the character sheet (see "Stats panel" under "Saves per
  profile").
- `statistics` (true or false) counts playtime, runs and kills by character, on a page of their own (see "Statistics" under
  "Saves per profile").
- `affixRanges` (true or false) shows what each affix can roll in an item's popup (see "Affix ranges" under "Saves per
  profile").
- `hudInfo` (true or false) turns the HUD Info option on by default: life and mana above the orbs, experience above its
  bar and the belt's filled rows above its slots (docs/DIFFERENCES.md).
- `lastDifficulty` (true or false) starts a character in the difficulty its save was last played in, without asking; with
  Shift held on the character screen the game asks, as 1.14d does (0673). On touch it always asks.
- `rememberToggles` (true or false) starts each game with the automap and the Show Items toggle as the player last left them
  (0677). The launch flag `-remembertoggles` does the same with any profile or none.
- `cowPortalAfterKing` (true or false) opens the cow portal for a character that has killed the Cow King, once a game as
  ever (0675; `Mods/better-diablo` has it, and the next two). 1.14d's cube recipe also refuses his leg in that difficulty:
  clear its `op` (28).
- `manaBurnFix` (true or false) has the Mana Burn modifier drain in a melee hit what it drains with a missile (0681;
  `Mods/better-diablo` has it): 66 to 100% of monlvl.txt's damage for the monster's level with a unique monster, 33 to 50%
  with its minions in Nightmare and Hell. 1.14d multiplies it by 256 once too often in melee, which empties any mana.
- `combatRebalance` (true or false) has Project Diablo 2's rules for weapon attacks (0678; `Mods/better-diablo` has it). A
  player's or a mercenary's hit with a melee weapon (no wand) also hits every monster within 4 sub-tiles of its target, 5 with
  an exceptional or elite weapon: the same roll of damage against each one's own resistances, half the leech, its own rolls of
  crushing blow and open wounds, no stun, freeze, knockback or other effect of a hit. Their melee attacks reach 1 sub-tile
  farther at a moving target, their missiles leech half, and a running player defends and blocks as a standing one. The
  skills.txt column `splashradius` adds sub-tiles to a skill's splash, again for each next blow of one with Zeal's functions.
  The missiles.txt column `piercefade` (with or without the key) is the percent of its damage a missile loses with each
  enemy it goes through, down to a fifth; for missiles with `pSrvDoFunc` 1.
- `baalWaveDelay` (0 to 100) is the percent of 1.14d's pauses between the waves in the Throne of Destruction.
- `bulkPoints` (true or false): a click on a stat's or a skill's button spends 5 points with Ctrl, 20 with Shift and all of
  them with both. A skill takes as many as its maximum and the character's level allow. Without it Shift spends all the
  stat points, as in 1.14d.
- `itemFilter` (a path in the mod, `"filters/BetterDiablo.filter"`) gives the mod an item filter (0672): a file in Project
  Diablo 2's filter language that hides and renames the labels of what lies on the ground, renames items and adds notes in
  their popups, and marks drops on the automap, with a sound and a line of chat. See "Item filter".
- `mercenaryGear` (true or false) lets mercenaries wear gloves, boots and a belt (see "Mercenary gear" under "Saves per
  profile").
- `damageNumbers` (true or false) turns the Damage Numbers option on by default (Esc, Options, Gameplay Options; 0680): the
  life monsters lose shown as numbers that rise over them, in single player (engine/patches/0655-damage-numbers.patch;
  `Mods/better-diablo` and `Mods/damage-numbers` have it). White is physical, red fire, blue cold, yellow
  lightning, orange magic and green poison: the colour is the hit's largest part. Poison and burning add up in one number
  for a second. Damage to the player, his pets and his mercenary isn't shown.
- `showLevelInfo` (true or false) enables item levels in tooltips and adds the area level and loaded mod count
  under the automap version. Chronicle enables it. The launch flag `-levelinfo` works with any profile or none.
  The area level comes from the current difficulty and Classic or Expansion column of levels.txt. Terror Zone
  bonuses to individual monsters are separate. The count includes only mods loaded in this process.
- `showItemLevel`, `showMaxSockets` and `showItemTier` (true or false) add lines to item tooltips (engine/patches/0209, 0683):
  - `showItemLevel`: "Item Level: N" on every item;
  - `showMaxSockets`: "Max Sockets: N" on an item with no sockets yet whose type and level allow some;
  - `showItemTier`: "Base: Normal", "Base: Exceptional" or "Base: Elite" on weapons and armor, but for quest items and
    throwing potions.

  Each is on when any mod in the profile turns it on.
- `reliableTeleport` (true or false) makes a player's Teleport (skills.txt `srvdofunc` 27) land as near as it can to the
  cursor where 1.14d's cast fails: aimed more than 50 sub-tiles away, off the loaded map, or past a wall in a level whose
  `Teleport` is 2 (Duriel's Lair). A level whose `Teleport` is 0 still forbids it
  (engine/patches/0684-reliable-teleport.patch).
- `itemCounts` lists item codes (`["tbk", "ibk"]`) whose quantity is drawn at the bottom left of their picture, in the
  inventory, stash and cube (engine/patches/0661-better-diablo.patch). The lists of every mod in the profile are joined.
- `itemHotkeys` lists clicks with Ctrl or Shift on an item, each `[keys, action]`: `["ctrl+shift+right", "cubeStack"]`
  (engine/patches/0661; `Mods/better-diablo` has it). The keys are `ctrl`, `shift` or both, then `left` or `right`. The
  first mod in the profile that has the list gives all of it. The actions:
  - `transfer` moves the item: from the inventory to the open stash or cube, from there to the inventory;
  - `transferStack` moves its stack, and joins stacks already there. The gems, runes, potions or scrolls of its kind on
    the same page count as its stack;
  - `transferOne` moves one of a stack. A tome always moves whole;
  - `cubeOne` and `cubeStack` do the same into the cube, open or not, if it is in the inventory (or in the stash while
    that is open);
  - `identify` uses a Tome of Identify in the inventory, else a scroll there or in the belt;
  - `drop` drops it on the ground, also from the belt, from the character and from his mercenary.

  The same keys can have several actions: the first that fits the item where it is now runs, so `shift+left` can identify
  an unidentified item and move an identified one. If none fits, the click does what it does without the mod. With a
  trader or a trade open they are all off. An item's popup lists the clicks that work on it. Their words can be changed
  in the mod's strings: `ItemHotkeyCtrl`, `ItemHotkeyShift`, `ItemHotkeyLeft`, `ItemHotkeyRight`, `ItemHotkeyIdentify`,
  `ItemHotkeyDrop`, `ItemHotkeyTransfer`, `ItemHotkeyTransferOne`, `ItemHotkeyTransferStack`, `ItemHotkeyToInventory`,
  `ItemHotkeyToStash`, `ItemHotkeyToCube` and `ItemHotkeyToCompendium`.
- A cube wider than 3 columns needs only inventory.txt's `Transmogrify Box Page 1` and `Transmogrify Box2` rows (`gridX`,
  `gridLeft`, `gridRight`): the engine draws the extra columns from the cube panel's own picture (0661). Its rows stay 4.
- `identifiedTypes` lists itemtypes.txt codes (at most 4 letters each) whose items are made identified whatever
  their quality (engine/patches/0356). The Darkening lists its books (`dbok`): they are magic only to carry their spell
  as a suffix, and Diablo I always shows a book's spell. The lists of every mod in the profile are joined, up to 16
  codes; the codes are read when the game makes its first item.
- `terrorZones` (true or false) turns D2R's Terror Zones on, as `-terrorzones` does, when a mod in the profile says
  true. The Resurrected mod says it, because D2R's Terror Zones work offline (the owner's ruling). `-noterrorzones`
  turns them off either way.
- `author`, `description` and `icon` are for the Mods screen (below). `description` is plain text; `\n` starts a new
  paragraph. `icon` is a file inside the mod: a `.png` (any colour type, not interlaced, at most 1024x1024; scaled
  down to fit 96x96) or a one-frame `.dc6` (at most 96x96, drawn as it is). Make it square, 96x96 or 64x64, on a
  see-through background. A PNG's colours are matched to the front end's palette, so keep it to strong, simple
  shapes; a pixel less than half opaque is see-through. An `icon` that isn't a `.png` or `.dc6` inside the mod
  stops loading like any manifest mistake; one that can't be read is named on the Mods screen, and the mod loads.

### The Mods screen

The main menu has a **Mods** button under Other Multiplayer when a `Mods` folder sits next to the exe (or the game
runs with a profile); `-nomodmenu` hides it. Decided 2026-12-08 (the owner): a mod loader screen, with an icon each
mod can bring, shown next to its details.

- **Left:** the profile shown (it starts on the one the game runs with; "No mods" is vanilla), **Next profile**
  (cycles through `Profiles\*.txt`, then "No mods") and **New profile** (an empty `Profile1`, `Profile2`, ...).
  Under them, every mod in `Mods\`: the profile's mods first, numbered in its order (white), then the others by
  name (grey). A mod with a problem is red: its manifest doesn't read, it's in `Mods\` twice, or the profile names
  it and it isn't there. A mod that requires one that isn't installed, doesn't read, or is at a version its range
  doesn't take is orange, with "(needs a mod)" after its name. **Add** / **Remove** puts the chosen mod at the end of
  the profile or takes it out (double click does the same); **Up** and **Down** move it in the order. Add also puts
  the mod's installed requirements that fit, and theirs, into the profile before it, and says which it added. Adding a
  mod while "No mods" is shown makes a new profile for it.
- **Right:** the chosen mod's icon (its manifest's `icon`), name, version, author, kind and place in the load order;
  then its problem in red; each requirement on its own line with its state: in this profile (green), installed but not
  in this profile (gold), or not installed, at a version that doesn't fit, or broken (red, naming the installed
  version); the mods it can't load with; its `description` (scrolling) and its folder. At the bottom, whether
  the profile loads: the screen checks the order as loading does (requirements and their versions, incompatible
  mods, cycles), and says what stops it.
- **Characters** copies a local character into the profile shown after **To** (0642). Use **Next profile**
  to choose a destination, including **No mods**. Select a character by name and source folder and press **Copy**.
  The list scans the save folders, so a deleted profile text file does not hide its characters. Apply any new
  profile or mod changes before copying. **Copy** writes immediately and keeps the original. **Apply** switches
  to the destination. **Back to mods** returns to the mod list.
  - The importer checks the save header, name, size and checksum, rejects conflicting destination names, and
    copies the character's key bindings, maps, mod record and per-mod state before publishing the save.
    Shared stash and Chronicle files stay in their own profiles.
  - Custom classes need matching class providers in order. Copying preserves the source data and mod record.
    The normal compatibility warning still applies on load. Different mod tables or profile row numbers can
    change items or skills. The importer does not remap those IDs. Saving the copy records its new mod set.
- **Apply** (Enter) refuses a profile that wouldn't load, naming why. Otherwise it writes `Profiles\<name>.txt`
  (one id a line, with two comment lines at the top; a hand-written profile's comments aren't kept), sets
  `-profile <name>` in IblisEngine.ini (taking out any other `-profile`, keeping every other flag and comment; for
  "No mods" the `-profile` is only taken out) and, when that isn't what the game started with, starts the game again
  with the same command line and the new `-profile`, and closes this one. **Cancel** (Esc) discards menu edits. Characters already copied remain in the destination.
- The screen reads manifests with the loader's own code, so it agrees with what loading would say. An `.mpq` mod's
  archive is opened only to read its manifest and icon, then closed; a `.zip` mod's manifest and icon are unpacked
  into its cache folder as when it loads.
- Checked: tests/mods/test-menu (a 128x128 RGBA PNG icon) and, beside it in a test game folder, a classic mod, a
  mod whose manifest isn't valid JSON, a mod with a DC6 icon, a `.zip` mod with a palette PNG icon and a missing requirement, and a profile
  naming a mod that isn't installed (docs/DIFFERENCES.md, "Mods screen").

### Events

D2R's offline games have two events that 1.14d's own game left to Battle.net's servers. A mod turns them on, as D2R's
tables and a manifest entry do; without such a mod they stay as 1.14d has them (engine/patches/0105-uber-events.patch).

- **Diablo's clone**, by the `diablocloneweight` column (D2R's tables give The Stone of Jordan 1). Selling a vendor
  an item whose base item or unique has a weight above 0 tells everyone in the game (D2R's "An item has been sacrificed
  to the Lord of Terror.", the string `DiabloCloneItemSold`), and in a Hell game whose clone hasn't come yet, "Diablo Walks the Earth":
  the next superunique that spawns, anywhere, is Diablo's clone in its place (monstats.txt's diabloclone, whose
  treasure class drops Annihilus). One clone a game, as D2R's offline games have it.
- **Pandemonium** (`"events": ["pandemonium"]`): the cube's Pandemonium Portal recipe (the three keys) opens a red
  portal in Harrogath in Hell to one of the three Pandemonium levels the game hasn't opened yet, picked by a roll as
  D2R picks it; the Pandemonium Finale Portal recipe (the three organs) opens the one to Uber Tristram, once a game.
  Elsewhere, in another difficulty, or once all are open, the transmute fails as 1.14d's does. The keys' and organs'
  drops, the uber bosses and Uber Tristram's torch were 1.14d's already.

### Forms

1.14d's shape-shift skills (skills.txt `srvdofunc` 116, the Druid's Werewolf and Werebear) take any class into the
form their `aurastate` names: the state (`transform` 1, `restrict` 1, `gfxtype` 1) draws the player as the monster
`gfxclass` names, with 1.14d's stand-ins for the modes that monster lacks (run as walk, cast and a second attack as
the first, block as get-hit), and the skills.txt `restrict` and `state` columns say which skills work in it. A mod
can let the weapons in hand pick the form instead (`"forms"` in the manifest; engine/patches/0162-weapon-forms.patch):

```json
"forms": [ { "skill": "Ancestral Form", "states": [
    { "state": "madawc", "itemTypes": ["thro", "tpot"] },
    { "state": "korlic", "twoHanded": true },
    { "state": "talic" } ] } ]
```

- **`skill`** is a skills.txt name (1.14d's own are spelt `Wearwolf` and `Wearbear`) whose `srvdofunc` is 116.
- **`states`** are up to 8 rules, in order: the first the hands match is the form. `state` is a states.txt name;
  `itemTypes` (up to 8 itemtypes.txt codes, a type under one matching too) matches an item of one in either hand;
  `twoHanded` matches a two-handed weapon in either hand (weapons.txt `2handed`, so a Barbarian's swords count); a
  rule with neither always matches. With no rule matching, the skill's own `aurastate` is the form.
- **The cast** puts on the picked state, with the skill's bonuses and length as 1.14d's do; casting again while in it
  ends it, as 1.14d's does for every state in that state's `group`, so give the form's states one group.
- **Changing weapons in form** (equipping, taking off, swapping weapon sets) changes the form at once to the one the
  hands now pick, keeping its stat list: the bonuses and the time left stay, and the new state goes on before the old
  comes off, so the player is never out of shape between them (`IBLIS_FormsUpdatePlayer`, each game frame).
- **A form's own missile** (`"missile"` in a rule, a missiles.txt name; engine/patches/0166-form-missile.patch): while
  its state is on, a throw (Throw's and Double Throw's do functions, 3 and 74, on the server; ThrowWeapon and
  FireWeaponMissile, client do functions 2 and 42) makes that missile in place of the thrown weapon's, the weapon still
  giving the damage. Iblis: Scions' Madawc throws `ancient throwing axe`, his own, whatever the Berserker holds.
- **A name the tables lack** leaves out that form, rule, item type or missile; `-modlog` says which.
- Without a mod's `"forms"` nothing is checked and the skills play as 1.14d's.

### A pet for a while

A skills.txt row with server do function 173 (engine/patches/0190-timed-pets.patch; Iblis: Scions' echoes of the
Ancients) calls a pet as Valkyrie's (do 16) does: the row's `summon`, `pettype` and `petmax`, its base and passive
stats. When its `auralencalc` gives a number of frames, the pet is killed that many frames after it was called, by
its owner's pet list as an unsummon would (or simply killed if he has left). Without a row naming do 173 nothing
changes.

- **Repeating its owner** (engine/patches/0194-echo-repeat.patch): when the owner casts a skill himself (not an
  item's) whose `anim` is the player mode in the summoning skill's `Param5` or `Param6` (0 for none: 7 A1, 8 A2,
  11 TH, 13 S1, 18 SQ…), each of his do-173 pets called by that skill uses its monstats `Skill1` in `Sk1mode`, or with
  no Skill1 its first attack (A1, a missile if `MissA1` names one), at his target, unit or point, unless it is already
  in an attack or skill mode. Iblis: Scions' Madawc throws when he throws, Talic sweeps when he swings, Korlic leaps
  when he leaps.
- **Its owner's echo stats** (engine/patches/0300-echo-bonuses.patch): when a mod's itemstatcost.txt has rows named
  `item_echo_damage`, `item_echo_lowlife` and `item_echo_kinship`, every 5 frames each living do-173 pet's damage
  percent is its owner's `item_echo_damage`, plus his `item_echo_lowlife` times the part of his life he is missing (the
  whole value at none left), plus his `item_echo_kinship` while he wears the state the summoning skill's
  `auratargetstate` names. Not its `aurastate`: 1.14d's summon code (D2GAME_SetSummonPassiveStats) puts that state
  on the pet itself. Only what this adds is changed. Iblis: Scions' Ancestral Blood and Kinship (the Ancient's own
  Ancestral Form).
- **Raising its own** (engine/patches/0635-pet-raises.patch): the summoning row's `petraises` names another skills.txt row. While the pet stands or walks with an enemy
  of its owner's within 20 sub-tiles, every `calc3` frames (25 at least) it calls that row's `summon` beside itself, up to the row's `petmax`, and plays the row's
  `monanim`. They are its owner's pets, of the row's `pettype`, with the row's own base and passive stats at the summoning skill's level, and go when the time of the
  one that raised them is up. Never in town. The owner needn't have the row's skill. Iblis: The Darkening's Mad King.
- **Taking his hits** (engine/patches/0300-echo-bonuses.patch): event function 49 (`auraeventfunc1` 49 with
  `auraevent1` `absorbdamage`, on a skill with server do 23 as Energy Shield) moves the skill's `calc1` percent (at
  most 100) of each damage type the owner takes, while its `aurastate` is on him, to his living do-173 pets, split
  evenly and taken from their life; a pet brought to none dies as if its time ran out. With no pet out nothing is
  moved. Iblis: Scions' Ancestral Ward.
- **Catching up** (engine/patches/0305-echo-catchup.patch): every 8 frames, a living do-173 pet farther from its owner
  than the summoning skill's `Param7` (sub-tiles; 0 for never) and not attacking uses its monstats `Skill2` (in
  `Sk2mode`) at his spot. Iblis: Scions' echoes, whose Skill2 is the monsters' Jump (the Sand Leapers'): they leap after
  him when he outruns them.

### A skill that casts others

A skills.txt row with server do function 174 (engine/patches/0195-cast-several.patch; Iblis: Scions' Call the
Ancients) runs, for the caster, the server do function of each skill its `sumskill1`-`sumskill5` name, at the level
its `sumsk1calc`-`sumsk5calc` gives, or its own level where a calc gives none above 0. Without a row naming do 174
nothing changes.

### Swords that fly from the inventory

A skills.txt row with server do function 179 (engine/patches/0459-flying-swords.patch; Iblis: Scions' Flying Scimitar) calls
its `summon` as do 173 does (`pettype`, `petmax`, the base and passive stats; `calc1` its life percent, `calc2` its level),
and equips it with a copy of a sword of the caster's: the first in his inventory, not the cube or the stash, that he could
wield himself, identified, not worn out and not flying already.

- **The sword stays in the inventory.** The copy is the pet's and goes with it, so nothing can lose the sword or make two
  of it. What is in its sockets, and its runeword, count only with
  the stat `item_runebound` (below).
- **It comes home** (the pet is unsummoned) when the sword is taken up, equipped, dropped or stored, or is worn out: each
  second hit of the pet's takes one of the sword's durability, and at none the sword is broken until it is repaired. A sword
  with no durability never wears. With `petmax` out already, a cast brings home the one that has flown longest and sends
  the next sword; with no sword left to send, it does nothing.
- **Its damage** is the copy's. A `passivestat` `damagepercent` scales the physical part as always, and the sword's
  elemental, magic and poison damage by the same percent.
- **Its chance to cast** goes off as on a player's weapon, at most once a second for each sword.

The `summon` needs monstats.txt's `inventory`, for the copy.

### Flying swords round him, and home through his enemies

For the swords of do 179 above (engine/patches/0460-steered-swords.patch; Iblis: Scions' Parry Ring and Return Cut):

- **Round him.** While their owner has a mod's itemstatcost.txt stat `item_parry_missile`, his flying swords circle him, a
  turn a second and 4 sub-tiles off, and strike no one. The stat itself, and `item_parry_melee`, are the chance that a
  missile or a melee blow is knocked aside, rolled before block and dodge, whatever he does or holds; like an Evade it
  doesn't interrupt him. An overlay.txt row of the stat's name plays on him. Both work with no sword out.
- **Home to him.** Server do function 180: each sword he has flying comes back to him, a sub-tile and a half a frame, and cuts
  every enemy within 2 sub-tiles of its way once, never missing, at `calc1` percent over the damage it flies with; then it
  fights on. With none flying, the row's own `summon` is called as do 179 calls it, where he points, for one cut, and then goes.

A sword steered like this stands in no one's way.

### Sockets and runewords on a flying sword, and lightning between them

For the swords of do 179 above (engine/patches/0461-runebound-spark.patch; Iblis: Scions' Runebound Blades and Spark Chain):

- **Sockets and runewords.** Without the itemstatcost.txt stat `item_runebound` on their owner, a sword flies without the bonuses of
  its runeword and of what is in its sockets. With it, each of those bonuses counts at that percent (100 at most) and is never
  scaled to nothing, but an aura or a charged skill never counts. It is read as the sword is sent. The sword in the inventory
  is not changed. A sword with more in its sockets than its kind can hold flies without them.
- **Lightning between them.** Server do function 181, as the `srvactivefunc` of a skill whose do function gives its caster an
  `aurastate` (do 124): every `Param4` frames (25 without one) an arc from each flying sword to each other one, no longer than
  40 sub-tiles; with one sword out, between it and him; with none, from him to the nearest enemy within `aurarangecalc`. An
  arc does the skill's elemental damage to each enemy within about 2 sub-tiles of it, 48 at most, and never misses. `srvmissilea` is its picture.
- **The picture.** Missile client do function 80, for a missile of no picture that is sent from one place to another: at
  once it lays `CltSubMissile1` all the way between them, one every `CltParam1` pixels of screen (16 without one), and
  `CltSubMissile2` at each end. Up and down the screen, where the pieces overlap, they lie further apart.

### Every flying sword at one enemy, and one that bursts

For the swords of do 179 above (engine/patches/0462-converge-shatter.patch; Iblis: Scions' Converge and Shattering Edge):

- **All at once.** Server do function 182: each sword the caster has flying is at one enemy in the same frame, 10 frames on,
  strikes it once, never missing, at `calc1` percent over the damage it flies with, and is back where it was in 10 more. The
  enemy is the one he points at, or the nearest within 6 sub-tiles of the place. With none flying, the row's own `summon` is called as do
  179 calls it, for one blow from where he stands, and then goes.
- **A worn-out sword bursts.** With the itemstatcost.txt stat `item_blade_burst` on its owner, a flying sword that wears its sword out
  first does that percent of the sword's greatest damage, physical, to each enemy within the `aurarangecalc` of
  the skill whose `passivestat1` the stat is (64 at most), never missing. That skill's `srvmissilea` is the picture. The
  sword is broken as before, not lost.
- **A burst's picture.** A missile the server sends starts at any of its frames on the client. One of client do 80 (above) sent nowhere
  lays one `CltSubMissile1` and one `CltSubMissile2` where it is, each from its first frame.

### Flying swords that fall and burst, and all of them for a while

For the swords of do 179 above (engine/patches/0463-volley-arsenal.patch; Iblis: Scions' Shattering Volley and Tempest Arsenal):

- **They fall.** Server do function 183: each sword the caster has flying (32 at most) goes up and drops on the place he points to, one after
  another, round its middle (one alone on it), and bursts there as a worn-out sword does (above): `calc1` percent of the
  sword's damage as it is rolled, within `aurarangecalc`, with `srvmissilea` as the picture. Then it fights on. It isn't worn by it. With
  none flying, the row's own `summon` is called as do 179 calls it, for one drop.
- **All of them.** Server do function 184, as the `srvactivefunc` of a skill whose do function gives its caster an `aurastate` (do 124): every
  `Param4` frames one more sword flies as do 179 sends it, by the skill's own `summon`, `pettype`, `petmax`, `calc2` and passive stats,
  until all he could send do, and they come home when the state ends. Give it a pettype of its own: they count apart
  from the ones do 179 sent.
- Of more than five ends, do 181's lightning (above) strikes from each to the next two alone, not between every two.

### A hunter's mark, and a shot that springs back

engine/patches/0464-hunters-mark.patch; Iblis: Scions' Hunter's Mark and Evasive Shot:

- **The mark.** Server do function 185 puts the skill's `auratargetstate` on one enemy for `auralencalc` frames: the one the player
  points at, or the nearest within 5 sub-tiles of the place. Its `aurastat`s apply as a curse's do (resistances by Lower Resist's
  rule for the immune). The first of them must be the itemstatcost.txt stat `skill_markdamage`: the percent more damage of every kind the enemy
  takes from the player who marked it and from what is his, and from nobody else.
- **It bursts.** With `auraevent1` `killed` and `auraeventfunc1` 50, an enemy that dies marked bursts 4 frames later: `calc1` percent of its
  most life, physical, to each enemy within `aurarangecalc` (64 at most), and marks each of them, so that one the burst kills bursts too.
  `srvmissilea` is its picture (one of client do 80 sent nowhere, as above). The state's states.txt row needs `monstaydeath`
  and `bossstaydeath` 1.
- **A shot that springs back.** Server do function 186 shoots as do 187 does (below; client do 120 since engine/patches/0465, 18 before), and with an enemy within `aurarangecalc` sub-tiles of him the player springs back from the nearest, `calc2`
  sub-tiles or as far as there is room, facing it, as a knockback moves him.
- The engine's own event functions may now be numbered up to 63.

### A bola, and a steady aim

engine/patches/0465-bola.patch; Iblis: Scions' Bola Shot and Steady Aim:

- **A bola.** A missile with server hit function 62 wraps the monster it hits, beside its own damage: the skill's `auratargetstate`
  for `auralencalc` frames (25 if empty, 99 at most), and then the skill's elemental damage to each enemy within `aurarangecalc`
  sub-tiles (64 at most), never missing. It goes off where the monster is by then, or where it fell. `srvmissilec` is its picture (one of client
  do 80 sent nowhere, as above). Each bola goes off for itself, so several may be wrapped round one monster. A player's only.
- **A shot of its own missile.** Server do function 187, with client do 120, shoots `srvmissilea` from a bow or `srvmissileb` from a
  crossbow (`cltmissilea`, `cltmissileb`) for `calc1` percent more damage. It flies on for its whole `Range`. Do 10's, Guided Arrow's, ends at the spot
  he clicked when he aims at no enemy, so it suits only a missile that then looks for a target.
- **A steady aim.** The itemstatcost.txt stat `skill_steadyaim` (add it with that name) is the percent more damage of every kind a player
  does himself to monsters, not what is his, while no living enemy is within 8 sub-tiles of him. It is read as the damage lands,
  not as he shoots. With a mark's (above) the two multiply.

### A held stream of arrows, and a blow at the weak

engine/patches/0466-rapid-fire.patch; Iblis: Scions' Rapid Fire and Cull the Weak:

- **A held stream.** Give the row Blade Fury's functions (server start 26 and do 48, client start 8 and do 6), `anim` `SQ`, `seqnum` 27,
  `seqinput` 8, `repeat` and `usemanaondo` 1. While the button is held it shoots `srvmissilea` from a bow or `srvmissileb` from a crossbow
  (`cltmissilea`, `cltmissileb`) every `prgcalc1` frames, for `calc1` percent more damage and the mana cost each; with `decquant` 1 each uses up an arrow.
  He stands still, and it follows the cursor, or the monster it began on.
- Sequence 27 is made from the class's own first attack with his weapon, by its AnimData record, so any player class may use
  it. While the stream is held a client draws the frames about the shot over and over.
- **At the weak.** The itemstatcost.txt stat `skill_cull` (add it with that name) is the percent more damage of every kind a player does himself, not
  what is his, to a monster that is chilled, frozen, stunned, moving slower than its own speed or marked by him (above).
- A shot by client do 120 (above) shows `cltmissileb` from a crossbow since this patch.

### An arrow that bursts, and a critical strike that builds

engine/patches/0467-spine-burst.patch; Iblis: Scions' Spine Burst and Sharpshooter:

- **A ring.** A missile with server hit function 63 sends `HitSubMissile1` out all round from where it ends, the skill's `calc2` of them (32 at
  most), or `HitSubMissile2`, `calc3` of them, when it struck a monster marked by its shooter (above). Each does `calc1` percent
  more damage, as do 10 and 187 give the arrow itself. With `AlwaysExplode` 1 it bursts on a wall, at the end of its way and when it misses too; shot
  by do 10 with client do 18 it ends at the spot he clicked. The skill's `srvmissilec` is its picture (one of client do 80 sent nowhere, as above).
- Give what flies out `NextHit` 1 and a `NextDelay`: the one struck is then left alone for that many frames, and nobody is hit by two at once.
- **A chance that builds.** The itemstatcost.txt stat `skill_sharp` is the percent a player's chance of a critical strike on a monster grows each second since
  his last, `skill_sharp_most` the most it comes to (add both with those names). It is rolled as the damage lands, after his other chances, for
  blows and missiles that do physical damage. A critical strike by any of them starts it again.
- Client do 18 shows `cltmissileb` from a crossbow, if the row has one, since this patch.

### A rain of arrows, and an execution

engine/patches/0468-execution.patch; Iblis: Scions' Rain of Vengeance and Execution Shot:

- **A rain with a weapon's damage.** Blizzard's functions (skill do 28, its centre's server do 10 and client do 13) scatter any missile in the
  skill's `calc1` sub-tiles, one every `calc2` frames. A falling row with `SrcDamage` does the weapon's damage; with server hit
  function 64 the skill's `calc3` percent more.
- **An execution.** A missile with server hit function 65 does the skill's `calc2` percent more, of all its damage, to a monster its
  shooter marked (above): 100 is double. If the monster is dead a frame later, whoever killed it, the shooter marks the nearest
  enemy within `aurarangecalc` sub-tiles of where it was hit, by the skill whose first `aurastat` is `skill_markdamage`, at his level in it, 1 at
  least. For a missile that does not pierce.

### Grenades that bounce, and spikes on the ground

engine/patches/0469-iblis-grenades-caltrops.patch; Iblis: Scions' Grenades and Caltrops:

- **A bounce.** A missile thrown to a spot (skill server do 43 with client do 5) whose row has server hit function 66 and client hit
  function 15 goes on from where it comes down, as its `HitSubMissile1` and `CltHitSubMissile1`, `sHitPar1` (and the same in `cHitPar1`)
  sub-tiles away from its owner, but no more than a third of the way it has come; `cHitPar2` is how high. The next row may
  bounce again, up to 8 times. The skill's throw is drawn in so that the last one ends at the target. The last row does the damage (as Fire Blast's
  "bomb on ground").
- **Spikes.** Missile server do 51 (the quicksand, above) with a `Param1` over 0 drags nobody, and every `Param1` frames does the missile's damage
  to each enemy in the skill's `aurarangecalc`. Leave its `LastCollide` empty, or each is hurt once. Client do 81 strews `CltParam2` (32 at
  most) of its `CltSubMissile1` within `CltParam1` sub-tiles, to last as long as it does.
- **Critical strikes that build** (0467) are now only for missiles with `SrcDamage`: spikes and the like neither get one nor use it up.

### Missiles that slow

engine/patches/0470-iblis-fan-of-knives.patch; Iblis: Scions' Fan of Knives: a missile with server hit function 67 slows each enemy
it hits by its skill's `calc1` percent (less on a boss or a player) for `auralencalc` frames, in the skill's `auratargetstate`; a hit on one slowed already
starts the time again. `CollideKill` says whether it ends there or flies on. Fan of Knives throws a ring of them with skill
server do 154 and client do 99, `calc2` the count (a power of two).

### A snare, and a blast's own size

engine/patches/0471-iblis-root-snare.patch; Iblis: Scions' Root Snare and Grenadier:

- **A snare.** Skill server do 188, for a player or (as Root Snare) a trap's own skill: the target, or the enemy nearest within
  `aurarangecalc` sub-tiles, is slowed by `calc1` percent in `auratargetstate` and stunned where it stands, both for `auralencalc` frames (250 at
  most). A boss is only slowed. The player, or the owner of the pet, marks it by his skill whose first `aurastat` is `skill_markdamage`, at his level in it, 1 at least.
- **Bouncing throws.** Skill server do 43 and client do 5 spread missiles with server hit 66 (above) by the skill's `calc1` instead
  of its `aurarangecalc`, so a last row with no `sHitPar1` can take its blast's size from `aurarangecalc`.
- **Marks and pets.** `skill_markdamage` counts for the hunter's pets and traps as well.

### A blade that comes back, and a trap that draws enemies in

engine/patches/0472-iblis-chakram-bell.patch; Iblis: Scions' Chakram and Bell Trap:

- **A loop.** Skill server do 190 with client do 121 throws `srvmissilea` (`cltmissilea`) out to the target, 6 to 18 sub-tiles away, and back to
  where it was thrown from, out on the right and back on the left. Give the row a `Range` long enough for the way there and back,
  and no `CollideKill` for one that cuts through.
- **A trap's missile.** Skill server do 189 leaves `srvmissilea` where its user stands. From a pet it is the owner's, so it outlasts the pet.
- **Drawing in.** Missile server do 51 (the quicksand, above) with a `Param2` works every so many frames instead of every 10, draws in
  monsters in the middle of a blow too, the nearest first, and takes them round what is in the way. Bosses stay where they are.
- **Numbers.** `SKILLS_RegisterSrvDoFunction` takes skill server do functions up to 255 now (191 before).

### Every trap at once, and a crush

engine/patches/0473-iblis-killing-field.patch; Iblis: Scions' Killing Field and Deadfall:

- **Every trap at once.** Skill server do 191: each pet of the player's with the Assassin's sentries' AI (`AssassinSentry`) uses its monstats
  `Skill1` at once, at the enemy nearest it within 4 sub-tiles or where it stands, and keeps the shots it has left. `calc1` is how
  many times, 20 frames apart (10 at most). With none down, `calc2` (8 at most) of the skill's `srvmissilea` go off in a ring `aurarangecalc` sub-tiles
  round the player each time.
- **A crush.** Missile server hit function 68, for a row with `AlwaysExplode` that stays where it is (as skill server do 189 leaves it): its
  damage to each enemy within the skill's `aurarangecalc` sub-tiles, `calc2` percent more physical damage to one that is frozen, chilled,
  stunned or slowed.

### Companions, and a leap that leaves a decoy

engine/patches/0474-iblis-companions.patch; Iblis: Scions' Vault and Companion:

- **A decoy left behind.** A skill with Leap's functions (`srvstfunc` 40, `srvdofunc` 77) and a `summon` leaves it where the player leapt
  from, by the Amazon's Decoy's rules: `calc2` is how long it lasts in frames, `calc3` its life in percent of the player's. Its
  `aurastate` draws it as the player: a copy of the state `dopplezon` with the class's number in `gfxclass`.
- **A cooldown that shortens.** `skills.txt` `localdelaylevel`: the frames taken off `localdelay` for each level after the first.
- **Companions.** Skill server do 192: the skill's `summon` as Raven's (its damage from the skill in `monstats.txt` `SkillDamage`), and then that of
  each `sumskill` whose `sumsk1calc` comes to more than 0, which is its level.
- **What the Raven AI does.** It goes for the nearest enemy its owner has marked ("Hunter's Mark" above) within 25 sub-tiles before any other. If `Param5` and `Param6` of
  its monster's `Skill1` give no count of blows, it stays for good.
- **A raven that fights from afar.** A monster with the Raven AI and a `Skill2` uses that skill (in `Sk2mode`) in place of the blow, on what stands within `aip6`
  sub-tiles of it (20 when empty) with nothing between that stops a missile, and flies nearer when there is something; each use counts as a blow. The skill's
  level is the one the summon gives it (`sumskill1` and `sumsk1calc`, as Hydra's), so a missile whose `Skill` is the summoning skill does that skill's damage (engine/patches/0617).
- **Fetching gold.** `monstats.txt` `fetchgold`: a pet with the AI `Totem` runs to gold on the ground within so many sub-tiles of its owner and
  picks it up for him, but not gold that a player dropped.

### The first hit on a new mark, and criticals in the dark

engine/patches/0475-iblis-thrill-and-night.patch; Iblis: Scions' Thrill of the Hunt and Night Stalker. Both are stats that a mod adds to
`itemstatcost.txt` by name and a passive skill gives, and both need a mark ("Hunter's Mark", engine/patches/0464):

- `skill_thrill`: a player's first hit on an enemy he has newly marked stuns it for so many frames, by the game's own rules for stuns (never a
  boss, 10 s at most). Renewing a mark doesn't bring it back. The burst of a marked enemy's death is a hit on those that it marks.
- `skill_nightcritical`: so many percent more chance of a critical strike with his weapon on an enemy he has marked, rolled beside his others. It
  counts where `levels.txt` has `IsInside`, from sunset to sunrise elsewhere (while the camps' lamps burn), and in Act II's eclipse. A game starts at noon, and the
  sun sets about 14 minutes later.

### A hawk that dives

engine/patches/0476-iblis-hawk.patch; skill server do 193, Iblis: Scions' Carrion Hawk:

- It picks the nearest enemy that the player has marked ("Hunter's Mark", engine/patches/0464) within `aurarangecalc` sub-tiles of him (25 without one). With none
  marked, it takes the one he points at, or the nearest within 5 sub-tiles of the place.
- `srvmissilea` is the bird, only a picture: give it no collision (`CollideType` 0). It sets out `calc1` sub-tiles from the enemy, on the player's side,
  and flies through it. `calc2` frames after the cast the blow lands, wherever the enemy is by then: the skill's own physical damage, and a stun of
  `auralencalc` frames by the game's rules for stuns. With `Vel` 22, a missile covers 10 sub-tiles in 11 frames.

### A swarm of bats, and a buff on landing

engine/patches/0477-iblis-night-wings.patch; Iblis: Scions' Night Wings and Tactical Advantage:

- **A swarm.** Skill server do 194 takes every enemy that the player has marked ("Hunter's Mark", engine/patches/0464) within `aurarangecalc` sub-tiles of him
  (20 without one), 24 at most. With none marked, it takes the one he points at, or the nearest within 5 sub-tiles of the place. For `auralencalc` frames each has the skill's
  `auratargetstate`, for its look, and every `calc2` frames (10 without one) it takes the skill's own physical damage, of which the player gets
  `calc1` percent as life. `srvmissilea` is a bat, only a picture (`CollideType` 0), that flies through it at each bite from another side.
- **A buff on landing.** `skill_afterleap`, a stat that a mod adds to `itemstatcost.txt` by name. A passive skill gives it as its `passivestat1`; its value is the
  level at which that skill's `sumskill1` is put on the player each time he lands from a leap (skill server do 77), as a buff of server do 18.

### Homing arrows with each shot, and a mark on every enemy hit

engine/patches/0478-iblis-homing-shots.patch; Iblis: Scions' Vengeance and The Great Hunt. Both are stats that a mod adds to `itemstatcost.txt` by name
and a buff (skill server do 18) gives while it lasts:

- `skill_homingshots`, as the buff's `aurastat1`, its value the buff's level. Each time the player attacks with a bow or a crossbow in hand, uses a skill with `decquant`, or
  looses an arrow of a stream (sequence 27), `calc1` (8 at most) of the buff's `srvmissilea` fly as well, each at another enemy within `aurarangecalc` sub-tiles (20
  without one), the nearest first and never the one aimed at. They use up no arrows. `calc2` is their enhanced damage, and the part of the weapon's damage they do is the
  buff's `SrcDam`. The missile homes with `pSrvDoFunc` 7 and `pCltDoFunc` 74.
- `skill_greathunt`, above 0: every monster that the player hits is marked ("Hunter's Mark", engine/patches/0464) if it isn't yet, by his skill that gives
  `skill_markdamage`, at its level or at 1. The mark comes before the hit's stun of `skill_thrill` (0475), but after its own bonus to that hit.

### Skills copied from monsters

engine/patches/0479-iblis-copied-skills.patch; Iblis: Scions' Soul Imprint and Library. A player holds a cast on a monster, as Inferno is held, and copies one of its skills:

- The skill that copies has server start 71 and do 195, client start 15 and do 122, `anim` SQ with `seqnum` 6, `repeat`, `TargetableOnly` and `usemanaondo` (its mana is spent each
  second). `calc1` is the percent chance of the first second, `calc2` what each further second adds, `calc3` the level of the copies, `calc4` the percent of its life that the
  monster must be at or below. `auratargetstate` is on the monster meanwhile. One press copies one skill at most.
- **What a monster gives.** `imprint`, a column of the engine's own in skills.txt, on a skill that monsters use: the Id of the skill that a copy of it is, its own Id
  for one that is copied as it is. The same column in monstats.txt is for a monster whose spell is no skill (a skeleton mage's bolt). It must be a skill of a class.
- **Where copies are kept.** Three itemstatcost.txt stats that the mod adds, `skill_copy1` to `skill_copy3` (`Saved` 1, `CSvBits` 9), newest first; the oldest gives way.
  He has one of them, or as many as his stat `skill_copyslots` says (3 at most).
- **How a copy works.** It is his skill at `calc3`'s level on the server and on his client, and items' bonuses to skills don't raise it. His stat `skill_copydamage` (which the mod must
  add) is a percent added to its elemental damage in place of its own synergies. In such a mod any other skill of another class that a player has levels in is taken from him.
- The mod strings `iblis_imprint_got` (the skill's name follows it), `iblis_imprint_strong` (the monster has too much life) and `iblis_imprint_none` are shown over his head.

### A copied monster's resistances, and copies that grow with the player

engine/patches/0480-iblis-borrowed-hide.patch; Iblis: Scions' Borrowed Hide and Mimicry, on top of "Skills copied from monsters":

- **Skill server do 196**, a buff on the player or, with `TargetPet` and `TargetAlly`, on the ally he aims at: for `auralencalc` frames `aurastate` gives `calc1` percent of the
  resistances that the monster his latest copy came from has in monstats.txt for this difficulty. The copy's own element (`EType`) gets at least `calc2`; physical and magic
  resistance are `calc3` at most. What the monster is weak to is left out. With no copy it does nothing but show the mod string `iblis_hide_none`.
- The monster is kept in the mod's stat `skill_copyfrom` (its row in monstats.txt and 1; `Saved` 1, `CSvBits` 10).
- **The stat `skill_copyperlevel`**: hundredths of a percent of damage to copies for each level the player has, added to `skill_copydamage`.

### A copied skill bound to the weapon

engine/patches/0481-iblis-bound-copy.patch; Iblis: Scions' Imprint Weapon, on top of "Skills copied from monsters":

- **Skill server do 197** binds the player's latest copy, or, with one bound already, the next one he holds. Only a skill with `ItemEffect` can be bound, as only those
  can be cast by an item in 1.14d. The buff (`aurastate`, `auralencalc`) keeps the copy's Id in the mod's stat `skill_boundcopy`. The mod strings `iblis_bind_got`
  (the skill's name follows it) and `iblis_bind_none` are shown over his head.
- **Event function 51**, for the row's `auraevent1` to `auraevent3` (`domeleedamage`, `domissiledamage`): each hit of the weapon has a `calc1` percent chance to cast the bound copy at
  what it hit, at the copy's level and for no mana. The copy's own hits don't count, and nothing is cast once a newer copy has taken its place.

### A copied skill cast twice, and copies that draw on gear

engine/patches/0482-iblis-echo-copy.patch; Iblis: Scions' Echo Cast and Deep Imprint, on top of "Skills copied from monsters". Both are stats that a mod adds to
`itemstatcost.txt` by name:

- `skill_echocast`, as the `aurastat1` of a buff (skill server do 18): the next copy that the player casts goes off again 8 frames later, at the same enemy or place, at the same level and
  for no mana, and the buff ends. The buff's other stats, `skill_copydamage` for one, count for both casts. Copies that a second cast adds nothing to
  don't use it up: those without `ItemEffect` (the held ones), buffs, curses, Bone Wall, Bone Prison, Teleport and Shout.
- `skill_copygear`, from a passive: that percent of the damage the player's gear adds to his blows is added to his copies of the same element, after their own bonuses. It counts as
  the skill's base damage does (its `HitShift`), so a skill that burns over time adds it over time. The gear's levels to skills of the element (`item_elemskill`) count for copies too.

### A copied skill for a buff, and all copied skills at once

engine/patches/0483-iblis-open-library.patch; Iblis: Scions' Devour Imprint and Open Library, on top of "Skills copied from monsters":

- **Skill server do 198** destroys the player's oldest copy and gives him `aurastate` for `auralencalc` frames: `calc1` percent more damage with skills of the copy's element and `calc2`
  percent resistance to it (a third of that for magic). For a copy with no element, a curse for one, `calc1` is his weapon's damage and a third of `calc2` his physical
  resistance. The mod strings `iblis_devour_got` (the skill's name follows it) and `iblis_devour_none` are shown over his head.
- **The stat `skill_openlibrary`**, above 0 from a buff (skill server do 18): each copy he casts has his others cast as well, 4 frames apart, at the same enemy or place, at their own level
  and for no mana. Buffs, Teleport and copies without `ItemEffect` (the held ones) are left out.

### Champions' and uniques' modifiers as a crown, and more damage to them

engine/patches/0484-iblis-crowns.patch; Iblis: Scions' Crown Theft and Regicide:

- **The theft** is the held cast of "Skills copied from monsters" with skill server do 199 instead of 195 (start 71, client start 15 and do 122, `calc1`, `calc2` and `calc4` as there): what it takes
  from a champion, unique or superunique is up to three of its modifiers, in the order it has them.
- **What a modifier gives** is monumod.txt's `crown`, a column of the engine's own: `stat:base:more,stat:base:more`, stats by their itemstatcost.txt names, `more` in tenths for each skill level after the
  first. A modifier without one can't be taken. `crownname` is its name over the thief's head, after the mod string `iblis_crown_got`; `iblis_crown_none` says there is none to take.
- **The crown** is kept in three stats that the mod adds, `skill_crown1` to `skill_crown3` (`Saved` 1, `CSvBits` 8); a new one takes the old one's place. The first modifier is the thief's, as the
  skill's `aurastate`, at the level of the skill, for as long as he has the skill. The rest are kept for other skills to use.
- `skill_crowncurse`, a stat for a `crown`: with event function 52 as the skill's `auraeventfunc1` (`domeleedamage`) and `auraeventfunc2` (`domissiledamage`), each hit of his weapon has that percent
  chance to curse what it hits with Amplify Damage.
- **`skill_regicide`**, a stat by name, from a passive: that percent more damage, of every kind, to champions, uniques, superuniques and bosses.

### A crown shared, and carried in the weapon

engine/patches/0485-iblis-stolen-crown.patch; Iblis: Scions' Stolen Crown and Crowned Blade. Both use the crown of the section above.

- **The aura**: skill server do 200, on a row set up as Might's (`aura`, `immediate`, `perdelay`, `aurafilter`, `aurarangecalc`). `calc1` is how many of the crown's modifiers it gives, `calc2` how many percent
  stronger, and `calc3` the monumod.txt row it gives while its wearer has no crown. The amounts are the `crown` column's at the aura's level.
- `aurastate` is the wearer's state and `auratargetstate` the others'; one who wears such an aura gets nothing from another's. The wearer's first modifier is not counted twice: he has the better of the aura's and
  the theft skill's. With event function 52 in `auraevent1` and `auraevent2` a shared `skill_crowncurse` works for the others too.
- **The weapon**: skill server do 201 on a passive skill with an `aurastate`. Its `EMin` and `EMax` go into his weapon's damage, shared evenly among the elements of all his crown's modifiers: `crownelem` in
  monumod.txt, a column of the engine's own, `fire`, `ltng`, `cold` or `all`. With none of them, `calc1` percent of it as magic damage. `calc2` is the length of the cold in frames.

### A unique's aura, stolen, and a strike that steals life

engine/patches/0486-iblis-aura-theft.patch; Iblis: Scions' Aura Theft and Mosquito's Kiss:

- **The theft** is the held cast of "Skills copied from monsters" with skill server do 202 instead of 195 (start 71, client start 15 and do 122, `calc1`, `calc2` and `calc4` as there). It takes the aura of a
  champion, unique or superunique with the Aura Enchanted modifier: whichever of the Paladin's auras is among its skills. The monster keeps its own.
- **The aura** is kept as a skill id in a stat that the mod adds, `skill_crownaura` (`Saved` 1, `CSvBits` 9); a new one takes its place. For as long as he has the skill he wears it at level `calc3`, as
  an item's aura is worn, so beside the aura of his right button. `blvl` in `calc3` is his hard points alone.
- `srvoverlay` plays on him when he takes one. The mod strings `iblis_aura_got` and `iblis_aura_none` are what he sees.
- **The strike**: skill server start 72 is start 32 (Bash) and also steals `aurastatcalc1` percent of the blow's damage as life, under the rules of an item's life steal. Do 203 is do 2 and also
  gives back `aurastatcalc2` mana for a hit, whatever was hit.

### A crown worth more from a harder difficulty, and a hexing hit

engine/patches/0487-iblis-usurper.patch; Iblis: Scions' Usurper and Hexed Edge:

- **Where it was taken**: with the stats `skill_crownfrom` and `skill_aurafrom` (`Saved` 1, `CSvBits` 2) in a mod, a crown and a stolen aura remember their difficulty. The same crown or aura can then be
  taken again in a higher one. One from before there were such stats counts as Normal's.
- **The passive**: skill server do 204. `calc1`, `calc2` and `calc3` are the percent that a crown taken in Normal, Nightmare and Hell gives more, to the thief and to a shared crown's party;
  `aurastatcalc1` and `aurastatcalc2` the levels more of an aura taken in Nightmare and Hell, up to level `calc4`.
- **The hex**: skill server do 205 puts `aurastate` on the caster for `auralencalc` frames. With event function 53 in `auraevent1` (`domeleedamage`) and `auraevent2` (`domissiledamage`), the first hit
  of his weapon ends it and puts `auratargetstate` on the monster for `calc2` frames: `calc1` percent slower to move and attack (half of that for a boss), and no life regained. A monster that Prevent
  Monster Heal leaves alone (monstats.txt's `nopreventmonsterheal`) goes on healing.

### Two crowns at once, and a sweep to look at

engine/patches/0488-iblis-twin-crowns.patch; Iblis: Scions' Twin Crowns and Molten Edge:

- **The second crown**: with the stats `skill_crownb1` to `skill_crownb3` (`Saved` 1, `CSvBits` 8) and `skill_crownbfrom` (2 bits) in a mod, a new crown sends the one before it there. The same crown from a
  higher difficulty only takes its own place.
- **Wearing it**: skill server do 206 puts `aurastate` on the caster for `auralencalc` frames. Meanwhile the second crown's first modifier is his at the theft skill's level, do 200's aura shares as many of
  its modifiers as of the first's, and do 201's weapon has the elements of both. With no second crown it does nothing and says `iblis_twin_none`; use `usemanaondo`, so that it costs nothing
  then. `iblis_twin_got` goes before the second crown's names.
- **The sweep**: skill client do 123 sends `cltcalc1` of `cltmissilea` out over the `cltcalc2` degrees in front of the caster. They are only to look at: pair it with a server function that hits what is in
  front of him, as do 164 does (Cleave: `calc5` of `calc6` of the circle, `calc7` further than a blow reaches).

### Inferno as a cone, a flame that wears resistance down, a bolt that returns mana

engine/patches/0489-iblis-fetish-flame.patch; Iblis: Scions' Fetish Flame and Gloam Drain:

- **The cone**: `flamecone` in skills.txt, a column of the engine's own, on a skill with Inferno's functions (server start 11 and do 19, client start 15 and do 24): how many degrees wide it is. Beside
  each flame to the target goes a second one, by turns further to either side.
- **The wear**: missile server hit 69 (`pSrvHitFunc`). Each hit takes the skill's `calc3` percent more off the monster's fire resistance, `calc4` at most, in the skill's `auratargetstate`, until `auralencalc`
  frames after the last hit. An immune monster loses a fifth of it, as with Lower Resist. Needs the stat `skill_statestacks` in the mod to count in.
- **The mana**: missile server hit 70 gives the player the skill's `calc1` mana for each hit, and shows the skill's `srvoverlay` on what was hit.
- After either the missile goes on, unless it has `CollideKill`.

### A heal for an ally or oneself

engine/patches/0490-iblis-mercy.patch; Iblis: Scions' Zakarum's Mercy. Skill server do 207 gives `calc1` life to the ally that the caster aims at (a player, a hireling or a pet; the row needs `TargetAlly`
and `TargetPet`), or to himself when he aims at nobody of his own, and shows the skill's `srvoverlay` on the one healed.

### A pet that is a bomb, and a chain that returns mana

engine/patches/0491-iblis-doll-bomb.patch; Iblis: Scions' Doll Bomb and Wisp Chain:

- **The bomb**: `bombskill` in monstats.txt, a column of the engine's own, on a pet with the AI `Totem`: the Id of a skill of its owner's. The pet walks to the enemy nearest to it, within 24 sub-tiles, and
  there leaves the skill's `srvmissilea` where it stands, at the owner's level of the skill, and dies. After 10 seconds it bursts wherever it is. With no enemy near it stays with its owner. The missile is
  the blast: one with `Range` 1, `AlwaysExplode` and server hit 3 with a radius in `sHitPar1`, and `ResultFlags` 5, or it does no damage.
- **The chain**: missile server hit 71 on a missile of Chain Lightning's functions (skill server do 26, client do 27) also gives the player the skill's `calc2` mana for each enemy it hits, and shows the skill's
  `srvoverlay` on it. `calc1` is how many it hits, as there.

### Pets that heal and pets that strike

engine/patches/0492-iblis-helpers.patch; Iblis: Scions' Bound Hierophant and Lantern Wisp. Two columns of the engine's own in monstats.txt, on a pet with the AI `Totem`, which follows its owner as the
druid's spirits do. Each holds the Id of a skill of its owner's, and works at his level of it; `calc3` is the frames between two uses and `aurarangecalc` how far from the pet it reaches, in sub-tiles.

- **`healskill`**: when a player, hireling or pet of its owner's side, or he himself, is wounded near it, the pet uses its own `Skill1` in `Sk1mode`; give that skill server do 208, which heals all of
  those by the owner's skill's `calc1` life and shows its `srvoverlay` on each.
- **`strikeskill`**: the pet sends the skill's `srvmissilea` at the enemy in sight with the smallest share of its life left; between equals, the one its owner aims at, then the nearest. The damage and the
  kill are its owner's.
- **Missile server hit 72**, for that missile: it hits only the one it was sent at, shows the skill's `srvoverlay` on it, and kills it outright at `calc1` percent of its life or less, unless it is a boss
  (`boss` or `primeevil` in monstats.txt).

A pet of skill server do 173 leaves after the skill's `auralencalc` frames, and the skill's `aurastate` is put on the pet: Lantern Wisp is the invisible `k9` with an overlay of 16 directions in that state.

### A pack of bombs, and a pool that holds

engine/patches/0493-iblis-doll-parade.patch; Iblis: Scions' Doll Parade and Drowning Pool:

- **Skill server do 209**: `petmax` of the skill's `summon` at once where the player points, each a pet with `bombskill` (above) naming this skill. The enemies within `aurarangecalc` sub-tiles of the place
  are shared out among them, the nearest first, and round again when there are more pets than enemies; with `calc3` above 0 at most that many go to each (engine/patches/0494). One whose enemy dies on the
  way goes for the nearest.
- **`Param3` above 0 on a missile of server do 51** (quicksand and caltrops): an enemy without the skill's `auratargetstate` is held where it stands for the skill's `calc2` frames before it is slowed. It is
  not held again while that state lasts. Bosses, champions and uniques are only slowed.
- **Client do 81**: with a `CltSubMissile2`, the first ones it lays face eight ways in turn, and every `CltParam3` frames one of the second comes up at one of the same spots. Poison that such a missile deals
  over and over should have its `EMin` and `EMax` alike: 1.14d doesn't renew a poison with a weaker one, so a range leaves gaps.

### A thief who has it already

engine/patches/0494-iblis-have-it.patch: the casts that copy a skill, a crown or an aura (server do 195, 199 and 202) tell a monster with nothing to take from one whose skills, crown or aura the player has.
The mod strings `iblis_imprint_have`, `iblis_crown_have` and `iblis_aura_have` are shown over his head in the second case, `iblis_imprint_none`, `iblis_crown_none` and `iblis_aura_none` in the first.

### A blow that rallies his pets

A skills.txt row with server do function 175 (engine/patches/0302-rally-pets.patch; Iblis: Scions' Taskmaster's
Blow) lands its blow as Bash's do 2 does (give it `srvstfunc` 32 and Bash's melee columns), then gives each of the
caster's pets (mercenary, summons, timed pets) within its `aurarangecalc` (sub-tiles; 0 for any distance) the
`aurastate` and `aurastat1`-`aurastat6` of the skill its `sumskill1` names, for that skill's `auralencalc` frames, as
that skill's warcry would, at the level `sumsk1calc` gives (the blow's own where it gives none above 0). The caster gets
nothing. The warcry is a row of its own because srvstfunc 32 puts the blow's own `aurastate` on the caster for the
attack. Without a row naming do 175 nothing changes.

### A blow that weakens what it hits

A skills.txt row with server do function 176 (engine/patches/0282-weaken-target.patch; Iblis: Scions' Breaker) lands its
blow as Bash's do 2 does (give it `srvstfunc` 32 and Bash's melee columns). When it hits and the target lives, the target
gets the `aurastate` and `aurastat1`-`aurastat6` of the skill its `sumskill1` names, for that skill's `auralencalc`
frames, as that skill's warcry would give them, at the level `sumsk1calc` gives (the blow's own where it gives none above
0). The blow's own `aurastate` and aurastats stay the attacker's for the attack (Breaker's Crushing Blow): 1.14d gives one
row's aurastats to both its `aurastate` and its `auratargetstate`, so the two need two rows. Without a row naming do 176
nothing changes.

The engine column `noblock` (skills.txt, 1) keeps the skill's melee hits from being blocked; the to-hit roll and dodges
stay, where D2R's `alwayshit` skips all three.

### A passive at low life

A passive skill whose `aurastate` names a state and whose `auralencalc` gives a life percent
(engine/patches/0197-lowlife-passives.patch; Iblis: Scions' Grave Oath and Blood of the Mountain) keeps that state on
its owner while his life is above the percent, and off at or below it. 1.14d's passive refresh already drops a
passive's stats while its aurastate is on, so its passive stats count only at low life. Give it a `passivestate` of
its own as well. Checked for each player each game frame; no 1.14d passive has an aurastate.

### Spell levels and half missile damage

A mod's itemstatcost.txt can name two stats the engine reads by name (engine/patches/0321-classless-skills-half-missile.patch;
1.14d's tables have neither, so nothing changes without them):

- **`item_classlessskills`**: that many levels more to every skill of no class (skills.txt `charclass` empty) a player
  has, as `item_allskills` adds to every skill. The Darkening: Diablo's spells, which no class owns (Angel's and
  Arch-Angel's).
- **`item_classlessskillsdown`** (engine/patches/0328-spell-levels-down.patch): that many levels fewer, never taking a
  skill the player has learnt below level 1 (Diablo casts it at level 0 at worst; a Diablo II skill at level 0 can't be
  cast) nor one he hasn't below 0. A stat of its own because a stat's save layout can't change once items carry it.
  The Darkening: the uniques with "-n to all spell levels" (Bovine Plate, Bloodslayer, Crackrust).
- **`item_halfmissiledamage`**: a player with it above 0 takes half of every missile's damage (each element), halved
  before the hit's damage is totalled and taken. The Darkening: "of thieves" and the Empyrean Band, as Hellfire has
  them.

### Knockback and running defense

A mod's itemstatcost.txt can name two stats the engine reads by name on a player (engine/patches/0442-player-hit-guards.patch;
1.14d's tables have neither, so nothing changes without them):

- **`item_noknockback`**: above 0, a blow that would knock him back is an ordinary hit, with hit recovery, as for a
  monster that has no knockback mode.
- **`item_runningdefense`**: above 0, his defense counts against a melee blow while he runs. 1.14d lands every melee
  blow on a running player without a to-hit roll (`SUNITDMG_GetResultFlags`); his block while moving is unchanged.

Iblis: Scions' Grit gives both, with faster hit recovery, as its own passive stats.

### Kills that give back life and mana

Three event functions for a stat's `kill` event (itemstatcost.txt `itemevent1` kill, `itemeventfunc1`, and `fCallback` 1 so a change of the stat registers it; engine/patches/0445, 0446), for a player:

- **48**: gives back the stat's value as a percent of his maximum life (1.14d's 28 gives a flat amount).
- **47**: the same for mana (1.14d's 17).
- **46**: while he is in a shape (a state with states.txt `restrict`), each timed shape state he is in ends the stat's value in frames later.

Give the stats from a passive skill (it needs a `passivestate`, or 1.14d applies none of its passive stats) or from an aura. Iblis: Scions' Ancestral Fury gives all three.

### A leap past its target

The engine column `leapover` (skills.txt, 1; engine/patches/0447-leap-over.patch) makes a skill with Leap's start
functions (`srvstfunc` 40, `cltstfunc` 29; do functions 77 and 43), aimed at a unit, take a player as far past the unit
as he stands before it, as 1.14d's monster branch lands a Sand Leaper. `aurarangecalc` still caps the leap and the
landing still moves to free ground nearby. Give the row `TargetableOnly` 1 so it is aimed at a unit; aimed at the ground
it leaps there, as Leap does. Iblis: Scions' Sand Vault.

### More damage from the side or behind

A mod's itemstatcost.txt row `item_flankdamage_percent` (engine/patches/0448-flank-damage.patch): a blow on a monster
by a player or his ally gets the stat's percent of enhanced damage when it lands from more than an eighth of a turn (8
of 64 directions) off where the monster faces. A monster turns to face what it fights, so the bonus comes mostly after
getting round it. Iblis: Scions' Flank Strike gives it as a passive.

### A front parry that strikes back

A mod's itemstatcost.txt row `item_guardparry_percent` (engine/patches/0449-guard-counter.patch): the chance that a player
parries a melee blow that would have hit him, when it comes from the half circle in front of him and he isn't walking or
running, as Weapon Block does with two claws. Give it from a passive skill whose `passiveitype` names the weapon he must
hold (the row needs `Send Param Bits` 8, as `passive_weaponblock`'s). With `itemevent1` attackedinmelee, `itemeventfunc1`
45 and `fCallback` 1 he also strikes the attacker at once whenever he parries, blocks or dodges such a blow: a plain blow
with his weapon, its to-hit rolled, without an animation. Iblis: Scions' Guard Counter.

### A repeat attack whose last blow lands

The engine column `lasthitlands` (skills.txt, 1; engine/patches/0450-last-hit-lands.patch): the last blow of a skill with
Zeal's functions (`srvdofunc` 13, `calc1` blows) always hits, unblocked. Iblis: Scions' Coil and Strike.

### A state that grows with his blows

A timed state that gains a stack with each melee blow and lasts as long as he keeps landing them
(engine/patches/0451-state-stacks.patch; Iblis: Scions' Sweeping Wind). It takes two itemstatcost.txt rows:

- one the skill's state gives through its `aurastat`, with the most stacks as its value, `itemevent1` domeleedamage,
  `itemeventfunc1` 44 and `fCallback` 1;
- `skill_statestacks`, by that name, which the engine counts in the state's list; read it in the skill's formulas as
  `stat('skill_statestacks'.accr)` (give it `Send Bits`, so the client's formulas see it too).

Each blow with a weapon of the skill's `itypea1` (any weapon, if it names none) also starts the state's time again, from
`auralencalc`. The state's own area damage and missiles don't count as blows. All the stacks end together.

A skill drawn by Hurricane's client function (states.txt `cltactivefunc` 90) can narrow or widen the ring with `cltcalc3`,
in percent of Hurricane's.

### A rush

A skills.txt row with Whirlwind's functions (`srvstfunc` 38, `srvdofunc` 76, `cltstfunc` 31, `cltdofunc` 45) and a number
in `rushspeed`, a column the engine adds (engine/patches/0452-rush.patch; Iblis: Scions' Tempest Rush), has a player run
through his enemies to his point instead of spinning there. Give it `seqnum` 4, Charge's, whose run repeats until he is
there. `rushspeed` is a percent of his run speed; his faster run/walk is added as Charge adds it. He strikes every enemy
in reach at each blow, as often as Whirlwind would with his weapon and at least each 8 frames, for the row's `calc1`
damage percent. Its mana pays for a second: it is taken again for each further second he runs, and he stops when he
can't pay. Holding the button starts the next run where one ends.

### After-images

A skills.txt row with server do 177 (engine/patches/0453-after-images.patch; Iblis: Scions' Mirage) leaves see-through
images of the player where he made his last five melee strikes, each striking on its own:

- **The skill:** `srvmissilea` names the image's missile (not `srvmissile`, which 1.14d would also send itself), `Param3`
  how far from him, in sub-tiles, a strike still counts, `calc1` the percent of his weapon's damage an image strikes for.
  A strike is Attack, or a skill in an attack or sequence mode with `SrcDam` above 0 and no missile, that he used
  himself; a rush is not one. Images that would stand on each other, or on him, are spread out; with no strike near, one
  image stands beside him. A new cast ends the images of the one before.
- **The missile:** `pSrvDoFunc` 50 and `pCltDoFunc` 77, no velocity, `CelFile` null, `Range` and `LevRange` its time, and
  `Param1` and `CltParam1` its reach in sub-tiles. Once a second it strikes the enemy nearest it, its to-hit rolled as his
  own, without using his weapon's durability. The client draws its owner there, in what he wears.

### A shroud that blinds

A skill with server do function 124 (Hurricane's: its `aurastate` for `auralencalc` frames) whose state has
`srvactivefunc` 178 in states.txt (engine/patches/0454-shroud-and-swarm.patch; Iblis: Scions' Sand Shroud) blinds every
enemy within its `aurarangecalc` of the player, every `Param4` frames, for `calc1` frames: the enemy is given the skill's
`auratargetstate` and behaves as under Dim Vision, by Dim Vision's rules (bosses can't be blinded, and higher
difficulties shorten it). The state can be a row of the mod's own, with its own overlay; give it `curse` 1, so that
another curse replaces it. An enemy already under another curse is left with that one.

### A swarm that moves on

A missile whose row has `pSrvHitFunc` 61, sent by a homing skill (server do 10, client do 18, `pSrvDoFunc` and
`pCltDoFunc` 7, as Bone Spirit's; engine/patches/0454-shroud-and-swarm.patch; Iblis: Scions' Swarm) flies past others to
the enemy it was sent at and clings to it. Its damage applies as any missile's, and for as long as the skill's element
lasts (`ELen`) the enemy has the skill's `auratargetstate` and doesn't regenerate life. With `auraevent1` `killed` and
`auraeventfunc1` 43, when the enemy dies meanwhile the missile (`srvmissilea`) goes on from there to the nearest enemy
within `aurarangecalc` that has no swarm on it, as often as the skill's `calc1` says for each cast. The state's states.txt
row needs `monstaydeath` and `bossstaydeath` 1, and itemstatcost.txt a `skill_statestacks` row to count the moves in.

### Sparks when struck

A skill with server do function 18 (Frozen Armor's: its `aurastate` for `auralencalc` frames, with its `aurastat`s) and
event function 42 (engine/patches/0455-sparks-when-struck.patch; Iblis: Scions' Scarab Shell) throws missiles while its
state is on: with `auraevent1` `damagedinmelee` and `auraevent2` `damagedbymissile`, `auraeventfunc1` and `2` 42, each time
the player is hurt that way he throws `calc1` (1 to 8) of the skill's `srvmissilea`, the first toward who hurt him and the
others evenly round him, but not within 10 frames of the last time. They fly straight, and every client is told of them.

### Sinking ground

Missile server do function 51 and client do function 78 (engine/patches/0456-quicksand.patch; Iblis: Scions' Quicksand) make a
missile that stays where it was put, as Blizzard's centre is, a hold on its owner's enemies. Every 10 frames each within
the skill's `aurarangecalc` sub-tiles gets its `auratargetstate`, its movement (not its attacks) slowed by `calc1` percent, at
most 90, or 50 for a player, champion, unique or boss; the state ends 15 frames after it was last held. A monster that is
none of those, and stands or walks, is moved a sub-tile nearer the middle when that spot is free, up to two away from it.
On the client the missile sends its `CltSubMissile1` in to its middle every `CltParam2` frames, from `CltParam1` sub-tiles
off, and one more for each `CltParam3` levels.

### A storm at a spot

Missile server do function 52 and client do function 79 (engine/patches/0458-storm.patch; Iblis: Scions' Sandstorm) make a
missile that stays where it was put a storm. At once, and then every `Param1` frames of its missiles.txt row (25 without
one), each enemy within the skill's `aurarangecalc` sub-tiles takes the missile's damage, and those that live are blinded
for `calc1` frames as the shroud (server do 178) blinds: given the skill's `auratargetstate` and Dim Vision's behaviour, by
its rules. Leave the row's `CollideType` empty, so that nothing is hit by touching its middle. On the client the missile
sends its `CltSubMissile1` round its middle every `CltParam2` frames, up to `CltParam1` sub-tiles off, and one more for each
`CltParam3` levels.

### Missiles that miss who moves

A mod's itemstatcost.txt stat named `item_missilemiss_moving` (engine/patches/0457-missiles-miss-moving.patch; Iblis: Scions'
Heat Haze) is the percent chance that a missile which would hit the player misses while he walks or runs. It is rolled after
Evade and counts as an Evade. An overlay.txt row of the same name plays on him each time.

### An apostrophe in a formula's name

A formula names a row of another table in quotes, as `skill('Bash'.blvl)`. A name with an apostrophe in it is written with the apostrophe doubled: `skill('Taskmaster''s Blow'.blvl)` reads the level of the skill named Taskmaster's Blow (engine/patches/0443). 1.14d ends a name at the first `'`, so there it can't be named at all.

### Thrown potion stats

A mod's itemstatcost.txt can name four stats the engine reads for thrown items (engine/patches/0186-potion-stats.patch;
1.14d's tables have none, so nothing changes without them; Iblis: Scions renames unused rows 209-212 to them). Each is
read as the thrower's unlayered value plus what a passive with passiveitype `thro` keeps in that layer:

- **`item_potion_damage`**: more elemental damage percent for a thrown potion's missile (added to its fire, cold,
  lightning and poison masteries, which its damage rolls read); half of it as damage percent for another thrown
  weapon's missile.
- **`item_potion_strength`**: that percent of his Strength plus his level added to the above for a thrown potion, so
  a potion scales as a weapon does (100: one percent a point).
- **`item_potion_radius`**: sub-tiles added to an exploding potion's radius (server hit 44's area).
- **`item_potion_cloud`**: loops added to a gas potion's cloud (server hit 2), each lasting the cloud missile's
  SubStop - SubStart frames more.

They are applied when a throw (Throw, Left Hand Throw, Double Throw, Full Load) makes the missile. And with a class's
`throwOffhand` (above), a throwing item in his hand stacks the off-hand item's item_extra_stack (`stack`) too: all of
it for a thrown potion, half for another throwing item.

### Throwing again the last throw

A skills.txt row with server do function 172 (engine/patches/0178-full-load.patch; Iblis: Scions' Full Load) throws
calc1 (3 when it is not above 0) of what the player last threw, in a spread around its target, as Echoing Strike's
missiles are spread (do 166). His last throw is the last skill he cast himself (not an item's) whose `anim` is the
throw mode (TH), other than a do-172 skill, kept for each player for the game:

- **A skill with a `srvmissile`** (a potion, a ball): that missile, at the level he threw it at, credited to that skill,
  so its own damage, synergies and hit functions apply.
- **A weapon throw** (no `srvmissile`: Throw, Double Throw): the throwing weapon in his hands makes its missile (or his
  form's own, above), credited to the skill he threw it with, with the weapon's bonuses; no quantity is used.
- **Nothing thrown yet**: the throwing weapon, credited to the do-172 skill itself.

Each missile gets calc2 more damage percent and is sent to every client, so the skill needs no client missile; give
it the throw `anim`. Without a row naming do function 172 nothing is kept or thrown.

### Pulls

A mod can make a skill's missiles drag what they hit to the thrower (`"pulls"` in the manifest;
engine/patches/0168-skill-pull.patch), as Diablo III's Ancient Spear does:

```json
"pulls": [ { "skill": "Haul", "bossStun": 25 } ]
```

- **`skill`** is a skills.txt name. When a missile of that skill hits a monster (the hit lands, after its damage), the
  monster is moved to the nearest free spot two sub-tiles from the missile's owner, on the owner's side; one already
  that close stays where it is. Players are never pulled.
- **`bossStun`**, 0 to 250 frames: a boss (monstats `boss`) is stunned that long instead of pulled; 0 leaves it be.
- A skill name the tables lack is left out; `-modlog` says which. Without a mod's `"pulls"` nothing is checked.

## Load order: worked out, then pinned

1. `requires` and `incompatible` are checked first: a missing or wrong-version dependency, or two incompatible mods
   enabled together, stops loading with the mods named.
2. The order is sorted from `requires`, `loadAfter` and `loadBefore` (a required mod loads before the mod that
   needs it). Where the rules leave a choice, the profile's own list order decides.
3. The player can pin a mod's place; a pin that breaks a rule is reported, not obeyed silently. (Not built yet.)
4. A cycle is an error naming the mods in it.

## Files: the virtual filesystem (E1)

Every file the game opens is looked up through the load order, last mod first, then the MPQs: the latest mod that
has the file wins, as in OpenMW. Nothing is copied into the install. A mod with no manifest is a classic mod (loose
`.txt` tables and art, as for `-direct -txt`): it loads as a whole-file mod, with its tables replacing the base ones
whole.

## Tables: merged by field, in stages (E3)

The excel tables (`weapons.txt`, `skills.txt`, `monstats.txt`, …) are where most D2 mods live, and where two mods
most often collide. Mods change them with **patch tables** rather than whole copies.

- **A patch table** is `patches/<stage>/<table>.patch.txt` inside the mod, with `<stage>` one of `base`, `update` or
  `final`, and `<table>` the table's file name (`misc`, `weapons`, `levels`, …). It is tab-separated like the table.
  - **Its first header cell names the key column** that picks rows: `code` for the item tables, `skill` for
    skills.txt, `Id` for monstats.txt, `Treasure Class` for treasureclassex.txt. The engine checks the key: when two
    rows share the value a patch names (magicprefix has three "Sturdy"), it stops and says so. `*row` instead keys
    rows by their number in the table (1 is the first row after the header), as it stands when the patch applies. A
    `*row` key of `+` adds a row at the end, for a table whose names repeat (engine/patches/0172).
    A row number past the end of 1.14d's table is a row some mod added, and which one depends on the load order:
    a mod's edits of the rows it adds go in its base patch rows, by name. `tools/mod_fold_rows.py` moves a mod's
    `*row` update edits of its own added rows there (Iblis: Resurrected's, loaded after iblis-scions, renamed
    Scions' monsters, 2026-12-15).
  - **Then only the columns it changes**, by their names in the table. A blank cell leaves that field alone.
    `*clear` empties it.
  - **Columns 1.14d's table lacks** stop the load with a message, except the engine's own: skills.txt's
    `Param9`-`Param20` (D2R's), kept beside the table for D2R's skillcalc names (`par9`, `pa10`-`pa20`, and
    `ln91`/`dm91`, `ln21`/`dm21`, `ln43`-`ln92`, `dm43`-`dm92` over them) when a mod's skillcalc.txt adds those
    rows (engine/patches/0022); and D2R's `diablocloneweight` in uniqueitems.txt, weapons.txt, armor.txt and misc.txt,
    what selling such an item to a vendor brings Diablo's clone (see "Events" below; engine/patches/0105); and D2R's
    treasureclassex.txt `ConditionCalc`, a condition on a class (engine/patches/0106): a class whose condition is 0
    for a drop is left out of the class naming it, with its chance, and drops nothing when reached first. The
    conditions read are `cond('Difficulty', normal|nightmare|hell)`, `cond('Desecrated')` (the dropper's area
    terrorized), `cond('IsDesecratedZonesEnabled')`, and D2R's Herald tests (0: no Heralds), with numbers, `( )`,
    `* / + -`, comparisons, `!` and `?:`. A class may name one defined after it, as D2R's tables do (1.14d's names
    none after it).
    D2R's monstats.txt number columns (engine/patches/0218, `kIntColumns` in engine/platform/Mods.cpp):
    `nopreventmonsterheal` (1: Prevent Monster Heal doesn't take the monster; without the column, 1.14d's Uber
    bosses), `CannotHerald` (1: never a Herald), `CannotDesecrate` (1: keeps its level in a terrorized zone) and
    `ShieldBlockOverride` (1: blocks without a shield, as `NoShldBlock`; 2: never blocks). D2R's difficultylevels.txt
    `MonsterFireEnchantExplosionDamagePercent` (engine/patches/0219): the percent of `MonsterCEDamagePercent`'s damage a
    Fire Enchanted monster's death explosion deals (without it, 1.14d's 75, 67 and 12.5). D2R's skills.txt `localdelay`
    (engine/patches/0220): the skill's own cooldown in frames, beside the shared `delay`; charstats.txt
    `MinimumCastingDelay`: the least a player's delay or cooldown lasts. D2R's skills.txt `alwayshit` (no to-hit roll,
    block or dodge for the skill's melee hits) and `prgchargesconsumed` (the charges a finishing skill takes; the rest
    stay), monstats.txt's `numunderlings` (engine/patches/0242: a bound summoner's raised or spawned underlings are the
    player's, at most that many), and `KeepCursorStateOnKill` (engine/patches/0236: the selected unit's death while the button is held keeps
    the button's state), `ContinueCastUnselected` and `ClearSelectedOnHold` (engine/patches/0238: the held skill goes on at
    the cursor with no target; a press lets the hover go). monstats2.txt's `SpawnUniqueState` (engine/patches/0230): a state, by its row, every monster of the class
    gets when it spawns, for D2R's `SpawnUniqueMod` (its `hidedead` unique mod turns on the `hidedead` state; with
    `hide` set on the state, the summon's dead body isn't drawn, selected or targeted). And monstats.txt's
    `HitMaxLifeDrain` (engine/patches/0311): the whole points of a player's maximum life the monster's melee hit takes
    for good when it lands (not when blocked, dodged or missed), as Diablo's Black Death takes one; never while the
    player's maximum or its base would fall to it or below. Blank or 0: none. And charstats.txt's
    `TwoHandedOffHandRestrictItemType` (engine/patches/0252), an item type code: the class holds a two-handed melee
    weapon in one hand, beside an off-hand item of that type only (D2R's Warlock: `grim`); a bow, crossbow or other
    two-handed weapon that isn't melee still takes both hands, and the weapon's damage stays two-handed. Blank: 1.14d's rule.
  - **A key the table lacks adds a row** at the end, its other fields blank (monstats.txt's `hcIdx` left blank is
    numbered by the engine, one past the row before; levels.txt's `Id` and lvlprest.txt's `Def` likewise). Other
    tables reach an added row by its name at its own row number: 1.14d's monstats.txt names cr_lancer8 twice, so
    1.14d's names after it reach the row before (kept as stock), and without engine/patches/0026 so did every
    monster a mod added (the Warlock's Summon Goatman raised a suicide minion). A `*remove` column set to `1` removes
    the row. Rows the game refers to by number (items, monsters, levels, skills) shift when one before them is
    removed, so removing is for tables that refer to rows by name.
  ```
  code	cost	namestr
  hp1	999	hp5
  ```
- **Copy a named row** with a `*copy` column. Put the new key first and the source key under `*copy`.
  The source must already exist exactly once, including changes made earlier in the load order or on earlier
  lines. Later edits to it do not affect the copy. Blank fields inherit, and `*clear` empties a field.
  The engine assigns a fresh `hcIdx` for monsters, `Id` for levels and `Def` for level presets unless you set one.
  Check any other IDs and links yourself. A copy cannot replace an existing key, remove a row or use `*row`.
- **Adjust an integer** by writing `*add:Field` or `*pct:Field` in the header. The first adds a signed amount.
  The second multiplies the current value by the given percentage and rounds toward zero. Both read the value
  after earlier patches and columns on the same line. A blank operand skips the change. The current value,
  operand and result must be signed 32-bit decimal integers. Use a plain column to initialize an empty field.
  Table-specific limits still apply, such as the range a byte can hold.

  For example, give ordinary Fallen a separate drop table in Normal. In
  `patches/base/treasureclassex.patch.txt`, copy the shared class, clear its upgrade group and halve its
  NoDrop weight. This changes the weight, not necessarily the drop probability by the same factor.

  ```tsv
  Treasure Class	*copy	group	*pct:NoDrop
  Fallen Cache	Act 1 H2H A	*clear	50
  ```

  In `patches/update/monstats.patch.txt`, point the Fallen at the new class and add five to its Normal
  experience field. Other monsters that use the original class keep its drops.

  ```tsv
  Id	TreasureClass1	*add:Exp
  fallen1	Fallen Cache	5
  ```

  The complete example is in `tests/mods/test-tables`. Use `-modlog` to check the results in `ModMerged`.
- **Merging is by field.** If one mod sets a sword's damage and another its speed, both changes stay. Only when two
  mods set the same field of the same row to different values does the later one win, and that is reported.
- **Three stages**, as in Factorio:
  - `base`: a mod's own content;
  - `update`: changes to other mods' content;
  - `final`: compatibility patches and balance passes that must see everything else.
  Every mod's `base` patches apply, in load order, before any `update` patch, and every `update` before any `final`.
- **A whole `<table>.txt`** in a mod (`data/global/excel/<table>.txt`, the classic way) replaces the player's table
  through the file lookup; the patches then apply over it.
- **How it loads.** When any mod in the profile has a patch table, the game loads every table from its `.txt`, in
  memory, through Blizzard's own text path (`DATATBLS_LoadFromBin` 0; 1.14d's `-txt` still uses the `.bin` data). Each
  patched table is merged just before it's parsed. Parsing every table fills the link tables a text table's
  columns resolve through (sounds, states, item types, stats), and the calc expressions compiled from the text
  replace the `.bin` code (`itemscode`, `skillscode`, `misscode`, `skilldesccode`). Nothing is written to disk.
  The client reads `sounds.txt` itself, for its sound table; a mod's patch to it is merged there too
  (engine/patches/0008-mod-sounds.patch), so a sound a mod adds has the same number in both. Its files are WAV,
  served from the mod's `data\global\sfx` like any other file.
  `-txttables` loads the tables this way without patches, for classic mods' whole tables. With every table read so,
  all 14 replay cases match stock 1.14d, the table dump included (`IBLIS_TXT_TABLES=1`, the same switch for the
  replay harness). Without a patch table or `-txttables`, the tables load from the `.bin` files as in 1.14d.

## Classes

A mod adds a player class with two things, in the same order when it adds several:

- **A manifest entry**: `"classes": [ { "name": "Test Class", "base": "necromancer", "description": "…" } ]`. `name`
  is what the game shows (create screen, character list, character screen, ears); `description` is the create
  screen's line under it. `base` is one of the seven stock classes: the new class uses its figure and sounds on the
  create screen, its preview in the character list, its skill tree panel, tab positions and skill icon file, its
  inventory layout, its voice lines and sounds, and its row in the lists that have one entry per stock class
  (attack speed, weapon frame bonuses, Anya's class reward, the Uber minions' choice of target, male or female
  titles), until the class brings its own.
- **Table rows**, as patch tables: a `charstats.txt` row (stats, start skills and items), a `playerclass.txt` row
  (its code, for `skills.txt`'s `charclass` and the item tables) and a `plrtype.txt` row (its animation token; the
  base's token reuses the base's art).

Classes are numbered in load order after 1.14d's seven (the first is class 7). The game stops with a message when
`charstats.txt`'s rows and the manifests' classes don't add up. The limits now: 32 classes in all, and figures on
the create screen for at most eight.

- **The create screen** (the owner's ruling, 2026-12-05): a class with `"figure": true` in its manifest entry stands
  on the create screen beside the stock seven, as the Warlock does. Every other class a mod adds is in the "Classes
  classes" list: a button above Exit that opens a list upwards, five rows at a time (with more classes, the last row
  turns the page). Hovering a row shows the class's name and description, picking it chooses the class as clicking
  a figure would, and the button then shows its name (engine/patches/0013-class-list.patch). One click on a row does
  it, "Next page" included, even where the row stands in front of a figure (0071, 0364).

- **In the game's code** the class count is `DATATBLS_GetPlayerClassCount()` (charstats.txt's rows; also the "no
  class" value, as in D2R) and, in the menus, where the tables aren't loaded yet, `IBLIS_ModClassCount()`.
  `IBLIS_ModClassBase(nClass)` gives the stock class to use where a list has seven entries.
- **Saves** keep 1.14d's format: the class byte is the class id, and the skill section is padded to the header's
  length for a class with fewer skills than the stock classes' 30. A stock class's save is byte for byte 1.14d's.
- **Its own art**, each optional, in the manifest entry's `"art"`:
  - `"token"`: the two letters of its `data\global\chars\` folder (the same as its plrtype row's), for the
    character list's preview; in the game the plrtype token alone decides.
  - `"createScreen"`: the common start of its eight create-screen cel files, as the Sorceress has them
    (`…nu1`, `nu2`, `fw`, `nu3`, `bw` and the overlays `fws`, `nu3s`, `bws`).
  - `"skillIcons"` and `"skillTree"`: its skill icon file and skill tree panel, as names under `data\global\ui\`
    (`Spells\\WaSkillicon`), at most 29 characters.
  - `"sharedSkillIcons"` (engine/patches/0438-shared-skill-icons.patch): a file for the skills of no class (Attack,
    the scrolls and books of Identify and Town Portal, a mod's own skills of no class), drawn for this class's players
    in place of `Spells\\Skillicon`, whose frame order it keeps (each skill's skilldesc `IconCel`). Without it, the
    shared file as before; other classes' players always see the shared file. Since 0438 a skill of no class is drawn
    from the shared file even when a mod adds classes (before, `SKILLS_GetClassIdFromSkillId`'s 7 for "no class" named
    the first mod class, and its `skillIcons` file drew them).
  - Its animations' records go in `animdata\*.txt` (below).
- **A spellbook panel** (`"skillPanel": "spellbook"`, engine/patches/0063-spellbook-panel.patch): the skill panel shows,
  as Diablo's spellbook does, the skills the player has that belong to no class and that skilldesc.txt puts on a page,
  each at its page, row and column, in place of the class's own skills. For a class that learns its skills another way
  (the Darkening's Diablo classes learn spells from books). Without it, or with `"tree"`, the class's tree as before.
  With Diablo's book art too (engine/patches/0064-diablo-spellbook.patch; `"art"` `"spellBook"`, the 320 x 352 book,
  `"spellBookTabs"`, its four tab images, and `"spellBookIcons"`, small icons numbered as the skills' `IconCel`), the
  panel is Diablo's spellbook instead: four pages of seven, each skill in its skilldesc page and row with its icon, name,
  "Level N" and "Mana: N" (or "Skill" for one that costs no mana or is at base level 0); clicking a skill makes it the
  right hand's, clicking a tab turns the page. `"ownSkill"` (a skills.txt name, engine/patches/0067-own-skill.patch)
  puts the class's own skill in the book's first square (page 1, row 1) whatever its skilldesc row, and nowhere else:
  a skill one class has as its own and other classes learn (Hellfire's Search) keeps its skilldesc square for them.
- **Its sex** (`"male": true` or `false`; engine/patches/0289-mod-class-male-no-arrows.patch): for its titles and the
  lines about its players. Without it, the base class's.
- **Diablo's character sheet** (`"characterPanel": "diablo"`, with `"art"` `"charSheet"`, Diablo's 320 x 352 char.cel,
  and `"charButtons"`, its charbut.cel: the level-up button, then each attribute's button up and down;
  engine/patches/0068-diablo-sheet.patch): the character panel shows Diablo's sheet inside its frame, with Diablo II's
  numbers in Diablo's boxes: name, class, level, experience, next level, gold; Defense as the armour class, the right
  hand's chance to hit (against a monster of the player's level) and damage; magic, fire and lightning resistance
  ("MAX" at the cap); Strength, Magic (Energy), Dexterity and Vitality, base and now; the stat points, whose buttons
  cover the "now" column while there are points, as Diablo's do; Life and Mana, max and now. A button spends a point as
  the panel's own does (with Shift, all). `"panel"`, or no key, keeps Diablo II's panel.
  A place can show the sheet to every class instead (below, "The interface by place").
  Diablo's screens (this sheet and the spellbook above) are drawn alone, with none of Diablo II's panel art or
  border frame around them (engine/patches/0077-diablo-screens-unframed.patch).
- **No skill points** (`"skillPoints": false`, engine/patches/0056-class-skill-points.patch): the class gets no skill
  points from its levels or from the quests that give them (the Den of Evil, Radament's book, Izual), for a class that
  learns its skills another way, as the Darkening's Diablo classes learn spells from books. Without it, or with
  `true`, it gets Diablo II's.
- **Diablo's spell mana** (`"spellManaPercent": 50`, engine/patches/0312-diablo-spell-mana.patch): the share of a
  skill's mana cost the class pays, after the row's cost and before its `minmana`, as Diablo's Sorcerer pays half and
  its Rogue and Monk three quarters. With it, and for skills.txt rows that give the engine's `ManaWhole` (1: the
  row's cost at a level in whole points, the fraction dropped, for a fall of half a point a level) or
  `ManaCharLevel` (points of mana a character level adds, as Diablo's Healing's 2), every cost the game works out
  (the check before a cast, what it takes, the description, Diablo's spellbook) is the same, `minmana` included.
- **Walking in towns** (`"townWalk": true`, engine/patches/0308-town-walk.patch): the class walks in a town when told
  to run, with its town walk; outside towns it runs as any class. Diablo has no run, and its players walk through
  Tristram with their town walk, so the Darkening's Diablo classes say it.
- **Its speeds in towns** (`"townWalkStep"` and `"townRunStep"`: milliseconds, 40 to 4000;
  engine/patches/0439-class-town-steps.patch): in a town whose place sets no `walkStep` or `runStep` of its own (Diablo
  II's towns), a player of the class steps as a place's `walkStep` and `runStep` have him (2 x 2 sub-tiles in that
  many milliseconds, below), and with `"townRunStep"` a `"townWalk"` class runs there, drawn with its town walk (0371).
  A place's own steps come first. Without the keys, Diablo II's town speeds and 0308's walk.
- **Mirrored Blades' swings and weapon copies** (`"mirrorModes": ["S3", "S4"]`,
  engine/patches/0278-mirrored-blades.patch): two player modes (not SC, DD or SQ) whose art draws D2R's two swings of a
  skill with client start 57 (Mirrored Blades' A1 and A2). The cast's sequence plays the cast mode; the class is drawn
  with the mode of the swing the client start picked, and its components S5 to S8 with the look of the weapon held
  (items' gfx code, the right hand's, else the left's), the first as many as the cast has copies (calc5 less one, at
  most cltcalc2). Give both modes' COFs and animdata the sequence's frame count for each weapon class. The Resurrected
  mod's Warlock says it.
- **Weapon outline by state** (`"hexOutline": {"indices": [139, 143, 155], "hexbane": [63, 81, 85], ...}`,
  engine/patches/0280-hex-outline.patch): the palette colours of the outline the class's weapon art draws, and per
  state (states.txt's name) the colours they become while a unit of the class has it; the first listed state the unit
  has wins. Applies to the right- and left-hand weapon layers and the Mirrored Blades copies, through the item's own
  colour table, not to shields or an off-hand book. D2R colours the Warlock's weapon outline by his hex this way; the
  Resurrected mod's Warlock says it.
- **Charges at the class's own level** (`"chargesAtOwnLevel": true`, engine/patches/0325-diablo-staves.patch): a
  charged skill (an item's charges) casts at the player's own level in that skill, with his items' bonus to it, at
  least 1, in place of the charges' level. Diablo casts a staff's spell at the player's level in it, so the Darkening's
  Diablo classes say it.
- **Items named after their charges** (the string `IblisChargedNameJoin`, engine/patches/0325-diablo-staves.patch): when
  a mod's strings have it (the Darkening's is " of "), a normal or magic item with a charged skill and no suffix is
  named its name, that string and its first charged skill's name: Diablo's "Short Staff of Firebolt".
- **Bows without arrows** (`"bowsNeedNoArrows": true`, engine/patches/0324-diablo-arrows.patch): the class's bows and
  crossbows shoot with no quiver and spend nothing; Diablo II's arrow missile flies. Diablo's bows need no arrows, so
  the Darkening's Diablo classes say it; Diablo II's classes still need theirs.
- **A belt without a belt** (`"belt": 1`, engine/patches/0082-diablo-belt-eight.patch): the belts.txt row (0 to 6)
  the class's belt is while it wears none, in place of Diablo II's row 2 (four slots): its slots, where a potion goes
  when it is picked up or shift-clicked, and what falls out when a belt comes off. Diablo has no belts, its eight
  slots always there, so the Darkening's Diablo classes say 1 (the sash's eight). A belt worn still counts as in
  Diablo II.
- **Mana on top of Energy** (`"manaAdd": 35`, engine/patches/0091-class-mana-add.patch): mana a new character of the
  class has on top of its Energy (halves allowed). Diablo II starts every class with mana equal to Energy, Diablo
  some with more: its Sorcerer has twice his Magic, so the Darkening's says 35 on top of 35 Energy. Its gains per level
  and per point stay charstats.txt's (ManaPerLevel, ManaPerMagic); life needs no key, charstats.txt's hpadd says it.
- **Its own experience table** (`"experience": [0, 2000, 4620, ...]`, engine/patches/0092-class-experience.patch):
  the experience each level starts at, level 1's 0 first, as a column of experience.txt is; the list's length is the
  class's top level (2 to 99). Without it a class past Diablo II's seven reads the Amazon's column, as 1.14d does. The
  Darkening's Diablo classes give Diablo's table, to level 50.
- **Diablo's kill experience** (`"experienceRule": "diablo"`, engine/patches/0093-class-experience-rule.patch): a kill
  gives a player of the class the monster's experience x (1 + (its level - the player's) / 10), none below 0, as
  Diablo's does, in place of Diablo II's level-difference tables and experience.txt's ExpRatio. Items' extra experience
  and Diablo II's parties still apply. Without it, or with `"diablo2"`, Diablo II's rule.
- **Whole-sprite classes** (`"sprite": "whole"`, engine/patches/0014-whole-sprites.patch): the class is drawn as
  one figure per mode and direction, as Diablo I draws its heroes, instead of Diablo II's layers. Its COFs have one
  layer, the torso (`TR`), and that layer's files are named by the body armour's weight (`lit`, `med`, `hvy`, from
  the armour's `Torso` column) in every mode, death included, and with a shield in either hand by that weight's
  shield set (`lis`, `mes`, `hvs`): `DWTRlisA11hs.dc6` is a Darkening Warrior in light armour with a shield,
  attacking with a one-handed swinging weapon. The weapon class comes from the item as for any class.
- **Which figure for which weapon** (`"weaponSets"`, engine/patches/0430-class-weapon-sets.patch): art drawn as whole
  figures has one per kind of weapon, where Diablo II's items name a grip: `{"axe": "2hs", "bow": "bow", "xbow": "bow"}`
  gives, by item type (itemtypes.txt's code, with the types under it; the first that fits), the weapon class whose
  figures show it, for every game's and mod's items. A type not named goes by the item's own weapon class. A class drawn
  in Diablo II's parts needs none: an item shows on it by its `alternateGfx`, so give a mod's items one of Diablo II's.
- **DC6 files for units**: a player, monster, object or missile sprite that a mod brings as a `.dc6` and that no mod
  brings as a `.dcc` is read as the `.dc6` (Diablo II itself reads `.dcc` for nearly every unit). That is how whole-body
  sprites, which are already cut frame by frame, come in.
- **Component roles** (`"art"` `"components"`, engine/patches/0145-component-roles.patch): for a class drawn from
  art made for another body, as the Scions' sprites are mercenary art whose weapon and shield pieces sit on spare
  component slots, a tab-separated table (`Mode`, `WClass`, `Component`, `Role`, `Tokens`) says per animation and
  component where its token comes from: `body` (the body armour's weight: `Tokens` lists the light, medium and heavy
  tokens, `LIT,MED,HVY`, a missing heavier one taking the one before; a helm slot can list `FHM,GHM`; after a `;`, the
  same with a helmet worn, `LIT,MED;LIH,MEH`, engine/patches/0151-helmet-looks.patch), `weapon` (the
  weapon held), `right` and `left` (the weapon in that hand, for a class that holds two), `shield`, or `none` (not
  drawn); the token of a weapon or shield role is the item's look (items' gfx code, `ssd`, `buc`), and a component with
  nothing in its hand is not drawn. A row with Component `*` and Role `mode` draws and times an animation the art lacks
  with another (`KK 1HS * mode A1`: the kick with the attack); the COF and its animdata record are both looked up under
  that mode. A component the table doesn't list for an animation isn't drawn; a class without the table is drawn as
  before. The character list's preview has no items, so it shows the body only.
- **Equip lock** (`"equip"`, engine/patches/0146-equip-lock.patch): `{"1hs": ["axe", "ssd", ...], "1ht": [...], ...,
  "shields": ["buc", ...]}`, the looks (gfx codes) the class may wield in each weapon class (a two-handed weapon by its
  two-handed class, others by their one-handed one) and the shields it may wear. Any other weapon or shield is shown in
  red and can't be equipped, as an item the player lacks the strength for (the item's text doesn't say why). Without
  `"equip"` the class may use whatever its stats allow. The Scions' packer writes each class's lists from the looks
  its art has.
- **Two weapons** (`"dualWield": true`, the same patch): the class may hold a one-handed weapon in each hand, as the
  Barbarian does (1.14d's three checks: `UNITS_CanDualWield`, `INVENTORY_CanItemsBeWieldedTogether` and the item
  mode's two-weapon flag). Its weapon class still comes from the right hand's weapon, so its art draws the left one with
  a `left` role.
- **Each hand to its kind** (`"fixedHands": true`; engine/patches/0370-fixed-hands.patch): a weapon goes only in the
  weapon hand (body locations 4 and 11, the swap's too) and a shield only in the off hand (5 and 12), as the
  Darkening's owner ruled for Diablo's classes (2026-12-15), which don't dual wield; Diablo II lets either hand take
  either while the other is empty. D2Common's INVENTORY_CanEquipItemAtBodyLoc, which the client's cursor and the
  server's equip both ask.
- **An off hand for its throws** (`"throwOffhand": "cata"`, an itemtypes.txt code; engine/patches/0172-throw-offhand.patch):
  the class holds a throwing weapon or potion as a bow is held with its quiver. Beside a throwing item the other hand
  takes nothing or an item of that type, and that type goes beside nothing or a throwing item; a second weapon, a
  second throwing item or a shield is refused, and placing one swaps the other hand's item to the cursor as the game
  does for a bow. The class's art draws the throwing weapon in both hands (its `right` and `left` roles) while the
  other hand holds no weapon. The Scions' Berserker holds his catalysts so.
- **Its thrown weapons refilled** (with `throwOffhand`; engine/patches/0182-throw-refill.patch): the
  item_replenish_quantity such a player has beyond his equipped throwing weapons' own (from a passive skill, unlayered
  or, with passiveitype, in the thrown weapons' layer as the masteries keep theirs; or from the off-hand item) adds one
  to each stackable throwing weapon in his hands every 2500 / that value frames (at least 25), as the weapon's own
  stat refills it. Iblis: Scions' War Machine refills this way.
- **Its voice and body sounds**: `"soundPrefix": "warlock"` plays, in place of each base-class sound named
  `<base>_x` (necromancer_hit_1, necromancer_cantcarry_1, necromancer_act1_complete_andariel), the row named
  `warlock_x` when the sound table has one (the mod adds those rows in `sounds.txt`); the rest stay the base's
  (engine/patches/0009-mod-class-voice.patch). It covers the get-hit, death and event sounds and the spoken lines.
  A sound not named for the base, its footsteps (heavy_walk_dirt_1 and the rows after it, by floor, walk and run), is
  the row named with the prefix before the whole name (warlock_heavy_walk_dirt_1) when there is one; give the whole
  block in 1.14d's order, as a footstep's floor is a row after it. A row of `Volume` 0 silences a sound.
- **Its skill tab names**: `"skillTabs": ["KEY1", "KEY2", "KEY3"]`, the string keys naming skill pages 1 to 3 (from
  any string table or a mod's `strings/*.json`). The skill tree draws each over the word "Skills", page 3 on top as
  the stock classes have it (engine/patches/0007-class-skill-tabs.patch). Without it the tabs are blank.
  A page whose key is `""`, in a class that names another, is one it doesn't have (engine/patches/0287-skill-tree-pages.patch):
  its tab can't be clicked and has no hover text, so its skill tree art should leave the tab out. The Darkening's Warrior,
  Rogue and Monk have two trees so.
- **Its skill tree's close button**: `"skillTreeClose": ["middle", "left", "middle"]`, the column (left, middle or
  right) of the bottom-row square the skill tree art leaves for the close button, on pages 1 to 3. 1.14d places it by
  class; without this the class's buttons go where its base's art has them (engine/patches/0028).
- **Experience** has one column per stock class in `experience.txt`; a new class levels by the first (Amazon), as
  1.14d does for a class id outside the seven. 1.14d's columns are all the same.
- **Not yet:** the Battle.net and TCP/IP screens (their class lists and ladder buttons have seven entries), the
  class's own inventory layout, and class-only checks written against a stock
  class id (an Assassin's claws, a Barbarian's two-handed swords; his two weapons a class gets with `"dualWield"`), which a new class doesn't get from its base.

## Places outside the acts

A mod adds a level that belongs to no act's chain (the Darkening's Tristram, a guild hall, a test town) with table
rows and a manifest entry (engine/patches/0015-places.patch; framework step D3 in docs/DARKENING.md):

- **A levels.txt row** (`patches/base/levels.patch.txt`, keyed by `Name`), with `Id` left blank: the engine numbers
  each added row after 1.14d's 136 (the "Expansion" line is not counted). `Act` names the act the level is loaded
  with (0 to 4); its other columns are levels.txt's own (tiles, size, monsters, `LevelName`, `EntryFile`).
  `EntryFile` names the picture shown on entering ("Entering ..."); `@` and a string's key instead shows that string,
  written in the game's large font (0519), and an empty one shows nothing.
- **What its map is made of**, as for any level: a preset level (`DrlgType` 2) has a `lvlprest.txt` row whose
  `LevelId` may be the level's `Name` (the engine puts the number in) and whose `Def` is left blank (numbered the
  same way); a maze or an outdoor level uses those tables. A maze's `lvlmaze.txt` row may name the level in its `Level`
  column too. A level with no entrance of its own is entered at its middle, or on the nearest open ground
  (engine/patches/0507-level-open-ground.patch); one with no map at its middle, as most mazes, at the end of it farthest
  from the middle, always the same for a seed (engine/patches/0509-quest-places.patch).
- **Its light** is the levels.txt row's `Intensity`, `Red`, `Green` and `Blue` (all colours 0: the act's own). Act II's eclipse
  is 32, 0, 30, 243. Lava is drawn at full brightness whatever the light; `"lavaGlow": false` in the place's manifest entry
  gives it the level's light, as the ground has (engine/patches/0508-dark-lava.patch).
- **A manifest entry**:
  `"places": [ { "level": "Iblis Test Town", "from": "Act 1 - Town", "way": "portal", "town": true } ]`.
  `from` is the levels.txt `Name` of the level the way in stands in, in the same act. The first player there opens
  it: a red portal beside him, with its partner in the place leading back, which stays for the game. A place's
  `"wayInAt": [[x, y], ...]` (engine/patches/0434-way-in-at.patch) puts it on a fixed spot of `from` instead: one
  spot per map `from` may pick (its lvlprest.txt File1, File2 ...: the Rogue Encampment's TownN1, TownE1, TownS1,
  TownW1), in sub-tiles from that level's corner, the nearest free sub-tile to it; a map with no spot listed, or a
  level that is no single preset, keeps the portal beside the player. The log's "way in opened" line names the map.
  `"wayInPieces": [832, 833]` with `"wayInPieceAt": [8, 8]` (engine/patches/0509-quest-places.patch) puts it on the open
  ground nearest that spot, in sub-tiles from its corner, of the first such map piece the level has (lvlprest.txt `Def`
  numbers or `Name`s, as a fixture's `pieces`), for a level laid out at random; `"wayInPieceNear": 811` takes the one nearest the
  level's first piece of that `Def` instead (engine/patches/0513-pieces-near.patch).
  `town` makes
  the place a town: no fighting, as in the acts' towns. `"fromOpen": false` keeps the way in shut until a quest
  opens it (the native `WayInSet`; engine/patches/0118-quest-exits.patch, docs/QUESTS.md Q3). `"wayInShut":
  "<objects.txt Name>"` is what stands there while a quest has it shut but showing (`WayInSet` 2;
  engine/patches/0515-way-in-shut.patch): any row, with its own `object.operate` behaviour if a click on it should do
  something. When the way opens, the engine waits for its operating frames if it is playing them (`ObjectSetMode` 1),
  takes it away and puts the portal in its place; after those frames the portal stands open at once, else it plays its
  own opening. A row whose opened mode (ON) looks like the open portal therefore turns into it unseen.
- **The HUD by class** (engine/patches/0374-hud-by-class.patch): the HUD's screens, `"controlPanel"`,
  `"controlBulbs"`, `"controlButtons"`, `"charSheet"`, `"charButtons"` and `"inventoryTable"`, follow the player's
  class, not the place. A class whose manifest entry says `"ui": "diablo"` (or `"d2"`, the default) sees its mod's
  everywhere, Diablo II's acts too; every other class, the stock ones included, sees Diablo II's everywhere, a Diablo
  place too. What follows of these screens "in a place" now holds for such a class wherever it is. The quest log,
  the quest box and the stores' box stay the place's, for every class.
- **The interface by place** (engine/patches/0075-ui-by-place.patch): a place whose entry says `"ui": "diablo"` shows
  every class, the stock ones too, the screens its mod's manifest names in `"uiArt"`, while the player is in that
  place, and Diablo II's own elsewhere. So far there is one screen, the character sheet, with `"uiArt"`
  `{ "charSheet": ..., "charButtons": ... }` (the art and the sheet as `"characterPanel": "diablo"` above). A
  class's own `"characterPanel": "diablo"` still shows it everywhere.
  `"controlPanel"` (Diablo's panel8.cel) and `"controlBulbs"` (p8bulbs.cel, the empty flasks) put Diablo's
  control panel at the bottom of the screen, centred, in place of Diablo II's, with nothing of Diablo II's control
  panel drawn (orbs, belt, skill buttons, mini panel, stat and skill buttons, help buttons). Its flasks fill with life
  and mana as Diablo's do, and the world is drawn down to the screen's edge beside it
  (engine/patches/0079-diablo-control-panel.patch). Its eight belt slots hold the belt's first two rows (slots 0 to
  7): a left click picks up or puts down an item, a right click uses it, and the mouse over a slot names its item;
  clicks elsewhere on the panel do nothing, the inventory's own included (engine/patches/0080-diablo-belt.patch,
  0082-diablo-belt-eight.patch). The keys 5 to 8 use slots 4 to 7 as Diablo's do, whatever Diablo II binds to them
  there; 1 to 4 stay Diablo II's belt keys (0082). `"controlButtons"` (panel8bu.cel) gives its six buttons their
  held-down frames: CHAR, QUESTS, MAP, MENU, INV and SPELLS, let go over themselves, do what the mini panel's
  character, quest log, automap, game menu, inventory and skill buttons do; clicks on Diablo's panel reach it first,
  whatever panels are open (engine/patches/0083-diablo-panel-buttons.patch). While the player has stat points to
  spend and no panel is open on the left, "Level Up" stands above its left end with `"charButtons"`' plus button under
  it, which opens the character sheet (engine/patches/0084-diablo-level-up.patch). Its spell button shows the right hand's
  skill and opens or closes Diablo II's skill list for that hand, and the skills are checked as Diablo II's control
  panel checks them (engine/patches/0085-diablo-spell-button.patch). Its text area names what the cursor is
  over, or the item it holds (a portal with where it goes, a player with his level), centred on Diablo's rows, magic
  items blue and uniques and players gold (engine/patches/0086-diablo-info-box.patch). `"questTextBox"` (Diablo's TextBox.CEL), `"questTextFont"`
  (MedTextS.CEL) and `"questTextFontTable"` (a tab-separated table in the mod, with a header line and the columns
  code, frame and advance: for each character code 0 to 255 its glyph's frame, counted from 1, 0 for none, and how
  far the next character starts; a code left out is left out of the text) give the place Diablo's quest box: the
  texts of `QuestText` and `QuestScroll` scroll in it as Diablo's do (engine/patches/0131-diablo-quest-text.patch).
  `"questLog"` (Diablo's Quest.CEL), `"questLogPent"` (PentSpn2.CEL), `"questLogFont"` and `"questLogFontGold"`
  (SmalText.CEL, white and gold), `"questLogFontTable"` (as the quest box's table) and `"questLogTitle"`,
  `"questLogClose"` (string keys) give the place Diablo's quest log in place of Diablo II's, with the lines the mods
  send (`QuestLogSet`; engine/patches/0139-diablo-quest-log.patch).
- **Diablo's inventory** (`"uiArt"` `"inventoryTable"`, engine/patches/0087-diablo-inventory.patch): a tab-separated
  table in the mod with inventory.txt's columns for a 640 x 480 screen (the panel at x 320 to 640, y 0 to 352) and a
  `panel` column (the panel's art), one row per class: a stock class by its name (Amazon ... Assassin), a mod's class
  by its name or `anything:name` (`darkening:warrior`). In the mod's Diablo places the player's inventory uses his
  class's row: its art in place of Diablo II's panel, no empty-slot pictures, and its grid and slots where the row
  puts them, placed where Diablo's screens stand. The grid's size and the slots are the same as Diablo II's, so only
  where things are drawn and clicked changes. Diablo's panel has no close button (I, the INV button or Esc close it),
  and the gold button and the gold carried sit on the stone under the panel's left column (its x 337, rows 191 to
  209), with the gold button's label over it (engine/patches/0088-diablo-inventory-gold.patch).
- 1.14d's levels are untouched: the act ranges, towns and portals of levels 0 to 136 work as before, and a profile
  without places has nothing more to do. With `-modlog`, ModLog.txt notes each way that opens.
- Limits now: 255 levels in all (levels.txt's `Id` is a byte); a place's way in is a portal (doors and stairs are
  level links, the map generator's tables, docs/LIMITS_AUDIT.md); a place lies in its act, so the way in is in a
  level of the same act; what happens on dying there is not checked yet.

## Diablo I tile layer

A place can be drawn from Diablo I's own level art instead of Diablo II's tiles (engine/patches/0016-d1-tile-layer.patch;
framework step D4 in docs/DARKENING.md). Its `places` entry names three files:

```
"d1": { "map": "data\\global\\darkening\\levels\\oldtristram.d1lvl",
        "floors": "data\\global\\darkening\\tiles\\town_floor", "pillars": "data\\global\\darkening\\tiles\\town_upper" }
```

- **The map** (`.d1lvl`): `D1LV`, version 1, width and height in squares (uint32 each), then each square's pillar
  (uint16, 0xFFFF for none) and its Diablo I SOL byte, rows top first. A square is 2 x 2 sub-tiles from the level's
  corner; the level's levels.txt size is its squares in Diablo II tiles (2.5 squares a tile).
- **The pillars**, two cel files (DC6) with a frame per pillar: its floor (the bottom 32 rows), drawn under everything,
  and the rest, drawn with the units in depth order (a square's pillar after the units behind it and before the
  units on it). Each frame's offsets place it from its square's bottom corner. They are drawn in the level's palette
  as Diablo II's sprites are, lit as a unit on the square is.
- **Collision** comes from the squares' SOL: blocks walking, sight and missiles as Diablo II's sub-tile bits 1, 2
  and 4, in place of the plain floor tiles of the level's preset map, which gives Diablo II its rooms.
- **Its own palette** (`"palette"`, a `.d1pal`: the level's 256 colours as red, green, blue, then each colour's
  nearest in Diablo II's Act I palette; or a list of up to 16 of them, of which each game picks one for the level from
  its seed, the same on every side, as Diablo I's LoadRndLvlPal picks one of a level type's four) and **colour cycling** (`"cycle": [[1, 31]]`, up to four ranges each turned
  one step per 50 ms, Diablo I's tick: the Caves' lava). With SDL presenting the frame (the default), the pillars are
  drawn in the level's own indices, lit by Diablo I's light (16 levels, each colour's nearest at that brightness,
  computed from the palette; each pixel's level blended from its square's four corners' light, so the light changes across
  a square instead of in steps at its edges: engine/patches/0137-d1-smooth-light.patch), and shown in the level's colours; everything else (units, missiles, the HUD) in the
  game's (engine/patches/0017-d1-palettes.patch, engine/platform/SdlVideo.cpp). The frame is still one 8-bit
  picture: the palette layer keeps its own copy of the pillars it drew, and a pixel shows in the level's colours
  while it still holds its pillar's index. Without SDL (`-nosdl`, `-3dfx` ...) or with `-hudlayer` the pillars are
  drawn in their nearest Diablo II colours and lit as Diablo II lights a unit.
- **Arches** (`"arches": { "cels": "<a cel file>", "at": [[pillar, x, y, frame], ...] }`,
  engine/patches/0424-d1-arches.patch): Diablo I's dSpecial pieces, the part of a doorway, an arcade or a roof nearer
  than whoever stands on its square, drawn after him. Wherever the grid shows `pillar`, the square `x`, `y` from it
  (-8 to 8) gets that frame, both counted from 0; a later rule wins. The frames are placed as the pillars' are.
- **Light** (`"light": "diablo"` or `"hell"`, engine/patches/0427-d1-shade-tables.patch): the place darkens by Diablo
  I's own tables, made from its palette's ramps, and its units with it; `"hell"` gives colours 1 to 31 Hell's blood
  rule. Without it each colour is dimmed evenly, to the nearest of the palette. The palette must be laid out as Diablo
  I's are (ramps of 16, of 8 from 128 to 159).
- **Draw order** (engine/patches/0420-d1-square-order.patch): the squares are drawn one by one, as Diablo does. An
  object whose objects.txt `OrderFlagN` is 1 in its mode N is drawn under whoever stands on its square, any other over.
- **See-through walls** (engine/patches/0173-d1-see-through.patch): a generated level's squares can carry Diablo I's
  transparency regions (`IblisLevelRequest.pTrans`, Diablo I's `dTransVal`; 0 none). Each frame the engine marks the
  regions the local player sees, as Diablo I's `DoVision` marks `TransList`: every square within 10 of his own (his
  light radius), along a straight line from him that ends at the first square blocking sight (SOL 2), and that doesn't
  block sight itself, gives its region; region 0 never. A pillar whose SOL has the see-through bit (8) on a square of
  a marked region is drawn through Diablo I's `WallMask` (a checkerboard), and its floor piece's halves through
  `LeftMask` and `RightMask` where the SOL's bits 0x70 make it an arch's foot (1 or 3 the left, 2 or 3 the right), as
  Diablo I's render.cpp draws them; what was drawn there before shows through. The lines of sight are the engine's own
  (a straight line to each square of the circle), not Diablo I's crawl table, so a square at the edge of what he sees
  can differ. Only with the palette layer; without it (`-nosdl`, `-hudlayer` ...) the walls are drawn whole.
- **Its own map** (`"d1": { ..., "automap": "<an automap.draw behaviour>" }`, engine/patches/0309-d1-automap.patch): in
  place of Diablo II's automap, the place draws its own (engine/include/IblisModApi.h, `IblisAutomap`). On the client,
  every frame the local player is in the place, the behaviour is called to look (bDraw 0: his square in 256ths and
  his facing, to mark what he sees); and while the automap is open, again to draw (bDraw 1) with `DrawLine` and
  `SetPixel` in the place's own colour indexes, each drawn as its nearest Diablo II colour. It is given the level as
  the engine keeps it (squares, pillars, SOL) and the megatiles its level.generate gave (`pMegatiles` in the request,
  since 0309), so it reads nothing the server's thread may change. Since engine/patches/0629 it also gets the local
  player's unit id and the level's top corner in sub-tiles, so a `missile.move` behaviour running on the client can have
  the map mark squares for its owner alone. Diablo II's automap text (the level's name) stays.
  The Darkening's levels give Diablo's map.
- **Not yet:** the automap of a place drawn from a map (Old Tristram has Diablo II's).

### Generated levels and exits

A place's grid can be made by the mod's native code instead of read from a map (engine/patches/0021-d1-generated-levels.patch;
framework step D6): `"d1": { "generate": "<a level.generate behaviour>", "param": "any text", "floors": ..., "pillars": ... }`.
The behaviour (engine/include/IblisModApi.h, `IblisLevelRequest`) is given the level, the place's `param` and the game's
seed, and writes the size (at most 256 x 256 squares), each square's pillar and SOL, and the squares its exits stand on;
since 0173 also each square's see-through region (`pTrans`, zeroed; check `nSize` covers it: an older engine has none).
It runs when the place is first needed in a game, on the server and on each client, and must depend only on what the
request gives it (the engine keeps one grid per level and seed). With `-modlog` each made level is logged with its seed
and a hash of its grid. The place's levels.txt and lvlprest.txt rows still give it a preset map as large as its biggest
grid (all plain floor; the squares give the collision). A behaviour reads the profile's files with `ReadFile`
(the last mod that has a file wins), and a place may name another mod's art.

`"exits": [ { "to": "<a place>" }, ... ]` are a place's ways to other Diablo I places in its act: Diablo I's stairs.
A generated place's behaviour says where each stands; a place drawn from a map gives it, `{ "to": ..., "at": [x, y] }`
in squares. Each is a linked pair of permanent portals, one on the exit's square and its partner on the square of the
target's exit leading back, opened the first time a player is in either place and kept for the game. An exit to a
place with no exit back stays closed (the log says so), and so does `{ "to": null }`, an exit the place has but
that leads nowhere yet (its index still counts: a generator numbers its exits by the list). By default the pair is drawn as red portals; Diablo I's stairs
themselves are in the pillars. A place's `"playerLight": N` (engine/patches/0336-d1-player-light.patch) gives the local player's light radius there in
squares, 1 to 15, two sub-tiles each, plus his items' light radius (counted in squares there, engine/patches/0376, the whole kept to 6 to 31 sub-tiles), up to 31 sub-tiles (Diablo II's 13, capped at 18,
elsewhere): the Darkening's dungeons give Diablo I's 10. In such a place an object's light (objects.txt `LitN`, a diameter in sub-tiles) may reach past Diablo II's 18 sub-tiles, up to 31 (0376). A place's `"unlitMissiles": true`
(engine/patches/0352-unlit-missiles.patch) draws missiles there at their art's own brightness, as Diablo I draws all
but a few, not by the light where they are; a mod's top-level `"litMissiles": ["row", ...]` names missiles.txt rows
still drawn lit in such places (Diablo I's acid puddle, for one). A place's `"lightThroughWalls": true`
(engine/patches/0353-light-through-walls.patch) lights it as Diablo I does: every light reaches each cell within its
radius by distance alone, walls and what is behind them included, where Diablo II's light stops at walls and leaves
them dark. A place's `"brightestLight": true` (engine/patches/0368-brightest-light.patch) has overlapping lights take
the brightest of them in each cell, as Diablo I's DoLighting keeps each square's brightest, where Diablo II adds them
up to full (near a few braziers a Diablo I room was lit full well past the player's own light). A place's `"exitsAs": "stairs"` (engine/patches/0134-diablo-stairs.patch) makes its
exits Diablo I's stairs: their portals are neither drawn nor lit and block nothing, and a player takes one by walking
onto its square or to one sub-tile from it (a player is two sub-tiles wide, and Diablo I's doorways one square), as
he would by operating the portal; he comes out on the partner's square, and isn't taken back until he has walked
off those stairs (engine/patches/0164-d1-stairs-arrival.patch; before it, standing still there 3 seconds, the portal's
own time, took him back). `"exitsAs": "portals"` is the default. In such a place one exit can still be a red portal: its `"as": "portal"` (engine/patches/0158-d1-exit-as-portal.patch)
leaves it drawn, lit and taken by a click as any portal (`"as": "stairs"`, the place's default, changes nothing). For
Diablo's red portal on level 15 to Lazarus's lair.

In such a place an exit can be named as Diablo's trigs.cpp names its stairs (engine/patches/0144-d1-stairs-hover.patch):
`"label"`, a string-table key, with `"labelValue"` for its `%i`; `"pieces"`, the pillar numbers (Diablo's dPiece
less one) that show it; `"reach"`, 0 to 4 more squares east of the cursor's that are looked at too (Diablo's caves
stairs down: 2); and `"near"`, 0 to 16: when set, only squares fewer than that from the exit's own, across and down
(Diablo's `dx < 4 && dy < 4`). When nothing else is under the cursor and its square (or one `reach` east of it) shows
one of an open exit's pieces, Diablo's info box shows the label and a left click walks the player onto the exit, as
Diablo's click on a stair does. An exit with a label and no pieces is named on its own square only.

A place drawn from a map can name `"squareSets"` (engine/patches/0148-d1-square-sets.patch): `{ "name": [[x, y,
pillar, SOL], ...] }`, at most 32, a pillar of -1 for none. A `quest.event` behaviour's `QuestSquares(level, name, in)`
puts a set in or takes it out, as Diablo's TownOpenHive and TownOpenGrave put other pieces on Tristram's squares and
T_Pass3 leaves a town warp's closed tile out: its squares take its pillars and SOL (the map's own again when out, where
no later set that is in names them), drawn and walked so at once, and the game's players are told; a player joining
is told how every set stands. A map place is one for the whole process, so the last word holds for every game in it:
a mod sets each set it uses when a player joins or comes into the place.

A generated place's squares change one at a time (engine/patches/0161-quest-level-square.patch): a `quest.event`
behaviour's `QuestLevelSquare(level, x, y, pillar, SOL)` gives a square of a Diablo I level in the event's game other
pieces, as Diablo's quest code does when a way opens (Lazarus's death opening the pentagram on level 15). The level is
the engine's copy for the game's seed (made first if it isn't yet), which drawing and collision read: every game of the
process with that seed has the change, as a door opened by `ObjectSetSquare`, and a game made later starts from the
level as generated, so a mod puts the squares in again when a player comes in. The collision of the level's rooms in
play follows at once. The event's `nGameSeed` (since 0161) is the game's seed, as a `level.generate` has it, for a
mod that makes the level again to know which squares change.

A mod's manifest can name `"cinematics"` (engine/patches/0169-mod-cinematics.patch): `{ "name": [ "movie", ... ] }`,
each movie a file the game reads (in the mod, as `data\\global\\...`). A `quest.event` behaviour's
`QuestCinematic(name, leave)` plays one to the event's player, its movies in turn as Diablo II plays its own in a game
(a key or a click skips a movie; one that can't be read is skipped), and with `leave` he then leaves the game, as Save
and Exit does: Diablo's ending after Diablo's death. Keys and clicks still queued for the game before a movie don't
skip it. The movies play where 1.14d plays its own (`-sdl`, the default, or the DirectDraw and Direct3D renderers);
the x64 build reads Bink (`.bik`) and Smacker (`.smk`, Iblis-64 #81).
`QuestEnding(x, y, ticks, name)` (engine/patches/0174-quest-ending.patch) is Diablo's death as Diablo plays it
(monster.cpp `M_DiabloDeath`, `M_DoDeath`, `PrepDoEnding`). Every other monster of the level where the event happened
dies where it stands, with no item and no experience. Only monsters in rooms in play exist to die; a player's own
summons are kept. Then each player of the game stops taking keys and clicks (moving the mouse still shows the
cursor). His view moves from him toward square (x, y), two sub-tiles (one Diablo square) every 50 ms on each axis, as
Diablo moves its view one square a tick. After `ticks` ticks of 50 ms (Diablo: 140, seven seconds), the cinematic plays
and he leaves the game, as `QuestCinematic(name, 1)`. A call while an ending is already under way is ignored on the
client. The player is not made invulnerable meanwhile: Diablo stops its players instead, which only matters for a
missile already in flight.
A cinematic can also be `{ "title": "a string key", "movies": [ ... ] }`, and a manifest's `"cinematicsTab"` (a string
key, the tab's name) gives the main menu's Cinematics screen a second tab (engine/patches/0171-cinematics-tab.patch):
the two tabs, Diablo II and the mod's, stand where the screen's title was, and the mod's lists its cinematics that
have a title, in the manifest's order (seven at most), each played as the menu plays Diablo II's (a key or a click
skips a movie), then back to the tab. They are all there from the start (Diablo II's open as its acts are done). The
first mod in load order with a `"cinematicsTab"` has the tab. Only the expansion's screen has it.

In a Diablo I place a unit two sub-tiles across meets the squares' own bits at its sub-tile only
(engine/patches/0149-d1-narrow-ways.patch), so it walks Diablo's ways one square wide.

Diablo's spell list (engine/patches/0349-diablo-spell-list.patch): a class's `"skillPicker": "diablo"` gives its right
hand Diablo's list (devilution DrawSpellList): its `ownSkill`, then its spells, scrolls and charged skills, laid as
Diablo lays them; the class's art `"skillPickerFrames"` (four frames: scroll, charges, skill, spell) frames the hovered
icon, and Diablo's lines show in Diablo's info box. `"list"` (the default) keeps Diablo II's.

A mod's pictures (engine/patches/0347-quest-picture.patch): `"uiArt"` keys starting `picture` (at most 15 characters)
name art a `quest.event` behaviour shows with `QuestPicture(key)` over the player's view, drawn as Diablo's 640 x 352
view with its bottom left at 0, 351, until a click or a key.

Diablo's store box (engine/patches/0154-diablo-store-box.patch): with `"uiArt"` `"storeBox"` (TextBox2.CEL),
`"storeFontBlue"` and `"storeFontRed"` (SmalText.CEL in PrintChar's blue and red) besides the quest box's and the
quest log's art, a `quest.event` behaviour's `QuestMenuLine(row, key, x, flags, value)` sets a row of the next menu
(`IBLIS_MENU_CENTRED`, `IBLIS_MENU_CHOOSABLE`, `IBLIS_MENU_LINE`, a colour `IBLIS_MENU_BLUE`, `_RED` or `_GOLD`; a
value right-aligned when not centred), `QuestMenuShow(menu, big, row)` shows them, and `QuestMenuClose()` closes the
box. The player's choice comes back as an `IBLIS_QUEST_MENU` event: `nUnitId` the menu, `nExit` the row (-1 for Esc).
For Diablo's store lists (engine/patches/0180-store-lists.patch): `QuestMenuText(row, text, x, flags, value)` sets a row
with its own text (up to 95 characters: an item's name, its powers, its damage and requirements), `IBLIS_MENU_LOWER`
puts a row 6 pixels lower (a list's "Back", OffsetSTextY), and `QuestMenuScroll(upRow, downRow, first, count)` makes the
next menu a list that scrolls, as stores.cpp's: its first and last items' rows, the first item shown and how many there
are, with Diablo's slider at the right (`"uiArt"` `"storeSlider"`, TextSlid.CEL). At the first item's row Up comes back
as the row `IBLIS_MENU_SCROLL_UP`, at the last Down as `IBLIS_MENU_SCROLL_DOWN`, Page Up and Page Down as `_PAGE_UP` and
`_PAGE_DOWN` (Page Up elsewhere moves to the first item's row, as STextPrior); the slider's arrows are Up and Down; a
click on an item's other rows chooses its first, and the row 22 is chosen by a click though not choosable. The mod
shows the list again from its new first item with `QuestMenuShow(menu, big, -2)`, which keeps the chosen row. While the
box is open nothing is hovered under it and no unit's name shows, as under Diablo's store.
**Skills on a class's own items** (engine/patches/0291-class-staff-mods.patch): an itemtypes.txt row with a mod class's code
as its `Class` and `StaffMods` gives its items skills of that class, as Diablo II's orbs and pelts have. Diablo II picks
them by their place among a class's thirty; for a class with another number of skills they go by `reqlevel` (1, 6, 12, 18, 24,
30), from the nearest tier below when the one rolled has none left. An item a behaviour names gets them too, though it has
no other skills of the game's own (0326).

**A mod's townsperson who hires men out** (engine/patches/0535-mod-hirers.patch) needs no code: add rows to hireling.txt (`Version` 100) with his monstats.txt Id
as `Seller`, and a click on him opens Diablo II's hire menu, with the player's fallen man to bring back above it. `Class`, the man's own monster, may be an Id
too. Give the rows an `Act` no shipped hireling has (4), `Id`s of their own past 29, each Id's rows together and the Ids going up, and `NameFirst` and
`NameLast` two strings of the mod's with the names between them next to one another in its file: more than ten, at most 69. A character's save keeps the
Id and the name's number, so keep the Ids, and keep the names first in the mod's strings. 

**A trader who recharges items** (engine/patches/0539-rechargers.patch) needs no code either. The manifest's `"rechargers"` is a list of

    { "npc": "jamella", "perSkillLevelSquared": 5, "perItemLevel": 1,
      "rarity": { "magic": 1, "rare": 1.5, "crafted": 1.5, "tempered": 1.5, "set": 2, "unique": 2, "runeword": 2 },
      "strings": ["MyRecharge", "MyRechargeAll", "MyRechargeCost", "MyRechargeAsk"] }

`npc` is the monstats.txt Id of a townsperson who already has a shop (the mod must patch monstats.txt). Her shop gets a smith's two buttons, which fill charges and
mend nothing. A missing charge costs (`perSkillLevelSquared` x the skill's level squared + `perItemLevel` x the item's level) x the rarity's factor (1 where none is
given), less the buyer's share off prices; an item's price is rounded to whole gold. As with a smith, an ethereal item isn't taken, and the second button does what
is worn. The strings are the button, the second button with `%d` for its price, the words before an item's price, and the question's first line.

**A mercenary with a body of the mod's own** (engine/patches/0537-mod-mercenaries.patch): name a monster the mod adds as the rows' `Class`, and he is one of
Diablo II's mercenaries: equipped, healed, revived, saved and drawn with his bag as they are. In monstats.txt give him the `Hireable` AI and `aip1` 2 for a man
who fights hand to hand or 1 for one who keeps his distance (D2R's meaning of it). hireling.txt's `WType1` and `WType2`, which 1.14d never reads, name the item
types he may hold (itemtypes.txt codes); with a shield among them he takes one-handed weapons only, as the Iron Wolves do. `NoShldBlock` and a blank `ToBlock`
let him block with his shield's own chance. In monstats2.txt list each piece's looks (`LGv` "hvy,med"). As with the shipped five, he always has the
first head, body, weapon and shield, and of every other piece one at random whenever the game makes him, whatever he wears. Only the names in compcode.txt work there; `fileAliases` can point one at any art. His portrait is
pettype.txt's: on the row `hireable`, `mclass4` (the free one of four) with his monstats.txt Id and `micon4` with a file of data\global\ui\Hireables.

**Diablo II's trade window for a mod's townsperson** (engine/patches/0290-mod-traders.patch), from a `quest.event`
behaviour, such as a row of the box above. `TradeBegin(npcId)` empties the player's own stock at him, `TradeAdd(&item,
seed, tag, flags)` puts an item in it, written as a `monster.drop` behaviour writes one (`IblisMonsterDrop`: rares and
uniques too), and `TradeOpen(flags)` opens the window. The stock is that player's, and only there while the window is, so
the mod gives it each time: the same `seed` makes the same item. Diablo II's own code does the rest: weapons, armour and
the rest on their pages, its prices, buying, selling (an item sold to him is gone) and, with `IBLIS_TRADE_REPAIR`, repairs.
`IBLIS_TRADE_ALWAYS` items never run out (Shift buys many, as Diablo II's potions); `IBLIS_TRADE_GAMBLE`, on the items
and on the window, sells them unidentified at Diablo II's gambling prices. A purchase is an `IBLIS_QUEST_TRADE` event
(`nUnitId` the trader, `nExit` the item's tag), during which `TradeAdd` can put another in its place. The monster needs
`interact` and `inventory` 1 in monstats.txt; an npc.txt row of its own sets its prices, else they are Charsi's. Diablo
II's own traders can't be given a stock.

`QuestGiveItem(&item)` (engine/patches/0181-quest-give-item.patch) puts an item in the event's player's inventory, as a
store sells one: an `IblisGiveItem` names the base by code, its level and quality, a magic one's prefix and suffix by
name, each with the value Diablo rolled and the range it rolled in (each of the affix's properties takes its own range's
value at that place; a range of 0 to 0 leaves the game's roll), a charged skill and whether it is identified. It goes
where Diablo II places a bought item; when it doesn't fit nothing is made and the call answers 0. The item is whole, as a
vendor's: its durability at its maximum, never ethereal and without sockets (engine/patches/0187-quest-give-whole.patch),
and with no staff skills (engine/patches/0326-diablo-items-plain.patch).
Name a prefix by its row's key (a mod's prefix whose name Diablo II uses has its own key, as the Darkening's
"darkening:Garnet"): the name alone finds Diablo II's row of that name.

`UserItemInfo(id, &info)` (engine/patches/0198-user-item-info.patch), for the player a quest event or an object's
operation acts for (as `UserItems`), tells of one of his items what a store needs to price it as Diablo does: its level;
a magic item's prefix and suffix (each its row's key, and for each of the row's mods the value the item has of the mod's
stat, with the row's range, so a mod can work back to the number Diablo drew); a unique's uniqueitems.txt index; its
durability, defense, quantity and first charged skill. `UserGoldRoom()` is the gold he has room for (Diablo II's limit
for his level, less what he carries), as Diablo's `StoreGoldFit` asks before a sale.

### Monster AI and population

A mod's monsters can think in its native code (engine/patches/0025-monster-ai.patch; framework step D7). A monai.txt
row the mod adds (`patches/base/monai.patch.txt`, keyed by `AI`) names a `monster.ai` behaviour; monstats rows whose
`AI` is that row call it, on the server, each time the monster is ready for its next action. It is given an
`IblisMonster` (position, mode, life, its target in sight with the distance and whether it's in reach, whether it is
being hit, monstats `aip1`-`aip8` for the difficulty, three ints kept with the monster, and the level's corner and the game's
seed, so a behaviour can rebuild the level's own grid as its generator made it; since engine/patches/0383 also the nearest
living player on its level, seen or not, as Diablo's M_Enemy knows him: `nEnemyId`, `nEnemyX`, `nEnemyY`) and gives one command
through `IblisEngine`'s `Ai` functions: attack in a mode, walk or run to its target or to a point, walk away, stand
for some frames, use a skills.txt skill by name; `AiRandom` draws from the monster's own seed. Since
engine/patches/0429 also `AiAnimate`, a mode's animation with no blow, and `AiState`, which sets or takes off a state
(`invis`: not drawn, not under the cursor) and may go with a command. A behaviour that gives
no command stands for 10 frames. The row's text is matched without case (the game keeps it in lower case).

An `object.label` behaviour (engine/patches/0355-object-label.patch), registered as `label:<objects.txt Name>`, runs on
the client wherever an object of that row is named (its hover label and a Diablo I place's info box): given the object,
its level, the game's seed and the level's origin, the local player's playerclass.txt code and the engine's own name, it
may give another name and a Diablo II text colour (`IblisObjectLabel`). It must only read what the mod keeps: the
Darkening names a trapped Diablo object "Trapped <name>" in red for its Rogue, as Diablo's GetObjectStr.

A mod's skills can run in its native code (engine/patches/0029-skill-cast.patch; framework step D7). A `skill.cast`
behaviour registered under a skills.txt row's skill name (case-blind; a mod's own row or a stock one) runs on the server
when a cast of that skill lands, in place of the row's `srvdofunc`; the row still gives the start function, the
animation, the targeting, the mana and the client side. It is given an `IblisSkillCast` (the skill and its level, the
caster's type, id, class code, position, life, mana and attributes, the target unit if there is one and the point;
since engine/patches/0354-skill-cast-seed.patch also the game's seed and the level's origin in sub-tiles, as an
`object.operate` gets them, so a behaviour finds its own state for that game's level) and
acts through `IblisEngine`'s `Skill` functions: a missiles.txt missile from a point at a point (the caster's, with the
skill and its level), the skill's own damage on a unit (a share of it), a fixed amount of an element, a heal of life or
mana, the caster moved, a states.txt state on a unit for some frames with an itemstatcost stat while it lasts, a draw
from the caster's seed; and (engine/patches/0030-skill-states.patch) a state with several stats
(`"strength=30;dexterity=22"`) that, when it ends, can be followed by a second state with the same stats negated for its
own frames, the unit losing some life as the last ends (Diablo's Blood Boil). A mod may add its own states.txt rows
after 1.14d's 185 for such states. Damage reaches only units hostile to the caster. `tests/mods/test-native` runs every command
from Teeth (`-profile nativetest -testuse 67`).

A mod's missiles can move in its native code (engine/patches/0033-missile-move.patch; framework step D7). A
`missile.move` behaviour registered under a missiles.txt row's name (case-blind) runs every frame of each missile of
that row, after its own do function, on the server and on each client: Diablo II flies a missile separately on each
side, so the behaviour must make the same choices on both. It is given an `IblisMissile`: the side, the frames flown
and the missile's range, where it is, where it started and what it was first aimed at, its current target point, its
owner and skill level, a seed, eight ints of memory kept for that missile on that side, and whether this is its first
call. The seed is the same on every side for the same missile: it comes from the row, the start, the aim and how many
of its siblings (same row, start and aim, fired together) came before it. It acts through `IblisEngine`'s `Missile`
functions: turn to a point (the missile keeps its speed), end it (removed as when its own do function ends it), or
fire another missiles.txt missile from a point at a point (same owner, skill and level), or
(engine/patches/0037-missile-find-unit.patch) find the nearest living player or monster within some sub-tiles of
it, as that side knows them (its type, id and position), or (engine/patches/0041-missile-find-units.patch) up to 64
of them, players, monsters or both, its owner left out if asked, nearest first. A missile a `skill.cast` behaviour fires whose row is marked
`ClientSend` is sent to the clients when it is made (Diablo II sends such a row only to a client that comes into its
room), so a still missile laid by a cast, such as a rune, is on both sides, and a moving one (engine/patches/
0320-skill-missile-path.patch) is sent with its path, so each client's copy flies the server's way. A behaviour
sees its missile's owner's level (`nOwnerLevel`, engine/patches/0322-missile-owner-level.patch: a player's character
level), for a missile whose doing grows with its caster; once a behaviour ends its missile, it is not
run for it again on that side. On the server's side (engine/patches/0039-missile-skill-commands.patch) a missile's
behaviour can also use the `Skill` commands, acting for the missile's owner with the missile's skill and level (a hit,
damage, a heal, a state, a draw from the owner's seed), and `SkillUnitLife` gives a unit's life and most life (from a
`skill.cast` too), and `SkillLifeCost` has the caster (or the missile's owner) pay some life, never going below 1
(engine/patches/0046-skill-life-cost.patch); on a client's side they do nothing and return 0. The Darkening's Charged Bolt, Lightning, runes and
Bone Spirit are the examples. `SkillTownPortal` (engine/patches/0327-skill-town-portal.patch) has a player's `skill.cast`
open a town portal where he stands, as his scroll of Town Portal does (none in a town or a level that prevents one; his
earlier one closes): the Darkening's Town Portal spell. `UserMessage` (engine/patches/0329-user-message.patch), from an
`object.operate` or `quest.event` behaviour (or a player's `skill.cast`), shows a mod string over the player's head for
his own eyes, as Diablo II shows a unit's overhead chat (one byte a letter): the Darkening's shrine messages. `ObjectTrap`
(engine/patches/0330-object-trap.patch), from an `object.operate` behaviour, sets off a trap at the operating player:
Diablo II's own unseen trap monster appears on a square of his Diablo I level at the character level given, casts a
skills.txt skill at him at the skill level given, and goes after the frames given (a `skill.damage` behaviour reads the
level as its caster's): the Darkening's trapped chests and wall traps. `ObjectBurst` (engine/patches/0331-object-burst.patch) makes the
object burst: the players and monsters near it take damage of an element, each from its own range, and the objects of
its row near it are set off in turn (Diablo's exploding barrels). `UserItemSetBase` (engine/patches/0332-item-base.patch)
makes one of the operating player's items again as another base of the same size where it lies, in his inventory or
belt (Diablo's Eldritch shrine). `UserExperience` (engine/patches/0333-user-experience.patch) gives the player
experience as a kill's, or takes it away without a level lost (Hellfire's experience shrines).

A skill's damage can come from its caster (engine/patches/0313-skill-damage.patch): a `skill.damage` behaviour,
registered as `damage:<skill>` (the skills.txt row's skill name, case-blind), is given the skill's level and the caster's
character level, Strength, Dexterity, Energy and Vitality (items and states included) and fills the elemental damage's
lowest and highest, in 256ths, in place of the row's `EMin`, `EMax`, their levels and `EDmgSymPerCalc`, wherever the game
works them out: its missiles' hits on the server, and its description and missiles on the clients, so it must give the
same from the same numbers on every side. The game picks a hit's damage between the two and adds an elemental
mastery's bonus after. Returning 0 leaves the row's own. On the server it may also roll a missile's or a hit's damage
itself (engine/patches/0314-skill-damage-roll.patch): asked with `bRoll` 1, it gives one value as both ends, from
`nRollSeed` (that missile's or hit's own number) or `nCastSeed` (the cast's, the same for every missile the cast makes),
so a mod can roll dice the way its game does. The Darkening's spells take Diablo's damage this way (Firebolt's
Magic / 8 + spell level + 1 to + 10, Fireball's 2 x character level + 4 to + 40, an eighth more a spell level).

A player's `skill.cast` behaviour can aim the skill at one of his items (engine/patches/0058-skill-item-target.patch),
as Diablo's Repair and Recharge do: `SkillTargetItem(nCursor)` opens his inventory with an item cursor (frame
`nCursor` of the shop cursors, 1 the repair hammer; the cursor state 1.14d kept for Transmogrify and never showed).
When he clicks one of his items, in his pack or worn (engine/patches/0070-item-target-worn.patch), the behaviour runs again, with `nTargetType` 4 and the item's id, and reads and
changes the item's base stats with `SkillItemStat`, `SkillItemStats` (each of one stat's layers, such as a staff's
charged skills, stat 204: layer skill << 6 | level, value charges | most charges << 8) and `SkillSetItemStat` (the
owner's client is told). Clicking anything else cancels. `SkillIdByName` gives a skills.txt row's id by name. The
Darkening's Item Repair and Staff Recharge are the examples. A skill whose row has `TargetItem` (Telekinesis's
targeting) is cast at the object clicked, so its behaviour gets `nTargetType` 2 and the object's id; there
(engine/patches/0059-skill-objects.patch) `SkillObjectTrap` gives the object's trap (Diablo II's chest and door traps,
0 none) and `SkillObjectSetTrap` sets it, 0 disarming it, and `SkillAreaLevel` gives the monster level of the caster's
area for the game's difficulty. The Darkening's Trap Disarm is the example. `SkillStateLeft` gives the frames a unit's
state has left, so a cast can add its time to a running one, as Hellfire's Search does
(engine/patches/0065-skill-state-left.patch). `SkillDestroyItem` destroys the item a cast was for, as Diablo's Repair
does when the item's most durability reaches 0 (engine/patches/0069-skill-destroy-item.patch).

A mod's states.txt can flag a state `showitems` (the engine's own column, engine/patches/0060-automap-items.patch):
while the player has such a state, the items lying on the ground in the rooms around him show on the automap as
yellow crosses, as Hellfire's Search shows them. The Darkening's Search is the example.

A mod's skill can be a scroll's (engine/patches/0061-mod-scroll-skills.patch): a books.txt row names it as the
`ScrollSkill` of an item code (a scroll: an item type whose equivalent is `scro`), and its skills.txt row is marked
`scroll` with `checkfunc` 5 but keeps its own do function (or a native `skill.cast` behaviour) instead of the scrolls'
113. Carrying such items puts the skill in the player's skill list with their count, as Diablo II does for its scrolls of
Town Portal, and each cast that does something uses one of them up (a native behaviour's by its result; a cast on a
spell's own do function whenever it reaches it, engine/patches/0062-scroll-missile-spells.patch). The Darkening's Hellfire runes are the example.
A mod's top-level `"readScrolls": { "targeted": ["skill", ...] }` (engine/patches/0440-read-scrolls.patch) has such
scrolls read as Diablo I reads them: a right click on one in the inventory, or its use from the belt (a click on the
slot or its key), readies its scroll skill in the right hand. A skill the list doesn't name is cast at once at the
cursor and the hand's skill given back; one it names waits, as Diablo's targeting cursor does, for the next left click
on the map, which casts it there, or a right click, which gives the old skill back with the scroll kept. A scroll whose
skill can't be used where the player stands (Diablo II's own test, and skills.txt `InTown` in a town) does nothing and
stays. It covers the items whose books.txt row (their first magic suffix) has a `ScrollSkill` and no `pSpell`;
Diablo II's scrolls of Identify and Town Portal and the rows that say a `pSpell` keep Diablo II's use. Without the key,
a right click on such a scroll sends Diablo II's use message, which does nothing for it.

A mod's items can be used in its native code (engine/patches/0054-item-use.patch; framework step D7). An `item.use`
behaviour registered under an item's code (case-blind, its three or four letters) runs on the server when a player
uses one (a right click in the inventory or belt), before Diablo II's own use. It is given an `IblisItemUse`: the
item's code, level and quality, the skill its first `item_singleskill` property names (stat 107; -1 without one), the
user's class code and unit id, the game's difficulty, and (engine/patches/0055-item-use-stat.patch) the skill's
skills.txt name. It answers 0 to let Diablo II use the item as before, 1 when
it used it up (the item is removed, as a used potion is), or 2 to refuse (the item stays and the user hears his
"I can't" sound). While it runs, `ItemUserSkillLevel` gives the user's base level in a skill and `ItemUserSetSkill`
sets it (0 takes it away; the user's client is told, engine/patches/0063), so a book can teach a spell, and `ItemUserStat` gives one of his base stats
(itemstatcost.txt row: 1 is energy) for a requirement, `ItemUserLife` gives his life, most life, mana and most mana
in whole points and `ItemUserHeal` adds life and mana up to the most (engine/patches/0095-item-user-heal.patch), so a
potion can heal its own way. The Darkening's spell books are the example: a magic book
"of Firebolt" raises the reader's Firebolt by one, and only the Diablo classes with Diablo's Magic for it can read it.

A place's `"populate": "<a level.populate behaviour>"` plans its monsters: once per game, level and difficulty, the
behaviour lists monstats Ids and the squares they stand on (from the level's corner, as a Diablo I grid's), up to
1,024. Each room of the place is filled with the planned monsters standing in it when Diablo II would populate it,
in place of Diablo II's own choice; `-modlog` logs the plan and each room filled. An entry named
`"object:<objects.txt Name>"` is an object instead (engine/patches/0099-populate-objects.patch): it stands on its square
as a preset object does (the last row of that Name, case-blind, so a mod's own rows win over Diablo II's); a Diablo I
level's barrels, chests and shrines come this way. An entry `"item:<code>"` or `"item:<code>:<level>"`
(engine/patches/0109-populate-items.patch) is an item lying on its square, normal quality, at that item level (1 when
none): a Diablo I level's floor potions come this way.

A place's `"resistPenalty": false` (engine/patches/0096-place-resist-penalty.patch) takes away Nightmare's and Hell's
resistance penalty there (difficultylevels.txt's ResistPenalty, -40 and -100 in the expansion): a player's
resistances count as they are against damage in that place, and the character sheet and the stat displays show them
so. Diablo took nothing off on its harder difficulties, so the Darkening's Diablo levels say false.

A place's `"hitRule": "<a combat.hit behaviour>"` (engine/patches/0316-hit-rule.patch) gives the chance that an attack
there lands: the behaviour gets both units' numbers (`IblisHitChance`: level, attributes, attack rating, to-hit percent,
armour class, Diablo II's defense and chance, missile or blow, distance) and sets the chance, or leaves Diablo II's.
The Darkening's gives Diablo's to-hit to its four classes and leaves Diablo II's classes alone. Asked with `bBlock`
(engine/patches/0317-block-rule.patch) it gives the chance that a landed attack is blocked instead, seeing the
defender's mode and what it holds. Asked with `bDamage` (engine/patches/0318-damage-rule.patch), for a player's
melee blow that landed on a monster, it may drop Diablo II's +50 % for a blunt weapon on undead (`nDamagePhase` 0,
`nChance` 0) and then change the blow's physical damage after Diablo II's bonuses and critical strikes (`nDamagePhase`
1, `nPhysDamage` in 256ths), knowing what the player holds (`nWeaponKinds`: 1 a sword or dagger, 2 a mace, club or
hammer) and with a number of the blow's own (`nRollSeed`). The Darkening's gives its Warrior Diablo's double-damage
blows and its four classes Diablo's swords and maces against undead and animals. Asked with phase 2 (engine/patches/0323-diablo-base-damage.patch),
before Diablo II rolls the blow, it may give the blow's whole base damage itself, in place of Diablo II's roll, its
Strength and enhanced damage bonuses and its critical strikes, knowing the base damage of the weapons in hand, the
player's whole minimum and maximum damage and his enhanced damage percent; the Darkening's gives its classes Diablo's. The
same phase 2 is asked with `bMissile` (engine/patches/0324-diablo-arrows.patch) as a player's arrow (a missile of his
Attack) hits a monster, for the arrow's physical damage; no other phase follows it. Asked with `bRecovery`
(engine/patches/0319-hit-recovery-rule.patch), it gives the chance that a landed hit gets its defender hit back
(`nPhysDamage` the hit's whole damage), once Diablo II's exceptions are out (frozen, poison alone, a monster with no
hit mode; a stunned unit always is); the Darkening's gives Diablo's: a monster at the hit's life of its level + 3, a
Diablo class at its level. While it is asked a melee blow's damage (phases 1 and 2), `HitAttackerStat` gives the
player's whole value of an itemstatcost.txt stat by its name (engine/patches/0359-hit-attacker-stat.patch), for a mod's
own item stats: the Darkening's Jester's and "of devastation"; `HitAttackerLoseLife` takes life from him, down to 1
(engine/patches/0360-hit-attacker-life.patch), as Hellfire's "of peril" does; in phase 1 `HitDefenderClone` makes a copy
of the monster hit beside it, a plain one only (engine/patches/0361-hit-defender-clone.patch), as Doppelganger's does;
`HitAttackerWeaponDecay` has the weapons in his hands with a given item stat lose its value from their enhanced damage
once the hit is done, crumbling at a floor (engine/patches/0362-hit-weapon-decay.patch), as "of decay" does.
It is also asked for a monster's spell or a mod trap's missile, which Diablo II doesn't roll (`bSpell`, `bTrap`,
`bMagic`; engine/patches/0378-d1-missile-hit.patch: a mod trap's missile then strikes monsters too), and for a
monster's melee blow on a player (`bDamage` with `nDamagePhase` 3, engine/patches/0379-d1-spells.patch), where it may
change the blow's physical damage, read and change the player's stats (`HitDefenderStat`, `HitDefenderAddStat`) and
send damage back to the monster as thorns do (`HitReflect`): Hellfire's Reflect. A skill.cast behaviour may raise a
unit's base stat (`SkillAddStat`, 0379), and a `skill.summon` behaviour registered as `"summon:<skill>"` gives the pet
of a golem-kind summon (skills.txt srvdofunc 56) its own life, armour, to-hit and damage (`IblisSummon`): Diablo I's
Golem.

A place's `"walkOnly": true` (engine/patches/0315-walk-only.patch) has every player walk there when told to run,
as nobody runs in Diablo's dungeons; since engine/patches/0363 the client walks him too (it no longer asks to run
there), so the two agree. A place's `"eightWays": true` (engine/patches/0363-eight-ways-walk.patch) has every player
move in Diablo's eight directions there: each leg of his walk that is neither straight nor diagonal on the sub-tile grid
becomes a diagonal and a straight part (cut in two and tried again where neither way is clear), in the path code
both sides share.
A place's planned monsters (and a quest's, and a swap's stand-in) stand on their own sub-tile (engine/patches/0373):
where Diablo II's collision blocks it, a townsperson (monstats `npc`) stands there anyway, as Diablo's townsfolk stand
in doorways, and another monster is put nearby.
In a Diablo I place the floors are drawn before what lies on them (engine/patches/0372-d1-floor-items.patch), and
Diablo II's shadows are left out there. An item's drop animation (its `flippyfile`) must have 17 frames, as Diablo II's
do: the item at rest is drawn as frame 16 (D2Common's item modes), so a shorter file leaves it undrawn.

A place's `"walkStep": <ms>` (40 to 4000; engine/patches/0366-diablo-step.patch) has a walking player step as Diablo
does there: the larger of his two axes moves 2 sub-tiles (one Diablo square) in that many milliseconds, so a diagonal
covers 2 on both axes in the same time, where Diablo II moves at one speed every way. Diablo's step is 400 (8 frames
at 20 a second, in town and in the dungeon alike, devilution `PWVel` and the town's velocities). It holds for the walk
and town walk modes; running, knockback and the rest keep Diablo II's velocities, and so does a player's walk speed
from items or states, as Diablo's players have none.
A place's `"worldZoom": <hundredths>` (100 to 200; engine/patches/0419-d1-world-zoom.patch) draws its world that much larger under SDL while the HUD keeps its size: the world goes on its own layer at the game's screen made that much smaller, shown scaled up to the same rectangle. The Darkening's places say 125, Diablo's 480 rows on Diablo II's 600.

A place's `"runStep": <ms>` (40 to 4000; engine/patches/0371-town-jog.patch) is the same for a run, where the place
allows one (it doesn't say `"walkOnly"`): Hellfire's town jog is 200, twice its walk (devilution's `jogging_opt`). In a
town, a class that says `"townWalk"` then runs there instead of walking (0308 turns a run into the town walk where the
town has no `runStep`), and its run is drawn with its town walk's art and timing (TW in place of RN, in D2Common's
COMPOSIT and the client's art tokens), as Hellfire's jog plays the walk; the run keeps its mode, so client and server
move it alike.

A place's `"townPortal": "<a place's levels.txt Name>"` (engine/patches/0369-place-town-portal.patch) is its town: a
town portal opened there (the spell, a scroll, a book, Diablo II's portal shrine) leads to that place, not to its act's
town, the portal's label names it, and a player who dies there comes back in it (on its first warp's room, as a town's
revival point). The town place's `"townPortalAt": [x, y]`, a square of its Diablo I map (two sub-tiles each), is where
such a portal stands; without it the portal stands at the level's first warp or middle, as Diablo II's rule for a
level with no town portal spot. The Darkening's places name Old Tristram, whose portal stands on 57,40 (devilution
portal.cpp WarpDropX/WarpDropY, the first player's).

A mod's top-level `"townPortalArt": "<objects.txt Name>"` and a place's `"wayInArt": "<objects.txt Name>"`
(engine/patches/0433-portal-art.patch) draw portals with another objects.txt row's art: its art path and token, its
frames, speed and directions, while the portal stays Diablo II's (its row, its label, where it leads, when it opens). A
town portal opened by the mod's `SkillTownPortal` takes `townPortalArt`, at both of its ends; the place's way in takes
`wayInArt` on the side it stands in (`from`), its partner in the place left as it is. The server marks such a portal
in its portal flags (0x40, 0x80) and the client, told them with the portal's state (packet 0x60), draws it as the
named row; nothing changes on the server. The row is a mod's own, made for the art: the Darkening's are Diablo's town
portal and red portal, with OP the opening and ON the loop. With neither key, portals are drawn as before.

A place's `"soundEnviron": "<a soundenviron.txt Handle>"` (engine/patches/0310-mod-sound-environs.patch) is its sound
environment in place of its levels.txt row's `SoundEnv`: its music (`Song`), ambience, events and footstep material.
A mod adds rows to soundenviron.txt with a patch, as to any table (`patches/<stage>/soundenviron.patch.txt`, keyed by
`Handle`); its `Song`, `Day Ambience`, `Night Ambience`, `Day Event` and `Night Event` may name a sounds.txt row
instead of giving its number. A row's song plays as 1.14d's songs do (the music volume; stopped when the place's song
changes; fading), but starts from its beginning each time, as 1.14d keeps a place only in its own songs. A song row is
`Stream` 1 and `Music Vol` 1, with `Stereo` as its file is. A mod's streamed sounds (its music, and speech marked
`Stream`) play from its folder: 1.14d streamed only from an archive. The Darkening gives each of its places Diablo's
track for it, with no ambience.

A place's `"drop": "<a monster.drop behaviour>"` decides what its monsters drop (engine/patches/0089-monster-drop.patch):
as a monster killed there dies, after its treasure class is chosen, the behaviour is given the monster (its monstats
Id, level with the difficulty's, normal level, difficulty, whether it is unique) and a seed from the monster's own,
and writes gold and at most one item by the tables' own names: a base code, an item level, a quality (normal, magic,
unique) and a prefix and suffix by magicprefix/magicsuffix Name or a unique by uniqueitems index, and a charged
skill on it (a skills.txt name, its level and charges, as a Diablo staff's spell: engine/patches/0090). A rare item
(quality `IBLIS_QUALITY_RARE`, 6) names up to three prefixes and three suffixes the same way, a tab between them
(engine/patches/0286-rare-named-drop.patch); its rare name is the game's. A unique has its powers only on the base its
uniqueitems.txt row names. Returning 1 makes
that the drop (nothing included); 0 leaves the monster its treasure class. The item is the one named: never ethereal,
without sockets and with no staff skills (engine/patches/0326-diablo-items-plain.patch). The engine makes the item as a treasure
class's is made, the affixes and unique forced (a name a mod shares with Diablo II's means the mod's row, the last of
that name; an affix that doesn't fit the item is rolled as any other); magic and unique items drop unidentified, and
Diablo II's gold find applies to the gold. In every other level nothing is asked and nothing rolled, so the drops stay
1.14d's. `-modlog` logs each drop.

A mod's objects can be used in its native code (engine/patches/0103-object-operate.patch). An `object.operate`
behaviour registered under an objects.txt row's Name (case-blind) runs on the server when a player operates an object of
that row (a click on it), before the row's OperateFn. It is given `IblisObjectOperate`: the row's Name, the object's id
and sub-tile, its level, the level's top corner in sub-tiles (as `IblisMonster`'s) and the game's seed, the difficulty,
the object's mode (neutral, operating, opened), the player's class code and id, and a draw from the object's region
seed. Returning 1 means it handled the use (the OperateFn doesn't run); 0 leaves it to the OperateFn as before. While it
runs, `IblisEngine`'s `ObjectSetMode` sets the object's mode (operating plays its OP frames and the game ends them as
for its own barrels) and whether it can be clicked again, `ObjectDrop` drops gold or an item beside it as a
`monster.drop` describes one, and `ObjectSpawnMonster` makes a monstats Id beside it. Rows with no behaviour, and every
object when no mod registers one, operate as in 1.14d.
On a Diablo I level (engine/patches/0107-object-squares.patch) the behaviour can also change a square, as Diablo's
`ObjSetMicro` does when a door opens: `ObjectSetSquare` sets its pillar and SOL bits in the engine's copy of the level,
which both drawing and collision read, and the collision of its four sub-tiles follows (a unit's own bits stay);
`ObjectSquareTaken` says whether a player, a monster or a corpse stands on a square (a door doesn't close on them). And
an object's collision now follows its mode as `ObjectSetMode` sets it (the row's `HasCollision` for that mode), so a
door row that blocks while closed stops blocking once opened. The test switch `-testsquare X,Y` moves the player, once,
to square X,Y of the `-testlevel`'s Diablo I level.
The player who operated the object is open to its behaviour too (engine/patches/0112-object-user.patch): the `ItemUser`
commands act on him as for an item's use; `UserItems` lists his items (worn, inventory, belt, elsewhere) with their
codes, qualities and whether they are identified; `UserTargetItem` makes one of them the item the `SkillItemStat`,
`SkillItemStats`, `SkillSetItemStat` and `SkillDestroyItem` commands read and change (durability, defense, damage, a
charged skill's charges); `UserAddStat` adds to one of his base stats. For Diablo's shrines.
The event's player of a `quest.event` (a talk, a menu choice, a pick-up ...) is open to it the same way
(engine/patches/0176-quest-user.patch): the `ItemUser` and `User` commands act on him, as for an object he operates
(Diablo's healer healing him, a store taking his gold). An event with no player (a kill by a monster) has none, and the
commands answer 0, as before 0176.
Also (engine/patches/0114-object-user2.patch): `UserIdentifyItem` identifies one of his items as a scroll does;
`UserTeleport` moves him to a square of his Diablo I level (the nearest free place); `UserCastSkill` casts a skill from
him as an item's effect does (no cost, no need to know it); `UserGold` adds gold up to what he can carry. `UserItems`
also gives each item's inventory width and height.
`ObjectReset(x, y)` (engine/patches/0116-object-reset.patch) puts the object standing on a square of a Diablo I level
(its room filled) back to neutral and usable, with its row's collision for that mode: a Diablo shrine refilling the
level's chests.
`ObjectSound(name)` (engine/patches/0175-object-sound.patch) plays a sounds.txt row (its Sound name) at the object for
every player of the game in its level, placed where the object stands, as Diablo's `PlaySfxLoc` plays a lever's,
door's or chest's sound (event message 109). The name is looked up in the sound table the game's client loaded, as
`QuestSound`'s is: with no sound device the table isn't loaded, and nothing plays. With `-modlog` each one is logged.

`tests/mods/test-generate` (it needs the Darkening's converted files) makes two places from the Anvil of Fury's grid,
mirrored by the seed, linked by one exit each; the first has four of Diablo II's zombies planned by
`test-generate.monsters`, given the native AI `IblisTestChase` by an update patch to monstats.

## Quests on Diablo II's quest log

`"questLog"` in the manifest (engine/patches/0511-quest-panel.patch) puts a mod's quests on the pages of Diablo II's own
quest log, and may move the shipped ones on their page:

```json
"questLog": [
  { "quest": "a4q2", "act": 4, "slot": 4 },
  { "id": "pens", "act": 4, "slot": 2, "icon": "a4uqpens", "title": "MyQuestTitle" }
]
```

- **A quest of the mod's** has an `id` (its name to the mod's code), an `act` (the page, 1 to 5), a `slot` (its place
  there, 1 to 6: three across, two down), an `icon` (a DC6 in `data/global/ui/menu`, by its name) and a `title` (a string
  key). The icon is as the shipped ones, 72 by 86 with the arch, 27 frames: 0 begun, 1 to 24 burning to stone, 25
  pressed, 26 not begun; a 28th is the stone one pressed.
- **A shipped quest** is named by its icon, `a1q1` to `a5q6`, and stays on its own act's page. A page holds six. The icons aren't
  always numbered as the quests are: in Act IV `a4q2` is Hell's Forge's and `a4q3` Terror's End's. `QuestPanelSet` with such a name
  (engine/patches/0521-diablo-stone.patch) puts the mod's text in place of the game's while that quest is under way.
- **What each says** comes from the mod's code, a `quest.event` behaviour's `QuestPanelSet(id, state, text, last, speech,
  tell)`: not begun, begun, finishing (it burns when the player next opens the page) or done; the page's text; what the
  page's speech button shows and plays again; and whether the quest log button comes up. Send every quest at the join.

## Fixtures: things in Diablo II's own levels

A mod puts an object, a townsperson or guards in any level, Diablo II's own included, without touching its maps
(engine/patches/0500-level-fixtures.patch). Each is made once a game, on the server, as the room it stands in fills:

```json
"fixtures": [
  { "id": "ezekiel", "level": "Act 4 - Town", "at": [51, 40], "monster": "unearthed_ezekiel" },
  { "id": "pen1", "level": "Act 4 - Mesa 1", "pieces": [828, 829, 830, 831], "object": "UnearthedSoulPen1",
    "guards": { "monster": "regurgitator1", "count": 4 } },
  { "id": "forge", "level": "Act 4 - Lava 1", "pieces": [853, 854], "ask": "unearthed.forge",
    "guards": { "monster": "megademon2", "count": 4, "packs": 5 } } ]
```

- **`id`** names it in the log and for its `ask`; **`level`** is a levels.txt `Name`.
- **Where:** `pieces` are lvlprest.txt `Def` numbers or `Name`s (a mod's own piece has no number to count on; 0516), the map pieces a random level is laid out from: it stands in one
  the level has, wherever this game's map put it. `nth` picks among several (0 the first, in the level's own order; past
  the last it starts again), and `"farthest": true` takes the one farthest from where the level is entered
  (engine/patches/0509-quest-places.patch), `"near": 811` the one nearest the level's first piece of that `Def`
  (engine/patches/0513-pieces-near.patch). A level with none of them goes without the fixture. `at` is a spot in sub-tiles from the
  piece's corner (without it, the piece's middle), or with no `pieces` from the level's corner, for a level that is
  always the same map; or a list of them, `[[135, 41], [154, 65]]`, for one that picks among a few, a spot for each `File1`, `File2` ... of its
  lvlprest.txt row (0540). `"exact": true` puts an `object` with an `at` on that spot itself, clear or not, as a piece of a bridge needs
  (engine/patches/0523-rising-road.patch).
- **What:** `object` (an objects.txt `Name`) goes on the nearest spot in the room that is clear all round and joined to
  open ground, so never on a ledge; `monster` (a monstats.txt `Id`) stands on the spot itself, as a townsperson does
  (with `pieces`, on the open ground nearest it), and `state` gives it a states.txt state for good, such as one with only a
  `colorpri` and `colorshift`, a tint (give the monster `restore` 2 in monstats2.txt, or it is gone once nobody is near);
  `guards` appear round it: `count` of a `monster` in each of `packs` packs, or one `superUnique` (superuniques.txt's
  name) with its minions, which 1.14d makes once a game.
- **`ask`** names a native `level.fixture` behaviour, called as it is about to be made: it may change the number of
  packs or leave the fixture out (`IblisFixtureAsk`).
- With `-modlog`, ModLog.txt says where each fixture of a level will stand when the level is first entered, and what was
  made. `-seed N` with `-testlevel L -testsquare X,Y` (the square it names) goes there.

A mod's own object needs two things of its tables: rows 573 to 582 of objects.txt are 1.14d's numbers for its random
shrine and chest spawners, so a mod's objects come after ten empty rows (`Name` dummy, `Token` NU0); and objtype.txt gives
an object its art token by the same row number, so it gets the same rows.

### A townsperson's menu

`"npcMenus"` (engine/patches/0540-npc-menus-travel.patch) adds up to four rows to the menu of anyone who can be talked to, above what Diablo II
has there; a mod's own townsperson needs nothing else to have one:

```json
"npcMenus": [
  { "npc": "my_crier", "rows": [ { "text": "MyEnterHall" } ] },
  { "npc": "my_seer", "rows": [
    { "text": "MyRespec", "goldPerLevelSquared": 50, "ask": ["MyRespecAsk", "MyYes", "MyNo"] } ] } ]
```

- `npc` is a monstats.txt `Id`, `text` a string key. `goldPerLevelSquared` times the player's level squared is the price put where the text has
  `%d`; without that much, carried and in his stash, the row can't be chosen. `ask` puts a question in the menu's place first: its text, yes and no.
- A chosen row ends the talk and comes to the mod's `quest.event` behaviour as `IBLIS_QUEST_MENU`, `szMonster` who it was and `nExit` the row, 0 up.
  The engine takes no gold: the mod does, with `UserGold` of less than 0, and says so if there isn't enough.
- `UserTravel(level)` sends that player to a level of any act, so one hall can serve every town, and `UserTravel(0)` home, to the town of the act he
  left; a game saved in the level starts there too. The level is a place with `"town": true` and `"fromOpen": false`, and a levels.txt `Position` of 1
  has him arrive at its map's own start tile (orientation 10, style 30, sequence 0). `UserRespec()` gives back his skill and stat points as Akara does.

- **A list in the menu** (engine/patches/0541-npc-lists.patch): with `"list": true` a row keeps the talk open, and the mod answers its
  `IBLIS_QUEST_MENU` event with a list of its own, `QuestMenuText` and `QuestMenuShow` as for Diablo's store box. It stands in the menu's place, under
  the townsperson's name and above Cancel, with at most 8 rows. A row chosen in it is the next event, `nUnitId` the id the list was shown with; the mod
  shows another list or ends the talk with `QuestMenuClose()`.

From a kill event (0541), `QuestMonsterKind()` tells a champion, a unique and a unique's minion apart (`IBLIS_KIND_CHAMPION`, `_UNIQUE`, `_MINION`), and
`QuestMonstersLeft(level)` counts what is left in a level as the Den of Evil's quest does, -1 while parts of it haven't been seen.
`UserMessageText(text)` is `UserMessage` with the mod's own words.

### An object that rises

An object whose objects.txt `InitFn` is 200 (engine/patches/0523-rising-road.patch) lies in its neutral mode until a mod's
`quest.event` behaviour calls `QuestRise("<its Name>")` for the game. From then each one plays its operating mode as a player comes
within `Parm0` sub-tiles of it (18 when it is 0) and stays in its opened mode, for that game, whoever leaves and comes back. With
`HasCollision0` and `HasCollision1` set and `HasCollision2` not, it keeps everyone off the ground under it until it has risen: a road
over lava is walkable lava in the map with such objects laid along it. Its row needs `Mode0`, `Mode1` and `Mode2`, and `FrameCnt1`, its
operating mode's length. Quest state isn't kept by the engine, so the mod calls it again in each new game.

## Waypoints

A level has a waypoint when its levels.txt `Waypoint` is a number of its own. 1.14d uses 0 to 38; a character's save has room for 112,
so a mod's are 39 to 111 (engine/patches/0524-waypoints.patch).

- **A map of the mod's** holds the waypoint itself, an object of one of the waypoint rows, and its lvlprest.txt row has `Scan` 1. A
  player who travels there, or enters without a square of his own, arrives beside it. A portal into a mod's level that would open on
  the waypoint stands behind it.
- **The Outer Steppes and the Plains of Despair** (`Act 4 - Mesa 1` and `2`) get the City of the Damned's piece, `Act 4 - Mesa Warp`, when
  the mod's `levels` patch gives them a number. In the Plains, Izual's piece then goes as far from it as the level allows.
- **The panel's page** for an act is the mod's to order, up to nine levels. Without this a page shows only Diablo II's own levels:

```json
"waypoints": { "act": 4, "levels": ["Act 4 - Town", "Act 4 - Mesa 1", "Act 4 - Mesa 3", "My Caves"] }
```

## Diablo in a level of a mod's own

`"diabloIn": "<level>"` (engine/patches/0520-diablo-elsewhere.patch), by its levels.txt `Name`, has Diablo wait in that level, of Act IV,
in place of the Chaos Sanctuary. Its map needs his start point, object 255 of objects.txt (46 in Act IV's list of objects for maps): he
comes there, with his voice and the quake, about ten seconds after a player has come near enough for its room to be in play, once a game,
and whatever the Sanctuary's seals. The last seal still kills what is left in the Sanctuary, and nothing more. His death does all it does in
Diablo II: Terror's End is completed for those near him and their party, and Tyrael opens the way to Act V.

`"diabloStone": "<item code>"` (engine/patches/0521-diablo-stone.patch) has him drop his soulstone instead, an item of the mod's
(misc.txt; copy `mss`, with `quest` 24, Terror's End's number and one, and `questdiffcheck` 1). One falls for each player his death would
have completed the quest for who hasn't one. Each destroys his own on the Hellforge, laid on the anvil and struck three times with the
Hellforge Hammer, which completes Terror's End for him and gives gems and a rune as Mephisto's stone does. The stone leaves his pack only
with the last blow. A player keeps the hammer until he has destroyed both, and the forge is ready again after each stone. If he
loses it, Hephasto has another for him in a later game (engine/patches/0530-hammer-again.patch); he drops one for each player who needs one (0532).
The Lord of Destruction only: in a classic game his death does what it always did.


## Maze pieces: stairs and other rooms added to a maze

The manifest's `"mazePieces"` (engine/patches/0514-maze-pieces.patch) joins a map piece of the mod's to one of a maze's rooms, as
Diablo II joins the River of Flame's stairs to it. The maze may be a mod's own or the River of Flame (`Act 4 - Lava 1`).

```json
"mazePieces": [
  { "level": "My Caves", "piece": "My Caves - Way Down", "side": "north", "wayOut": true, "fill": 836 },
  { "level": "Act 4 - Lava 1", "piece": "My Landing", "side": "south" } ]
```

- `piece` is the lvlprest.txt `Name` of a piece the size of the maze's rooms (24 x 24 tiles). `side` is the side of a room it
  goes on, so its own opening faces the other way: a piece put on the north side is entered from its south edge.
- `wayOut` puts it as far from another end of the maze as there is room, and the maze is then entered in the middle of the
  piece farthest from it. Without it, the first room with that side free gets it.
- `fill` is the `Def` of a blank piece laid round the maze's rooms (836 is the River's lava).
- `"wayIn": true` (engine/patches/0524-waypoints.patch) puts it as far from the `wayOut` piece, listed before it, as there is room.
- `then` (engine/patches/0516-maze-rows.patch) is a list of up to 8 more pieces, each laid past the one before on the same side, as
  the River's bridge to the Chaos Sanctuary is. The row starts from the room farthest out on that side, so nothing stands in its way:
  `"piece": "Act 4 - Bridge 1", "side": "north", "then": ["Act 4 - Bridge 2", "My Island"]`.
- A way out is a warp in the piece, as in Diablo II: the tile's style is the number of the `Vis` and `Warp` columns it uses in
  levels.txt. `Vis0` to `Vis7` may hold a level's `Name`, a mod's included; the other level needs a warp whose `Vis` leads back.

### A maze of a mod's own rooms

`"mazeRooms"` (engine/patches/0518-maze-rooms.patch) gives a mod's maze its own rooms in place of those Diablo II has for its
`LevelType`:

```json
"mazeRooms": [ { "level": "My Halls", "rooms": "My Halls ", "fill": 836 } ]
```

- `rooms` is what the lvlprest.txt `Name`s of its 15 rooms start with; the rest says which sides are open, as in the names of the River
  of Flame's: `W`, `E`, `EW`, `S`, `SW`, `SE`, `SEW`, `N`, `NW`, `NE`, `NEW`, `NS`, `NSW`, `NSE`, `NSEW`. Each may have up to six files, one
  of which is picked at random. All are the size lvlmaze.txt gives the maze's rooms, and open at the same place on each side.
- `fill` is the `Def` of a blank piece laid round them. With it, a maze without a `wayOut` piece is entered in the middle of the
  room farthest from the first one laid.
- The level's `SizeX` and `SizeY` must hold the rooms however they fall, a line of them all included, or the game stops.

## Insets: a level inside another

The manifest's `"insets"` (engine/patches/0512-insets.patch) sets the Chaos Sanctuary inside one of Act IV's outdoor levels,
so that a player walks from one into the other: the outer level has a hole of its shape, edged as the level's outside is.

```json
"insets": [
  { "level": "Act 4 - Diablo 1", "in": "Act 4 - Mesa 3", "at": [5, 4], "ruins": 4,
    "pieces": [[0, 861, 0], [858, 862, 859], [0, 860, 0], [0, 857, 0]],
    "leave": [[3, 11], [5, 11]], "gate": [4, 11], "plaza": [[3, 12], [4, 12], [5, 12]],
    "noLava": { "keep": [37, 34, 8], "earth": [[32, 92, 9, 5]] },
    "walls": { "tileSets": [128, 1280], "tiles": [[37, 96, 2, 10, 0], [38, 96, 2, 10, 2]] } }
]
```

Cells are 8 x 8 tiles, as the outdoors are laid. `level` is `Act 4 - Diablo 1` and `in` one of `Act 4 - Mesa 1` to `3`: the
code that lays those is the only one that knows of insets.

- `at` is the inner level's corner, in the outer one's cells. At least one cell of the outer level stays on every side. The
  outer level's size is its levels.txt `SizeX` and `SizeY`; the outdoors may be up to 1024 cells (32 x 32), where 1.14d has 256.
- `pieces` are the inner level's, 24 x 24 tiles each, by lvlprest.txt `Def`: a row of them for each row, 0 for none. Everything
  else counts from the inner level's corner.
- `leave` gives cells of those pieces back to the outer level, and `gate` is the cell by which the two meet: the edge is
  broken there, and only there.
- `plaza` is cells of the outer level (just past the gate) that no ruin or cliff is put on. Without some, one can block the gate.
- `ruins` places the outer level's ruins and pits so many times over, for one larger than 1.14d's.
- `noLava` takes the inner level's lava away, with the fires that stood on it: nothing is drawn there, and nobody walks
  there. `keep` is a circle [x, y, radius] of tiles whose lava stays; `earth` is [x, y, width, height] each, in tiles, where
  it becomes ground to walk on.
- `floors` changes floor tiles of the inner level for others of its sets: [x, y, style, sequence] each, x and y in tiles, the
  uppermost floor there (engine/patches/0513-pieces-near.patch).
- `walls` puts wall tiles over the seam: [x, y, orientation, style, sequence] each, x and y in tiles, the rest as in the tile
  set (.dt1). `tileSets` are the sets they need, in the outer level's rooms and in the inner one's, as lvlprest.txt's `Dt1Mask`.

The River of Flame loses its bridge to the Sanctuary and is reached by its own stairs. The seals' bosses come on the
nearest open ground in the Sanctuary, where 1.14d's search could end in the outer level or nowhere. A patch of levels.txt
that gives both levels the same `Layer` puts them on one minimap. Tiles from another
level type's files have no pictures on the minimap until automap.txt has rows for them under the level's own type: a patch table keyed
`*row`, with `+` for each new row, adds them (engine/patches/0533-automap-rows.patch).

## File aliases

`"fileAliases"` reads one of the game's files for another path (engine/patches/0501-file-aliases.patch), so a mod can use
the player's own art under a name the game asks for without carrying it:

```json
"fileAliases": { "data\\global\\monsters\\O6\\TR\\O6TRLITNUHTH.dcc": "data\\global\\monsters\\O6\\TR\\O6TRLITTNHTH.dcc" }
```

The last mod in the load order that names a path wins, before any mod's file of that path; the file it names is then
looked up as any is (mods first, then the MPQs). Where the game asks for a sprite as a `.dcc` and the art is a `.dc6`, as
the Hell Gate's is (token 1y), name the `.dc6` on both sides, and the game reads that (0516). Diablo II's unused townspeople have only the players' town animation
(TN), and are monsters with a neutral one (NU) through this.

## Gloves that strike

Gloves whose armor.txt row has `mindam` and `maxdam` give that damage to a player with no weapon in his hands, on top of
his bare hands' 1 to 2, with the row's `StrBonus` and `DexBonus` in place of bare hands' Strength bonus, as a boots row does for
a kick (engine/patches/0288-unarmed-gloves.patch). A weapon's damage takes nothing from them. The mod's string
`IblisUnarmedDamage` ("Unarmed Damage:") heads the line on the item; without it no line is drawn. 1.14d's gloves have none.

## Tempering and items with named effects

Three things that work together (engine/patches/0504 to 0506); Iblis: Unearthed uses all of them.

- **The Horadric Cube** asks each native `cube.transmute` behaviour, in the order of their names, before Diablo II's
  recipes. It gets the cube's items and may answer the press with `CubeTemper`: a copy of a rare in the cube, as a tempered
  item (Diablo II's own quality 9, which nothing in 1.14d makes). It keeps the base, defense, etherealness, sockets, name
  and class skills; up to a number of its affixes, picked at random, are rolled again with their lowest values raised;
  properties are added. 1.14d's save has no room for a tempered item's affixes, only for what they give, so the level they
  need is put on the item as `item_levelreq`.
  With `bJewelSocket` (engine/patches/0529) an item whose base can hold no socket, such as a ring, an amulet or a belt, gets
  one that takes a jewel only; a mod's string `ItemJewelSocket` ("Socketed for a Jewel") says so in its text. The level a
  tempered item asks for is the higher of its own and its fillers'.
- **Recipes that count.** In cubemain.txt an `op` on a stat of the first item (15 to 26; 16 is "no more than `value`") takes the
  stat's name in `param` (engine/patches/0529), so a mod's own stat can stop a recipe: Iblis: Unearthed's upgrades of a
  tempered item each add 1 to such a stat, and ask that it be 4 or less.
- **`worn.effect`**, registered as `worn:<Stat>`, is asked when a player whose worn items give him that stat hits, is hit,
  is about to block, blocks, kills, drinks a potion or dies. It can scale the damage or the potion, change the chance to
  block, keep the potion, heal, stun or destroy the item (`IblisWornEffect`, `WornHeal`, `WornStun`, `WornDestroy`).
- **`"itemEffects"`** in the manifest names the stat that says which effect an item has (its value, 1 up):

```json
"itemEffects": { "stat": "item_tempered", "strings": "UnearthedTempered", "once": true, "temperedColor": 11 }
```

  The string `<strings><n>` is drawn on a line of its own under a rare, crafted or tempered item's name, and
  `<strings><n>Text` (which may have several lines) among its properties. With `once`, an item with an effect can't be used
  while another is worn, on either weapon set: the first has to come off. `temperedColor` is the colour of a tempered item's
  name (11 purple; Diablo II's own is 10, dark green). The first mod in the load order with `"itemEffects"` has it.

- **As he casts, and each second** (engine/patches/0527): `IBLIS_WORN_CAST` comes as he is about to pay for a skill that costs mana, his target the
  other unit if he has one; `nDamage` is the cost and `nPercent` scales it (0: free, though he must have the mana to begin it).
  `IBLIS_WORN_SECOND` comes once a second while he lives. Every event says whether it is night in his act (`bNight`); for a potion,
  `bAtOnce` has one that heals over time give all its life now. `WornCharm(frames)` wins the other unit, a monster, over for a time as Mind
  Blast does (not a boss, a champion or a unique), and `WornNear(range, state, frames, stats)` puts a state with stats on every enemy near him.
- **`worn.item`** (engine/patches/0292), named alike, is asked once for each different value of the stat among the items he
  wears, with that value, so one stat can hold a different effect in each item (a mod's uniques, each with its own number), and
  their texts come from `"itemEffects"` without `once`. Both kinds can also draw a number (`WornRandom`), read a stat of his or
  of the other unit's (`WornStat`), cast a skill as Diablo II casts an item's own (`WornCast`), take mana or life
  (`WornSpendMana`, `WornLoseLife`), ask whether he has a weapon and strikes with it (`WornWeapon`), give charges back
  (`WornRecharge`), change the weapon's enhanced damage (`WornEnhance`), and raise the monster he killed or have it drop again
  (`WornRaise`, `WornDropAgain`). A `skill.cast` and a `missile.move` behaviour can ask whether the caster or the missile's owner
  wears such an item (`SkillWears`, `MissileOwnerWears`).

A passive skill can give two stats of its own, itemstatcost.txt rows the engine looks for by name (engine/patches/0293):

- **`passive_still_critical`** is a chance of a critical strike, added to `passive_critical_strike`'s, for blows and missiles, that
  counts only while the player has stood where he is for a second (25 frames).
- **`passive_close_damage`** is the percent more physical damage his missiles do to a target within ten sub-tiles of him; from there
  it falls to nothing at twenty.

A `missile.move` behaviour can look for another missile of the same owner with `MissileFindMissile(name, radius, &x, &y)`, which gives
the point that one flies toward: a laid trap that its owner's arrow sets off.

**Charges** (engine/patches/0294): `SkillCharges(state, skill, add, most, frames)`, from a `skill.cast` behaviour or a `missile.move` one on
the server, gives the caster or the missile's owner charges kept and drawn as the Assassin's are: a states.txt row with `pgsv`,
`pgsvoverlay` (the overlay for one, the next two for two and three) and `setfunc` and `remfunc` 1, whose `stat` counts them. They all end
that many frames after the last one gained. A negative `add` spends them, 0 asks how many there are. More than three are drawn as three,
and their number over the right skill's picture (engine/patches/0602).

**A missile that landed** (engine/patches/0296): a `missile.hit` behaviour, registered under the missiles.txt row's name, runs on the server
once such a missile has hit a unit and its damage is done, with the unit, the damage and whether it died; the `Skill` commands act for the
missile's owner. Diablo II keeps 31 letters of a row's name: a longer one is cut, and a behaviour under the full name never runs.

**A missile that ended** (engine/patches/0298): a `missile.stop` behaviour, called as a `missile.move` one is, runs once on the server when the
missile ends by itself: on what it hit, at a wall, or at the end of its range. A row may have one behaviour of each of the three kinds;
`IblisMissileHit`'s `pMemory` is what its `missile.move` behaviour keeps.

**A state that changes a player's shots** (engine/patches/0600): an `arrow.land` behaviour, registered under a states.txt state's name, runs
on the server where a player in that state lands a shot, a missile that carries his weapon's damage (`SrcDamage`): on each unit it
hits, and where it ends when that hit nothing. `SkillAs(skill, level)` names the skill its commands use. And with the states.txt column
**`ArrowMissile`** (a missiles.txt row) such shots are drawn with that row's picture while the state lasts; only the picture changes.

**A player unseen** (engine/patches/0601): while a player is in a state with the states.txt column **`Unseen`** 1 that gives him the
itemstatcost.txt stat **`state_unseen`** (how near, in sub-tiles, an enemy sees him), no monster finds him, those that hunted him lose him,
and he is drawn see-through. The state ends when an enemy that near has nothing in the way, or when he strikes, shoots, throws or
uses a skill; a skill with the skills.txt column **`KeepsUnseen`** 1 leaves it. One such state is looked for.

**A monster held in place** (engine/patches/0296): while a state gives a monster the itemstatcost.txt stat **`state_rooted`**, it starts no
walk or run, as when it has no way there, and stops the one it is on; it still turns, strikes and casts.

**A string of shots at one target** (engine/patches/0297): a skill on Strafe's functions (`srvstfunc` 8, `srvdofunc` 12, `cltstfunc` 13,
`cltdofunc` 20) with the skills.txt column **`OneTarget`** 1 keeps shooting the unit it was used on while that one lives, then the next in
range as Strafe does. Used at a place, it shoots at that place, where Strafe looks for a monster.

**A line of missiles further apart** (engine/patches/0298): the skills.txt column **`MissileSpread`** N lays the missiles of a skill on
Multiple Shot's functions (`srvdofunc` 8, `cltdofunc` 17) N times as far apart as they are, one of them always where the skill is aimed.

**A sure shot** (engine/patches/0299): with the skills.txt column **`SureStat`** (an itemstatcost.txt name), the missiles a skill makes while
its user has any of that stat (charges held, for one) are critical hits, land without a to-hit roll or a block, and go through every
unit they hit; a wall still stops them. Their rows need `Pierce` 1 and a `SrcDamage`.

**Missiles that pass over defense** (engine/patches/0636): the skills.txt columns **`DefenseIgnored`** and **`LevDefenseIgnored`** (percent, and percent more for each
level after the first) take that share off a unit's defense in the to-hit roll of the skill's missiles, up to 100. It counts in full on bosses and players, where the item
stat `item_fractionaltargetac` counts by half.

**A skill cheaper by a stat** (engine/patches/0297): the skills.txt columns **`ManaCut`** (percent) and **`ManaCutStat`** (an itemstatcost.txt
name) take that percent off the skill's mana for each point of the stat its user has: charges held, for one. The skill's text shows the
cost as it stands. **`ManaCutMost`** (engine/patches/0602) is the most it takes off in all, in percent.

**Gear that wears less often** (engine/patches/0607): an itemstatcost.txt row **`skill_slowerwear_percent`**, from a passive skill, a state or an item, is the chance
that an item of the player's keeps the point of durability it would have lost.

**Blinding the enemies before a unit** (engine/patches/0608): `SkillBlindFront(nX, nY, nRadius, nParts, nFrames)`, from a `skill.cast` behaviour,
blinds the hostile monsters within `nRadius` sub-tiles in `nParts` sixty-fourths of a circle towards (nX, nY) that the caster sees, with Dim Vision's
state and rules (a monster whose monstats `switchai` is 0 can't be), and returns how many.

**A burst from its first frame** (engine/patches/0609): a missile made with `SkillMissile` whose row has `LoopAnim` 0 starts at its first frame on
the clients. Its pace there is `AnimSpeed`, in sixteenths of a frame each of the game's 25 a second.

**A player turned to a statue** (engine/patches/0610): while a player is in a state with the states.txt column **`Statue`** 1 he can't walk, strike,
cast, block or be thrown back, and is drawn standing still; the state's `colorpri` and `colorshift` give him a colour (73 is grey). It is meant for a state
his own skill gives him; blows still hurt him, unless a `worn.effect` of a stat of the state takes them. One such state is looked for.
`SkillStateSooner(nUnitType, nUnitId, szState, nFrames)`, from a `skill.cast` behaviour, ends a unit's state so many frames sooner.

**A palm's blow, and who is before him** (engine/patches/0620), from a `skill.cast` behaviour. `SkillFront(nX, nY, nRange, nParts, ...)` lists the caster's enemies in sight within `nRange`
sub-tiles and `nParts` 64ths of a circle about the way to a point, the nearest first. `SkillPalmHit(nUnitType, nUnitId, nPercent, nToHit)` strikes one with his bare hands, whatever he holds:
his gloves' damage ("Gloves that strike"), rolled to hit and blocked as a melee blow is, from any distance. `WornWeapon` says bare hands while it lands. `WornWears("tors")`, from a
`worn.effect` or `worn.item` behaviour, is 1 while he wears an item of that itemtypes.txt kind anywhere.

**A charge that ends in a palm's blow** (engine/patches/0621): the skills.txt column **`PalmHit`** 1 on a skill with Charge's functions: a player's charge ends in `SkillPalmHit`'s blow,
`calc1` percent harder and with the row's `ToHit` and `LevToHit`, and throws nobody back. Not for a charge that runs through the line (`ThroughStat`).

**What a monster leaves as it dies** (engine/patches/0622): the states.txt column **`DeathMissile`** (a missiles.txt row's name): a monster that dies in that state leaves the missile where
it stands, whoever killed it. The missile is of the unit that put the state on it, with the state's skill and level; give its row `ClientSend` so that it is drawn.
Its `missile.move` behaviour has the dead one's most life in `nDeadLife` on the server (engine/patches/0623).

**A swing that takes in those beside** (engine/patches/0624): `IBLIS_WORN_SWING` asks a `worn.effect` or `worn.item` behaviour as the plain attack's blow is about to fall, with
or without a target, never for a bow. `WornSideBlows(nPercent, nToHit)`, from there, has the swing also strike the nearest enemy to each side of the way he strikes that a
melee blow reaches, for `nPercent` of what the weapon does, each rolled to hit for itself. As Hellfire's Monk does with a staff.

**Beside whom he strikes, at once** (engine/patches/0625): while a player is in a state with the states.txt column **`DashStrikes`**, a skill of a melee blow's reach (skills.txt `range`
h2h; the plain attack without a bow) used on an enemy up to that many sub-tiles off, with no wall or door between, sets him beside it instead of having him walk there, and the blow falls. **`DashMissile`**, a missiles.txt
row's name, is laid on every sub-tile of the way. Skills of no reach of their own (`none`) and those that shoot stay as they are.

**A unit nothing harms** (engine/patches/0626): while the itemstatcost.txt stat **`state_unharmed`** is above 0 on a unit (a state gives it), no hit of another unit's, blow, missile or spell,
takes life or mana from him, chills, stuns, poisons, staggers or throws him back, and nothing answers it as a hit. What a skill of his own costs him still counts. Poison and the like already on
him go on, and curses still take: end the first with `SkillStateSooner`, and give him `curse_resistance` 100 against the second. `state_untouched` (0611) is its lesser: blows and arrows alone.

**The fallen raised** (engine/patches/0628): `SkillRaise(nX, nY, nRange, nLifePercent, nManaPercent, ...)`, from a player's `skill.cast` behaviour, has the dead player nearest that point stand up
where he fell, if he is in the caster's level, no enemy of his and hasn't pressed Escape yet. What his body held and the experience in it are his again, as when he finds it. A hardcore player stays dead. With no player there the
caster's own dead mercenary comes back beside him, as a hirer brings one back but without the gold. It tells who and where he is, so the behaviour can go on with him (a state, a missile), and returns 0 with no one to raise.

**Who an aura of his would reach** (engine/patches/0632): `SkillAllies(nRange, aUnits, nMax)`, from a `skill.cast` behaviour, lists his party, their mercenaries and pets near him by the skill's `aurafilter`, never himself, so the
behaviour can heal or strengthen each (`SkillHeal`, `SkillStates`).

**Bad luck** (engine/patches/0633): two itemstatcost.txt stats by their names, which a mod's state gives a unit. `state_misses_percent`: so many in a hundred of the blows and arrows of its that would have landed miss (after
everything else, a place's `hitRule` included). `state_gold_percent`: a monster that dies with it drops so many percent more gold, added to its killer's own gold find, whoever kills it.

**A unit made of light** (engine/patches/0619): while a unit is in a state with the states.txt column **`LightRamp`**, 2 to 8 colours from dark to bright (`"4,12,76;120,130,250;255,255,255"`), its
picture is drawn in those colours by its own brightness, whatever it wears, at full light. The brightness runs through it in waves, a little over a second each, and it glows about its edge
in the ramp's darkest colours. Black stays, so Diablo's sprites keep the shadow in their picture. Up to four such states.

**A unit no blow touches** (engine/patches/0611): while the itemstatcost.txt stat **`state_untouched`** is above 0 on a unit (a state gives it), every melee
blow at it misses, and every arrow (a missile with `ToHit` and no `EType`) and every other missile that carries no elemental damage. Spells reach it.

**Taunt on all around** (engine/patches/0612): `SkillTauntAround(nRange)`, from a `skill.cast` behaviour, does Diablo II's Taunt to every enemy within `nRange`
sub-tiles that the caster sees, by the skill's own `aurafilter`, `auratargetstate` (`taunt`), `aurastat1` on and `auralencalc` (empty: for good), and
returns how many. A monster whose monstats `switchai` is 0 can't be taunted.

**The shield's own blow, thrown** (engine/patches/0613): `SkillShieldHit(nUnitType, nUnitId, nPercent)`, from a `skill.cast`, `missile.hit` or server `missile.move` behaviour,
strikes an enemy with the shield the caster holds as Smite does, from any distance, `nPercent` more than its own damage, with no stun; it returns the damage.
`SkillNextEnemy(nX, nY, nRange, nLastId, ...)` finds the enemy Chain Lightning would go to next. While a player of a class drawn as one whole sprite is in a state with
the states.txt column **`ShieldAway`** 1 he is drawn without his shield, though he wears it. One such state is looked for.

**A missile thrown in an arc** (engine/patches/0614): `MissileLob(nPixels)`, once, from a `missile.move` behaviour's first frame, has the missile drawn higher on its way
from where it is to where it is headed, `nPixels` at the middle. Only the picture rises: what it hits is on the ground, and the behaviour ends it where it lands
(a row with `CollideType` 6 stops at walls only). A missile whose `iblisfloor` (0274) is 1 lies under everyone in Diablo I's places too.

**What he holds** (engine/patches/0615): `WornItemType("staf")`, from a `worn.effect` or `worn.item` behaviour, is 1 while he holds an item of that itemtypes.txt kind in either
hand. A passive's own `passiveitype` binds a stat to blows with such a weapon: Diablo II keeps it where a spell's damage doesn't look, so a mastery of an element
"while holding a staff" is a state given while this is 1 (`WornState`).

**A staff's charges as fuel, and one skill that casts another** (engine/patches/0618), from a `worn.effect`, `worn.item` or `skill.cast` behaviour. `HeldCharges("staf", nSpend, ...)`
finds the first charged skill with `nSpend` charges left on an item of that itemtypes.txt kind in either hand, takes them, tells his client, and gives the skill's name and level and the
charges left; -1 without one, and 0 for `nSpend` only asks. `OwnSkillLevel` is his level in a skill. `CastAs(szSkill, nLevel, bAtTarget, nX, nY)` casts another skill as an item does, for
nothing and whether he has it or not, at a place or at the other unit of a worn behaviour. It leaves from him, as with items that cast on striking. It gives 0 for a skill no item can cast:
one whose skills.txt `ItemEffect` is empty. A blow taken whole by Energy Shield is still `IBLIS_WORN_STRUCK`, with `nDamage` 0.

**A mastery of magic** (engine/patches/0616): the stat `passive_mag_mastery`, which 1.14d's itemstatcost.txt has and its code never reads, adds its percent to a skill's or
missile's magic damage as `passive_fire_mastery` does to fire.

**A change of weapons** (engine/patches/0606): a `worn.effect` or `worn.item` behaviour is asked with **`IBLIS_WORN_SWITCH`** when the player has changed to his
other set of weapons. From any of its events it may use **`WornState`** (a state for some frames with stats, or its end), **`WornStateLeft`**, **`WornStateLonger`** (its end
put off, to at most so many frames from now) and **`WornOverlay`** (an overlay.txt picture once). The stat asked for may come from a passive skill as well as an item.

**A passive skill with a weapon for each stat** (engine/patches/0605): the skills.txt columns **`PassiveItype1`** to **`PassiveItype6`** (itemtypes.txt codes)
bind `passivestat1` to `6` each to its own kind of weapon, over `passiveitype`; such a stat needs `Send Param Bits` 8. For a stat with `fCallback` 1 and
`itemevent1` domeleedamage, `itemeventfunc1` **60** gives its percent chance to open wounds and **61** to stun for a second, with that weapon in either hand.
**`hitheals`** 1 on a skill with Zeal's functions (`srvdofunc` 13): each blow that lands gives him `calc6` percent of his life.

**A charge through the whole line** (engine/patches/0604): the skills.txt column **`ThroughStat`** (an itemstatcost.txt name) on a skill with Charge's
functions: a player who has any of the stat runs that many sub-tiles (40 at most) past his target, over everything but walls, and strikes each
enemy in reach once. `WornSkill(name)`, from a worn.item or worn.effect behaviour, tells whether the wearer is using that skill.

**A monster thrown back without art for it** (engine/patches/0603): the monstats2.txt column **`KnockDist`** (sub-tiles, with `mKB` 1) lets a blow
that knocks back throw a monster that far in its get-hit animation, in place of the knockback mode's own art, COF and animdata row.

**A summon that rises whole** (engine/patches/0634): the monstats2.txt column **`RisesWhole`** 1 plays the S1 animation a summon appears in (skills.txt
`summode` S1) from its first frame. 1.14d starts every monster that comes into view at a random frame, a rising skeleton too.

An item can only keep what its stat's save bits hold: a negative `toblock`, for one, comes back as a large bonus, which is
why the chance to block has its event.

## Strings

A mod adds or replaces the game's text with `strings/*.json`, read in file-name order, later mods last:

- D2R's own layout, so a player's D2R string files work as they are: a list of `{ "Key": "skillname384", "enUS":
  "Eldritch Blast", … }` entries (other members are ignored; `enUS` is the language read for now); or
- one object of `"key": "text"` pairs.

A key is looked up in the mods' strings before the game's three string tables, so a mod can name its own skills,
items and monsters (the keys its table rows give) and replace a stock text that the game finds by key. Text the
game finds by number (most of the menus) is not replaced. Each mod string gets a number from 30000 up, past the
tables' ranges, for the table fields that keep a string by number; 35,535 strings fit.

A mod's text replaces a stock key only when it takes the same arguments as the game's, in order (a number for `%d`,
`%+d`, `%i` or `%u`, a string for `%s`): the game's code fills it as it fills its own. Otherwise the game's text stays,
so D2R's "Duration: %d seconds", written for D2R's code, doesn't replace 1.14d's "seconds", which 1.14d's code puts
after a number. Wording changes come through: D2R's "%+d to Strength" for 1.14d's "+%d to Strength". The game's
formatter also takes `%+d` (sign always shown) and `%i`, and writes any other code as it stands where 1.14d halted
(engine/patches/0020).

Skill descriptions: skilldesc lines 76 (a synergy: textA filled with the skill name textB and calcA), 78 (textA filled
with the string textB) and 79 (as 76, calcA divided by calcB) are D2R's; 136 is D2R's 36 (calcA divided by calcB into
textA, or into textB when that is given and the value isn't 1), since 1.14d's 36 is another line. 74 and 75 are the
same in both. 79 and 136 write a value that isn't whole with one decimal ("+0.2 seconds per level"), as D2R does.

## Animation data

`AnimData.d2` gives each animation (a COF's name) its frames per direction, its speed and its per-frame events
(the attack's hit frame, a footstep). A mod adds or replaces records with `animdata/*.txt`: tab-separated, a header
line, then `CofName`, `FramesPerDirection`, `AnimationSpeed` and up to 144 frame events per line. The engine adds
them to the game's file when it loads; without them a new character folder's animations have no length.

## Saves per profile

- Each profile saves in `Profiles\<profile>\` inside 1.14d's save folder (`Saved Games\Diablo II\` by default, `Save\` beside the game in
  [portable play](ENGINE_SETTINGS.md#portable-play)), so
  saves stay in the player's own folder rather than next to the exe, which may not be writable. Vanilla (no profile)
  keeps 1.14d's save folder and writes `.d2s` files byte for byte as 1.14d does.
- A modded character records the profile's mods and their versions in `<name>.mods` beside its `.d2s`, which stays
  1.14d's format. Loading it with a different set (vanilla included) warns, naming what was added, removed or
  changed: OK plays it, Cancel goes back without loading it. Since profiles save apart, this only happens when a
  profile's mods change or a character is moved by hand.

### Row numbers

A row's number in itemstatcost.txt, skills.txt, uniqueitems.txt, setitems.txt, magicprefix.txt, magicsuffix.txt and
runes.txt is its place in the merged table: the `Id`/`ID` columns are labels the game doesn't read. A saved character
keeps those numbers (an item's stats and affixes, its unique, set or runeword, its skills), and the rows mods add come
after 1.14d's in load order, so adding a mod to a profile or reordering it used to renumber them.

A profile keeps them (engine/platform/Mods.cpp, `KeepRowNumbers`; 0414). The first time a row a mod adds is merged,
its place after 1.14d's last row goes into `Profiles\<profile>.ids`, by name (and which of the added rows with that
name, for magicprefix's repeated names). Each later start puts every added row back at its place:

- **Reordering mods** changes no number.
- **Adding a mod** puts its rows after every row the profile already has.
- **Removing a mod** leaves a blank row (`iblis-unused-<number>`) in each of its rows' places, so nothing after them
  moves. An item that had one of its stats or affixes still has the number, which now names nothing.
- **A patch that removes one of 1.14d's rows** (`*remove`) moves every row after it, so that table's places aren't
  kept, and `-modreport` says so.

Without a profile nothing is kept, and 1.14d's own rows never move. The file is written by the game; deleting it
starts the profile's numbering again from the load order (its characters' items then follow the new numbers).

Two profiles with the same mods can number their added rows differently, so the multiplayer lock takes the profile's
row numbers too: players whose numbers differ are refused, as for different mods. A profile's numbers aren't sent to
a joining player yet, so for now players need profiles that were set up the same way.

### D2R's game mode

D2R 3.x plays a game as one of three versions: the base game, Lord of Destruction ("expansion" in its data) and Reign
of the Warlock ("rotw"), the one its newest characters play. Its tables are shared, but some of its data and code have
a Reign of the Warlock version: `desecratedzones.json` gives each a block of Terror Zone settings, and only the
`rotw` block's Hell has Heralds. A mod's manifest `"d2rMode": "rotw"` makes the game play as Reign of the Warlock
wherever the engine has both (`IBLIS_ModRotw`); `"expansion"`, or no key, keeps the expansion's. So far the engine
reads the Terror Zones' settings from the `rotw` block (the `expansion` block where the file has no `rotw`).

A mod's own `desecratedzones.json` can have more than D2R's (0675; `Mods/better-diablo` has it). In a zone list,
`"after_baal": true` keeps the zones from a game until a character that has killed Baal in its difficulty is in it, and
`label` and `zone_label` are the automap's words. In a difficulty's `defaults`, `density_percent` is how many percent more
monsters a zone has. A difficulty the file leaves out has no zones when `after_baal` is set.

Heralds in a mod of its own (0679; `Mods/better-diablo` has them). A difficulty's `defaults` with `max_herald_tiers` and
`herald_tiers` has Heralds in the `expansion` block too. They need the states `herald` and `desecrated` in states.txt (both with `monstaydeath` and `bossstaydeath` 1 so the state survives death for drops and tier advancement) and a
missile `heraldspawner` in missiles.txt, all found by name, not by D2R's row. `herald_treasure_class` there names the treasure
class of a Herald whose monstats.txt row gives none, and a string `HeraldTier1` (to `HeraldTier9`) names the Heralds of that tier;
without one they have a unique monster's name.

itemstatcost.txt `SaveMin` (0679): the least value the stat can have on an item. 1.14d can't save a value under minus `Save Add`: a
resistance of -90 came back from a save as +166. With `SaveMin` such a value is saved in the top of the save bits' range and read
back as it was; items saved before read the same as long as none had 2^`Save Bits` + `SaveMin` or more (151 for a resistance with -105).

### Shared stash

With a mod's `sharedStashPages` in a game saved to local files (single player; not an open or TCP/IP game), the
stash has D2R's two tabs (engine/patches/0113-shared-stash.patch). Personal is the character's own stash. Shared has
the given number of pages, turned with the arrows under the grid ("Page 1 / 5"), and every character of the profile
playing the same load order sees the same ones: softcore characters in `SharedStashSoftCoreV2.d2i`, hardcore ones in
`SharedStashHardCoreV2.d2i`. D2R gives offline characters 3 shared pages and Reign of the Warlock characters 2 more,
so the Resurrected mod asks for 5.

Each load order has its own shared stash (0416; owner, 2026-12-15): the profile's mods' ids in order, their versions
left out so a mod's update keeps the stash. Its files are in `Stash <id>\` beside the profile's saves, with a
`load order.txt` naming the mods (`IBLIS_ModStashFile`). A character saved with another load order is warned when it's
loaded (above); played on, it uses the stash of the load order it's in now, and since every load order of a profile
numbers the rows its mods add the same way ("Row numbers"), that stash's items read as its own do. The stash from
before 0416 (beside the profile's saves) became the stash of the first load order to open it. A mod whose folder
holds only its `manifest.json` (such as `Mods/damage-numbers`) adds no items, so it doesn't count (0651): adding or
removing one keeps the stash. A stash kept under the whole list's id moves to the new place if that has none.

- The stash's grid holds the page shown, as PlugY does: a switch takes the grid's items out into the page left and
  puts the new page's items in (D2Game PLAYER/PlrSave.cpp, `IBLIS_StashSelectTab`). An item on the cursor stays there,
  so it can be carried from one page to another. The client asks for a page with button 0x60 of message 0x4F, which
  1.14d's client never sends.
- The stash opens on the Personal tab and goes back to it when closed. The `.d2s` always holds the personal page: a
  save made while a shared page is shown writes the personal items kept aside in place of the grid's, and writes the
  shared file too.
- The file has D2R's `.d2i` layout (a 64-byte header per page: 0xAA55AA55, hardcore, version, gold, the page's
  length; then the page's item list, "JM", a count and the items), but its items are 1.14d's (version 0x60), so it
  is not D2R's file and D2R's isn't ours.
- Gold (engine/patches/0115-shared-stash-gold.patch): the shared tab has one gold pool for all its pages, up to
  2,500,000 a page as D2R's has (D2Common 0x14034B2F0), kept in the file's first page header. On a shared page the
  stash's deposit and withdraw buttons move gold between the player and the pool; the personal stash's gold stays
  as it is. The server tells the client the pool with event 0x5A type 98.
- What a shared page refuses, as D2R's does: a quest item (misc.txt's `quest`, so the Horadric Cube and the quest
  items) can't be put on it, and an item on it can't be used, stacked onto, filled with scrolls or socketed. The
  player hears "I can't" and reads D2R's line (event 0x5A type 97; the mod's strings `SharedStashCantInsertItem`,
  `SharedStashCantUseItem`, `SharedStashCantSocketItem`, else D2R's English).
- Leaving a shared page, and any change to the pool, saves the shared file and the character together, so an item or
  gold moved between them is never in both files nor in neither. Before 0651 a switch from one shared page to another
  saved only the shared file. A page is shown to one player at a time.
- The shared and advanced files are written whole beside the old one and then put in its place, so a crash in the
  middle leaves the old file. A file that can't be read whole is copied to `<file>.damaged` first
  (`IBLIS_ModWriteStash`, `IBLIS_ModKeepDamaged`; 0651).
- Ctrl-click moves an item between the inventory (or the Charms tab) and the Personal or Shared page shown, where it
  fits (0651; button 0x68 of message 0x4F, the item's ID). The page's own rules hold, as for an item put by hand.
- The art is the mod's: `ui\panel\StashTabs` (D2R's legacy buyselltabs), `SharedStash` (additionalstash) and
  `StashNav` (buysellbtn); the tab and page names are the mod's strings `personal`, `shared` and `SharedStashPage`,
  else D2R's English. The Resurrected tool's `--legacy-ui` copies them.

### Framed stash

With a mod's `stashPageTabs`, the Expansion's stash is drawn in the frame of `ui.panel` (engine/patches/0661-better-diablo.patch;
`Mods/better-diablo` has it). Its picture comes from the player's own archives, so the mod brings no art.

- **The grid** is the size inventory.txt gives `Big Bank Page 1` and `Big Bank Page2` (`gridX`, `gridY`), up to 10 wide and
  15 high. The engine places it, so the other columns can stay as they are.
- **The tabs**, above the frame: `P` is the personal stash, `I`, `II` and so on are the shared pages, as many as
  `sharedStashPages` gives. Everything under "Shared stash" holds for them. Without shared pages, as in a TCP/IP game,
  there is no tab row.
- It needs a HUD at least 600 rows high, which `-sdl` always gives. With less, the control panel covers the lowest rows.
- A mod's `maps` adds its page as the last tab, `M`.
- A mod's `advancedStash` tabs are side tabs of the frame (see "Advanced stash").
- Taking the mod out, or making the grid smaller, leaves items without a place. Empty the cells that go first.

### Stash compendium

With a mod's `stashCompendium` the framed stash (`stashPageTabs`) has tabs at its left: Stash, Uniques and Set Items.
The last two hold one of each unique and set item, in a slot of its own
(engine/patches/0661-better-diablo.patch; `Mods/better-diablo` has it).

```json
"stashCompendium": { "types": [ ["Helms", ["helm"]], ["Daggers and Claws", ["knif", "h2h"]] ] }
```

- **`types`**, 1 to 16 of them, are the tabs A, B, C and so on over the uniques. Each is a name and the itemtypes.txt codes it
  takes, with the types under them (`helm` takes circlets and pelts too). An item goes in the first that takes it. One that
  none takes is counted, and only the search finds it.
- **The list** is every enabled row of uniqueitems.txt, or every row of setitems.txt, but for quest items. A card is
  lit while its item is in it. The button beside the progress goes through All, Owned and Missing; the search goes through
  every type.
- **The set items** have no types: each set of sets.txt has a page of its own, with all its items (more pages past six).
  Owned leaves the sets with an item in its slot, Missing those with an empty one; the search takes a set's name or an item's.
- **Putting in**: the item hotkeys' `transfer` and `transferStack`, and a double tap on touch, put an identified unique or
  set item from the inventory in its slot. If the slot is taken it goes to the stash. An item on the cursor goes in with a click on the
  cards. What the compendium doesn't take (unidentified, a second one, another quality) stays on the cursor, with the line
  `CompendiumRefuses` of the mod's strings.
- **In the popups** an identified unique or set item whose slot is empty has the line "Can be added to the compendium" (the
  string `CompendiumCanAdd`) wherever it is, with the stash closed too (engine/patches/0688-compendium-popup.patch).
- **Taking out**: a click on a lit card puts the item in the inventory, if it has room. The pointer over a lit card shows the
  item itself, with its own rolls and what is in its sockets.
- **The file** is `CompendiumSoftCoreV2.d2i` or `CompendiumHardCoreV2.d2i` in the shared stash's folder, so the profile's
  characters share it. It starts empty: nothing is put in for the player, and `Chronicle.json` isn't read or written for it.
  Take the items out before removing the mod. TCP/IP games have no compendium items.
- The side tabs are at the stash's left, or at its right where it is at the screen's edge (the Native HUD).
- **Drop chances**: the pointer over an empty card, or over any slot of the slot tabs (`advancedStash`; 0683), shows the ten
  monsters likeliest to drop it in one kill, with their area and difficulty, for the player's magic find and the players setting. They are worked out from the merged tables each time, so
  what a mod adds is in them without more:
  - every monster in a levels.txt row's `mon`, `nmon` and `umon` columns, at that level's own monster level. A level a mod's
    `maps` opens counts in Hell alone, with the atlas's magic find;
  - for a slot tab's item, what `maps` has any monster of Hell drop (`treasureClass` and `zone`), as "Any monster", "Any
    champion" and so on, Anywhere or in Corrupted zones;
  - every superunique a mod adds, and every monster it adds with `boss` or `primeevil`. A map's `boss` is in its map, and an
    endless one also with the deeper `treasureClass`;
  - for the area of another boss, give its superuniques.txt or monstats.txt row the engine's column `IblisArea`: a level's
    `Name` in levels.txt. Past Normal a boss that isn't `boss` or `noRatio` has that level's monster level, which decides what
    it can drop. Without the column no area is shown and the level is monstats.txt's.
  - Not counted: a boss's first-kill quest drop, chests, Terror Zones, Heralds, `monster.drop` behaviours, and what a map
    item rolls. `tests/mods/test-boss` adds a zone, a boss in it and a map.

### Charm inventory

With a mod's `charmInventory` in a single-player Expansion game, the inventory has two tabs over its grid, Items and
Charms (engine/patches/0648-charm-inventory.patch; `Mods/better-diablo` has it). The Charms tab is a second
grid of the same size (10x4 with 1.14d's inventory.txt) that takes charms alone, and charms work only from there: one in
the Items tab, the stash or the cube does nothing.

- A charm picked up, bought, made or taken from the cube goes to the Charms tab while it has room, else to Items.
- The tab is item page 5 (the inventory is 0, the cube 3, the stash 4), saved in the `.d2s` as any page is.
  `IBLIS_CharmPage` is the page charms work from: 0 where the tab isn't in use, as in 1.14d.
- As a character is loaded, charms in the inventory move to the tab. With the mod off, or in a TCP/IP game, they move
  back. One without room stays where it is: in a tab that isn't shown it is kept and saved, but can't be reached until
  the mod is on again or there is room as the character is loaded (`IBLIS_CharmSettle`).
- 1.14d itself doesn't know the page: turn the mod off and save once before taking such a character to it.
- The tabs' names are the strings `CharmTabItems` and `CharmTabCharms`, "Items" and "Charms" without them.
- The tabs are drawn from the panels' own stone, black and gold (0661), so a mod needs no art for them.

### Stats panel

With a mod's `advancedStats` (true) the character sheet has an "Advanced Stats" button, and the 8 key opens the same
panel when nothing is bound to 8 (engine/patches/0661-better-diablo.patch; `Mods/better-diablo` has it). It stands at the
right, or over the sheet when a right-hand panel is open. The key, the button, its close button and Escape close it.
With the mercenary's inventory open, the key shows the mercenary.

- It needs no art and no table. The numbers are what 1.14d's own damage and speed code reads, so a mod's changes count.
- Resistances are after the difficulty's penalty and before the cap, which is beside them. The lengths are what is left
  of a chill (cold resistance shortens it, too), a poison (the difficulty's penalty counts) and a curse.
- Base AR, defense and damage are before percent bonuses; the sheet has the final ones.
- Breakpoints go up to 200%, the one reached in orange and the frames it gives in brackets. IAS is for the right skill, else
  the left, when it is a plain swing, throw or kick: one swing of it, so not Zeal's or Dragon Talon's faster later blows.
  For any other skill it is the normal attack. FCR is the normal cast, not the slower one of Lightning and Chain Lightning.
- It needs a HUD at least 600 rows high, as the framed stash does.

### Affix ranges

With a mod's `affixRanges` (true) an item's popup shows, in grey after each value that was rolled, the least and the most it
could have been: `All Resistances +28 [20-35]` (engine/patches/0661-better-diablo.patch; `Mods/better-diablo` has it). A line
with two rolled numbers has both ranges: `Adds 1-20 lightning damage [1 to 11-23]`.

- The ranges are read from the item's own unique, set, affix, superior, runeword or crafting record, so a mod's tables count.
  When several affixes give the same stat, the range is their sum. A value that can't vary has no range.
- What is in an item's sockets counts as it is: the range is the item's own, moved by what the jewel or rune adds.
- Sockets rolled by an affix have a range too. The bonuses for wearing a whole set, a staff's own skills, charges and chances
  to cast have none, nor does the base's defense.
- A crafted item doesn't record its recipe. It is found from the item's kind and stats; when that isn't certain, or a value
  lies outside the range (the item was changed since), nothing is shown.

### Statistics

With a mod's `statistics` (true) Ctrl+T opens a page with the playtime, games, deaths and kills, and the runs of each boss
and super unique (engine/patches/0661-better-diablo.patch; `Mods/better-diablo` has it). The boxes at its top choose this
character or all of them, and the difficulty. A mod's own `ui.screen` or `ui.panel` on T takes the key instead.

- **A run** is a game the monster died in, however often it did. Its time is the time played from entering the game to the
  first kill, so one game can be a run of several bosses, each timed from the start.
- **Playtime** is counted as the Chronicle's (0649): loading and time away from the window don't count, a paused game does.
- **Kills** are the bestiary's: the player's, his hireling's and summons', and his party's; monsters with treasure alone.
  Uniques lists the super uniques (superuniques.txt). Bosses are the ones monstats.txt marks as such.
- They are in `Statistics.json` beside the saves, by character name and by row of `monstats.txt` and `superuniques.txt`,
  written every 30 seconds and on leaving a game. Nothing from before the first start with this patch is counted. A damaged
  file is kept as `Statistics.json.damaged`. A deleted character's numbers stay in "All characters".

### Maps

A mod's `maps` gives the game items that open a level of their own, made dense and dangerous by what the item rolled
(engine/patches/0654-maps.patch). Hell and the Expansion only.

```json
"maps": { "treasureClass": "Maps 1", "chance": [15, 100, 60, 800], "atlasBonus": 5,
          "list": [ { "item": "ma1", "levels": ["Map Restless Crypt 1", "Map Restless Crypt 2"], "boss": "Gravewarden Morvane",
                      "noImmune": "magic" } ],
          "endless": { "item": "ma7", "treasureClass": "Map Depths", "life": 15, "damage": 8, "resist": 2, "drop": 10 } }
```

- **The item** (`item`) is a misc.txt row with `pSpell` 16. Right-clicked in Hell, in its levels' act, it opens a red
  portal to one of `levels` not opened yet in this game and is used up; else the player reads why (the mod's strings
  `MapOnlyHell`, `MapOtherAct`, `MapAllOpen`) and keeps it. At most 32 maps.
- **The levels** are copies of a level: rows of `levels.txt`, with a row each in `lvlmaze.txt` (whose `Level` may be the
  level's `Name`) or `lvlprest.txt`. A character's own game keeps its seed, so a copy has the same layout each time.
  Give each a `Layer` from 100 up: 1.14d uses all of 0 to 99, and those from 100 are kept in a second automap file
  (`.mb0` beside `.ma0`). Keep x + y under 8191 tiles, or the automap halts.
- **Outdoor levels** (`DrlgType` 3, no row in `lvlmaze.txt` or `lvlprest.txt`) are laid out as one of 1.14d's own by
  `LevelType`: 2 as the Moo Moo Farm, 16 as the Canyon of the Magi, 27 as the Outer Steppes. Take the size and the
  `Sub...` columns from that level (39, 134, 104). Other level types have no outdoor layout for a mod's level.
- **An element without immunes** (a map's `"noImmune"`, optional): `physical`, `magic`, `fire`, `lightning`, `cold` or
  `poison`. No monster in its levels has over 75 of that resistance, whatever its kind, its unique mods or the map's
  rolls give it. The other resistances are as ever. Say it in the item's text: the engine doesn't.
- **The boss** (`boss`) is a superuniques.txt row, or a list of them: the first is the one that counts, the others come
  beside it (0675). With `"bossMods": false` in `maps`, none gets the two unique mods Hell adds at random. It comes in the room farthest from the portal, or in another when
  that one has no place for it. The rooms made with the portal, where the players arrive, stay without monsters.
- **What an item can roll**, by the itemstatcost.txt stats the mod adds: `map_density`, `map_life`, `map_damage` (percent
  more monsters, and life and damage for each), `map_resist` (taken off the players' resistances), `map_rarity` (magic
  find there), `map_quantity` (the chance that a monster drops twice), and `map_umod<N>`, which gives every monster
  monumod.txt's mod N.
- **Where they come from**: any monster killed in Hell drops from `treasureClass` with the `chance` of its kind, in ten
  thousandths: normal, champion, unique and minion, superunique. `"zone": { "treasureClass", "chance" }` is one more such
  drop, in a terrorized zone alone (0675).
- **The atlas**: the first time a character kills a map's boss, it is marked for good, and each mark adds `atlasBonus`
  percent to the chance of a map and to magic find in maps. It is kept in the mod's state file beside the save.
- **An endless map** (`endless`, optional): one of the list's items goes on. Its boss always leaves the same map one
  depth on, or at half the player's deepest when that is more, up to depth 1000.
  - The depth is the item's stat `map_depth` (itemstatcost.txt, 10 save bits), given by the property `map-depth`
    (properties.txt). The item itself comes from the treasure class `Map Next Depth`. The mod names all three.
  - Each depth adds `life` and `damage` percent to the monsters, takes `resist` points more off the players'
    resistances (100 at most with the item's own) and adds `drop` percent to `map_quantity` (500 at most). Over 100,
    that is a further drop for each full hundred.
  - The boss has one more unique mod every 5 depths, 3 at most, and no resistance over 75. Life stops growing at about
    two million.
  - From depth 1 the boss drops from `treasureClass` in place of its own.
  - The deepest depth whose boss the character has killed is in the mod's state file, and the item's text says it
    (strings `MapDeepestDepth`, and `MapDeepest` over the player's head). A `usetype` cube output keeps the depth.
- **The Maps tab**: with `sharedStashPages` too, the stash has one more shared page, for maps alone, as its last tab
  (string `maps`, `MapsStashOnlyMaps`). It is the shared file's page after the others, so an older file's pages stay
  as they are. `"stashTab": false` in `maps` leaves it out (0675).
- **A name after 1.14d's own twice-given one**: in monstats.txt a link to a row of 1.14d's end (`skeleton8`) gives the row
  before it. Copy the row under a name of the mod's and link to that.

A cubemain.txt output `corrupt` changes a finished item once and for all: `mod 1` is always given, then one of `mod 2`
to `mod 5` by its chance in a hundred, or the item turns into a rare of its base (`lvl`, the chance), or nothing more
happens. An item with the stat `item_corrupted` is refused by the cube afterwards.

With `op` 0 and a `value`, `corrupt` recipes for the same items are weighed instead (0675; `Mods/better-diablo` has 265):
one is picked, by its `value` against the others', and gives all of its `mod 1` to `mod 5`. `lvl` 100 makes the item a new
rare of its base, or of the quality the output names, ethereal if it was. Only these recipes then refuse a corrupted item.
Their `param` adds up what the inputs can't say: 1 a one-handed weapon, 2 a two-handed one, 4 a white item, 8 one that
isn't. Where a row with `sock` is picked for an item that has sockets or can't, another row that
changes the item is picked instead (0689), never one with `lvl`; with no other row the item is only marked. A white item with
sockets isn't taken, so no runeword either. The new rare gets one of the rows for the same inputs without `lvl` too.

`item_curse_resistance`, a stat of a mod's own, shortens the curses on its bearer by its percent, 75 at most, on top of 1.14d's
`curse_resistance` (0689). `itemeventfunc1` 28 on `domeleedamage` and `domissiledamage` gives life at each hit.

The popup shows `item_corrupted` in red. For the lines a corruption gave to be red too (engine/patches/0685-red-corruption.patch),
give the row one more mod, `corruption`, with its own number as min and max: a property (func1 1) of the stat `item_corruption`,
which the item keeps (`Mods/better-diablo`: 9 save bits, so 1 to 511). Never give a number to another row: items have it saved.

### Mercenary gear

With a mod's `mercenaryGear` in a single-player Expansion game, a mercenary wears gloves, boots and a belt as well
(engine/patches/0653-portable-and-mercenary-gear.patch; `Mods/better-diablo` has it). His panel is
laid out as Project Diablo 2's (engine/patches/0661-better-diablo.patch): the gloves under the weapon, the belt under
the body armour and the boots under the shield, which move up to make room. Its art is cut from the player's own
panels, so the mod brings none. A mod whose inventory.txt gives the hireling's record a place for the belt keeps its
own places for all three, and must draw them in its own panel. The items need his level, strength and dexterity as his other gear does, and are saved with him in the `.d2s` as that is.

- With the mod off, or in a TCP/IP game, the three places aren't shown and take nothing. What he wears there stays on
  him, works and is saved; to take it off, turn the mod on again.

### Advanced stash

With a mod's `advancedStash` beside `sharedStashPages`, in the same games as the shared stash, the tab bar has D2R's
five tabs: Personal, Shared, Gems, Materials and Runes (engine/patches/0210-advanced-stash.patch).
- **The pages:** each of the last three is a panel of slots, and each slot keeps one item kind (by its code) and a
  count, up to the manifest's `limit`. Its item is drawn in it, faded when there are none, with the count in its
  corner. The slot under the mouse shows the item's name and count, and "Click: take one, Shift-click: take all" when
  it holds some, with "Ctrl+Shift: to the cube" for a player who has one (the string `StashSlotHint`).
- **Shared, as D2R's:** every character of the profile sees the same counts. Softcore characters' are in
  `AdvancedStashSoftCoreV2.d2i` and hardcore ones' in `AdvancedStashHardCoreV2.d2i`, beside the saves. The file is
  "IBAS", the number of entries, then each entry's item code and count, four bytes each. Entries no slot keeps (a
  mod's list that changed) and counts over the limit stay in the file (0651).
- **Stacks (0651):** a stack counts as what it holds, so 12 Skeleton Keys add 12; before, they became 1. When the slot
  has room for a part, the rest stays in the stack. Shift-click takes keys out in full stacks.
- **Putting in:** holding an item and clicking the panel puts it in its slot. An item no slot keeps, an ethereal or
  personalized one, or one whose slot is full is refused: the player hears "I can't". These pages' grids take
  nothing.
- **Taking out:** clicking a slot takes one item out into the inventory, where it fits. As D2R's withdraw does, the
  item is made anew from its code.
- **Shortcuts (0647)** work while Gems, Materials or Runes is open. Ctrl-click a backpack item to deposit
  one. Shift-click to deposit every matching item from the backpack up to the slot limit. The slot is
  chosen by item code. Click or Ctrl-click a slot to withdraw one. Shift-click withdraws as many as fit.
  The belt and equipped items stay untouched.
- **On Personal and Shared too (0651):** Ctrl-click a gem, material or rune in the backpack puts one in its slot
  without turning to its tab; Shift-click puts in every matching one. Shift-click on one lying on the stash page does
  the same for that page. With the slot full, the item goes to the page as any other. Other items keep Ctrl-click's
  move between backpack and page.
- **The Horadric Cube (0651):** with the stash open, Ctrl+Shift-click an item in the backpack or on the page puts it
  in the cube, and Ctrl+Shift-click a slot withdraws one into it. Ctrl-click an item in the cube's grid takes it out
  to the backpack. With the cube's own window open, Ctrl-click moves items both ways. The cube refuses what doesn't
  fit, and itself.
- **Saving:** each transfer saves the counts and the character once.
- **Messages:** message 0x4F uses 0x65 for cursor deposits, 0x66 and 0x67 for one or all (item ID),
  and 0x63 for withdrawals (slot in the low word, high word 1 for a stack). 0x62 belongs to ground drops. The
  server sends the counts with event 0x5A type 112 (the slot << 16 | the count; 0xFFFFFFFF first, to clear them).
  1.14d uses none of these. Event type 121 is the tab the server shows, sent after its items; the client turns the page
  only then, so no frame has one tab's items on another (0661).
- **Gold:** these tabs have no gold.
- **Art:** the mod's `ui\panel\AdvStashTabs` (five tabs, 63x31: active frames 0-4, inactive 5-9),
  `AdvStashGems`, `AdvStashMats` and `AdvStashRunes` (the pages, in the stash panel's four pieces) and `AdvStashCube`
  (the cube cover). When AdvStashTabs is absent, patch 0647 fits the game's native shop tabs (`buyselltabs.dc6`)
  directly to the stash with no black text-box overlay, uses the shop arrows for shared pages and draws black slots
  against the quest log stone.
- **Names:** the tab names are the mod's strings `gems`, `materials` and `runes`, else English.
- **The Horadric Cube** (engine/patches/0211): as in D2R's Reign of the Warlock, a player who has the cube sees its
  grid on these pages, where the manifest's `cube` puts it, with D2R's Transmute button under it (`ui\panel\MiniConvert`,
  32x32, 27 right and 121 down from the grid).
  - The grid is the cube's own page, so items go in and out and Transmute works as in the cube, without opening it.
  - "Has the cube" means a Horadric Cube in the inventory, or on the personal stash page.
  - A player without one sees the cover (`AdvStashCube`), or without that art a faded cube and the strings
    `StashCubeHint1` to `StashCubeHint3`, "Keep the Cube / in your backpack / or Personal tab" in English.
  - The server tells the client with event 0x5A type 113 (1 or 0), and Transmute is button 0x64 of message 0x4F,
    which runs the cube's own transmute.
- **In the framed stash** (0661, with `stashPageTabs`; `Mods/better-diablo` has it): these tabs are side tabs under Stash,
  before a compendium's. `tabs` names them, `["Gems", "Runes", "Bossing", "Misc"]`, and a slot's tab is its place in that
  list. The row of page tabs stays above, and Stash goes back to the page last shown.
  - The frame needs no art: each slot is drawn in the stash's own cells, so squares are best 29x29 for each cell of the
    item. `y` counts from the page tabs' top, 24 above the frame; the room inside is x 18 to 302 and y 48 to 478.
  - With `cube` 24 or more under a tab's last slot, the cube has a pane of its own. The cube is as large as inventory.txt
    makes it, the Transmute button in the middle under it.
  - The shared gold is shown, put in and taken out here as on a shared page.
- **Left out:** D2R's Withdraw button on these pages takes items out of the previous season's stash (D2R's
  `AdvancedStashWithdrawTooltip`), which has no offline meaning, so it is not ported (Claude, 2026-12-10).

### Loot filter

D2R's loot filter (engine/patches/0214) needs a mod's `lootFilter`, which says what D2R's own tables say:
`{"categories": [[name, is equipment 0/1, parent row, quality filter 0/1], ...], "types": {item type code: category},
"items": {item code: category}}`.
- **Categories:** the rows of D2R's itemuicategories.txt, in order.
- **types:** itemtypes.txt's UICategory.
- **items:** an item's own UICatOverride, which wins over its type's.
- `tools/resurrected_tables.py` writes all three from D2R's tables.

The player's profiles are D2R's "profile code", the JSON D2R's loot filter screen exports and imports. They are
kept for every character of the save folder in `LootFilter.json`: `{"selected": name, "profiles": [code, ...]}`.
`lootFilter`'s `presets` (engine/patches/0248) is a list of profiles in the same code the mod ships: with no
`LootFilter.json` yet, the player starts with them (none selected, so every item is labelled until one is picked);
the screen's Presets button and `/lootfilter presets` add any the player hasn't, by name.
The selected profile decides which items the Show Items key (Alt) labels:
- an item a show rule matches is labelled;
- otherwise, one a hide rule matches is not;
- every other item is, and so is every quest item.

Matching follows D2R's rules, each with its rarities, qualities, categories (a category matches its children's
items), item codes and gold threshold. The item on the ground is unchanged, and pointing at it still names it.

In chat:
- `/lootfilter` lists the profiles.
- `/lootfilter <number or name>` selects one; `/lootfilter off` selects none.
- `/lootfilter import` adds the profile code on the clipboard and selects it.
- `/lootfilter export` puts the selected profile's code on the clipboard, for D2R or a filter builder.
- `/lootfilter reload` reads the file again.
- `/lootfilter presets` adds the mod's preset profiles the player hasn't (0248).

The Linux build has no clipboard: there, the code goes into `LootFilter.json` by hand.

The loot filter screen (engine/patches/0217): L opens it, when the player has bound nothing to L. Escape, L or its
X closes it. Since 0645:
- **Profile bar:** the arrows go through the profiles, and the one shown is in use and edited. A click on its name
  renames it. New, Delete (twice), Presets and Off.
- **Rules, at the left:** in use or not, Show or Hide, each in the color it gives. New, Copy, Delete (twice), Up, Down.
- **The chosen rule:** its name (a text box), rarity, normal/exceptional/elite, ethereal/socketed, and gold piles above
  or below an amount that is typed in.
- **Items:** the categories, each with how many of its base items the rule has. A click on a name lists its base items,
  with their exceptional and elite versions beside them; a check box takes a whole category or one item (an Aegis and
  no other shield). Taking one item out of a category that was checked whole keeps the others, by code. The search box
  finds a base item by name. In the profile code these are D2R's `equipmentCategory`, `itemCategory`,
  `equipmentItemCode` and `itemCode`.
- **How a Show rule's items look:** a color of the game's font, a sound as they drop, and a text for the label, where
  `%name%` stands for the item's own name. Each is taken from the first rule in the list that fits the item and sets it. They are
  the engine's own keys in the profile code (`iblisColor` 0 to 12, `iblisSound`, `iblisName`); whether D2R takes a code
  that has them was not tried.
- **Your own sounds:** `.wav` files in a `LootSounds` folder beside the game (up to 64, names up to 48 characters)
  are offered after the game's. They are read when the game starts. 16-bit PCM, 22050 Hz, mono is what the game's own are.
- **Saving:** each edit saves at once, in D2R's profile code.

### Item filter

A manifest's `"itemFilter": "filters/BetterDiablo.filter"` (0672) gives the game an item filter in the language of Project
Diablo 2's `.filter` files (`Mods/better-diablo/filters/BetterDiablo.filter` is one, with comments). Only the client's text and
automap change: no item, drop or packet does. A player adds filters as `Filters\*.filter` beside the game; one with the mod's
filter's own name is used in its place. In the game **Ctrl+L** opens the page: the filter, its strictness level, its sounds and
notices, and Reload Filters. In chat `/lootfilter` tells what is in use and the lines left out, and `/lootfilter 2`,
`/lootfilter off` and `/lootfilter reload` change it. The choice is kept in `ItemFilter.json` beside the saves.

| Line | Is |
|---|---|
| `ItemDisplay[conditions]: name{note}` | A rule. They are tried from the top, and the first whose conditions hold decides, unless it has `%CONTINUE%`: then `%NAME%` in the rules after it is the name (in the braces, the note) it made. An empty name hides the label; pointing at the item still names it, and quest items are always labelled |
| `Alias[NAME]: text` | `NAME` stands for the text in every rule |
| `Formula[X]: formula` | `FORMULAX` in conditions, `%FORMULAX%` in text; `$f(...)` has one in place. `+ - * / ^`, comparisons, IF AND OR XOR NOT COUNT EXP LN FLOOR CEIL ROUND MIN MAX MOD AVERAGE SQRT POW ABS SIGN |
| `ItemDisplayFilterName[]: name` | A strictness level, from 1; rules ask for it with `FILTLVL>1`. Level 0 is always there |
| `// ...` | A comment |

**Conditions** side by side must all hold; `OR`, `!` and brackets work as usual. An item's code (`r24`, `uit`) is one. Kinds:
`NMAG MAG RARE SET UNI CRAFT INF SUP ID ETH RW GEMMED NORM EXC ELT`, `ARMOR WEAPON HELM CHEST SHIELD GLOVES BOOTS BELT CIRC AXE
MACE SWORD DAGGER THROWING JAV SPEAR POLEARM BOW XBOW STAFF WAND SCEPTER 1H 2H DRU BAR DIN NEC SIN SOR ZON CLASS JEWELRY CHARM
QUIVER MISC` (and EQ1-7, WP1-13, CL1-7), the player's class (`AMAZON` ...), and where it is: `GROUND INVENTORY CUBE STASH EQUIPPED
MERC SHOP`. Numbers are compared with `= < > <= >=` or `~1-20`, and added with `+`: `ILVL ALVL CRAFTALVL REROLLALVL QLVL CLVL DIFF MAPID
FILTLVL PRICE GOLD RUNE GEMLEVEL GEMTYPE SOCK MAXSOCKETS ED DEF RES LVLREQ REQSTR REQDEX UPLVL UPSTR UPDEX QTY WIDTH HEIGHT`, the usual
stats (`IAS FCR FHR FRW LIFE MFIND` ...), `STAT39` (a row of itemstatcost.txt), `CHARSTAT0` (the player's), `SK54`, `OS54`, `CHSK54`,
`CLSK1`, `TABSK17`, `ALLSK`, `MULTI107,54`, `PREFIX`, `SUFFIX` and `AUTOMOD`. `GOLD`, `RUNE` and `GEMLEVEL` comparisons hold only for gold,
runes and gems.

**In the text**, `%NAME%`, `%BASENAME%`, `%RUNENAME%`, `%RUNENUM%`, `%GEMLEVEL%`, `%GEMTYPE%`, `%CODE%`, any number above between percent
signs, `%NL%` (a new line: lines go upwards, as the game's popups do), `%CL%` and `%CS%` (a line or space only between texts), `%PERCENT%`,
and the colours `%WHITE% %RED% %GREEN% %BLUE% %GOLD% %GRAY% %BLACK% %TAN% %ORANGE% %YELLOW% %DARK_GREEN% %PURPLE%` (`%CORAL% %SAGE% %TEAL%
%LIGHT_GRAY%` are the nearest of these). `%BORDER-62%`, `%MAP-62%`, `%DOT-62%` and `%PX-62%` mark the item on the automap, large to
small, in a colour of the palette (hexadecimal); a marked item's drop is also told in chat, in the colour `%NOTIFY-4%` gives, not at all
with `%NOTIFY-DEAD%`, and only up to level 2 with `%TIER-2%`. `%SOUNDID-14%` plays a row of sounds.txt. Marks and sounds come from every
rule that holds, past the one that decides, too.

What this game hasn't (map tiers, corruption, items Project Diablo 2 adds) matches nothing. A line that isn't understood is left out, and
the page and `/lootfilter` say which. `tests/item_filter_test.cpp` checks the language, and reads and times the filters it is given.

### The Holy Grail

With a mod's `chronicle.holyGrail` (true) the Chronicle (J, below) becomes a list of everything there is to find:

- **Unique, Sets and Runewords** show names even before discovery. The Grail includes enabled uniques,
  set pieces and complete runewords, including rows excluded by another mod's Chronicle settings.
  Rainbow Facets use separate row numbers. Runewords show the rune sequence, socket count and an example
  nonmagical base where one fits. Ladder restrictions still apply. For offline ladder recipes and events,
  use `-offlinecontent`.
- **Items** counts one per base code across qualities. It covers spawnable and quest rows plus special
  items such as keys, organs, essences and rejuvenation potions. The Legacy category lists the other base rows
  separately so they do not block completion. Random affix combinations share a base.
  Each tab uses the Chronicle's 2,048-entry limit.
- **Sources** show an example from the expansion act bosses' ordinary treasure classes at a sufficient
  level, vendor availability, quest guidance or a cube recipe. The boss search checks Normal through Hell.
  These are leads, not drop probabilities. Scripted sources assume stock rules. Custom tables, event conditions
  and game mode can change availability. Some table entries have no ordinary source.
- **Progress** uses the profile's `Chronicle.json`. Existing Chronicle events still count. Every quarter
  second during play and when opening the list, the mod also checks the local player's inventory, equipped
  gear, belt and loaded stash, including starter gear and trades. Unidentified items count toward their
  base only. Items disposed of before a scan can be missed. Open each character to register existing gear.
  Previously discarded items cannot be recovered from a save. No changes to drop rates or character format.
- **Playtime** (0649) shows at the screen's top left and in `/chronicle`: the time in games of all the profile's
  characters, counted from the first start with this patch. Loading and time away from the window don't count.
- **Bestiary** (0649) lists every super unique, boss and other monster with treasure, with its kills (champions and
  uniques apart). A kill by the player, a hireling or a summon counts, and a party member's kill too, in any area.
  Earlier kills are not in the saves, so all counts start at 0. A click on a monster opens its **loot table**: each base
  item (in any quality), unique and set item with the chance that one kill drops at least one, for the difficulty
  picked under the search box, and for a champion, a unique or a boss's quest drop where that differs. Back or Escape
  returns. **Remaining** leaves the items not collected yet.
  - The chances are worked out from the profile's own tables as the drop is rolled: NoDrop for the players setting, the
    character's magic find, the classes' quality bonuses and the limit of six items (`IBLIS_LootTable`, D2Game
    ITEMS/Items.cpp; `tests/bestiary_test.cpp` compares it with rolled drops).
  - The level is the monster's own from `monstats.txt`. In Nightmare and Hell an ordinary monster takes its area's level
    in the game, so a high area can drop more than its table shows. Terror Zone treasure and a unique that already
    dropped in the game are not taken into account. The Pandemonium bosses' event drops are not listed.
  - Kills and playtime are in `Bestiary.json` beside `Chronicle.json`, by row of `monstats.txt` and `superuniques.txt`,
    written every 30 seconds and on leaving a game.

### Chronicle

D2R's Chronicle (engine/patches/0215) needs a mod's `chronicle`: `{"exclude": {"sets": [set item, ...], "uniques":
[unique item, ...]}}`, the items it leaves out by index name (D2R's `disableChronicle`; `tools/resurrected_tables.py`
writes them).

- **When it records:**
  - A set item or unique that drops is marked with the players in the game.
  - While the item is unidentified, its tooltip says "Eligible for Chronicle" to them.
  - When one of them identifies it (scroll, tome or Cain), it is recorded for him, and for each of them still in the
    game and in his party (engine/patches/0235). A runeword is recorded when its
    maker makes it.
  - The marks last as long as the game, as D2R's do.
- **Where:** the record belongs to the save folder's characters, in `Chronicle.json` beside the saves. Each entry
  keeps its index name, name, finder, dropping monster and time.
- **In chat:** `/chronicle` shows the uniques, sets and runewords found against D2R's totals, and the five newest.
- **Strings:** `ChronicleEligibilityNotice` and `ChronicleItemFoundPrefix` from the mod's strings, else English.
- **The screen** (engine/patches/0216): J opens it, when the player has bound nothing to J. Escape, J or its X closes
  it. The manifest's `chronicle` also gives:
  - `categoryNames`: an item category's name, for the Uniques list, which groups its uniques by the loot filter's
    categories;
  - `runewordCategories`: `[[code, name], ...]`, the Runewords list's categories;
  - `runewords`: a runeword (runes.txt's Name) -> its categories' codes.
- **Search** (engine/patches/0231): a click on the box under the tabs gives it the keys; letters, digits, space, `'` and
  `-` type, Backspace deletes, Enter or Escape lets the keys go (none reach the bound keys meanwhile). The list shows the
  entries whose name holds the text, case ignored. The box's placeholder is the mod's string `ChronicleSearch`, else
  "Search".
- **The look** (engine/patches/0244): D2R's layout in LoD's art, as docs/RESURRECTED.md tells. Each entry shows its
  inventory picture shrunk to the row (found: its own `invfile`, else its base item's unique or set one; not found:
  the base item's, faded; a runeword: its first rune's). Strings it takes from the mod, else English: `Unique`,
  `Sets`, `Runewords`, `ChronicleFilterRemaining`, `ChronicleSearchPlaceholder`, `ChronicleComplete`,
  `ViewRewardsButton`, `ChronicleRewardsReturnToChronicle`, `ChronicleEntryFoundTimestampText`,
  `ChronicleEntryDroppedBy`, `ChronicleEntryFoundBy` (D2R's keys).
- **Rewards** (engine/patches/0243): a list completed earns D2R's reward for it, in the classic look, for the local
  player only: all the uniques, the **Backlight** (overlay.txt's `valkyrie` glow behind the player); all the set
  items, the **Footsteps** (missiles.txt's `footprint`, coloured green, left every two subtiles walked or run); all the
  runewords, the **Town Portal** (the player's own town portals in gold, RandTransforms.dat's row 3). The line at the
  Chronicle screen's View Rewards page (0244; a line at its top left before) shows each reward: ON or OFF once earned (a click turns it, saved as
  `rewardsOff` in `Chronicle.json`, a bit each: 1 Backlight, 2 Footsteps, 4 Town Portal), else how to earn it. Its
  texts are the mod's strings `ChronicleRewards…Title`, `…Description`, `On` and `Off` (D2R's keys), else English.

## The conflict report (E2)

`-modreport` writes `ModReport.txt`, and later the mod manager shows the same:

- for each file, which mods have it and which one wins;
- for each table field set by more than one mod, every value and the winner;
- each whole-table replacement, and the patches applied before it that it hides;
- Lua hooks and native detours that two mods register on the same behaviour;
- dependency, version and order problems.

## Scripts and native code (E4, E5)

Lua (E4) is not planned for now (owner, 2026-12-07); mod logic is native code. As designed, Lua mods (sandboxed, deterministic on the server: docs/ARCHITECTURE.md §3) and native mods (the versioned C
interface: §4) load in the same order, so a later mod's hook runs after an earlier one's. Both appear in the report.

### Native mods

A mod brings compiled code by naming a 64-bit DLL inside it and the interface it was built for:

```json
"native": { "library": "native\\mymod.dll", "interface": 1 }
```

The interface is `engine/include/IblisModApi.h`, plain C. After the profile's mods are read the engine loads each
library in load order (from a folder mod, or unpacked from a `.zip` mod with the other files of its folder, so a library
it loads from beside itself is there too; not from an `.mpq`) and calls its one export,
`int IblisModInit(const IblisEngine* pEngine)` (a mod built for a newer engine of the same interface checks
`pEngine->nSize` before using a function added at the end: `ReadFile` came after the first). The mod registers its
behaviours there by kind and name
(`pEngine->Register("place.enter", "mymod.welcome", &Welcome)`) and returns the `IBLIS_MOD_INTERFACE` it was built
with. The game stops with a message naming the mod when the manifest's `interface` or the library's answer isn't the
engine's, the library isn't in the mod or doesn't load, it has no `IblisModInit`, or a manifest names a behaviour no
library registered. A name two libraries register goes to the first; the report (`-modreport`) lists every behaviour
and the mod that registered it.

Mods reach the engine only through the functions in `IblisEngine` and the plain event structs: never the game's own
structures, which are still being named. Each struct starts with its size, so later engines add fields at the end
and older mods keep working; a change that would break a built mod is a new interface number.

The kinds of behaviour so far:

| Kind | Called | Gets |
|---|---|---|
| `ui.screen`, `ui.panel` | On the client each frame the player has the screen open | `IblisUi` with the controls of the stone screen or the framed panel. See Native screens below. |
| `place.enter` | On the server, when a player comes into a place whose `places` entry names it as `"onEnter"` | `IblisPlaceEvent`: the level, the level he came from (0 when he starts there), his unit id and name, the place's name |
| `level.populate` | On the server, once per game, level and difficulty, when the place's first room is filled | `IblisPopulateRequest`: the level, the place's `param`, the game's seed and difficulty; it writes the monsters and their squares |
| `monster.ai` | On the server, each time a monster whose monai row names it is ready for its next action | `IblisMonster`; it gives one command through `IblisEngine`'s `Ai` functions |
| `skill.cast` | On the server, when a cast of the skills.txt row of the same name lands, in place of its `srvdofunc` | `IblisSkillCast`: the skill and its level, the caster (class, position, life, mana, attributes), the target unit or point; it acts through `IblisEngine`'s `Skill` functions |
| `missile.move` | On the server and each client, every frame of each missile of the missiles.txt row of the same name, after its own do function | `IblisMissile`: the side, its age and range, where it is, started and was aimed, its target, owner, skill level, a seed both sides share, eight ints of memory; it acts through `IblisEngine`'s `Missile` functions (turn, end, spawn, find a unit near it) |
| `item.use` | On the server, when a player uses an item whose code names it, before Diablo II's own use | `IblisItemUse`: the item's code, level, quality and its skill property, the user's class and id, the difficulty; it answers keep, used up or refused, and can change the user's skills through `IblisEngine`'s `ItemUser` functions |
| `item.requirement` | On the client, when an item's tooltip is made; registered as `requirement:<item code>` (engine/patches/0066) | `IblisItemRequirement`: the item's code, quality, its skill property's id and name, the player's base level in that skill and his class; it fills a stat (itemstatcost.txt row), a value and a label and returns 1, and the tooltip shows "label: value", red when the player's base stat is below it. Refusing the item stays the mod's (its `item.use` or `skill.cast`), unless it sets `bEnforced` (engine/patches/0357): then the requirement is the item's own, as Strength's is (`ITEMS_CheckRequirements`, asked on the client and the server, the player's whole stat): below it the item can't be equipped, gives none of its stats and is drawn red, and the line is red by the whole stat. Since 0357 it is also given the item's first charged skill (`nChargedSkillId`, `szChargedSkill`) |
| `object.operate` | On the server, when a player operates an object of the objects.txt row it is registered under, before the row's OperateFn (engine/patches/0103) | `IblisObjectOperate`: the row, the object's id, sub-tile and mode, the level, its corner and the game's seed, the difficulty, the player's class and id, a seed draw; it answers 1 (handled) or 0 (the OperateFn runs), and acts through `IblisEngine`'s `Object` functions |
| `quest.event` | On the server, every one the mods register, in load order, whatever the place (engine/patches/0117; docs/QUESTS.md Q2): a player came into a level (and which exit of a Diablo I place he took), a monster died, a player picked up, dropped or used an item, or operated an object | `IblisQuestEvent`: the event, the player (id, name), the difficulty, the level, the previous level and the exit, the monster (its monstats Id, unique, superunique row), the item's code or the object's Name, the unit's id, the sub-tile and the level's corner; it answers nothing, and keeps its quests in its own state (`StateRead`, `StateWrite`); from it, and from `place.enter`, `ExitSet` opens, closes or restores a Diablo I place's exit and `WayInSet` a place's way in, for that game (engine/patches/0118); from `quest.event`, `QuestDrop`, `QuestSpawnMonster` and `QuestSound` make gold and an item, a monster or a sound near where the event happened (0121); a talk to a monster that can be talked to is an event too, with `QuestTalkTaken` to keep Diablo II's own talk from starting and `QuestText` to show a string in the talk box with its speech (0130), or in Diablo's quest box in a place that has it, with `QuestScroll` for Diablo's scroll speed (0131); a join event once a game, and `QuestLogSet` for a line of the player's quest log (0139); `QuestMonsterSwap` makes every monster of one monstats Id in a level of the game another, now and when rooms fill later (0140); `QuestMonsterKill` makes every monster of one monstats Id there now in a level of the game die with no killer, its treasure dropped or not (0335; not one that isn't `killable`); `QuestMonsterLeave` sends an NpcStationary character off after a set time as Izual's spirit goes, by his art's own death mode, with a sound (0510); `QuestPanelSet` sets a line of Diablo II's own quest log, for a quest the manifest's `"questLog"` lists (0511); `QuestItemRemove`, from a drop event, takes the dropped item off the ground once the event is done (0337) |
| `monster.drop` | On the server, as a monster killed in a place whose `"drop"` names it dies (engine/patches/0089) | `IblisMonsterDrop`: the monster, its levels, the difficulty, whether it is unique, the level, a seed; it writes gold and at most one item (base code, item level, quality, prefix and suffix or unique, by name) and returns 1 when that is the drop, 0 for the treasure class |
| `level.fixture` | On the server, once a game, as a fixture whose `"ask"` names it is about to be made (engine/patches/0500) | `IblisFixtureAsk`: the fixture's id, the level, the difficulty, the game's seed and its packs of guards, which it may change; it returns 0 to leave the fixture out |
| `cube.transmute` | On the server, when a player presses Transmute, before Diablo II's recipes (engine/patches/0504) | `IblisCubeUse`: the player and the cube's items; it answers with `CubeTemper` and returns 1, or 0 to leave the press |
| `worn.effect` | On the server, as something happens to a player whose worn items give him the stat it is registered under, `worn:<Stat>` (engine/patches/0505) | `IblisWornEffect`: the event, the stat's value, his life and mana, the other unit, the damage, and eight ints kept for him while the game runs |
| `worn.item` | As `worn.effect`, for each different value of the stat among his worn items (engine/patches/0292) | `IblisWornEffect`, `nEffect` that value |
| `missile.hit` | On the server, when a missile of the missiles.txt row of the same name has landed on a unit and its damage is done (engine/patches/0296) | `IblisMissileHit`: the missile, its owner and skill level, the unit, the damage and whether it died |
| `missile.stop` | On the server, once, when a missile of that row ends by itself: what it hit, a wall, its range (engine/patches/0298) | `IblisMissile`, as `missile.move` |
| `arrow.land` | On the server, where a player in the state of that name lands a shot (engine/patches/0600) | `IblisArrowLand`: the missile, where, whose, and what it hit |
| `level.generate` | On the server and each client, when a Diablo I place whose `"d1"` names it as `"generate"` is first needed in a game | `IblisLevelRequest`: the level, the place's `param` and the game's seed; it writes the grid and the exits (see "Generated levels and exits") |

`tests/mods/test-native` is the example: its library (the CMake target `test_native`) writes a line to ModLog.txt
when a player comes into its test town. Libraries are build output, so they are never committed: a mod's repo keeps
the source and its release carries the DLL.

On Linux the engine loads the `.so` of the same name beside the `.dll` the manifest names (`native/mymod.so`), so one mod
carries both.

### Native screens

Register a screen during `IblisModInit` with `engine->Register("ui.screen", "K", (void*)&Journal)`.
An uppercase letter binds Ctrl plus that letter in a game. O is reserved for Graphics. Check the return value.
A duplicate binding returns zero and the first mod keeps the key. Use `-modreport` to check the owner.

The client calls `int Journal(const IblisUi* ui)` once per frame while open. Return 1 to stay open or 0 to
close. Keep the tab, page, selection and input buffers in the mod. Draw controls in a stable order. The
interface and its functions are for the current frame only. A screen changes client state and grants no
server commands. Escape, the close control or the same shortcut closes the screen. Close Chronicle, Loot
Filter or Graphics before opening one. Tab cycles controls and Enter activates the focused control.

Register it as `ui.panel` instead to draw it in the framed panel, described below. A key belongs to one screen or
panel. Opening another by its key takes the place of the open one.

Coordinates start at the top left of the 640 by 476 Chronicle stone panel. Keep controls within x 4 to 635
and y 38 to 471. Out-of-bounds controls are skipped. Labels take UTF-8 text in the game's available fonts.

| Call | Result |
|---|---|
| `Title(text)` | Centered gold heading above the content. |
| `Label(x, y, width, text, color)` | One fitted line. Use 0 for white or 4 for gold. |
| `Button(x, y, text)`, `Tab(x, y, text, selected)` | A 128 by 35 stone button. Returns 1 on activation. The selected tab stays pressed. |
| `Input(x, y, buffer, capacity, hint)` | A 169 by 26 Chronicle search field. Returns 1 on edit. Supply a terminated buffer. It holds up to 38 characters plus the terminator. Letters are lowercased. Digits, spaces, hyphens, apostrophes and Backspace work too. |
| `Grid(x, y, cellWidth, columns, labels, count, selected)` | A row-major grid of selectable text cells at least 48 pixels wide, 32 pixels per row. Returns the activated zero-based index or -1. Use -1 for no selection. Pass the visible page only. |
| `Pager(x, y, page, pages)` | Returns the new zero-based page, clamped to the available range. Allow 384 by 35. The first pager takes Page Up, Page Down and wheel steps over the panel. |

#### The framed panel

`ui.panel` draws a 320 by 502 scrollwork frame in the style of the stash, with side tabs outside its left edge. Its
art is cut from Lord of Destruction's own panels in the player's archives, so a mod ships none. Coordinates start at the
frame's top left and controls must lie within it. The inside is x 15 to 304, y 21 to 456, and the footer below it runs
to y 495. The engine draws no close button here: return 0 from a control of your own. Escape and the shortcut still
close it. The panel needs a screen at least 600 rows high. At 640 by 480 the control panel covers its footer.

These calls come after `Pager` in `IblisUi`. Check `ui->nSize` before using them if the mod must also load on an engine
without them. All but `SideTabs` also work on the stone screen, and the older calls work in the panel where they fit.

| Call | Result |
|---|---|
| `SideTabs(y, labels, count, selected)` | Pointed tabs down the frame's left edge, 24 high each, between two chained caps of 20. Returns the activated index or -1. |
| `Cells(x, y, columns, labels, count, selected)` | A grid of 24 by 24 stone cells, such as the letters of an index. Returns the activated index or -1. |
| `Pane(x, y, width, height)` | A gold-rimmed marble area, at least 100 by 40. Draw it before what goes on it. |
| `Card(x, y, card)` | A 90 by 150 item card from an `IblisUiCard`: set `nSize`, the name (one or two lines) and the picture, the name of a file in `data\global\items` without `.dc6` (up to 39 characters). `lit` draws it in gold and colour, else grey and dimmed. `marked` adds the red gem. Returns 1 on activation. |
| `Icon(x, y, icon, lit)` | A stone button: `IBLIS_UI_FILTER` and `IBLIS_UI_GEM` are 24 by 24, `IBLIS_UI_ACCEPT` and `IBLIS_UI_CANCEL` 34 by 34. Returns 1 on activation. |
| `Progress(x, y, width, value, total)` | A 24 high box that reads `3% (15/425)`. |
| `Field(x, y, width, icon, text)` | A 20 high text box, with `IBLIS_UI_COIN`, `IBLIS_UI_SEARCH` or `IBLIS_UI_NONE`. |
| `Search(x, y, width, buffer, capacity, hint)` | A 20 high search field with a magnifier. The buffer follows `Input`'s rules. Returns 1 on edit. |
| `Pages(x, y, page, pages)` | Two arrows and `3/3`, 101 by 24. Returns the new zero-based page. Page Up, Page Down and the wheel work as they do for `Pager`. |

#### Trying the sample

Build the `test_ui` CMake target. Copy `tests/mods/test-ui/manifest.json` into `Mods/test-ui/` in a test
installation and the resulting DLL into `Mods/test-ui/native/test_ui.dll`. Add `test-ui` to a test profile
and press Ctrl+K in a game for the framed panel, or Ctrl+L for the stone screen. The sample in
`tests/mods/test-ui/src/test_ui.c` uses local entries to exercise every control without changing any game tables.

### Settings

A mod can have settings the player turns on and off (engine/patches/0435; designed for the Darkening's Hellfire switch,
its docs/DARKENING.md step D10). The manifest's `"settings"` lists them:

    "settings": [{ "id": "hellfire", "name": "Hellfire", "about": "what it does", "default": "on", "needs": "hellfire.mpq" }]

- **The Mods screen** shows the chosen mod's settings as buttons under its description ("Hellfire: on"): a mod's only
  setting on a wide button, the first two of several on two short ones (0437: the short button's font only just
  held "Hellfire: off"), each
  setting's `about` in gold in the description, and turns one on or off with a click. **Apply** keeps them: each
  setting not at its default becomes a line of IblisEngine.ini, `-modsetting iblis-darkening:hellfire=off`, and the
  running game follows the change at once (no restart). Cancel forgets them.
- **`-modsetting MOD:ID=on|off`** on the command line sets one too (the command line's first wins, then the ini's).
- **`"needs"`**: a file of the mod's `"convert"` sources; while it is in none of their places the setting is off, and the
  screen says so and won't turn it on (Hellfire without `hellfire.mpq`).
- **The mod reads it** with `IblisEngine::ModSetting("MOD:ID")` (1 on, 0 off, -1 no such setting), each time it matters.
  In a game with several players the server's reading is the game's, so the host's settings hold for every player.
  Settings aren't part of the multiplayer lock (E6).

### Converted files

A mod can be made without another game's art and sound and still use them: it ships a converter, which makes those
files on the player's machine from his own copy of that game, once, the first time the game starts with the mod (the
Darkening, from Diablo's and Hellfire's archives; owner, 2026-12-18):

```json
"convert": {
  "library": "native\\mymod_convert.dll", "version": "3f2a91c0",
  "sources": [ { "file": "DIABDAT.MPQ" }, { "file": "hellfire.mpq", "optional": true } ],
  "search": [ { "folder": "" }, { "folder": "hellfire" },
              { "registry": "SOFTWARE\\GOG.com\\Games\\1412601690", "value": "path" } ]
}
```

- `sources` are the files the converter reads. The engine looks for each in the `search` places in order: a folder of
  the game's (`""` the game's own folder), or a folder a registry value under HKEY_LOCAL_MACHINE names (read as a
  32-bit and then a 64-bit program sees it), with an optional `folder` inside it. A missing source stops the game
  with where it looked; an `optional` one is left out, and the converter is told.
- The cache is `%LOCALAPPDATA%\IblisEngine\Converted\<mod>-<version>\`. When it isn't complete, at start, before
  any native library loads or the game reads a file, the engine loads `library`, shows a small window with a bar, and
  calls its export `IblisModConvert` with an `IblisConvertHost` (engine/include/IblisModApi.h): the sources' paths, the
  mod's own files, writing a file into the cache (whole or not at all), progress, whether the player closed the
  window, and a log (`convert.log` in the cache; ModLog.txt with -modlog). Closing the window stops it; what was made
  stays, and the next start carries on. A failure stops the game with the converter's log.
- Once made, the cache is served as a folder behind the mod's own files: a file the mod holds wins, then the cache.
  `version` names the cache, so a mod changes it when its converter or what it makes changes (the Darkening's is a
  checksum of its converter and recipe) and the player's cache is made afresh; old caches are left as they are.

## Multiplayer (E6)

A Crossroads game requires every player to match the host's `gameplay` content: the manifests, the hash of every
file, in the load order. `visual` mods may differ per player. `server` mods run only on the server, so clients
don't need them; the host's game list (Crossroads) names them so a player knows what to expect.

- **The lock** is one line per gameplay mod in load order, `id version hash`, where the hash covers every file's
  name, size and CRC-32 (manifest.json and a native library included). A `.zip` mod's sizes and CRC-32s come from
  its central directory without unpacking anything (2026-12-16: summing its bytes unpacked the whole mod on the first
  join, 42 s for the Darkening's 744 MB, and the join timed out); a folder's or `.mpq`'s files are read and summed,
  so the same files lock alike packed or not. A classic mod (no manifest) is gameplay. Its
  32-bit token goes in the join packet; the full text is in `-modreport`.
- **No separate table hash.** The merged tables follow from the mods' files and the player's own 1.14d tables, so
  equal locks give equal tables when the base game is 1.14d (checked on first run, docs/ARCHITECTURE.md F8). A
  merged-table hash belongs in the desync check (F2) once it runs online, where a difference is found at the tick
  it matters.
- **1.14d's players** can join a host whose mods are all visual or server mods, and no other. A client with gameplay
  mods sends a version 1.14d's hosts refuse ("different version").

## The milestones with these parts

| # | Milestone | This document's parts |
|---|---|---|
| E1 | Virtual filesystem | Mods and profiles, files, classic mods, saves per profile |
| E2 | Manifest and mod manager | The manifest, load order, the conflict report, interface versions |
| E3 | Data mods | Patch tables, field merging, stages, key columns |
| E4 | Lua (not planned for now, owner, 2026-12-07) | Sandboxed scripts in load order, hooks in the report |
| E5 | Native mods | The C interface in load order, behaviours by name in the report |
| E6 | Multiplayer content lock | Kinds, hashes of files and merged tables |
| E7 | Iblis: Resurrected through the whole pipeline | Everything above |

## Checks

- With no profile, every M2 replay case stays identical with stock 1.14d, and saves are byte for byte 1.14d's.
- Each stage gets its own test mods: two mods editing different fields of one row keep both; the same field
  reports a conflict; a cycle is an error; a whole-table mod hides earlier patches and says so; a character from
  one profile warns in another and is refused in vanilla.

## Test switches

For trying a mod's skills without playing to them; each is off unless given on the command line
(engine/patches/0011-test-switches.patch):

- `-testlevel N` warps each player to level N once, after it joins (38 is Tristram, outside town, where every skill
  works).
- `-testdummy M` keeps a monster of monstats row M 4 subtiles from each player (in that level, with `-testlevel`):
  stunned, so it neither moves nor fights back, with 100,000 life, and a new one when it dies. 2 is a skeleton.
- `-testskills L` gives each player every skill of its class at level L.
- `-testcast A,B,...` has each player use those skills (skills.txt row numbers) in turn at its dummy, one every three
  seconds, as a cast runs them on the server: the start function, the do function, then the periodic run if the skill
  has one; no animation, mana or client function. 0 (Attack) instead lands a plain hit on the dummy, firing the
  player's hit events (a real attack needs its animation to reach the hit frame).
- `-testuse A,B,...` casts those skills for real, in turn, one every three seconds: each is given to the player at the
  `-testskills` level (or 1), set as its right skill and cast at the dummy as a click on it does (the animation, the
  client side and the mana, with mana raised to 1,000 first), whatever class the skill belongs to. `-modlog` gets a
  line per cast (the request's result, the skill's use state and mode) and one per drop in the dummy's life, so each
  skill's hits show; with it the switches run every frame. The cast is also sent to the player's own client (a click starts it there first, so the
  server tells only the others), so the skill's client missiles fly too (engine/patches/0033).

- A dying or dead player uses and casts nothing with `-testuse`, `-testcast` or `-testitem` (engine/patches/0436):
  before, a cast put him back in a live mode, so "You have died" never showed and Escape opened the game menu instead
  of restarting him in town.

- `-testitem A,B,...` makes each player one of each item code (item level 30, magic, so a book gets a spell), in
  turn every three seconds, and uses it as a right click does; `-modlog` gets a line per item: the code, whether it was
  made, the skill it names, that skill's level before and after, and the use's result (engine/patches/0054).
- `-teststat S,V,...` sets each player's base stat S to V (itemstatcost.txt row numbers), for trying an item's stat
  without the item: `-teststat 189,300` is a Flame Rift's Sunder value.
- `-testdummystat S,V,...` sets the dummy's base stat S to V: `-testdummystat 39,110` makes it immune to fire.
- `-testherald T,M[,D]` (with `-terrorzones`) makes, once a game, beside each player (in `-testlevel`'s level if given), a
  Herald of monstats row M at tier T, with difficulty D's Herald tiers (the game's own if D is not given); `-modlog` gets
  its class, tier, life, unique mods, damage boost and state (docs/HERALDS.md, engine/patches/0142). With `-testdrop N`
  it also rolls the Herald's treasure N times (difficulty D's), as its death in a terrorized zone would, takes the
  items off the ground again and logs the class it dropped by and a tally of the uniques and base items
  (engine/patches/0147).
- `-terrorumod N` (with `-terrorzones`) makes unique mod N the game's Terror Zone affix, in any difficulty, for
  trying one: `-terrorumod 6` makes the terrorized zone's monsters Extra Fast (engine/patches/0150).
- `-terrorzone N` (with `-terrorzones`) keeps terror zone N of the mod's desecratedzones.json terrorized, for
  trying a zone without waiting for it (docs/DIFFERENCES.md, "Terror Zones").
- `-testdrop N` rolls the dummy's treasure N times, once, as its death would with the player as the killer (for checking
  what a monster drops where it stands, as in a Terror Zone).
- `-testunique U,...` drops, once, a unique of uniqueitems.txt row U's base item at each player's feet, identified, at
  item level 99. The game picks among that base item's uniques, so a base with one unique gives that one: in the
  Resurrected mod `-testunique 408,409,410,411` gives the four Warlock grimoires.
- `-testobject O,...` makes, once, an object of objects.txt row O for each, in a row east of each player, 6 subtiles
  apart (in that level, with `-testlevel`): `-testobject 583,584,585,586` gives the Resurrected mod's Colossal altar and
  statues (engine/patches/0094).
- `-testportal L` opens, once, the cube's red portal to level L beside each player when he is in L's act, as
  cubemain's `Red Portal,lvl=L` output does: `-testlevel 109 -testportal 137` leads to the Resurrected mod's Colossal
  Summit (engine/patches/0097).
- `-testoperate S` has each player operate the first of those objects, once, S seconds after it is made, as a click on
  it does: `-testobject 583,584,585,586 -testoperate 4` wakes the Colossal Ancients (engine/patches/0083).
- `-testpad FILE` (with `-controller`) plays a gamepad script instead of reading a pad: lines of `frames buttons lx ly
  [rx ry]` (docs/CONTROLLER.md, "Testing without a pad"; engine/patches/0125).

`GAME_ARGS="-w -profile wcast -testlevel 38 -testdummy 2 -testskills 5 -testcast 373,373,375"` puts a Warlock in
Tristram with all his skills, something to cast them at, and has him summon two Goatmen and cast Death Mark.
`-testlevel 2 -testdummy 2 -testskills 10 -testcast 385,0,384,0,0` (in the Blood Moor) hexes the dummy with Hex Bane,
hits it, and casts Eldritch Blast, whose periodic runs then blast it.

