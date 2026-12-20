#!/bin/bash
# Builds libmain.so (via tools/android_build.sh) and packages the Android APK (android/app/build/outputs/apk/debug/app-debug.apk).
#
#     tools/android_apk.sh [REUSE=1]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT="$ROOT/build-android"

export JAVA_HOME=${JAVA_HOME:-/home/george/tools/jdk-21.0.13+9}
export ANDROID_HOME=${ANDROID_HOME:-/home/george/tools/android-sdk}
GRADLE=${GRADLE:-/home/george/tools/gradle-9.9.1/bin/gradle}

if [ "${SKIP_NATIVE:-0}" != 1 ]; then
  "$ROOT/tools/android_build.sh" "$OUT"
fi

# Stage arm64-v8a native libraries for Gradle (strip debug symbols so APK stays small for fast Wi-Fi ADB installs)
mkdir -p "$OUT/jniLibs/arm64-v8a"
cp "$OUT/libmain.so" "$OUT/libSDL3.so" "$OUT/libc++_shared.so" "$OUT/jniLibs/arm64-v8a/"
NDK=${ANDROID_NDK_HOME:-$(ls -d "$ANDROID_HOME"/ndk/* 2>/dev/null | sort -V | tail -n 1)}
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
if [ -x "$STRIP" ]; then
  "$STRIP" --strip-unneeded "$OUT/jniLibs/arm64-v8a/libmain.so" "$OUT/jniLibs/arm64-v8a/libSDL3.so" "$OUT/jniLibs/arm64-v8a/libc++_shared.so"
fi

# Write local.properties for Gradle
cat > "$ROOT/android/local.properties" <<EOF
sdk.dir=$ANDROID_HOME
EOF

echo "Building Android APK..."
cd "$ROOT/android"
"$GRADLE" assembleDebug --no-daemon

APK="$ROOT/android/app/build/outputs/apk/debug/app-debug.apk"
echo "APK built: $APK"
