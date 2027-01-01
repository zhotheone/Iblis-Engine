# Architecture decisions

The design choices the roadmap builds on, recorded once so later work doesn't reopen them (2026-11-28). Each says
what was decided and why. The roadmap (docs/ROADMAP.md) says when each one is built.

## 1. Vanilla is data; the engine is a behaviour library

The goal is OpenMW's: nearly any mod possible within the engine's basic shape. The base game is content in the same
load order as mods, not something the engine assumes.

- **The engine** is the machine: simulation, renderer, networking, files and assets, and a **behaviour library**.
  Every vanilla skill function, AI routine, missile function, item event and level generator becomes a named,
  built-in behaviour.
- **Vanilla** is the data that uses the library: its acts, classes, levels, skills, monsters, palettes and tables
  name those behaviours.
- **Mods** reuse behaviours by name and add their own, as native code. (Lua was the other way planned; it is not planned
  for now, owner, 2026-12-07. What this page says of Lua holds if it is taken up again.)
- **Engine features come upstream, in general form**, usually behind a setting. A mod is never made by forking the
  engine: forks can't be combined, each is its own multiplayer island, the conflict checker can't see them, and
  each needs rebasing on every update.

### Registries, demand-driven, after parity

Hard-coded counts (5 acts, 7 classes, 8 directions, act palettes, fixed tables) become registries that mods add to
**by string name**, not by row number. Modded saves record names and the mod list.

- **When:** after M2's replay cases exist and pass, one table at a time, with the replays passing after each step.
  Not a big rewrite: each time an Iblis mod hits a limit, that limit is opened upstream as a general registry and
  vanilla's use of it moves into the vanilla data.
- **Likely first:** acts (Hellfire, Act 6), class slots (Diablo 1 classes, mercenary classes, the Warlock),
  per-level palettes, direction counts.
- **The audit of hard-coded limits** (fixed arrays sized by act, class or direction count, switches over class IDs,
  palette lookups by act) is read-only and can be done at any time; it sizes the registry work. First pass:
  docs/LIMITS_AUDIT.md (the listing in docs/LIMITS_SITES.md, from `tools/limits_audit.py`).
- **Vanilla saves stay stock:** with no mods, the engine writes `.d2s` files byte for byte as 1.14d does (M2's save
  case). The name-keyed format is for modded characters only.

## 2. Time: one game clock, any frame rate, per-animation speed

- **The simulation stays at 25 Hz.** 1.14d counts time in ticks everywhere: skill and state durations, hit
  recovery and cast frames, AI timers, missile speeds, regeneration, and the attack-speed and cast-rate breakpoints,
  many of them integers rounded as the game goes. Another tick rate is a different game.
- **Rendering is uncapped** (vsync or a cap as a setting), with unit positions and the camera interpolated between
  ticks: smoother movement and scrolling, no change to play (docs/ENGINE_SMOOTH.md). A sprite still has only its authored frames.
- **Each animation has its own rate.** 1.14d stores rates in 1/256 frame per tick (256 = 25 fps). The engine adds
  exact fractional rates (n frames every m ticks), so Diablo 1's 20 fps is exactly 4 frames every 5 ticks, beside
  D2's 25. Vanilla's rates are unchanged.

## 3. Determinism

Server logic is deterministic: the same seed and inputs give the same game on every machine.

- Randomness comes from the game's own seed (`SEED_*`), never `rand` or time.
- **Lua on the server:** a fixed string-hash seed (Lua 5.4 randomises it at start, which changes `pairs()` order
  between machines); no `os.time`, `os.clock` or `math.random` from the C library; `math` functions are the
  engine's runtime, whose results are checked against 2005's (docs/RUNTIME.md) and re-checked on every toolchain
  change.
- Visual-only logic may differ per player.

## 4. Native mods: a versioned C interface

Native mods reach engine state through a versioned C interface of accessor functions and opaque handles, never
through the game's struct layouts. Those layouts are still being named and reshaped in Iblis Codex; exposing them
would freeze that work or break every mod on each change. Function replacement and detours are a last resort, and
the conflict checker flags them.

The mod interface has a version number; each manifest declares the engine versions it works with, so an engine
update breaks a mod loudly instead of silently.

## 5. Multiplayer: the content lock

A Crossroads game requires the same mod set on every player: the manifests and a hash of every file, native
binaries included. Signing identifies who made a mod (trust); it is not the lock. Server-only and visual-only mods
are declared as such and exempt where that is safe.

## 6. The foundation every later milestone stands on

These make "plays like 1.14d" something checked, and keep it checked once mods and multiplayer arrive.

| # | Piece | What it is | Milestone |
|---|---|---|---|
| F1 | Golden replay outputs | The stock oracle is run once per case and its output kept (numbers, not Blizzard bytes); every engine change is compared with the kept files on a developer machine with the MPQs. Public CI can't hold the MPQs | M2 |
| F2 | Desync detection | Server and clients hash the game state each tick and compare; a divergence (engine bug, mod mismatch, nondeterministic Lua) is reported at the tick it happens | M2 (in replays), M6 (online) |
| F3 | Game recording | A session's client-to-server packets and seed, replayed exactly: a bug report is a file, and every recording is a regression test | M2 |
| F4 | Headless server | A dedicated server build with no video or audio, building on Linux; the base of Crossroads hosting | M6 |
| F5 | Two kinds of bug | Gameplay bugs stay. Security bugs (duplication, crashes a client can trigger, the server trusting the client) get a server-side fix setting, on by default online; each in docs/DIFFERENCES.md | M6 |
| F6 | UI layout layer | Anchoring and scaling for the UI, which 1.14d places in fixed 640×480 and 800×600 coordinates. The visible map size is a server rule, since a wider view is an advantage in PvP | M4 |
| F7 | 64-bit audit | Pointers kept in ints, 32-bit structure-size checks, 32-bit fields in saves and packets: found while Codex is still naming the structures, not at M7 | before M3 |
| F8 | Install from the player's copy | First run checks the player's MPQs are 1.14d (by hash) and imports from them; the engine and its mods never ship Blizzard data | M8 |
| F9 | Crash reports | A crash dump and a log file in place of Fog's error dialogs | M3 |
| F10 | Mod interface versioning | Section 4 | E2 |

## 7. Iblis the Darkening (Diablo 1 and Hellfire)

- **Assets are converted on the player's machine.** The mod ships a converter that reads the player's own
  `DIABDAT.MPQ` (and Hellfire's), as DevilutionX does; converted sprites and tiles are Blizzard's art and are never
  distributed. Diablo 1 palette indices 128–255 are the same in every level palette, so sprites convert to DCC/DC6
  with every pixel index unchanged.
- **General engine features** (shared with Death's Dominion and the Fallout mod): per-level palettes, palette
  colour rotation, extra acts and classes, any direction count, fractional animation rates (section 2).
- **In the mod, as native code:** Diablo 1's light radius, its dungeon generators (ported, so the game plays like
  Diablo 1; check DevilutionX's licence before porting any of its code rather than reading it), and the hook for
  Diablo 1's whole-body player sprites.
- Hellfire's colour cycling: baked animated tiles until palette rotation exists.

## 8. Out of scope

The engine stays 2D isometric with rooms and tiles, a 25 Hz tick and a client/server split. Lua is for game logic,
not per-pixel or per-path-step work; heavy work belongs in native mods. Plugins that patch the 1.14d exe (D2FPS and
the like) aren't needed: the port renders uncapped and sleeps properly by design.
