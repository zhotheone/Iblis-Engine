# The Linux build

The 64-bit build, built natively for Linux (x86-64 first, then ARM): the Linux part of M7, and what Iblis Engine's
Crossroads needs to host realms and their games on a Linux machine (its C12). Same source, same patch layer; the
replay cases against stock 1.14d stay the judge, and saves and packets keep their bytes on every platform.

## How

- **Compiler:** Clang for Linux with Microsoft's extensions (`-fms-extensions -fms-compatibility -fdeclspec`,
  `-fshort-wchar`, as Windows' 2-byte `wchar_t`). The game's 2005 code compiles there nearly as it does with MSVC.
- **`long` (patch 0060-long-widths):** Windows keeps `long` 32 bits wide on x64; Linux makes it 64 (LP64). Every
  `long` type in the game source is a macro, `D2_LONG` / `D2_ULONG` (`tools/x64_long.py`), whose default is the
  token it replaced, so the Windows builds compile the same code; the Linux build defines them as `int` and
  `unsigned int`. `long long` and `long double` are unchanged.
- **Windows calls:** every module declares the Win32 functions it calls itself (no `windows.h`). The Linux build
  gives them a library of its own on POSIX and SDL: the calls the SDL platform layer still leaves (time, files,
  threads, locks, sockets, a few window messages), each written to behave as the game relies on.
- **What stays Windows-only:** the renderers other than SDL's, DirectSound, Warden, the crash dialog's dbghelp.

## Steps

| Step | What | Check |
|---|---|---|
| L1 | `long` widths (0060) and the compile check (`tools/linux_compile.sh`) | The Windows builds unchanged (all replay cases identical); on Linux the size checks of saves, packets and Win32 records hold |
| L2 | Every module compiles for Linux | `tools/linux_compile.sh` with no errors |
| L3 | The Win32 library for Linux; the program links (`tools/linux_build.sh`) | A Linux `Game` links with no unresolved symbol |
| L4 | The replay cases run natively on Linux (`tools/linux_replay.sh`) | All replay cases identical against stock 1.14d's outputs |
| L5 | The game server headless on Linux (`-server`, no video or sound) | Iblis Engine's realm games hosted on Linux, Windows clients playing |
| L6 | The client on Linux (SDL video, audio, input) | A Linux client plays with Windows clients, TCP/IP and on a realm; saves identical across platforms (done: see L6 below) |

## State

L1 (0060): 3,189 types in 250 files; every save, packet and Win32-record size check holds on Linux.

L2 (0061-linux-compile, `engine/platform/linux/`): every one of the 512 game source files compiles for Linux
(`tools/linux_compile.sh`). Each change is the Linux build's alone (`#ifdef __linux__`); the Windows builds
compile the same code.

- **No C library headers in game files.** As on Windows, a game file sees only its own declarations (its own
  `FILE`, `va_list`, `SOCKET` ...). `engine/platform/linux/msvc_compat.h`, forced in after `runtime2005.h`, adds
  only `<typeinfo>` (for `typeid`), the SEH keywords and the Winsock renames; `engine/platform/linux/include/intrin.h`
  stands in for MSVC's (Clang has the intrinsics built in under `-fms-extensions`).
- **Structured exceptions:** a `__try` block runs once (`__leave` leaves it), an `__except` handler never runs, a
  `__finally` block always does.
- **Winsock:** the names it shares with POSIX (`select`, `send`, `recv`, `socket`, ...) become `IblisWin_*`, given
  by the Linux build's Win32 library on the C library's sockets (L3): Winsock's `fd_set` and `SOCKET` aren't
  POSIX's.
- **Variadic arguments:** the game walks them by address (`typedef char* va_list`, `(va_list)(&szFormat + 1)`), which
  Windows x64 allows and System V doesn't (they come in registers). Every such typedef, `va_start`, `va_arg` and
  hand-made `va_list` uses the compiler's own on Linux. The renderers' `OutputString` keeps its `char*` parameter,
  which carries the `va_list` state's pointer.
