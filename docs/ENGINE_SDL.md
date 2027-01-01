# The SDL 3 presenter (`-sdl`)

The first step of the engine's SDL 3 video (ROADMAP M3, docs/PORT_PLATFORM.md). With `-sdl` the game draws exactly as
it does with the GDI renderer, and the finished frame reaches the screen through SDL 3 and the GPU instead of
through GDI. That brings fullscreen, and fullscreen at the display's own resolution.

| Command line | What it gives |
|---|---|
| `-sdl`, or no renderer flag (the default since 2026-12-05) | Fullscreen at the desktop's size: the whole game drawn 600 rows tall and scaled up, as `-hud` (the classic zoom, also at a size from `-res` or Video Options; `-hudlayer` draws the world 1:1 under the large HUD instead, and `-nohudlayer` the HUD at 1.14d's size; docs/ENGINE_HUD_LAYER.md). The menus' 800×600 frame is scaled to fit, its shape kept, with bars at the sides |
| `-sdl -res WxH` | Fullscreen at that size, scaled to fit the display if it isn't the display's size |
| `-sdl -w` | Windowed, as `-w`, presented through SDL |
| `-borderless` | Desktop-sized window without borders or a title bar, including in menus |
| `-vsync` | Synchronize presentation to the display, also available in [Video Options](ENGINE_SETTINGS.md) |
| `-nosdl` | 1.14d's renderers, unchanged (before 2026-12-05 this was the default) |
| `-3dfx` | 1.14d's Glide renderer with its Perspective option, through a 64-bit glide3x.dll in `Iblis64\` next to the exe (dgVoodoo2's `3Dfx\x64\Glide3x.dll`; Iblis-64's 0052). In game it uses the classic zoom at the desktop's shape, with the centred HUD, and dgVoodoo2 scales it to the screen (docs/ENGINE_GLIDE.md). Wins over IblisEngine.ini's `-sdl` |
| `-d3d` | 1.14d's Direct3D renderer, the same way (Iblis-64's 0051). It runs under Wine, but real 64-bit Windows has no 64-bit DirectX 6/7 Direct3D, so there it stops at "Found no valid Direct3D devices" |

## How it works

- **The drawing is the GDI renderer's.** `-sdl` selects video mode 1 (GDI), so every draw routine, the light map
  mode, the layout and every check on the display type are the ones the windowed game uses. Two of 1.14d's
  start-up rules tie these to the windowed switch, so `-sdl` sets them too: video mode 1 (Main.cpp), and the light
  map's GDI mode (`GAME_ApplyConfigWindow`). Without the second, a fullscreen game drew GDI's floor with Direct3D's
  light map, in stripes. `main` no longer sets Direct3D for a fullscreen `-sdl` game.
