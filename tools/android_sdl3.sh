#!/bin/bash
# Builds SDL 3 for Android arm64-v8a (the release pinned in CMakeLists.txt), as a shared library (libSDL3.so),
# installing headers, libSDL3.so, and SDL's Java sources (org/libsdl/app) into PREFIX (build-android/sdl3 by default).
#
#     tools/android_sdl3.sh [PREFIX]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
PREFIX=${1:-$ROOT/build-android/sdl3}
mkdir -p "$PREFIX"
PREFIX=$(cd "$PREFIX" && pwd)

ANDROID_HOME=${ANDROID_HOME:-/home/george/tools/android-sdk}
NDK=${ANDROID_NDK_HOME:-$(ls -d "$ANDROID_HOME"/ndk/* 2>/dev/null | sort -V | tail -n 1)}
CMAKE_BIN=${CMAKE_BIN:-$(ls -d "$ANDROID_HOME"/cmake/*/bin 2>/dev/null | sort -V | tail -n 1)}
API=${ANDROID_API:-28}
TAG=$(grep -o 'GIT_TAG release-[0-9.]*' "$ROOT/CMakeLists.txt" | head -1 | cut -d' ' -f2)

[ -d "$NDK" ] || { echo "Android NDK not found under $ANDROID_HOME/ndk"; exit 1; }
[ -d "$CMAKE_BIN" ] || { echo "Android CMake not found under $ANDROID_HOME/cmake"; exit 1; }

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

SRC=${SRC:-}
if [ -z "$SRC" ]; then
  echo "Cloning SDL $TAG..."
  git clone -q --depth 1 --branch "$TAG" https://github.com/libsdl-org/SDL.git "$WORK/src"
  SRC=$WORK/src
fi

echo "Configuring SDL $TAG for Android arm64-v8a (API $API)..."
"$CMAKE_BIN/cmake" -S "$SRC" -B "$WORK/build" -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$CMAKE_BIN/ninja" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM="android-$API" \
  -DANDROID_STL=c++_shared \
  -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
  -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF \
  -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_INSTALL_TESTS=OFF \
  > "$WORK/configure.log" 2>&1 || { cat "$WORK/configure.log"; exit 1; }

echo "Building SDL $TAG..."
"$CMAKE_BIN/cmake" --build "$WORK/build" -j "$(nproc)" > "$WORK/build.log" 2>&1 || { tail -40 "$WORK/build.log"; exit 1; }
"$CMAKE_BIN/cmake" --install "$WORK/build" > /dev/null

# Copy SDL 3's matching Java sources (SDLActivity, etc.) for the Android Gradle app
rm -rf "$PREFIX/java"
mkdir -p "$PREFIX/java"
cp -r "$SRC/android-project/app/src/main/java/org" "$PREFIX/java/"

echo "SDL $TAG for Android arm64-v8a installed in $PREFIX"