- **Layout:** Itanium (Linux) reuses a non-POD base's tail padding for the derived class's members; MSVC doesn't.
  Storm's hash node (`TSHashObject`) fills its tail on Linux, so `SGAMEDATA` matches `D2GameStrc` (0x3898) as on
  Windows. Other bases with tail padding are to be audited (L4).
- **Linkage and definitions MSVC accepts:** a variable redeclared with another language linkage keeps its first;
  a `static` definition before the initialised `extern` one is one variable; constant offsets through
  `__builtin_offsetof`; a string literal passed as `void*`; Clang's own `_alloca`.
- **`Runtime/`** (the engine's own code over the C library) compiles in GNU mode, without `-fms-compatibility`,
  which glibc's headers need (Clang defines no `__GNUC__` under it).
- **The 2005 runtime:** `runtime2005.cpp` takes the renames back before its C library headers and uses 2005's
  32-bit `LONG_MAX`/`ULONG_MAX`. The UCRT's legacy printf options (2005's rounding, three-digit exponents) have no
  glibc equivalent: whether any replay case prints a float the Linux build formats differently is L4's question.

L3 (`tools/linux_build.sh`, `tools/linux_link.py`, `engine/platform/linux/win32/`): **the Linux program links**
(`build-linux/Game`) and starts: under a desktop-less session it gets as far as D2Hell's fault dialog (its
window can't open until L6). Building takes about a minute on two cores.

- **The link lists** (`tools/linux_link.py`): the Windows link's lists (x64/link: comdat_any.txt, link_aliases.cpp,
  link_retarget.txt, link_layout.txt's per-file statics, and the game source's own `/alternatename` pragmas, which
  Clang ignores on Linux) carried over to the ELF objects. A Microsoft name finds its Itanium name by the demangled
  forms, normalised (calling conventions, `struct`/`class`, `__ptr64` and spaces dropped; integers by width, so
  MSVC's `long` matches Linux's `int`; a variable by its name). Then, as `llvm-objcopy` commands and linker
  arguments: identical copies made weak (select-any), a piece's copy dropped (weak), made local or exported
  (renamed from its internal `_ZL` name and made global), and aliases bound (`--defsym`; a jump in `thunks.s`
  where the target is the C library's, as Microsoft's runtime names for `exit` or `memset` are). Without the lists:
  290 names defined twice, 1,444 unresolved. With them: none.
