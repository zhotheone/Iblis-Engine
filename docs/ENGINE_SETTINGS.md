# The settings file: IblisEngine.ini

`IblisEngine.ini` sits next to the exe and holds command-line flags to use whenever the game starts, so the engine
can run with a double-click instead of a shortcut or a .bat.

```
# IblisEngine.ini
-sdl          # the SDL renderer
-hud          # the 800-wide control panel, scaled to fill the screen (docs/DIFFERENCES.md)
```

How the file is read:

- Flags can sit on one line or many. Text after `#` is a comment.
- Any flag the engine or the game reads works. That includes the engine's own (`-sdl`, `-hud [HEIGHT]`,
  `-res WxH`) and the game's (`-w`, `-ns`, `-direct`, `-txt`, ...).
- The file's flags go after the real command line's, and every parser takes the first match. So a flag given on the
  command line wins over the file's, as with `-res 1280x720` against a file that says `-res 1920x1080`.
- With no file, nothing changes: the game starts as 1.14d, and the replays don't read one.

`engine/platform/Settings.cpp` reads the file once. Two functions expose the result:

- `IBLIS_CommandLine()`: the command line with the file's flags. The engine's parsers use it (SdlVideo.cpp, and
  D2Gfx's `-res`/`-hud` in x64/patches/0054).
- `IBLIS_CommandLineArgs()`: WinMain's argument line with the file's flags, for the game's own flags (Main.cpp,
  x64/patches/0054).

## SDL Video Options

Open **Esc → Options → Video Options** in Classic or Expansion. The stock controls keep their
renderer checks. Perspective still requires a renderer that implements it.

| Option | Choices | Applies |
|---|---|---|
| Resolution | The sizes below | Immediately |
| Display | Fullscreen (default), Windowed, Borderless | Immediately |
| HUD | Classic (default), Layered, Native | Immediately |
| Classic height | 600 (default), 720, 900 or 1080 rows | Immediately, Classic HUD only |
| VSync | Off (default), On | Immediately |

Borderless keeps a frameless window at desktop size from startup through menus and gameplay.
Resolution changes the game image inside it. The menus scale to fit at 4:3 with side bars on wide
displays. For gameplay without bars, select a resolution matching the desktop aspect ratio.
Fullscreen also covers the desktop. Windowed keeps a framed window.
Classic scales the whole game up when the output is taller than the chosen height. Layered draws
the world at full resolution under a scaled HUD. Native draws both at the selected resolution.
The original 640×480 and 800×600 layouts stay intact.

The new rows save their zero-based choices alongside Resolution as `Iblis Display`, `Iblis HUD`,
`Iblis HUD Height` and `Iblis VSync`. Startup flags still apply on every launch, including flags
in `IblisEngine.ini`. Use `-borderless` for a desktop-sized window or `-w` to request a window
with the saved border preference. Use `-vsync` to start with synchronization on. The HUD flags
in [ENGINE_HUD_LAYER.md](ENGINE_HUD_LAYER.md) select the startup layout and `-hud HEIGHT`
can still supply a custom height. Remove startup overrides to use the saved choices.

## The Resolution option

With `-sdl` or `-res`, the Resolution entry in Video Options steps through a list of sizes. Clicking it or pressing
the right arrow steps forward; the left arrow steps back.

- **The list** is 1.14d's 640x480 and 800x600, then the common sizes that fit the desktop: 1024x768, 1280x720,
  1280x800, 1280x1024, 1366x768, 1440x900, 1600x900, 1680x1050, 1920x1080, 1920x1200, 2560x1080, 2560x1440,
  2560x1600, 3440x1440 and 3840x2160. After those come the desktop's own size and, with `-hud`, its 600-row size.
- **The value** is drawn as text ("1920x1080") instead of 1.14d's two value pictures.
- **A new size applies at once.** Sizes above 800x600 are the high-resolution mode, which is changed through 800x600
  so the mode switch runs again. In fullscreen, a size smaller than the desktop is scaled up with its shape kept.
- **The choice is saved** in the registry next to 1.14d's own "Resolution", as "Iblis Resolution": the width
  times 65536 plus the height, or 1 for 800x600. The next start uses it unless `-res` is given. Whether 640x480 or
  a larger size was chosen goes in "Iblis Resolution Mode" (0 or 1), not in 1.14d's "Resolution", so a stock
  Game.exe left at 640x480 doesn't make this build start at 640x480.

With `-nosdl` and no `-res` the entry is 1.14d's 640x480/800x600 toggle, and nothing is saved besides 1.14d's own value.

Code: D2Gfx's `IBLIS_GetResolutionChoices`/`IBLIS_SetHighResolution` (x64/patches/0054, Window.cpp) and the
entry's callbacks and value drawing in D2Client's Unknown_0047CC90.cpp.

## Single player extras

Flags for `IblisEngine.ini`, all off unless listed (docs/DIFFERENCES.md):

```
-autosave         # save the character every minute of active single-player gameplay
-offlinecontent   # ladder runewords, the Uber portals and their bosses, Diablo Clone in single player
-autogold         # gold within reach is picked up on its own
-levelinfo        # item levels in tooltips; area level, loaded mod count and /players setting under the automap version
-players 8        # every single-player or hosted game starts with /players 8 (1 to 8)
-showitemstoggle  # Alt toggles the item labels; Ctrl+Alt shows them only while held
```