- **The present is SDL's.** GDI's `GDICORE_BlitWindow` hands the 8-bit frame and its palette to
  `engine/platform/SdlVideo.cpp`. It turns them into an `XRGB8888` streaming texture and draws that with an SDL
  renderer (SDL's default; under Wine it picked Direct3D) on the game's own window, which SDL wraps (`SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER`).
  D2Gfx still creates the window, and the game's message loop and input are unchanged.
- **VSync** uses SDL 3's `SDL_SetRenderVSync` on the game window's renderer (engine/platform/VideoOptions.cpp,
  engine patch 0640). Interval 1 follows the current display's refresh without a fixed Hz list or a timer.
  The plain frame, HUD layers and movies share the renderer. SDL can simulate the interval on a backend
  without hardware synchronization. D2Win and D2Client keep their original 40 ms updates. Between updates
  the presenter reuses the uploaded scene textures, restores the indexed surface and draws the current
  cursor over it. The FPS display includes these presents separately from the game's skip counters.
  That is with Motion off: with it on (docs/ENGINE_SMOOTH.md), whole frames are drawn between updates.
  World animation stays at 25 ticks per second. Movies keep their encoded timing.
- **Borderless** uses windowed input with a desktop-sized popup. The menu's 800×600 backing image and
  subsequent game resolutions never resize that window. Cursor warps use the scaled frame coordinates.
- **Fullscreen** is a borderless window covering the desktop, made by D2Gfx as for Glide. The frame is drawn 1:1
  when it's the window's size. Otherwise it's scaled to fit with its shape kept, using SDL's pixel-art scaling
  (nearest pixel, edges smoothed), as docs/PORT_PLATFORM.md §2a asks.
- **Focus.** 1.14d's fullscreen modes minimise the window, hide the taskbar and pause drawing when the game loses
  focus, which exclusive fullscreen needs. SDL's fullscreen is a borderless window, so `-sdl` skips that
  (`D2Win_COMMANDS_ActivateApp`): Alt-Tab switches windows and the game keeps running behind, as windowed. With
  the 1.14d behaviour, the picture stayed stuck after Alt-Tab on real Windows.
- **The mouse.** A window procedure in front of SDL's moves mouse positions from the window into the frame's
  coordinates before the game sees them. The cursor warp the game does in fullscreen (`CURSOR_SetCursorPosition`)
  goes the other way. The same procedure keeps SDL from fixing the window's size, which it does for any window it
  doesn't see as resizable, so D2Gfx can still size the window for a new resolution.
- **Cinematics.** 1.14d's GDI renderer has no movie path: its `pfPlayCutscene` returns 0, so the game skips every
  movie, as stock 1.14d does with `-w`. Under `-sdl`, GDI's three movie functions (gdiCore.cpp) play them the way
  1.14d's DirectDraw renderer does (`DDCORE_PlayBinkMovie`):
  - the same file flags for each mode;
  - a frame decoded when `BinkWait` says it's due;
  - a key or a mouse button skips the movie, and WM_QUIT ends the game;
  - half a second's hold after the last frame.
  Each frame is copied as 32-bit BGRX and drawn by `IBLIS_SDL_PresentMovie`, scaled to fit with its shape kept,
  smoothly, on black: the 640×292 movies fill a 1920×1080 screen's width. The menus then go back to their own
  frames. With `-nosdl`, GDI is 1.14d's.
- **SDL 3** is release 3.4.22, fetched and built as a static library at configure time (CMakeLists.txt;
  `IBLIS_SDL3_SOURCE_DIR` points it at a local checkout). Zlib licence (NOTICE-SDL.txt).

## What was checked

- **Engine patch 0640** with SDL 3.4.22's Linux dummy driver. Instrumented runs through the menu,
  character creation and Rogue Encampment kept a desktop-sized borderless window and interval 1.
  At a simulated 1280×800 with Classic HUD, four seconds of active play produced 240 presents
  and 100 client ticks. At 1920×1200 with Layered HUD the world filled the display. The software
  renderer averaged about 30 presents per second there. Physical monitor timing remains unverified.
  `tests/video_options_test.cpp` checks both intervals, a missing renderer, scene ownership,
  cursor restoration and invalidation on resize. All 15 replay outputs matched the pre-0640
  Linux build byte for byte. The Windows x64 Release build linked.

- **Replays:** all 14 cases are identical with stock 1.14d. `-sdl` is only read at start-up, and the replays don't
  pass it.
- **Fullscreen `-sdl`** on a 1920×1080 desktop (Wine, Xvfb):
  - the main menu and character select, scaled to fit and clicked through;
  - the Rogue Encampment at 1920×1080, 1:1, with no stripes;
  - the inventory and quest log;
  - a click beside the panels walks the player.
- **`-sdl -w`** at 800×600 (the game and the inventory) and at 1920×1080. At 1920×1080, the control panel is
  identical pixel for pixel to GDI's (`-w`) frame.
- **`-w -nosdl`** still draws through GDI (`-w` alone is SDL windowed).
- **Cinematics** under `-sdl` at 1920×1080:
  - the Blizzard and Blizzard North logos at start-up, each skipped with a click;
  - The Sister's Lament from the main menu's Cinematics, then a click back to the list.
  - The in-game act movies end through `WINDOW_Resize` to the high resolution, the path the Video Options
    Resolution entry already takes. They haven't been played in a game here.

## Not yet

- **The menus are 800×600, scaled.** Only the game itself uses the high resolution, as with `-res`.
- **Glide's colour.** The picture is the GDI renderer's: light and transparency through the 256-colour palette.
  The next step (docs/PORT_PLATFORM.md §2a) moves the tile and cel drawing to the GPU with Glide's full-colour
  lighting and blending, as a renderer of its own.
- **Input, sound, files and the rest of M3** are still Win32. SDL only presents the frame for now.
- **Changing displays and multiple monitors** in fullscreen haven't been tried on real Windows. Alt-Tab is fixed
  as above, but couldn't be checked here: Wine doesn't send the focus loss real Windows does.
