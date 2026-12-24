# The graphics screen, effects and upscalers

Ctrl+O in a game opens the graphics screen, as D2GL's menu; Ctrl+O again, Escape or its button closes it. Every change
shows at once and is kept for the next start. Everything is off by default, and "All effects off" goes back to that.
The screen is for a game in play: the main menu has none, but shows the effects chosen.

It needs the SDL renderer (the default) on OpenGL 3.3 or OpenGL ES 3.0, which the engine asks for first. Without them the
upscalers, FXAA and sharpening do nothing and the screen says so; looks, HD text and HD cursor work on any.

| Row | What it does |
|---|---|
| Upscaler | One of the presets in the `Shaders` folder enlarges the frame. It acts only on a frame smaller than the screen: choose a lower resolution for more of it. |
| Look | Video Options' color profiles, those of `Looks.txt` and the LUT pictures of a `Looks` folder (docs/ENGINE_SETTINGS.md, "Looks") |
| Bloom, Vignette | A glow around what is bright, and darker corners |
| FXAA | Smooths stairs on edges, at three qualities |
| Sharpen, its limit and radius | D2GL's sharpening: how much, the most a pixel changes by (thousandths), and how far around it looks (tenths of a pixel) |
| HD text | Draws the game's text from outline fonts at the screen's resolution |
| HD cursor | Enlarges the cursor, and an item it holds, smoothly |
| Display, VSync, Monitor | As in [Video Options](ENGINE_SETTINGS.md#sdl-video-options). Monitor appears with multiple displays. |

They are applied in this order: upscaler, bloom and vignette, a HUD drawn apart, FXAA, sharpening, HD text, cursor.

## Your own shaders

`Shaders` beside the game is searched with its folders for RetroArch's `.slangp` presets. Copy a preset from
https://github.com/libretro/slang-shaders with the files it names, keeping their folders, and it is in the list at the
next start. Parameters set in a preset are used. Not supported: presets that read their own earlier frames
(PassFeedback, OriginalHistory) and mipmaps. The screen shows what is wrong with one that doesn't work. On OpenGL ES
some drivers can't compile a few of them (crt-geom, hq4x and pixel_aa on Mesa).

## HD text

`Fonts\heading.ttf` stands for the game's small capitals and `Fonts\text.ttf` for its other lettering. Put other
TrueType fonts under these names to change them; use only fonts you trust. Each letter keeps the place the game gives
it. A letter the font lacks, or any letter without the `Fonts` folder, is the game's own, enlarged smoothly. A letter
with something drawn over it stays as in the game's frame. Words that are pictures in the game's art, such
as the Escape menu's, stay as they are. HD text does nothing where the frame isn't enlarged, and is
off with the touch interface.

D2GL's own fonts and cursor pictures aren't used.

## Where it is kept

`HKEY_CURRENT_USER\Software\Blizzard Entertainment\Diablo II`: `Iblis Upscaler`, `Iblis Bloom`, `Iblis Vignette`,
`Iblis FXAA`, `Iblis Sharpen`, `Iblis Sharpen Limit`, `Iblis Sharpen Radius`, `Iblis HD Text`, `Iblis HD Cursor`.

## What was checked

`tests/effects_test.cpp` runs every shipped preset, FXAA and the sharpening on a real OpenGL context and compares the
result with the plain picture. All pass on Mesa's OpenGL 4.5 and an AMD card's Windows driver; on Mesa's OpenGL ES 3.2
all but the three named above. In play, on Linux with Mesa: the screen, each kind of effect, HD text on it, the
character and inventory panels.
