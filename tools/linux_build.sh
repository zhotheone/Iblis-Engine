#!/bin/bash
# Builds the Linux program (docs/LINUX.md): the game source compiled for Linux with Clang, the Linux build's Win32
# library, and the link with the Windows link's lists carried over (tools/linux_link.py); and the replay runner
# (docs/X64_REPLAY.md), linked as the program is, with the replay cases' main in place of the game's start.
#
#     tools/linux_build.sh [OUT]          (default build-linux; the programs are OUT/Game and OUT/replay_engine)
#
# Run tools/x64_apply.py first. Needs clang (18 or later), lld and the LLVM binary tools (llvm-nm, llvm-objcopy,
# llvm-undname, llvm-cxxfilt), Python 3, and CMake with Ninja for SDL 3 (tools/linux_sdl3.sh, run the first time; or
# set SDL3_PREFIX to an SDL 3 built as a static library). Set JOBS for the number of compilers run at once.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mkdir -p "${1:-$ROOT/build-linux}" && cd "${1:-$ROOT/build-linux}" && pwd)
T=$ROOT/x64/tree/Source
LINUX=$ROOT/engine/platform/linux
JOBS=${JOBS:-$(nproc)}
[ -f "$T/Main/Main.cpp" ] || { echo "x64/tree is missing: run python3 tools/x64_apply.py first"; exit 2; }
OBJ=$OUT/obj
rm -rf "$OBJ" "$OUT/lists"
mkdir -p "$OBJ"

