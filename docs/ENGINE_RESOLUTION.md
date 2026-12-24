# Native high resolutions (x64/patches/0054)

    Game.exe -w -res 1920x1080
    Game.exe -w -res 2560x1440

`-res WIDTHxHEIGHT` plays the game at that size, drawn 1:1. It isn't an upscale: more of the world is in view, as
in the owner's target screenshot. Any size from 800×600 to 7680×4320 is accepted. Without `-res`, every mode is
1.14d's. The menus stay at their stock 800×600 in the middle of the window; the game itself runs at the full size.
Under SDL this is the Native HUD (`-nohudlayer`), and from 1600×1200 up it is drawn at the size divided by a whole
number and scaled back (engine/patches/0660): 1280×720 at 2560×1440.

## How it works

1.14d has a fourth resolution mode, mode 3 (1344×700), which every renderer already knows. With `-res`, mode 3 takes
the given size (`IBLIS_GetHighResolution`, D2Gfx/SRC/Window.cpp), and the client uses mode 3 where it would use
mode 2 (800×600). The engine's helpers are in `Source/Include/IblisResolution.h`.

- **Layout.** The client lays mode 3 out as its 800×600 layout, which it already places by `gnScreenWidth` and
  `gnScreenHeight` (704 uses). Its 37 mode checks ask `IBLIS_GetLayoutMode()`, which reports mode 3 as 2.
- **Side panels** anchor to the screen's left and right edges, centred vertically (`gnPanelOffsetX` 0,
  `gnPanelOffsetY` −(H − 480)/2). The positions inventory.txt and belts.txt give for 800×600 move by the difference.
  The 800×600 border strips beside the panels aren't drawn, because there is no gap to fill. 1.14d slides the view a
  quarter of the screen when one panel is open, and doesn't draw the world under the panel's whole column. Its
  panels fill the full height, so neither shows. A high-resolution panel is 320 wide and 432 rows tall, so the view
  doesn't slide (`IBLIS_SlideFor` is 0) and the world is drawn everywhere, with the panel over it
  (`IBLIS_WorldCoverFor` is 0). 1.14d's click and hover tests ask which half of the screen the mouse is in: the
  game's own two, each panel's handler (character, skill tree, quest log, party, waypoint, NPC text, inventory and
  trade) and unit hover and labels. At a high resolution they ask about the panel's 320 columns and 432 rows instead
  (`IBLIS_LeftPanelEdge`, `IBLIS_RightPanelEdge`, `IBLIS_InPanelRows`), so a click anywhere else reaches the world.
  The client, the floor drawer, the wall drawer and the renderer all use these helpers. With both panels open the
  world still shows between them.
- **Control panel.** The belt and the middle box stay at the bottom centre. Between each skill button and the middle
  box is a bridge level with the box (its 47 rows), made from the scrollwork rectangle along the top of 1.14d's
  800×600 panel border (`Panel\800BorderFrame`, x 460–741 and rows 4–35 of the frame as 1.14d places it, 282 × 32).
  Each gap holds whole copies of it: as many as stay closest to its own shape at 47 rows, one at 1920 wide and two at
  2560. They are scaled (nearest pixel) to the 47 rows and to exactly the gap. The art is read from the player's own
  MPQs at run time. The bridge is built once per width and copied into the frame each frame.
- **The wider view's rooms.** The server puts in sight the rooms near the player's room, which is enough for
  800×600. At a high resolution the client also holds in sight, on its own copy of the map, every room within the
  view's half-diagonal plus 3 tiles (15 tiles at 1080), and releases rooms 2 tiles past that. The floor and wall
  passes draw them. The server, its rooms and its units are untouched. The holds count in the in-sight count
  `wRoomsInList[1]`, and the server's "set in sight" now tests its own share (the count less the engine's holds).
  With no holds, that test is 1.14d's.
- **Renderer.** The GDI renderer draws any size. Its row table (`ganRowOffsets`) now reaches 4320 rows, where
  1.14d's 732 covered 700. The window recentres as it changes size.

## What was checked

- Without `-res`, all 14 replay cases are identical with stock 1.14d, and an 800×600 game screen with the inventory
  open matches the earlier build's pixel for pixel. Every engine change is behind mode 3, which nothing reaches
  without `-res`.
- At 1920×1080 and 2560×1440 (windowed):
  - the menus;
  - entering a game;
  - the inventory, character and both panels together;
  - the belt and its potions;
  - the control panel bridge;
  - walking across the Rogue Encampment, where rooms load and release around the player and no black edges show
    except the map's own border.
  - the quest log, the skill tree, the stash (with the inventory) and the automap, each with the world drawn all
    around the panel and no black edges.
  - with the quest log, the character panel or the inventory open, clicks beside, above and below the panel walk the
    player, and a click on the inventory still picks up an item.

## Not yet

- **Renderers.** Only the GDI renderer's drawing draws a high resolution: windowed with `-w`, or presented through
  SDL 3 with `-sdl` (docs/ENGINE_SDL.md), which also gives fullscreen at the display's size. Direct3D, DirectDraw
  and Glide still have mode 3 at 1344×700, and the bridge is drawn in software.
- **Options.** The in-game resolution option still reads "800×600"; with `-res` it selects the high resolution. The
  settings layer (M4) will name the sizes.
- **Unchecked screens.**
  - Arreat Summit's sky backdrop is a fixed grid of 256-pixel tiles.
  - The NPC trade screen, the cube and the hireling panel are laid out by the same rules as the stash, but haven't
    been looked at at these sizes. The test character has no cube or hireling, and the trade screen needs a scripted
    walk to a merchant.

## Framed side panels under -hud (2026-12-05)

Under `-hud` the game is 600 rows tall at the screen's shape (1066×600 at 16:9), the height of 1.14d's 800×600 panel
frame (`Panel\800BorderFrame`). 1.14d already draws that frame as two halves, one per side panel
(`PANEL_DrawBorderFrameLeft` and `PANEL_DrawBorderFrameRight`, 400 columns each). With `-hud` the panels now sit inside
those halves as at 800×600: the left half at the screen's left edge as 1.14d places it, the right half moved to the
right edge (by the screen's width less 800), and the world drawn and playable between them, as Resurrected lays its
panels out. `IBLIS_FramedPanels()` (IblisResolution.h) turns it on: `gnPanelOffsetX` is 1.14d's 0x50 again, the
panels' click and hover edges are the frames' (400 from each edge, every row), and the frames are drawn with their own
draw shifts inside the control panel's `IblisHudScope`. Without `-hud` (1:1 sizes such as `-res`), the panels stay at
the screen's edges without the frame.

Checked at 1920×1080 (1066×600 scaled 1.8×): the inventory alone, then with the character panel; walking by
clicking the ground between them; picking a scroll up in the inventory and dropping it in another cell; all 14 replay
cases identical.

