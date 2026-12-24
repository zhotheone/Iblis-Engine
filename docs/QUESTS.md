# Plan: quests by name (framework step D8, docs/DARKENING.md)

Written 2026-12-07, before any code. Owner rulings this follows:
- **D8 itself:** "it can have its own quest trackers and menu and such. maybe a separate quest tab for darkening quests"
  (2026-12-05).
- **Faithful to Diablo:** the Darkening's quests are 1:1 with Diablo I: every trigger, step and reward, and its quest
  log (2026-12-01).
- **No random leaving-out:** every quest is in every game (2026-12-02).
- **Kept per character:** quest progress stays with the character, and bosses come back each game (2026-12-02).
- **Hellfire switch:** Hellfire quest progress is kept even in a game with Hellfire off (2026-12-03).

## Where things stand

As of 2026-12-07, the Darkening has these pieces, but nothing connects them:
- **What a quest is:** its table, its speech, and its steps written down from Devilution
  (the Darkening's `rules/quests.json`).
- **Quest pieces in the levels:** placed by Devilution's own generators.
- **Quest monsters:** placed by Devilution's own `InitMonsters`.

What's missing because no quest state exists (Iblis-The-Darkening `docs/PLAYTHROUGH.md`):
- **Hell 3 to Hell 4:** level 15 has no stairs down to 16. In Diablo they open once Lazarus is dead.
- **Stairs to town:** the stairs up to town on levels 5, 9 and 13 stay closed. These aren't quests. Diablo always has
  them; taking them sets a per-character flag (`pTownWarps`) that opens the matching entrance in town. Hellfire also
  opens it at character level 10, 15 or 20 (devilution `town.cpp`, `trigs.cpp`, `player.cpp` WM_DIABTWARPUP).
- **Old Tristram's ways in:** the Hive and the Crypt open on arrival with no condition. Hellfire opens them with quest
  progress:
  - the Hive with the Farmer's rune bomb (Farmer's Orchard) or the Jersey quest;
  - the Crypt with the Cathedral map (Grave Matters), or once Crypt 1 has been visited.
- **Set levels:** Leoric's tomb, the Chamber of Bone, the Poisoned Water's cave and Lazarus's lair aren't places yet.

## The approach

The same split as the levels and the monsters (D6, D7):
- **The engine** gives the general pieces any mod can use: per-character state, events, actions and a log page.
- **The Darkening** runs Devilution's own quest code in its native code (`quests.cpp`: InitQuests, CheckQuests,
  CheckQuestKill, the talk and object handlers), with Diablo's ids and state (`_qactive`, `_qlog`, `_qvar1`,
  `_qvar2`, `_qmsg`). Writing each quest again as data would drift from Diablo. Running Devilution's code keeps every
  trigger as Diablo's, and it can be checked against devilution line for line.

Another mod can write its quests in its own native code the same way, or later as data on the same engine pieces.

## The engine pieces, in build order (one pull request each)

### Q1: per-character mod state

Built 2026-12-07 (engine/patches/0072-character-state.patch).

- **The storage:** a mod keeps its own bytes per character and difficulty. It reads them when the character joins a
  game and writes them when Diablo II saves the character.
- **Where:** beside the `.d2s`, as `<name>.mods` already is (E2): `<name>.<mod id>.state`. The `.d2s` stays byte for
  byte 1.14d's.
- **API:** `IblisEngine` gains `StateRead(nDifficulty, pBuffer, nMax)` and `StateWrite(nDifficulty, pData, nSize)`,
  for the player whose event is running.
- **Check:** a test mod writes a counter. It survives save, quit and load. A vanilla character's `.d2s` is unchanged.

### Q2: events

