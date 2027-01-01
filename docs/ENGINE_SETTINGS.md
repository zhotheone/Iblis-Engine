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
| HUD | Classic (default), Native | Immediately |
| World rows | 600 (default), 720, 900 or 1080 | Immediately, Classic HUD only |
| VSync | On (default), Off | Immediately |
| Frame rate | Screen (default), 60, 120, Unlimited ([ENGINE_SMOOTH.md](ENGINE_SMOOTH.md)) | Immediately |
| Motion | Predicted (default), Smooth, Off | Immediately |
| Look | Off (default), fourteen color profiles, then your own | Immediately |
| Monitor | Connected displays, with the primary first | Immediately |

With two or more displays, choose **Monitor** here or under **Ctrl+O → Screen**. Use the arrows
to move the game. The setting is saved as `Iblis Monitor` and applies to all three display modes.
Switching monitors keeps the game resolution. Choose **Resolution** to change it for the new screen.

To start on a particular display, add `-monitor 2` to the command line or `IblisEngine.ini`.
Use `1` for the primary display. The numbers follow SDL's display order and can differ from
Windows display numbers. An unavailable number falls back to the primary display.

Borderless keeps a frameless window at desktop size from startup through menus and gameplay.
Resolution changes the game image inside it. The menus scale to fit at 4:3 with side bars on wide
displays. For gameplay without bars, select a resolution matching the desktop aspect ratio.
Fullscreen also covers the desktop. Windowed keeps a framed window.
Classic keeps the HUD and the panels at 800×600's proportions on every screen. World rows sets how
much of the world shows behind them: more rows zoom the camera out. Native lays the HUD out along
the screen's edges and scales the game by a whole number: 2 at 2560×1440, 3 at 3840×2160, 1 below
1600×1200. A saved Layered choice from before engine/patches/0660 is read as Classic.
The original 640×480 and 800×600 layouts stay intact.

The new rows save their zero-based choices alongside Resolution as `Iblis Display`, `Iblis HUD`,
`Iblis HUD Height`, `Iblis VSync`, `Iblis Frame Rate`, `Iblis Motion`, `Iblis Look` and `Iblis Monitor`. Startup flags still apply on every launch, including flags
in `IblisEngine.ini`. Use `-borderless` for a desktop-sized window or `-w` to request a window
with the saved border preference. Use `-vsync` or `-novsync` to start with synchronization on or off. The HUD flags
in [ENGINE_HUD_LAYER.md](ENGINE_HUD_LAYER.md) select the startup layout and `-hud HEIGHT`
can still supply a custom height. Remove startup overrides to use the saved choices.

### The graphics screen

Ctrl+O opens the looks below, effects, upscalers, HD text and cursor, Display, VSync, Frame rate, Motion and Monitor. See
docs/ENGINE_EFFECTS.md.

### Looks

A look changes the colors of the whole game, HUD and menus included (engine/platform/Looks.cpp, engine/patches/0645).
Movies keep their own. The built-in ones are Vivid, Bright, Warm, Cold, Gothic, Cinematic, Glow, Dream, Hellfire,
Emerald, Desert, Faded, Sepia and Noir.

Add your own in `Looks.txt` beside the game, one a line, read when the game starts:

```
My look: brightness 1.1, contrast 1.1, saturation 0.9, gamma 1.1, shadows 0.9 1 1.1, highlights 1.1 1 0.9, bloom 0.3, vignette 0.3
```

- `brightness`, `contrast`, `saturation` and `gamma` are 1 when left out. A gamma above 1 lightens the dark parts.
- `shadows` and `highlights` multiply the red, green and blue of the dark and the bright parts.
- `bloom` (light glowing around bright things) and `vignette` (darker corners) go from 0 to 1.
- A line starting with `#` is a comment.

A `Looks` folder beside the game adds LUT pictures as looks: PNG files 256x16, 1024x32 or 4096x64, the strips ReShade
and D2GL use, red to the right in each square, green down, blue from square to square.

The saved choice is the look's place in the list, so put new ones at the end of the file. Looks need the SDL renderer
(the default); the Glide one (`-3dfx`) doesn't have them.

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

## Portable play

Make a folder named `Save` beside the game's program, and all it keeps is in the game's folder, so the folder can be
moved or copied to another computer whole:

- Characters, profiles and shared stashes are in `Save\`, not `Saved Games\Diablo II\`. To bring yours along, copy what
  is in `Saved Games\Diablo II\` into `Save\`. The game doesn't do it, and doesn't read the old folder any more.
- What 1.14d keeps in the registry (options, the last character) is in `Save\Settings.ini`. A value not there yet is read
  from the registry once and copied. On Linux the file is `Save/registry.txt`, so options don't pass between the two;
  characters do.
- Logs are in `Save\` too, and the mods' caches (`ModCache`) beside the program. The game's files are looked for beside
  the program, not where the registry says.

Without the folder nothing changes. The program must be able to write to its folder: not under `Program Files`.

## Single player extras

Flags for `IblisEngine.ini`, all off unless listed (docs/DIFFERENCES.md):

```
-autosave         # save the character every minute of active single-player gameplay
-offlinecontent   # ladder runewords, the Uber portals and their bosses, Diablo Clone in single player
-autogold         # gold within reach is picked up on its own
-levelinfo        # item levels in tooltips; area level, loaded mod count and /players setting under the automap version
-monstercounter   # remaining hostile monster count for the current location in the automap top-right info block
-hudinfo         # life and mana, experience % and gain per second, and the belt's filled rows on the control panel
-players 8        # every single-player or hosted game starts with /players 8 (1 to 8)
-showitemstoggle  # Alt toggles the item labels; Ctrl+Alt shows them only while held
-remembertoggles  # the automap and the item labels toggle start each game as you last left them
```
