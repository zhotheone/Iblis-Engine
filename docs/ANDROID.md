# Iblis Engine on Android

The arm64-v8a build of the game: how to build it, where things are, and what was done and why. How the interface plays
is in docs/TOUCH.md.

## Building and installing

    python3 tools/x64_apply.py          # the patched game source, x64/tree
    tools/android_sdl3.sh               # SDL 3 for Android, once
    tools/android_apk.sh                # libmain.so (tools/android_build.sh) and the APK

The APK is `android/app/build/outputs/apk/debug/app-debug.apk`; install it with `adb install -r`. `ANDROID_HOME`,
`JAVA_HOME`, `GRADLE` and `SDL3_ANDROID_PREFIX` override the tools' places, `JOBS` the number of compilers at once.

The game's files go in `/sdcard/IblisEngine`. The app asks for All Files Access at its first start (`SetupActivity`) and
then starts the game (`IblisActivity`).

## Where things are

| Part | File |
|---|---|
| Changes to the game's source | `engine/patches/0652-android.patch`: storage and crash fixes, the touch interface's game side, aiming |
| In play: stick, buttons, bottom bar, aim ring | `engine/platform/TouchControls.cpp` |
| The full screens | `engine/platform/TouchUi.cpp`, `TouchUi.h` |
| Touch scripts for tests | `engine/platform/TouchScript.cpp` |
| Cursor hidden, enlarged parts of the frame | `engine/platform/SdlVideo.cpp` |
| The app | `android/app/src/main/java/com/iblisengine/app/` |

`0652-android.patch` follows the local patches through 0651 because it changes code they add. The files in
`engine/platform/` can't become patches, since they use the C++ standard library, which the patched game source can't
(CLAUDE.md).

## What was done

1. **The port.** arm64 build and app; `-fsigned-char` as on x86; unaligned 64-bit atomics; 16 KB pages; heap pointer
   tagging off; free disk space no longer read as 0; full-screen view (commits 5a1a1a08 to 522ec18e).
2. **The touch interface (2026-12-22, 29039d29).** Full screens in the game's own art in place of its small panels. The
   game's panel stays open underneath and a tap becomes its mouse click, so 1.14d's rules and messages hold.
   The app is kept in landscape, which SDL would otherwise let go of.
3. **The HUD, second pass.** The first drew over the game's own panel, so belt, menu icons and skills showed twice. Now
   one bar covers the panel's middle, the toolbar has four icons, holding a skill repeats it instead of opening the
   skill sheet, and no cursor is drawn.
4. **Aiming.** Spells of range `none` in skills.txt were taken for self-cast, so Fire Bolt, Blizzard and the curses
   never looked for an enemy; self-cast skills are now known by their server function (the gamepad gets this too).
   Under touch the search is all round, keeps its target and takes one behind a wall last. Placed skills are aimed by
   dragging their button.
5. **Faults found on the way.** The hire list was empty on 64-bit (32-bit offsets in its line counter), and the gold
   dialog crashed on Linux and Android.
6. **The "resistant" crash.** A unique pack with extra resistances ended the game on Linux and Android as it spawned:
   `MONSTERUNIQUE_UMod8_Resistant` and `MONUNIQUE_ApplyResistantMod` can end without the `return` they promise, which
   clang turns into an illegal instruction and MSVC doesn't. `-fno-strict-return` in `tools/linux_build.sh` and
   `tools/android_build.sh` gives MSVC's behaviour; four functions in the whole source end so (`-Wreturn-type`).
   With the same save in the Cold Plains, the old flags crashed in 2 runs of 2, the new in none of 2.
7. **The mods' newer screens (2026-12-28, 0687).** What the engine and BetterDiablo gained since the HUD's second pass had
   no touch side: the stats, statistics and filter pages opened under the full screens with no button to open them, the
   framed stash was a third of the screen's height, the context button took items the filter hides, and identifying
   by a scroll, 5 or 20 points at a tap, party and chat couldn't be reached. docs/TOUCH.md has how each is done now.
8. **The app's icon.** `Source/Main/res/Iblis.ico` redrawn as vectors in `android/app/src/main/res` (`ic_launcher*`): an
   adaptive icon, with a one-colour version for themed icons.

## Testing

- `-touch -testtouch FILE` on the Linux build plays touches and saves screenshots (docs/TOUCH.md); 2400x1080 is the
  phone's shape. `down2`, `move2` and `up2` are a second finger, for aiming while walking.
- To try a class's skills, edit a copy of a save: class byte at 0x28, skill keys from 0x38 (16 dwords), the 30 skill
  levels after `if`, then the checksum at 0x0C. `-testskills` won't do: it gives the skills on the server only.
- Everything is off without touch, except the gamepad's aim and the two fixes: the 15 replay cases stay identical.

Checked on a phone: installing, and the main menu in landscape (first pass). In the Linux build: the screens, the HUD,
and Teleport, Blizzard, Fire Bolt, Amplify Damage, Bone Wall, Bone Armor, Leap, Whirlwind, a trap, summons, Fissure
and the basic attack.

## Still open

- Not checked: play on a phone, and its frame rate there; aim past walls and in a
  crowd; trade between players, repair, socketing; a page's search field with the phone's keyboard.
- The drag that reaches the edge of the screen is 2.4 times a button's radius (`fFull` in `IBLIS_TouchSkill`), and may
  want tuning by hand.
