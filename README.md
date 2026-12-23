# Iblis Engine

A source port of Diablo II: Lord of Destruction 1.14d for modern systems, and a moddable engine built on it, in the
spirit of [DevilutionX](https://github.com/diasurgical/devilutionx) and [OpenMW](https://github.com/OpenMW/openmw).

Iblis Engine plays like 1.14d. It adds only what a modern port needs, and leaves everything else as 1.14d has it:

- higher resolutions and widescreen;
- automatic gold pickup;
- controller support;
- realm-only content in single player: ladder-only runewords and cube recipes, the Pandemonium Event and Diablo Clone;
- **Crossroads**, in place of Battle.net: add servers to your server list by address, then join one to reach its lobby, chat and game list; anyone can host a server;
- mod support: data and native mods, loaded in a load order, each described by one manifest.

Everything else, including 1.14d's bugs, stays as it is. Gameplay changes belong in mods.

**Status: early releases (0.1.0, December 2026).** It plays, in single player and over TCP/IP,
with mods and on Crossroads servers; its replay cases match stock 1.14d (docs/X64_REPLAY.md). Iblis: Resurrected and
Iblis: The Darkening already run on it. See [docs/ROADMAP.md](docs/ROADMAP.md).

## Playing

Download the release for your system from the repository's Releases page: Windows (64-bit) or Linux (64-bit). Iblis
Engine is one program: put it next to your Diablo II: Lord of Destruction game files and run it, with nothing to build
and nothing else to install. If it can't find the game's files, it says which ones are missing and where it looked.
How a release is made: docs/RELEASES.md.

It needs your own copy of the game: the MPQ archives of an installation of Diablo II: Lord of Destruction (any
retail or digital copy, patched to 1.14d). Iblis Engine ships no game data.

## Building from source

Only needed if you want to work on the engine. The source is a complete program: it builds with CMake and a current
C++ compiler, with no game files and no other project needed.

The engine is built on [Iblis-64](https://github.com/CaptainLegbreak/Iblis-64), the raw 64-bit port of the same
source, and pulls from it. With Visual Studio 2022, for x64:

    python3 tools/x64_apply.py
    cmake -G "Visual Studio 17 2022" -A x64 -S . -B build
    cmake --build build --config Release

The x64 build plays from the main menu into the game, saves, and plays TCP/IP against stock 1.14d; every replay case
gives stock 1.14d's results (docs/X64_REPLAY.md). The only 32-bit program is the replay oracle (`tools/oracle`, built
with `-A Win32`), which runs the cases on the player's own stock Game.exe.

## Repository layout

| Path | Contents |
|---|---|
| `Source/` | the game source synced from Iblis Codex, laid out like Blizzard's own source tree, one folder per original module; never hand-edited |
| `x64/` | the 64-bit port: the patch layer (`x64/patches/`), the link lists, the video replacements; `x64/tree/` is build output |
| `tools/` | sync, patch, build, replay and test tools |
| `docs/` | the roadmap, design notes, and the state of each port |

The source started from [Iblis Codex](https://github.com/CaptainLegbreak/Iblis-Codex), the reconstructed source of the
1.14d `Game.exe`. Iblis Codex stays a separate project: it is the reference for how 1.14d behaves, and is not needed to
build or play Iblis Engine. Above each function, a `// 0x<address>` comment gives its address in the 1.14d `Game.exe`,
so any function can be compared with the original.

## Licence

GPL-3.0 (see [LICENSE](LICENSE)). The licence covers the engine. Mods can use any licence their authors choose.

Parts of the source are adapted from Iblis Codex (`NOTICE-IBLIS-CODEX.txt`, MIT), D2MOO by ThePhrozenKeep
(`NOTICE-D2MOO.txt`, MIT) and zlib (`NOTICE-ZLIB.txt`). The effects, shaders and fonts of the graphics screen:
`NOTICE-EFFECTS.txt`.

Diablo II and its data belong to Blizzard Entertainment. This project is not affiliated with or endorsed by Blizzard.

Developed with AI assistance.
