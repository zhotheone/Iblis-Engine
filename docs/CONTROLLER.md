# Controller play

`-controller` lets a gamepad play the game: walking with the stick, attacking and talking to what the stick points at,
skills on the face buttons, potions on the d-pad, as D2R's controller mode does. It is off by default; without it
nothing here runs and the game plays as 1.14d (docs/DIFFERENCES.md, "Controller").

The pad is read through SDL 3's gamepad API (engine/platform/Gamepad.cpp), so any pad SDL knows works (XInput,
DualShock/DualSense, Switch Pro, Steam Input). The game side is engine/patches/0125-controller.patch:
`PLAYER_IblisControllerUpdate` in D2Client's UNIT/Player.cpp, called from the game loop beside auto gold.

## How it plays

| Input | In the game | With a panel open, or in cursor mode |
| --- | --- | --- |
| Left stick | Walks the way it points; past 0.8 of its travel, runs | Moves the mouse cursor |
| A | The left skill at the target (attack, talk to an NPC, open a chest, pick an item up); held, it keeps going as a held mouse button does | Left mouse button |
| B | The right skill at the target, held the same way | Closes the panels |
| X | Skill hotkey F1 cast at the target; with RT held, F5 | Right mouse button |
| Y, LB, RB | Skill hotkeys F2-F4 cast at the target; with RT held, F6-F8 | - |
| D-pad up, right, down, left | Belt columns 1, 2, 3, 4 | The next inventory cell or equipment slot that way |
| Back | Inventory | Inventory |
| Start | Game menu | Game menu |
| LT | Item names on the ground (held Alt) | Item names |
| Right stick click | Cursor mode on or off | Cursor mode on or off |

The target is what the stick points at, highlighted as the mouse's hover unit is (its name and life bar), so the
player sees what A will hit before pressing it. With the stick at rest it keeps the last direction. The highlight is
only the pad's while the pad is in use: three seconds after the last input the mouse gets its hover back, so the
mouse and keyboard still work beside the pad.

What a button aims at depends on its skill, as D2R's per-skill target groups do, read here from the skill's own
skills.txt columns (so a mod's skills get it too):

| Skill | Aims at |
| --- | --- |
| `TargetCorpse` (Raise Skeleton, Corpse Explosion, Find Item, ...) | Corpses |
| `TargetItem` (Telekinesis, Iron Golem) | Items on the ground; Telekinesis enemies too |
| `TargetPet` | The player's own summons |
| `TargetAlly` (Holy Bolt, ...) | Allies (players and their summons) and enemies |
| cast on oneself, by its server function (Battle Orders, Frozen Armor, ...) | Nothing: cast where the player stands |
| Any other | Enemies |

A's left skill, when it aims at enemies, also takes townsfolk, objects and items on the ground (D2R's
`allowInteractOnDefaultAttack`), so A attacks, talks, opens and picks up. While B is held the highlight shows B's
target. Whether a corpse or an ally can be a target at all is the game's own test (`CUNIT_IsUnitSelectable`), which
follows the selected skills as it does for the mouse; for that a hotkey's skill is selected before its target is
looked for.

A hotkey cast works as Quick Cast does (engine/patches/0103): the hotkey's skill is selected, cast at its target, and
the button's old skill selected again, except for a passive skill or an aura, which is only selected. A hotkey whose
skill the button already has casts it too. Each cast rumbles the pad lightly (D2R's DefaultSkillUseRumble: 0.25 low,
0.2 high, 100 ms).

Inventory, stash, shops and the other panels are worked with the cursor: the stick moves it and A and X are the left and right
mouse buttons. The d-pad steps it from cell to cell, as D2R's controller moves between inventory cells
(engine/patches/0127-controller-cells.patch): each press puts the cursor on the centre of the next cell that way,
across every open grid (the inventory, the stash, the cube, a shop, both pages of a trade) and the equipment slots;
off every cell, a press goes to the nearest one. Cursor mode (right stick click) does the same
outside the panels, for the automap, the skill tree and anything else that wants a mouse.

