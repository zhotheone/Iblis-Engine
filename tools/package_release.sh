#!/usr/bin/env bash
# Packs a release of Iblis Engine (docs/RELEASES.md): one download per platform, the engine alone, no game data.
#
#   bash tools/package_release.sh VERSION
#
# Takes the builds as they are: build/Game.exe (the Windows x64 build) and build-linux/Game (tools/linux_build.sh),
# both made from the commit being released. Writes dist/IblisEngine-VERSION-windows-x64.zip,
# dist/IblisEngine-VERSION-linux-x64.tar.gz and dist/SHA256SUMS-VERSION.txt.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VERSION=${1:?usage: tools/package_release.sh VERSION}
COMMIT=$(git -C "$ROOT" rev-parse --short HEAD)
WIN=$ROOT/build/Game.exe
LIN=$ROOT/build-linux/Game
for f in "$WIN" "$LIN"; do
    [ -f "$f" ] || { echo "missing $f: build it first (docs/RELEASES.md)" >&2; exit 1; }
done
if ! git -C "$ROOT" diff --quiet HEAD -- . ':!x64/tree'; then
    echo "the working tree has changes: release from a clean commit" >&2
    exit 1
fi
DIST=$ROOT/dist
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
mkdir -p "$DIST"

# the readme with the version and commit filled in, Windows line ends for the Windows download
readme() { sed -e "s/@VERSION@/$VERSION/g" -e "s/@COMMIT@/$COMMIT/g" "$ROOT/release/README.txt"; }
NOTICES=(LICENSE NOTICE-IBLIS-CODEX.txt NOTICE-D2MOO.txt NOTICE-ZLIB.txt NOTICE-SDL.txt NOTICE-EFFECTS.txt)

W=$STAGE/IblisEngine-$VERSION-windows-x64
mkdir -p "$W"
cp "$WIN" "$W/IblisEngine64.exe"
cp -r "$ROOT/Shaders" "$ROOT/Fonts" "$W/"   # the graphics screen's upscalers, HD text's fonts (docs/ENGINE_EFFECTS.md)
readme | sed 's/$/\r/' > "$W/README.txt"
for n in "${NOTICES[@]}"; do sed 's/\r*$/\r/' "$ROOT/$n" > "$W/$n"; done
(cd "$STAGE" && rm -f "$DIST/IblisEngine-$VERSION-windows-x64.zip" && zip -q -r -X "$DIST/IblisEngine-$VERSION-windows-x64.zip" "IblisEngine-$VERSION-windows-x64")

L=$STAGE/IblisEngine-$VERSION-linux-x64
mkdir -p "$L"
cp "$LIN" "$L/iblis-engine"
cp -r "$ROOT/Shaders" "$ROOT/Fonts" "$L/"
chmod 755 "$L/iblis-engine"
readme > "$L/README.txt"
for n in "${NOTICES[@]}"; do cp "$ROOT/$n" "$L/$n"; done
tar -C "$STAGE" --owner=0 --group=0 -czf "$DIST/IblisEngine-$VERSION-linux-x64.tar.gz" "IblisEngine-$VERSION-linux-x64"

(cd "$DIST" && sha256sum "IblisEngine-$VERSION-windows-x64.zip" "IblisEngine-$VERSION-linux-x64.tar.gz" > "SHA256SUMS-$VERSION.txt")
echo "Iblis Engine $VERSION ($COMMIT):"
ls -l "$DIST"/*"$VERSION"*
