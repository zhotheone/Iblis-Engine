# The HUD layer: the world at full resolution under a big HUD

The HUD layer is `-hud`'s large HUD at every resolution while the world is drawn sharp at the full resolution. The
world is the desktop's size, or the size chosen in Video Options (or given with `-res`). Because the world is drawn
1:1 at that size, the camera is zoomed out: the view shows much more of the level than 800x600 did.

Under `-sdl` the default is the classic zoom (since 2026-12-04; from 2026-12-03 the layer was), at every size: the
desktop's, the one given with `-res` or the one chosen in Video Options. The screen (or the window, with `-w`) keeps
that size, and the game runs as with `-hud`: 600 rows tall at the screen's shape, scaled up to fill it. The HUD and
the view are 800x600's at every resolution; the art's pixels are larger. The menu shows the size chosen (1920x1080),
not the game's own (1066x600). The layer is chosen with `-hudlayer`.

Since 2026-12-24 (engine/patches/0660) Classic uses the layer too when Video Options' World rows (or `-hud HEIGHT`) is
above 600: the world is drawn that many rows tall (at most the screen's) and scaled up, and the HUD and the panels stay
at 600 rows. Before, the whole game was drawn that tall, so the panels lost their frames and shrank with the world.
Layered left the menu, since its world was always the screen's full size: 2.4 times 800x600's at 1440 rows.

| Flags | What you get |
|---|---|
| `-sdl`, `-sdl -res WxH`, or a size chosen in Video Options | The classic zoom: the whole game drawn 600 rows tall at the size's shape and scaled up to fill it |
| `-sdl -hudlayer` | The HUD layer: the same HUD, the world at the full resolution (zoomed out) |
| `-sdl -nohudlayer` | The high resolution with 1.14d's HUD at its own size (docs/ENGINE_RESOLUTION.md), scaled by the largest whole number that leaves 800x600 (2 at 2560x1440) |
| `-sdl -hud [HEIGHT]` | The classic zoom with the world HEIGHT rows tall (`-hud -hudlayer` gives the layer) |
| no `-sdl` | 1.14d's renderers: no layer, as the replays run |

How it works:

- **The game itself runs as under `-hud`.** Its screen is 600 rows at the world's shape (for example 1066x600 for
  1920x1080). Every panel, the control panel, the menus, the mouse and all of `-hud`'s fixes work in that screen
  unchanged.
- **The world is drawn first, into its own frame at the world's size** (`GAME_DrawWorldLayer` in D2Client's
  Game.cpp). While it draws, the screen size, the automap size, the view's rectangles and position, the player's
  screen origin and D2Gfx's drawing bounds are the world's. Afterwards they go back to the game's own.
  - D2Gdi's `IBLIS_GDI_BeginWorld`/`EndWorld` swap the renderer's target.
  - D2Gfx's `IBLIS_SetDrawBounds` sets the drawing bounds.
- **The HUD frame then starts as the world scaled down into it** (nearest pixel), so the HUD's translucent pieces
  blend with the world as before. A copy of that start is kept, and the HUD draws as usual.
- **SDL shows both** (`IBLIS_SDL_PresentLayers`). The world frame is scaled to the screen rectangle (1:1 at the
  desktop's size). The HUD frame goes over it, scaled to the same rectangle. Its pixels that still equal the copy are
  see-through, so the sharp world shows there; the rest are the HUD's.
- **The mouse stays in the game's screen.** Where it becomes a world position, that is selection
  (`SELECT_AdjustCursorPerspective`) and click targets (`AUTOMAP_ScreenToMap`), `IBLIS_HudToWorldPoint` moves it
  onto the world's screen first.

## Labels that follow the world

Hover names, life-bar names, warp names, item labels on the ground (Alt) and overhead text are drawn with the HUD,
at positions worked out the 1.14d way: a world position less the HUD screen's origin or view position. Each is
moved to where that world position shows (`IBLIS_WorldToHudPoint`), so it sits on its unit at the HUD's size. A
height above the feet (monster heights, the name's 0x48) is scaled the same way (`IBLIS_WorldToHudLength`). The
sites are UI_DrawUnitHover's position and its heights in ui.cpp, the ground item labels in showitems.cpp, and the
overhead texts in text.cpp.

## Checked in play (step 3)

At 1920x1080 under Wine, with `-sdl -hudlayer`:

- **The Resolution option** in Video Options cycles the list (1920x1080, 1680x1050, 1600x900, 1280x1024,
  1440x900, ...). The world changes size and is pillarboxed where its shape differs, and the HUD stays the same size.
- **The automap (Tab)** draws at the HUD's size, with the player's marker on the player.
- **A click on the ground** walks to the clicked spot.
- **Talking to an NPC** (Warriv) shows the dialogue box centred, with the text scrolling.

The engine tour passes (23 of 23 steps, no faults) at all 16 sizes: 800x600, 1024x768, 1152x864, 1280x720,
1280x800, 1280x1024, 1360x768, 1366x768, 1440x900, 1536x864, 1600x900, 1680x1050, 1920x1080, 1920x1200,
2560x1080 and 2560x1440. The tour clears the Video Options menu's saved resolution first. A size saved there replaces
the screen's own when `-res` isn't given, and an earlier run of this check had left 1440x900 saved.

## Screens narrower than 4:3

The game's screen is never less than 800 wide. On a 5:4 screen (1280x1024) that makes the HUD wider than 600 rows at
the screen's shape, so the HUD fits by its width instead: 1280x960, centred. The world still fills the whole
screen, showing above and below it. One HUD pixel covers the same number of world pixels everywhere that converts
between the two: `IBLIS_HudLayerScale` (IblisResolution.h) for the cursor, labels and heights, and its copies in
gdiCore.cpp (the HUD frame's starting picture) and SdlVideo.cpp (where the world is drawn). Both screens are centred on
the same spot. At every other shape this gives the same result as before.

With `-nosdl` (or another 1.14d renderer), with `-nohudlayer`, or with `-hud` at 600 rows, nothing here runs.
