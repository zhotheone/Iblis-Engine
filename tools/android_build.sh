#!/bin/bash
# Builds libmain.so for Android arm64-v8a: compiles the game source with NDK Clang (aarch64-linux-android),
# applies the Linux/Android Win32 + SDL 3 + TouchControls platform layer, carries over the x64 link lists
# (tools/linux_link.py), and links build-android/libmain.so.
#
#     tools/android_build.sh [OUT]          (default build-android; produces OUT/libmain.so)
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mkdir -p "${1:-$ROOT/build-android}" && cd "${1:-$ROOT/build-android}" && pwd)
T=$ROOT/x64/tree/Source
LINUX=$ROOT/engine/platform/linux
JOBS=${JOBS:-$(nproc)}
[ -f "$T/Main/Main.cpp" ] || { echo "x64/tree is missing: run python3 tools/x64_apply.py first"; exit 2; }

ANDROID_HOME=${ANDROID_HOME:-/home/george/tools/android-sdk}
NDK=${ANDROID_NDK_HOME:-$(ls -d "$ANDROID_HOME"/ndk/* 2>/dev/null | sort -V | tail -n 1)}
API=${ANDROID_API:-28}
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
SYSROOT="$TOOLCHAIN/sysroot"
export PATH="$TOOLCHAIN/bin:$PATH"

CC="$TOOLCHAIN/bin/aarch64-linux-android${API}-clang"
CXX="$TOOLCHAIN/bin/aarch64-linux-android${API}-clang++"
[ -x "$CC" ] || { echo "NDK compiler not found: $CC"; exit 1; }

OBJ=$OUT/obj
rm -rf "$OBJ" "$OUT/lists"
mkdir -p "$OBJ"

# The game's files: cmake/Sources.cmake's, the 2005 runtime, Storm's PKWARE routines
{
  grep -o '${IBLIS_TREE}/Source/[^ )]*' "$ROOT/cmake/Sources.cmake" | sed "s#\${IBLIS_TREE}#$ROOT/x64/tree#"
  echo "$T/Runtime/runtime2005.cpp"
  ls "$T"/Storm/pklib/*.cpp
} | sort -u > "$OUT/sources.txt"

# ARM64 Android flags: -fPIC (required for Android shared libraries), Microsoft extensions, 2-byte wchar_t,
# 32-bit D2_LONG, hidden visibility so game symbols stay inside libmain.so.
COMMON=(-c ${OPT:--O1} -fno-strict-aliasing -fno-strict-return -fwrapv -fno-delete-null-pointer-checks -fPIC -fdata-sections -fsigned-char
        -fms-extensions -fdeclspec -fshort-wchar -w
        "-DD2_SIZE_T=unsigned long" "-DD2_INTPTR=long long" "-DD2_UINTPTR=unsigned long long"
        "-DD2_LONGPTR=long long" "-DD2_ULONGPTR=unsigned long long" -DD2_MEM_LAYOUT_CHECK_FAIL=1
        -DD2_LONG=int "-DD2_ULONG=unsigned int" -D_WIN64 -D_M_X64 -D_M_AMD64
        -fvisibility=hidden -fvisibility-global-new-delete-hidden)
export ROOT T LINUX OBJ CC CXX
export COMMON_FLAGS="${COMMON[*]@Q}"

compile_one() {
  set -e
  f=$1
  eval "COMMON=($COMMON_FLAGS)"
  rel=${f#$T/}; m=${rel%%/*}; o=$OBJ/${rel//\//__}.o
  case "$f" in *.c) L=(-x c -std=gnu11);; *) L=(-x c++ -std=gnu++14 -Wno-c++11-narrowing);; esac
  MSC=(-fms-compatibility); FORCE=(-include "$T/Runtime/runtime2005.h"); COMPAT=(-include "$LINUX/msvc_compat.h")
  CRT=(-I"$LINUX/include/crt")
  case "$rel" in Runtime/*) MSC=(); COMPAT=(); CRT=();; Storm/pklib/*) MSC=(); COMPAT=(); FORCE=(); CRT=();; esac
  "$CC" "${L[@]}" "${COMMON[@]}" "${MSC[@]}" -fno-builtin-wcslen -O0 -Xclang -disable-O0-optnone -S -emit-llvm -o "$o.ll" \
    -I"$(dirname "$f")" -I"$T/$m" -I"$T/Include" -I"$T/.." "${FORCE[@]}" "${CRT[@]}" -I"$LINUX/include" "${COMPAT[@]}" "$f"
  python3 "$ROOT/tools/linux_align.py" "$o.ll" "$o.fixed.ll"
  "$CC" -c ${OPT:--O1} -fPIC -fdata-sections -w -o "$o" "$o.fixed.ll"
  rm -f "$o.ll" "$o.fixed.ll"
}
export -f compile_one

GAME_NEW=(--redefine-sym _Znwm=iblis_game_new --redefine-sym _Znam=iblis_game_new_array
          --redefine-sym _ZdlPv=iblis_game_delete --redefine-sym _ZdaPv=iblis_game_delete_array
          --redefine-sym _ZdlPvm=iblis_game_delete --redefine-sym _ZdaPvm=iblis_game_delete_array)

if [ "${REUSE:-0}" = 1 ] && [ -f "$OUT/game/x64link__link_aliases.cpp.o" ]; then
  echo "reusing the game's ARM64 objects in $OUT/game"
else
  echo "compiling $(wc -l < "$OUT/sources.txt") game files for Android arm64-v8a ($JOBS at once)..."
  xargs -P "$JOBS" -n 1 bash -c 'compile_one "$0"' < "$OUT/sources.txt"
  compile_one "$ROOT/x64/link/link_aliases.cpp"; mv "$OBJ/"*link_aliases.cpp.o "$OBJ/x64link__link_aliases.cpp.o" 2>/dev/null || true
  cp "$LINUX/link_shims.cpp" "$T/Include/__linux_link_shims.cpp"
  compile_one "$T/Include/__linux_link_shims.cpp"; rm -f "$T/Include/__linux_link_shims.cpp"
  rm -f "$OBJ"/__* 2>/dev/null || true
  for o in "$OBJ"/*.o; do llvm-objcopy "${GAME_NEW[@]}" "$o"; done
  rm -rf "$OUT/game"; cp -r "$OBJ" "$OUT/game"
fi
cp "$OUT/game/"*.o "$OBJ/"

# SDL 3 for Android arm64-v8a
SDL3=${SDL3_ANDROID_PREFIX:-$OUT/sdl3}
[ -f "$SDL3/lib/libSDL3.so" ] || "$ROOT/tools/android_sdl3.sh" "$SDL3"

PLATFORM=("$ROOT/engine/platform/Settings.cpp" "$ROOT/engine/platform/SdlVideo.cpp")
TOOLS=()
[ -f "$ROOT/engine/linux.sh" ] && . "$ROOT/engine/linux.sh"

echo "compiling Win32 + platform layer for Android arm64-v8a..."
for f in "$LINUX"/win32/*.cpp "${PLATFORM[@]}"; do
  "$CXX" -std=c++17 -c -O1 -fPIC -fsigned-char -fshort-wchar -I"$LINUX/include" -I"$SDL3/include" -o "$OBJ/w_$(basename "${f%.cpp}").o" "$f"
done

# Run linux_link.py for ARM64 Android
mkdir -p "$OUT/lists"
CLANG_RT_DIR=$(ls -d "$TOOLCHAIN"/lib/clang/*/lib/linux 2>/dev/null | sort -V | tail -n 1)
export LINUX_ARCH="aarch64"
export LINUX_LIBC_LIBS="$SYSROOT/usr/lib/aarch64-linux-android/$API/libc.so $SYSROOT/usr/lib/aarch64-linux-android/$API/libm.so"
export LINUX_RUNTIME_LIBS="$SYSROOT/usr/lib/aarch64-linux-android/libc++_shared.so $SYSROOT/usr/lib/aarch64-linux-android/$API/libdl.so"
export LINUX_LINK_LIBS="$SDL3/lib/libSDL3.so $CLANG_RT_DIR/libclang_rt.builtins-aarch64-android.a $CLANG_RT_DIR/aarch64/libunwind.a"

echo "applying link lists for ARM64..."
python3 "$ROOT/tools/linux_link.py" "$OBJ" "$OUT/lists"
sh "$OUT/lists/objcopy.sh"
python3 "$ROOT/tools/linux_link.py" --fold "$OBJ" "$OUT/lists"
sh "$OUT/lists/objcopy_fold.sh"
sh "$OUT/lists/objcopy_layout.sh"
"$CC" -c -fPIC -o "$OBJ/zz_thunks.o" "$OUT/lists/thunks.s"

echo "linking $OUT/libmain.so..."
LINKARGS="$(sed 's/^/-Wl,/' "$OUT/lists/link.args") -Wl,-T,$OUT/lists/layout.ld"
"$CXX" -shared -fuse-ld=lld -Wl,-soname,libmain.so -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
  -o "$OUT/libmain.so" "$OBJ"/*.o $LINKARGS \
  "$SDL3/lib/libSDL3.so" -llog -landroid -lm -ldl

# Copy companion shared libs alongside libmain.so for Gradle packaging
cp "$SDL3/lib/libSDL3.so" "$OUT/libSDL3.so"
cp "$SYSROOT/usr/lib/aarch64-linux-android/libc++_shared.so" "$OUT/libc++_shared.so"

echo "built $OUT/libmain.so ($(grep -c '^unreachable' "$OUT/lists/report.txt" || true) names bound to iblis_unreachable_linux)"
