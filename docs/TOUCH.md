# The touch interface (Android; `-touch` elsewhere)

The phone's interface, drawn in Diablo II's own art and fonts, read from the player's MPQs at run time. It is on in the
Android build and with `-touch`; without it nothing here runs and the game is unchanged. Building the app, and
what was done for Android and why: docs/ANDROID.md.

| Part | File |
|---|---|
| In play: stick, skill medallions, context button, toolbar, portrait, belt, quest line | `engine/platform/TouchControls.cpp` |
| The full screens | `engine/platform/TouchUi.cpp`, `TouchUi.h` |
| `-testtouch` | `engine/platform/TouchScript.cpp` |
| The game's side | `engine/patches/0652-android.patch`, with the rest of the Android build's changes to the game source; `0687-touch-mod-pages.patch`, what builds on the mods' own pages |

## How it works

- Each frame the game publishes what the screens need by name (`IBLIS_TouchUiInt`, `IBLIS_TouchUiText`: which panels are
  open, the grids' places, stats, skills, quests, waypoints). `touchui::Shown()` picks the screen from the open panels.
- A screen never changes the game itself. The game's panel stays open underneath, and a tap becomes the mouse move and
  click a player would make there (`Queue`), so the rules, checks and network messages are 1.14d's.
- Icons, buttons, stone, frames and letters are the game's small pictures enlarged by super-xBR (`Twice`): icons and
  buttons four times, the rest twice, one picture a frame as each is first shown.
- Item grids, the shop's tabs and the game's dialogs are parts of the game's own frame, copied enlarged ("lenses");
  a touch on one is the game's mouse at the matching point.

## In play

- The bottom bar covers the middle of the game's own control panel, between the orbs: level, gold, experience (the line
  along its top), run and stamina, weapon swap, hold (attack without walking), the skill sheet, and the belt.
- Top right: ground item names, automap, inventory (its tabs lead to the other screens), game menu; the character and
  skill tree buttons join them while there are points to spend.
- Attack and the skills find their own target: the enemy nearest the way the stick points, or simply the nearest with
  the stick at rest, on every side of the player. One behind a wall is taken last, and the target is kept while another
  is only a little better. With nothing to hit, Attack swings in place.
- A skill that is fired goes off as its button is touched, and holding the button repeats it. Dragged, the button gives
  the way to fire.
- A skill that is placed (Teleport, Leap, Blizzard, Meteor, curses, traps, summons, walls, Whirlwind) is cast on letting
  go. A tap casts it at the target, or for Teleport and Leap ahead. Held, a ring shows where it will land, and
  dragging moves the ring, up to the edge of the screen; red is blocked ground. Dragged back onto the button, letting go
  casts nothing. The stick keeps walking meanwhile. Which skills these are goes by their server function in skills.txt,
  so a mod's skills are placed when they use one of the same functions.
- An empty slot, or the bar's Skills button, opens the sheet that fills the slots.
- No cursor is drawn, in play or in the menus, except an item it holds.
- The context button takes only items the loot filters label.
- A tap on the mercenary's portrait opens his screen, with the bag beside it; with a potion held it heals him.

## The screens

Inventory with equipment, stash, cube, shop, mercenary, skill tree, character, quests, waypoints, gold (a number pad),
and any dialog of the game (townsfolk menus, hiring, confirmations), enlarged. Tap an item to read it, double tap for
its first action, drag to move it.

Not there, as 1.14d has nothing behind them: skill reset, auto-sort, filter, sell all junk, a waypoint price.
Trade between players keeps the game's own panels with the TAP / USE / LOOK / SHIFT buttons.

- More, the last tab, lists the pages that open by a key alone: Advanced Stats, Statistics, Item Filter, Chronicle, Loot
  Filter and a native mod's own (`TEXT_IblisTouchPages`), and party and chat. An open page is shown enlarged with its
  side tabs, a close button and, on a phone, a Keys button for its search field. At a waypoint this tab is Waypoints.
- A framed stash has its side tabs and gold at the left, so the grid or the tab's slots have the height. The orbs aren't
  drawn while it is open: they would cover the foot of a compendium page.
- With a mod's `bulkPoints`, +5 and +20 buttons spend that many points at a tap (skills: +5).
- An unidentified item's first action is Identify while a tome or scroll is carried. After Use on a scroll, the next item
  tapped is the one it is used on.

## Testing without a phone

`-touch -testtouch FILE` plays finger events and saves screenshots. One step a line, each run MS milliseconds after the
one before; X and Y are fractions of the screen:

    MS tap X Y          MS down X Y     MS move X Y     MS up X Y
    MS key VK           MS text WORD    MS shot FILE.bmp    MS quit
    MS down2 X Y        MS move2 X Y    MS up2 X Y      a second finger
    MS wait KEY[:INDEX]         until the published value isn't 0 (20 s at most)
    MS wait interact KIND       until the context button offers that kind