Built 2026-12-07 (engine/patches/0117-quest-events.patch; docs/MODDING.md, the native behaviours' table). As built:
- **One event per kind:** `IBLIS_QUEST_ENTER`, `KILL`, `PICKUP`, `DROP`, `USE`, `OBJECT` in `IblisQuestEvent`
  (engine/include/IblisModApi.h). An exit taken is part of the enter event: the exit of the Diablo I place he left
  (its `"exits"` number), or -1.
- **Every quest.event behaviour hears every event,** in load order, whatever the place. The mod decides what an
  event means for its quests, so the engine needs no list of quest places.
- **Not sent:** an enter for the level a game starts him in; a use from the belt (Diablo's quest items are used from
  the inventory or by dropping them). Talk came with Q6.
- **Checked** with the test mod `test-native.quest` (docs/DIFFERENCES.md, "Quest events for a mod"). A pick-up from
  the ground was not checked in game: its hooks sit beside 1.14d's own `QUESTS_ItemPickedUp` calls.

The plan, as written before the code:

A new behaviour kind, `quest.event`, runs on the server with the player, the level, and one of these:
- he enters a level, or takes an exit (which one, and from where);
- a monster dies (its monstats row, and whether it was unique, by name);
- he picks up an item, or drops or uses one at a square (Diablo's quest items are used by dropping them on a spot in
  town: the rune bomb, the Cathedral map);
- he uses an object (a book, a lever, a sarcophagus);
- he talks to a townsperson (Q6).

The behaviour reads and changes its state (Q1) and asks for actions (Q3).

**Check:** a test mod logs each kind once.

### Q3: actions

Exits and ways in built 2026-12-08 (engine/patches/0118-quest-exits.patch):
- **`ExitSet(level, exit, target)`:** a Diablo I place's exit leads to a level (which needs an exit leading back), is
  closed (0), or is as the manifest says (-1).
  - Closing only works before the exit opens in the game: an open pair stays.
  - An exit found closed is looked at again after any change.
- **`QuestStateRead(quest, state)`** (engine/patches/0517-quest-state.patch) reads a state of one of Diablo II's own quests from the
  event's player, by the quest's number in his save: 27 is Hell's Forge, whose state 13 is set as Mephisto's soulstone breaks.
- **`WayInSet(place, open)`,** with a place's `"fromOpen": false` in the manifest, keeps a way in shut until a quest
  opens it. 2 keeps it shut but showing, as the place's `"wayInShut"` object (engine/patches/0515); a way in open in the
  game stays open when asked for 2.
- **Scope:** both act on the game the behaviour was called for (`quest.event` or `place.enter`), and the changes go
  when the game ends. The mod keeps per-character facts (Diablo's `pTownWarps`) in its own state and sets them again
  on each enter.
- **Things,** built 2026-12-08 (engine/patches/0121-quest-things.patch), from a `quest.event` behaviour:
  - `QuestDrop(drop, x, y)`: gold and an item, as a `monster.drop` answers, on the free place nearest a square;
  - `QuestSpawnMonster(monster, x, y)`: a monstats Id there;
  - `QuestSound(name)`: a sounds.txt row played to the event's player, sent to his client as event type 99.

  - `QuestMonsterSwap(level, from, to)` (engine/patches/0140-quest-monster-swap.patch): every monster of one monstats
    Id in a level of the event's game becomes another where it stands, now and when rooms fill later (Diablo's
    towners change so).
  - `QuestMonsterKill(level, monster, drop)` (engine/patches/0335-quest-monster-kill.patch): every monster of one
    monstats Id in a level of the event's game that is there now dies where it stands, with no killer (no experience),
    its treasure dropped when asked (Diablo's M_StartKill(i, -1): Lachdanan laid to rest).
  - `QuestItemRemove()` (engine/patches/0337-quest-item-remove.patch): from a drop event, the dropped item goes from
    the ground once the event is done, for every player (Diablo's InvPutItem placing nothing: Hellfire's Rune Bomb
    used up at the Hive's entrance).
  - The killer of a monster.drop (engine/patches/0338-drop-killer.patch): `IblisMonsterDrop.nPlayerId`, the player who
    killed it (0 for none), so a drop can follow that player's quest (Hellfire's Brain in place of a monster's drop).
  - The square clicked for a drop (engine/patches/0339-drop-target.patch): a client with mods that have quest events
    sends the square under the cursor before dropping an item; the drop event's `nTargetX`, `nTargetY` carry it, as
    Diablo's InvPutItem uses the cursor's square (the Rune Bomb at the Hive, the Cathedral Map at the Crypt).
  - `QuestMonsterStat(level, monster, stat, value, op)` (engine/patches/0340-monster-stat.patch): a base stat of every
    monster of one monstats Id in a level of the event's game set, added to, scaled by a percent or copied from another
    stat (Na-Krul weakened by his tomes).
  - An item's player in `item.use` (engine/patches/0341-item-use-user.patch): the User commands act on the player who
    used the item (the Spectral Elixir's +3 to every attribute).
  - `QuestDrop` out of reach (engine/patches/0342-quest-drop-later.patch): a drop whose squares' room isn't filled yet is
    kept for the game and made when the room fills (the Golden Elixir and the Fungal Tome laid on arrival).
  - `QuestMonsterRemove(level, monster)` (engine/patches/0343-quest-monster-remove.patch): every monster of one
    monstats Id in a level goes, unseen and with nothing dropped, now and when rooms fill later (a townsperson Diablo
    leaves out).
  - `QuestSoundLater(name, ticks)` (engine/patches/0344-quest-sound-later.patch): `QuestSound` held by the client for
    that many of Diablo's game ticks (50 ms), as Diablo's sfxdelay holds a line after the player comes into a level
    or picks up a quest item.
  - `QuestItemKeep(key, item)` and `QuestItemLay(key, x, y)` (engine/patches/0345-quest-item-keep.patch): a ground item
    kept as `<key>.item` in the save folder for every character, and laid on a square later (Hellfire's Cornerstone of
    the World, kept in the registry). A pickup event's target is where the item lay.
  - `QuestMissile(missile, x, y)` (engine/patches/0346-quest-missile.patch): a missiles.txt row made still on a square
    (Hellfire's Rune Bomb explosions at the Hive).
  - `QuestPicture(key)` (engine/patches/0347-quest-picture.patch): a picture named in the mod's `"uiArt"` (a key
    starting `picture`) shown over the player's view until a click or key (Hellfire's Cathedral Map).
  - `QuestObjectAdd(object, x, y)` (engine/patches/0348-quest-object.patch): an object made on a square, now or when its
    room fills (the doors and lights Diablo's ObjChangeMap adds as Ogden's Sign opens level 4).
  - `QuestItemLaid(key)` (engine/patches/0351-pickup-events.patch): the unit id the item kept as `key` was laid as in
    this game, 0 while it is not; Diablo II lays it on the nearest free sub-tile, so its pickup is known by its unit.
    Since 0351 a pickup into the inventory, belt or a hand sends a pickup event too, not only onto the cursor.

  Squares count from the corner of the event's level and must be near where it happened (its room or one beside it).
  Diablo's quest drops fall where a monster died or where a player stands.
- **The log line moves to Q4,** with the page that shows it: what a page reads decides how a line is kept.

The plan, as written before the code:

From a `quest.event` behaviour, or when a level is made:
- **An exit:** open or close it. A level's exit that "stays closed" today, such as level 15's way down or the stairs
  to town, asks the mod first.
- **A way in:** open or close it. A place's `"from"` way in can name a condition the mod answers, instead of opening
  on arrival.
- **Things:** drop an item at a square, spawn a monster, play a sound or speech.
- **The log:** set a quest's log line.

**Check:** with a test condition, Old Tristram's Crypt way in stays shut until the test mod opens it.

### Q4: the quest log page

Diablo's log built 2026-12-08 (engine/patches/0139-diablo-quest-log.patch): in a place with its art (manifest
`"uiArt"` `"questLog"`, `"questLogPent"`, `"questLogFont"`, `"questLogFontGold"`, `"questLogFontTable"`,
`"questLogTitle"`, `"questLogClose"`), the quest log button and key open Diablo's log, as devilution's quests.cpp
draws and drives it. Its lines come from the mods: `QuestLogSet(name, order, shown, text, sound, speed)` from a
`quest.event` behaviour, and a new event, `IBLIS_QUEST_JOIN`, once a game when the player is in it, to send them all.
Since 0511 a mod's quests can stand on Diablo II's own quest log (`"questLog"`, `QuestPanelSet`; docs/MODDING.md), but only
on the acts' pages: a page of the Darkening's own there is not built. Not yet: Diablo's menu sounds.

The plan, as written before the code:

- **For Diablo's classes:** Diablo's quest log (quest.cel, "Quest Log", the spinning pentagram, a chosen quest replays
  its message), in the style of the character sheet (0068), as a class option, `"questLog": "diablo"`.
- **For Diablo II's classes:** a page of their own quest log, so their Darkening quests show "beside Acts I to V"
  (docs/DARKENING.md D8).
- **Check:** a quest set to "in the log" by the test mod shows on both, and a vanilla character's log is unchanged.

### Q5: set levels as places

The four set levels become places:
- made from Devilution's own `LoadSetMap` for their DUN files;
- entered as Diablo enters them: Leoric's tomb and the Poisoned Water by stairs on levels 3 and 2, the Chamber of Bone
  by stairs on level 6 after its book is read, Lazarus's lair by the red portal on level 15;
- each opened by the quest (Q3).

### Q6: talk (with D9)

Talk built 2026-12-08 (engine/patches/0130-quest-talk.patch):
- **`IBLIS_QUEST_TALK`:** a player clicked a monster that can be talked to (monstats `interact`), before Diablo II's
  own talk. Every event now also carries the player's class (its playerclass.txt Code) and level, for Diablo's
  per-class lines.
- **`QuestTalkTaken()`,** during that event, keeps Diablo II's talk (and its NPC menu) from starting.
- **`QuestText(key, sound)`** shows one of the mods' strings to the event's player in the scrolling talk box, with a
  sounds.txt row as its speech (event message type 100). The engine wraps the text to the box; a first line of
  digits is its scroll rate, as in Diablo II's own talk strings, and 60 otherwise. It shows whatever the NPC speech
  option says, and scrolls from the start without waiting for the speech, which a mod's row need not stream.
- **Diablo's quest box,** built 2026-12-08 (engine/patches/0131-diablo-quest-text.patch): in a place whose mod
  names `"uiArt"` `"questTextBox"`, `"questTextFont"` and `"questTextFontTable"`, the text scrolls as Diablo's
  `minitext.cpp` scrolls it instead: its parchment box and font, its speed per text (`QuestScroll(key, sound, speed)`,
  Diablo's `txtspd`; `QuestText` is speed 5), closed by a left click above the control panel, Esc, or leaving the
  level, with the speech stopped. Elsewhere it is Diablo II's talk box as above.
- **The townsfolk's menus** and Diablo's stores followed with D9 (engine/patches/0154, 0180 and after, 2026-12-08 and 09).

The plan, as written before the code:

- **Townsfolk:** they talk through Diablo's text box with its voice, and their quest lines come from the Darkening's
  `quest_talk.txt`.
- **Monsters that talk:** Gharbad, Zhar, Lachdanan, Lazarus and the others use the same box from `M_DoTalk`.
- **Shops:** they belong to D9 and come after.

## What the Darkening does on them, in order

1. **The town stairs:** levels 5, 9 and 13's stairs up go to Old Tristram, always. The town's entrances open per
   character, as `pTownWarps`, or at character level 10, 15 or 20 with Hellfire on. This needs Q1 and Q3.
2. **The Butcher:** D8's own check (docs/DARKENING.md):
   - The quest starts at the wounded townsman or in his room on level 2.
   - It is done when he is killed, and his Cleaver drops.
   - Kept, saved and loaded.
   - It shows in the log.
   This needs Q1 to Q4 and Q6's talk.
3. **Level 15's stairs to 16** open once Lazarus is dead, with Lazarus's lair (Q5) and his talk.
4. **The Hive's and the Crypt's ways in:**
   - the Hive with the rune bomb dropped at its entrance, or the Jersey quest;
   - the Crypt with the Cathedral map dropped at its entrance, or once Crypt 1 is visited.
5. **The rest:** the remaining quests, one or a few per pull request, each checked against devilution and listed in
   `docs/PLAYTHROUGH.md`.

## Decided by best judgement, unless the owner says otherwise

- **Running Devilution's quest code natively**, rather than a quest data language. It's the surest way to be 1:1, and
  it's how the levels and monsters are done.
- **State per difficulty**, as Diablo keeps a game per difficulty. A character's Hellfire quests stay in their state
  when he plays with Hellfire off (the 2026-12-03 ruling).