- **What the Windows link never met:**
  - A function `static` in its definition but not in its first declaration: Clang keeps the first's (external)
    linkage, MSVC the definition's. Such a copy is made local (`linux_link.py`).
  - Copies Microsoft's names tell apart by return type, which Itanium names leave out: all but the first made
    weak (`--fold`).
    Where the two are different functions (link_aliases.cpp points one elsewhere), the alias can't apply and the
    caller has to name the one it means: `DRLG_GetActNoFromLevelId` (Linux and Android halted on loading a character
    past act I, fixed in 0502) and `PATH_GetDirection` (0642).
  - An `inline` function defined in one file and called from another: MSVC emits it where it is defined, Clang
    only where it is used. `msvc_compat.h` makes every `inline` function `used`.
  - The statics another piece refers to by name (comdat_any.txt's export lines): Clang drops a static it sees no
    use of, so 0061 marks the 51 of them `used`.
  - Names Microsoft's compiler and runtime give the Windows link (type_info's vtable, the vector constructor
    iterator, Unicode's default constructor closure, `_strnicmp`): `win32/helpers.cpp`.
  - In-class definitions the game declares out of line elsewhere (`CCritSect`, the game-node view's destructor,
    D2CMP's list views' `UnlinkAll`, two names of D2Win functions): `engine/platform/linux/link_shims.cpp`,
    compiled as a game file.
  - Left over, bound to `iblis_unreachable_linux` (stops the game with a message) and listed in
    `lists/report.txt`: eight names of the crash report's text formatting (`crashy::Report`'s destructor, seven
    format strings Fog's stack-frame printers name), whose references are in code the Linux build only emits.
- **The Win32 library** (`engine/platform/linux/win32/`): every Windows function the game imports, with Windows'
  contract as far as the game relies on it, at Windows x64's record layouts (`include/windows.h`).
  - `kernel32.cpp`: handles; files with Windows paths (`Z:\` is the Linux root, as Wine shows it; lookups ignore
    case where the exact name isn't there); finding files; file mappings; time (a 10 MHz performance counter);
    critical sections (a recursive mutex in Windows x64's 40 bytes), interlocked operations, events, threads
    (suspended starts); memory; modules (none load); system and locale queries (Windows 10, US English, code
    page 1252); code page 1252 and UTF-8 conversions; INI files; starting a program (`CreateProcessA`: the
    command line split as Windows does, the program's Windows path, none of this process's files inherited).
  - `winsock.cpp`: the `IblisWin_*` sockets, with Windows' fd_set, timeval, hostent, option levels and names, and
    error codes.
  - `crt.cpp`: Microsoft's runtime names (`_snprintf`, `_stricmp`, `_itoa`, `strncpy_s`, `_beginthreadex`,
    `_localtime64_s` ...) and the C library functions the game uses with Microsoft's meanings, renamed in
    `msvc_compat.h`: printf and scanf formats (`l` 32 bits, `I64`, 2-byte `%S`, three-digit exponents), `fopen`
    with Windows paths, Microsoft's `rand` (one seed per thread), `fseek` and `ldiv` with 32-bit longs,
    `wcsrchr` on 2-byte characters.
  - `user32.cpp`: the program's `main` (Windows' command line from the arguments, then `WinMain`); windows,
    drawing, input, DirectDraw, DirectSound, Bink, Smacker, the IME and the engine's SDL presentation answer as a
    machine without them would (L6); the registry is empty; the shell's folders are the user's home and XDG data
    folder.

L4 (`tools/linux_build.sh`'s `replay_engine`, `tools/linux_replay.sh`): **every replay case is identical
against stock 1.14d, natively on Linux.**

| Case | Lines | Result |
|---|---|---|
| `rng` | 2,169 | identical |
| `bitbuf` | 1,993 | identical |
| `startup` | 4,163 | identical |
| `sfile` | 938 | identical |
| `tables` | 1,094 | identical |
| `drlg` | 174,393 | identical |
| `sysinfo` | 2 | identical |
| `drops` | 11,578 | identical |
| `save` | 1,416 | identical |
| `movement` | 3,332 | identical |
| `combat` | 6,082 | identical |
| `skills` | 5,434 | identical |
| `roundtrip` | 465 | identical |
| `video` | 66 | identical |
| `state` | 13,904 | identical |

The stock outputs are the 32-bit oracle's (tools/x64_replay.sh under Wine: it runs the player's own Game.exe). What
the cases found:

- **1.14d's data order.** Some of 1.14d's code reads a table past its start into the global before it
  (`DRLGOUTDOORS_GetBorderLevelPrestId` reads `gaBorderIndices[-3]`). The Windows link lays the globals out in 1.14d's
  order (link_layout.txt); so now does the Linux one (`linux_link.py`'s layout step: each global, compiled into its
  own section with `-fdata-sections`, renamed after its 1.14d address, and `layout.ld` places them in address order:
  4,494 globals). The program is linked at a fixed address (`-fno-pic`, `-no-pie`).
- **Array alignment.** Clang aligns every global array of 16 bytes or more to 16 (on Windows too); MSVC only as its
  elements need. The padding moved `gaBorderIndices` 8 bytes from its neighbour, and map generation diverged in the
  Blood Moor. Each game file now goes through its IR (`tools/linux_align.py`): the front end's module, every array
  global given its element's alignment (and the module's references to it, or to an element of it, that said 16; without
  the second, auto gold's list crashed on its first pickup; tests/linux_align_test.py), then the optimiser. The
  generated code uses unaligned SSE moves on them, as it must.
- **The install path.** With the registry empty, the game finds `d2exp.mpq` beside the program or in its current
  folder (FOG_IsExpansion); the runner starts in the game's folder.

Not yet compared, as no case reaches them: the C library's `qsort` (it orders equal elements its own way), the math
functions (`sin`, `cos`, `pow`, `log`, `sqrt` can differ in the last bit), printf's rounding of halfway cases.

L5, in Iblis-64 (what a project built on this one needs from the Linux build):

- **Its own platform files:** `tools/linux_build.sh` reads `engine/linux.sh` when it exists, as the Windows build
  reads `engine/engine.cmake`; it adds files to `PLATFORM` (Iblis Engine: its mods, Crossroads client and game
  server). A compile error now stops the build: before, a file that failed was left out and its functions bound to
  `iblis_unreachable_linux`.
- **C library headers in game files** (Iblis Engine's patches include a few): `engine/platform/linux/include/crt/`
  gives `<stdlib.h>`, `<string.h>`, `<math.h>` and their `<c...>` forms with Microsoft's declarations in the game's
  types (32-bit `long`), so they agree with the game's own declarations and with the renames (`rand`, `strtol`,
  `strncmp` ...), where glibc's don't. Only game files get them; `Runtime/` and `pklib` keep the C library's.
- **The engine's own modern code** (engine/platform files): `windows.h` gains the file, folder, module and message
  calls the Win32 library gives (with `SetFilePointerEx`, `GetFileSizeEx`, `GetFileAttributesExA` and
  `MoveFileExA` new in it, and `CreateFileA` taking `FILE_APPEND_DATA`), `__int64`, and Microsoft's `_stricmp`,
  `_strnicmp` and `_strdup`. `winsock2.h` and `ws2tcpip.h` give Winsock's names over the C library's sockets
  (`SOCKET`, `closesocket`, `ioctlsocket`, `WSAGetLastError`, `WSAEWOULDBLOCK` ...); `select` works out its first
  argument from the sets, as Winsock ignores it, and `send` never raises SIGPIPE.
- **Aliases to renamed names.** An alias (link_aliases.cpp, `/alternatename`) whose target is a name the game's files
  take renamed on Linux (msvc_compat.h's Winsock and C library names, runtime2005.h's) now goes where the game's own
  calls go: `sub_006B0186_Select` to `IblisWin_select`, `sub_006823FD_Format` to `IblisCrt_sprintf`. Before, it went
  to the C library's function of that name. Fog's TCP/IP host called glibc's `select` with Winsock's `fd_set`, which
  overwrote its thread's stack, so a game server or TCP/IP host never answered a client.
- **Wide strings:** under `-fshort-wchar` the game's `wchar_t` is 2 bytes, but the C++ library's `std::wstring`
  code and `wcslen` were built for 4: the engine's own code keeps the game's text in `char16_t` strings on Linux.

L6, first step (the client's window, input and picture): **the game runs as a native Linux program in a window,
single player playable.** `Game -w -ns` (no sound yet) under X11: the main menu, the character list, a game in the
Rogue Encampment, the inventory, the Escape menu, and Save and Exit, which writes the character to the save folder.

- **Windows, messages and input are SDL 3's** (`win32/window.cpp`). A window the game creates is an SDL window. SDL's
  events become the messages the game's window procedures handle, queued and taken by `PeekMessage`/`GetMessage`:
  - the mouse's moves, buttons (double clicks for a class with `CS_DBLCLKS`) and wheel;
  - the keys as virtual-key codes (with Alt, the system keys), and typed characters as `WM_CHAR` in code page
    1252 (SDL's text input; Enter, Backspace, Tab and Escape from `TranslateMessage`, as Windows does);
  - focus (`WM_ACTIVATEAPP`, `WM_ACTIVATE`, `WM_SETFOCUS`/`WM_KILLFOCUS`) and closing (`WM_CLOSE`, then
    `DestroyWindow`'s `WM_DESTROY`).

  `GetKeyState`, `GetAsyncKeyState` and the cursor calls read SDL's state. A window's size is its client area's.
  `EnumThreadWindows` lists the windows a thread made (Iblis Engine's Mods screen closes them before restarting).
  `SendInput` (Iblis Engine's controller) queues the messages the mouse and keyboard would give the active window
  (`GetActiveWindow`: the window with the keyboard's focus): button presses at the cursor, keys with their scan code
  (`MapVirtualKeyA`), Alt as a system key, and `KEYEVENTF_UNICODE` characters as `WM_CHAR`; a key or button held
  this way counts as down for `GetKeyState` until released. `GetCursorPos` and `SetCursorPos` are SDL's global mouse.
- **The picture** is the GDI renderer's, presented by `engine/platform/SdlVideo.cpp` (`-sdl`, the default), as on
  Windows. On Linux it presents into the game's own SDL window instead of wrapping an `HWND`. GDI is what that path
  needs: the frame's DIB section is real memory, and DCs, palettes and fonts are tokens.
- **SDL 3** is CMakeLists.txt's pinned release, built as a static library by `tools/linux_sdl3.sh` the first time
  (or `SDL3_PREFIX`). It loads X11, Wayland, ALSA and PulseAudio itself when the game runs; a server never opens a
  window, so it needs none of them. `tools/linux_link.py` takes `LINUX_LINK_LIBS`, the static libraries linked
  beside the objects, so their names aren't bound to `iblis_unreachable_linux`.
- **The game's names stay in the program**, as in Game.exe.
  - The game's files are compiled with hidden visibility (with operator new and delete), so nothing of the game's
    is exported.
  - The game's operator new and delete (Storm's allocator) are renamed in its objects (`iblis_game_new` ...). The
    Win32 library, the engine's platform code and the libraries the program loads (SDL's, the graphics driver's)
    allocate through the C++ library.
  - Before, the graphics driver's LLVM allocated through Storm and crashed at start-up. The Linux registry's
    strings reached `SMemAlloc`, which reads the registry, and the program locked up before `main`.
  - `linux_link.py`'s layout step reads hidden symbols too (`llvm-objdump` marks them `.hidden`). Without that,
    only 182 globals kept 1.14d's order, and map generation diverged.
- **The registry** (`win32/registry.cpp`) is a file: `$IBLIS_REGISTRY`, or `~/.config/IblisEngine/registry.txt`.
  What the game writes it reads back. 1.14d writes its default gateway list and reads it again, and with the
  registry empty that recursed until the stack ran out. Keys are made on first use, as the game reads the registry
  from its static constructors.
- **With a `Save` folder beside the program** both the registry file and the saves are in it instead
  ([portable play](ENGINE_SETTINGS.md#portable-play)).
- **The save folder** is `~/.local/share/IblisEngine/Diablo II/` (`$XDG_DATA_HOME`): `SHGetKnownFolderPath`, which
  Fog finds in Shell32 with `GetProcAddress`, answers the engine's data folder for Saved Games.
- **The language file** (`D2.LNG`, which 1.14d loads as a data module) is a module with no resources when it is
  there.
- `tools/linux_build.sh` keeps the game's objects in `OUT/game`; `REUSE=1` takes them from there, for work on the
  Linux build's own files.

L6, second step (sound): **the game plays its sound on Linux**: DirectSound over SDL 3's audio (`win32/dsound.cpp`),
for D2Sound's samples and streams and Storm's stream player.

- `DirectSoundCreate` opens SDL's default output (stereo floats at 44.1 kHz). Each secondary buffer holds the game's
  PCM (8 or 16 bits, mono or stereo, at its own rate). It is written through `Lock`/`Unlock` and played from its
  play cursor, once or looping. The write cursor runs 15 ms ahead, as a sound card's does.
- SDL's audio thread mixes the playing buffers, each at its frequency, with its volume and pan (DirectSound's
  hundredths of a decibel). `DuplicateSoundBuffer` shares the sound's data.
- The interfaces are the game's own (D2DirectSound.h): COM's virtual function tables, in their order, which a
  class with only virtual functions has on Linux as on Windows.
- No 3D buffers or EAX: `QueryInterface` refuses them, as on a card without them.
- Without an audio device, `DirectSoundCreate` fails and the game runs silent, as 1.14d does then.
- Checked with SDL's disk output (`SDL_AUDIO_DRIVER=disk`): the main menu's music is written out at the levels
  a mix of the game's 22 kHz stereo music gives (tonal: zero crossings 3% of samples, neighbour correlation 0.99),
  and in a game the town's sounds follow. Cinematics are still skipped (the Bink library is Windows'), as 1.14d
  does with `-w`.

L6, last step (playing with Windows): **a Linux client plays with Windows clients, over TCP/IP and on a realm,
and their saves go both ways.**

- **This computer's address.** `gethostbyname` of the computer's own name answers its network addresses
  (`getifaddrs`, loopback left out), as Windows does. Linux resolves the name to a loopback address, which 1.14d's
  TCP/IP screen takes for none ("Cannot detect a valid TCP/IP address").
- **TCP/IP, checked:**
  - a native Linux client (Xvfb) hosted a game;
  - a Windows client (the x64 build under Wine) joined it at the address the Linux screen showed;
  - each saw the other's character in the Rogue Encampment, and both saved and left.
- **A realm** (Iblis Engine's Crossroads): a Linux client and a Windows client in one game on a Linux game server
  (Iblis Engine's docs/CROSSROADS.md).
- **Saves both ways.** The Windows client's character loaded and played on Linux, and the Linux client's on
  Windows, each straight after the other saved it. Saved again unchanged, each file matched the other platform's
  copy except for:
  - the checksum and the last-played time (bytes 12–15 and 48);
  - for a character with a corpse, the corpse record's first four bytes. 1.14d never sets them
    (`PLRSAVE2_WriteCorpsesSection` copies an uninitialised stack field), so they differ between any two saves.

Not on Linux yet: cinematics (1.14d's Bink library is Windows'; they are skipped, as 1.14d does with `-w`), 3D
sound and EAX, and the clipboard and IME.

Mods on Linux (Dec 18 2026): a mod packed as `Mods/<id>.zip` unpacks there too. Before, Storm's zlib stopped at
"Can't unpack manifest.json": Mods.cpp's copy of its `z_stream` had `unsigned long` fields, 8 bytes on Linux, where
Storm's zlib, built with the game's `D2_ULONG` (4 bytes on both), has 4, so `inflateInit2_` refused the size; the
fields are `std::uint32_t` now. (Dec 22 2026: a mod's native library loads there too, the `.so` beside its `.dll`.) A mod with native code (a converter or behaviour library, such as Iblis: The
Darkening's) that ships only Windows DLLs still doesn't load on Linux: the engine says which library failed.

Two faults found by playing Act IV (Dec 22 2026), both Linux's alone:

- **Every act but the first stopped the client** (Halt at 2078, `SCMD_HandleReassignUnit`); met on entering
  Act IV. 1.14d calls 0x00642740 there, which always returns 0; the source declares it by the name of 0x006427F0
  (`DRLG_GetActNoFromLevelId`), told apart only by its return type, which Itanium names leave out, so the link took the
  real one (engine/patches/0502-act-from-room.patch).
- **A superunique's Resistant minions stopped the program** (Hephasto's, so the Hellforge): `MONSTERUNIQUE_UMod8_Resistant`
  has a path that ends without its return value, which MSVC lets go on and Clang makes a trap.
  `tools/linux_build.sh` compiles the game with `-fno-strict-return`.

A project's own tools: `engine/linux.sh` can add `NAME=SOURCE` entries to `TOOLS`. Each is a program built as the
replay runner is: the source is compiled as the replay cases are, and linked with the game's objects and
`tools/replay/engine.cpp`, which binds the game's functions. It comes out as `OUT/NAME`. Iblis Engine's game
server packet fuzzer is one (its docs/SECURITY.md).