## The menus

Before the game, the front end's screens are worked the same way (engine/patches/0126-controller-menus.patch, from
D2Win's message loop): the sticks move the cursor and A clicks; the d-pad sends the arrow keys and Start Enter, which
the lists and dialogs take (Start on the character screen plays the selected character); B sends Escape, each
screen's back or cancel button. On the main menu B does nothing, since its Escape is Exit Diablo II.

Typing (a new character's name, an address) has an on-screen keyboard, as D2R's controller mode does
(engine/patches/0128-controller-keyboard.patch): while an edit box has the focus, Y opens it over the top of the
screen, and it opens by itself when a box takes the focus while the pad is in use (an input in the last ten
seconds). The d-pad or the left stick moves over the keys (held, it repeats), A types the key, X erases, Y is Shift,
B closes it, and Start closes it and presses Enter. Its last row has Shift, Space, Erase and Done. The edit box
itself still decides which characters it takes (a character's name: letters and one `-` or `_`).

## How D2R does it (what this follows)

Read from D2R's own data (`data/global/excel/controllersettings.json`, `controllerskillsettings.json`) and its code
(the Iblis-Resurrected decomp's briefs; nothing of D2R's is in this repo):

- A `ControllerManager` singleton keeps a state per local player and ticks once a frame. The stick is normalised and
  turned 45 degrees from the screen into the isometric world (D2R does it with a quaternion). Past
  `stickRunToggleThreshold` (0.8) the player runs.
- The target is picked per unit type, each with a cone (`targetAcquisitionRange`, degrees), a reach
  (`targetAcquisitionDistance`, in tiles) and a weight between distance and angle (`targetWeightScale`): monsters
  (melee 180/20/0.463, ranged 180/22/0.6, a middle ground 180/22/0.35 that classes such as the Amazon use), players
  180/35/0.5, objects 360/5.2/0.949, items 360/4/1.0, NPCs 180/4/1.0, pets and allies 180/35/0.5. Each candidate's
  score is `weight * distance / reach + (1 - weight) * angle / (cone / 2)`, lowest wins. This patch uses those
  numbers: hostile monsters 22/180/0.35, NPCs 4/180/1.0, hostile players outside town 35/180/0.5, objects
  5.2/360/0.949, items on the ground 4/360/1.0.
- Six buttons hold six skill slots, twelve with the right trigger held; Attack is on A by default and the class's
  first skill on B. D2R also has pseudo-skills (Interaction 357, Loot 358, Cube Loot 370) and, per skill, a usage type
  (attack, self-cast, interact, consume) and a target group (enemies, corpses, allies, own summons, loot, ...), so a
  corpse skill aims at corpses. Here the slots are the eight skill hotkeys the game already has, and the groups come
  from skills.txt's target columns (above) rather than a table of D2R's skills.
- Docking the target, predictive targeting, a free-target reticle, focus-based menu navigation and rumble beyond the skill-use one are D2R features not done here.

## Testing without a pad

`-testpad FILE` (with `-controller`) plays a script instead of reading a pad, from the first frame the pad is read (the
main menu, after the intro). Each
line is `frames buttons lx ly [rx ry]`: hold those buttons (`A+RT`, `-` for none; names A B X Y LB RB BACK START LS RS
UP DOWN LEFT RIGHT LT RT) and stick values for that many pad frames (40 ms each), then the next line. After the last
line the pad is let go.

```
120 - 0 0
40 A 0 0
20 - 0 0
3 BACK 0 0
20 - 0 0
3 B 0 0
```

In a game (the menus read the script too, so start it with enough idle frames to get there), with `-testlevel 2
-testdummy 2`, that attacks the skeleton the stick last pointed at for 40 frames, then opens the inventory and closes
it with B. From the main menu, with the cursor on its middle, `33 - 0 0.5` then `5 A 0 0` clicks Single Player and
`3 START 0 0` a little later plays the selected character.