# The game's files: cmake/Sources.cmake's, the 2005 runtime, Storm's PKWARE routines (as CMakeLists.txt adds them)
{
  grep -o '${IBLIS_TREE}/Source/[^ )]*' "$ROOT/cmake/Sources.cmake" | sed "s#\${IBLIS_TREE}#$ROOT/x64/tree#"
  echo "$T/Runtime/runtime2005.cpp"
  ls "$T"/Storm/pklib/*.cpp
} | sort -u > "$OUT/sources.txt"

# The 2005 code's needs: Microsoft's extensions, 2-byte wchar_t, the patch layer's widths (long 32 bits), the
# aliasing and overflow MSVC allows, and a function of the 2005 code's that ends without its return value going on with
# whatever is there, where Clang would stop the program (a superunique's Resistant minions did). The game's names stay inside the program, as in Game.exe: none is exported, so
# the libraries it loads (SDL's, the graphics driver's) keep the C++ library's operator new and their own names.
COMMON=(-c ${OPT:--O1} -fno-strict-aliasing -fwrapv -fno-strict-return -fno-delete-null-pointer-checks -fno-pic -fdata-sections -target x86_64-linux-gnu
        -fms-extensions -fdeclspec -fshort-wchar -w
        "-DD2_SIZE_T=unsigned long" "-DD2_INTPTR=long long" "-DD2_UINTPTR=unsigned long long"
        "-DD2_LONGPTR=long long" "-DD2_ULONGPTR=unsigned long long" -DD2_MEM_LAYOUT_CHECK_FAIL=1
        -DD2_LONG=int "-DD2_ULONG=unsigned int" -D_WIN64 -D_M_X64 -D_M_AMD64
        -fvisibility=hidden -fvisibility-global-new-delete=force-hidden)
export ROOT T LINUX OBJ
export COMMON_FLAGS="${COMMON[*]@Q}"
compile_one() {
  set -e
  f=$1
  eval "COMMON=($COMMON_FLAGS)"
  rel=${f#$T/}; m=${rel%%/*}; o=$OBJ/${rel//\//__}.o
  case "$f" in *.c) L=(-x c -std=gnu11 -Wno-incompatible-pointer-types);; *) L=(-x c++ -std=gnu++14 -Wno-c++11-narrowing);; esac
  MSC=(-fms-compatibility); FORCE=(-include "$T/Runtime/runtime2005.h"); COMPAT=(-include "$LINUX/msvc_compat.h")
  # A game file that includes the C library gets Microsoft's declarations in the game's types (include/crt/)
  CRT=(-I"$LINUX/include/crt")
  # Runtime/ and Storm/pklib/ are the engine's own modern code over the C library, whose headers need GNU mode;
  # pklib doesn't take the 2005 runtime's renames either
  case "$rel" in Runtime/*) MSC=(); COMPAT=(); CRT=();; Storm/pklib/*) MSC=(); COMPAT=(); FORCE=(); CRT=();; esac
  # Through the IR: the front end's module (-O0, no optnone), the global arrays given their natural alignment
  # (tools/linux_align.py: MSVC's placement), then the optimiser and code generator with the build's options.
  # Clang can turn the game's 16-bit UNICODE_StrLen loop into libc's 32-bit wcslen.
  clang "${L[@]}" "${COMMON[@]}" "${MSC[@]}" -fno-builtin-wcslen -O0 -Xclang -disable-O0-optnone -S -emit-llvm -o "$o.ll" \
    -I"$(dirname "$f")" -I"$T/$m" -I"$T/Include" -I"$T/.." "${FORCE[@]}" "${CRT[@]}" -I"$LINUX/include" "${COMPAT[@]}" "$f"
  python3 "$ROOT/tools/linux_align.py" "$o.ll" "$o.fixed.ll"
  clang -c ${OPT:--O1} -fno-pic -fdata-sections -target x86_64-linux-gnu -w -o "$o" "$o.fixed.ll"
  rm -f "$o.ll" "$o.fixed.ll"
}
export -f compile_one
# The game's operator new and delete (Storm's allocator) are the game's own, as in Game.exe, where Windows' libraries
# keep their own: renamed in the game's objects, so the Win32 library and the engine's platform code below allocate
# through the C++ library (the Linux registry's strings mustn't reach SMemAlloc, which reads the registry).
GAME_NEW=(--redefine-sym _Znwm=iblis_game_new --redefine-sym _Znam=iblis_game_new_array
          --redefine-sym _ZdlPv=iblis_game_delete --redefine-sym _ZdaPv=iblis_game_delete_array
          --redefine-sym _ZdlPvm=iblis_game_delete --redefine-sym _ZdaPvm=iblis_game_delete_array)
# The game's objects are kept in OUT/game; REUSE=1 takes them from there without compiling (for work on the Linux
# build's own files: the game source and x64/tree must be unchanged since)
if [ "${REUSE:-0}" = 1 ] && [ -f "$OUT/game/x64link__link_aliases.cpp.o" ]; then
  echo "reusing the game's objects in $OUT/game"
else
  echo "compiling $(wc -l < "$OUT/sources.txt") game files ($JOBS at once)"
  xargs -P "$JOBS" -n 1 bash -c 'compile_one "$0"' < "$OUT/sources.txt"
  # x64/link/link_aliases.cpp's definitions (the runtime literals, iblis_unreachable_emit) and the Linux link's own
  compile_one "$ROOT/x64/link/link_aliases.cpp"; mv "$OBJ/"*link_aliases.cpp.o "$OBJ/x64link__link_aliases.cpp.o" 2>/dev/null || true
  cp "$LINUX/link_shims.cpp" "$T/Include/__linux_link_shims.cpp"
  compile_one "$T/Include/__linux_link_shims.cpp"; rm -f "$T/Include/__linux_link_shims.cpp"
  rm -f "$OBJ"/__* 2>/dev/null || true
  for o in "$OBJ"/*.o; do llvm-objcopy "${GAME_NEW[@]}" "$o"; done
  rm -rf "$OUT/game"; cp -r "$OBJ" "$OUT/game"
fi
cp "$OUT/game/"*.o "$OBJ/"

# SDL 3 (the window, input and presenting; L6): SDL3_PREFIX's, or built into OUT/sdl3 the first time
SDL3=${SDL3_PREFIX:-$OUT/sdl3}
[ -f "$SDL3/lib/libSDL3.a" ] || "$ROOT/tools/linux_sdl3.sh" "$SDL3"

# A project built on this one (Iblis Engine) adds its own platform files to PLATFORM in engine/linux.sh, as it adds
# them to the Windows build in engine/engine.cmake
# and its own tools to TOOLS (NAME=SOURCE): programs built as the replay runner is, with the source in place of the
# replay cases (tools/replay/engine.cpp binds the game's functions for it)
PLATFORM=("$ROOT/engine/platform/Settings.cpp" "$ROOT/engine/platform/SdlVideo.cpp")
TOOLS=()
[ -f "$ROOT/engine/linux.sh" ] && . "$ROOT/engine/linux.sh"

# The Win32 library and the engine's platform code: modern C++ over the C library
for f in "$LINUX"/win32/*.cpp "${PLATFORM[@]}"; do
  clang++ -std=c++17 -c -O1 -fno-pic -fshort-wchar -I"$LINUX/include" -I"$SDL3/include" -o "$OBJ/w_$(basename "${f%.cpp}").o" "$f"
done
mv "$OBJ/w_entry.o" "$OUT/entry.o"   # the program's main, not the replay runner's

# The replay runner's own files (game headers and the C library: GNU mode, without the 2005 runtime's renames,
# which only the game's files take on Linux)
REPLAY=$OUT/replay
mkdir -p "$REPLAY"
eval "COMMON=($COMMON_FLAGS)"
for f in engine cases; do
  clang -x c++ -std=gnu++14 -Wno-c++11-narrowing "${COMMON[@]}" -D_stricmp=strcasecmp -o "$REPLAY/$f.o" \
    -I"$T/Include" -I"$T/.." -I"$LINUX/include" "$ROOT/tools/replay/$f.cpp"
done
for o in "$REPLAY"/engine.o "$REPLAY"/cases.o; do llvm-objcopy "${GAME_NEW[@]}" "$o"; done
clang++ -c -O1 -fno-pic -o "$REPLAY/engine_crash_linux.o" "$ROOT/tools/replay/engine_crash_linux.cpp"
mkdir -p "$OUT/tools"
for t in "${TOOLS[@]}"; do
  clang -x c++ -std=gnu++14 -Wno-c++11-narrowing "${COMMON[@]}" -D_stricmp=strcasecmp -o "$OUT/tools/${t%%=*}.o" \
    -I"$T/Include" -I"$T/.." -I"$LINUX/include" -I"$ROOT/tools/replay" "$ROOT/${t#*=}"
  llvm-objcopy "${GAME_NEW[@]}" "$OUT/tools/${t%%=*}.o"
done

# The lists, the copies only return types told apart, the C library thunks, the link
mkdir -p "$OUT/lists"
export LINUX_LINK_LIBS="$SDL3/lib/libSDL3.a"
python3 "$ROOT/tools/linux_link.py" "$OBJ" "$OUT/lists"
sh "$OUT/lists/objcopy.sh"
python3 "$ROOT/tools/linux_link.py" --fold "$OBJ" "$OUT/lists"
sh "$OUT/lists/objcopy_fold.sh"
sh "$OUT/lists/objcopy_layout.sh"
clang -c -o "$OBJ/zz_thunks.o" "$OUT/lists/thunks.s"
LINKARGS="$(sed 's/^/-Wl,/' "$OUT/lists/link.args") -no-pie -Wl,-T,$OUT/lists/layout.ld $SDL3/lib/libSDL3.a -lm -ldl"
clang++ -fuse-ld=lld -o "$OUT/Game" "$OBJ"/*.o "$OUT/entry.o" $LINKARGS -lpthread
clang++ -fuse-ld=lld -o "$OUT/replay_engine" "$OBJ"/*.o "$REPLAY"/*.o $LINKARGS -lpthread
for t in "${TOOLS[@]}"; do
  clang++ -fuse-ld=lld -o "$OUT/${t%%=*}" "$OBJ"/*.o "$REPLAY"/engine.o "$REPLAY"/engine_crash_linux.o "$OUT/tools/${t%%=*}.o" $LINKARGS -lpthread
done
echo "linked $OUT/Game and $OUT/replay_engine ($(grep -c '^unreachable' "$OUT/lists/report.txt" || true) names bound to iblis_unreachable_linux: $OUT/lists/report.txt)"
