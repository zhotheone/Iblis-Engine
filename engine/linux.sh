# Iblis Engine's own pieces of the Linux build (docs/LINUX.md), read by tools/linux_build.sh (Iblis-64's) when this
# file exists, as engine/engine.cmake is by the Windows build: the engine's platform files, and its tools (the game
# server's packet fuzzer, docs/SECURITY.md).
PLATFORM+=("$ROOT/engine/platform/Mods.cpp" "$ROOT/engine/platform/ItemFilter.cpp" "$ROOT/engine/platform/CrossroadsClient.cpp" "$ROOT/engine/platform/GameServer.cpp" "$ROOT/engine/platform/Security.cpp" "$ROOT/engine/platform/Desync.cpp" "$ROOT/engine/platform/Gamepad.cpp" "$ROOT/engine/platform/TouchControls.cpp" "$ROOT/engine/platform/TouchScript.cpp" "$ROOT/engine/platform/TouchUi.cpp" "$ROOT/engine/platform/GameFiles.cpp" "$ROOT/engine/platform/VideoOptions.cpp" "$ROOT/engine/platform/Looks.cpp" "$ROOT/engine/platform/Effects.cpp" "$ROOT/engine/platform/HdText.cpp" "$ROOT/engine/platform/Portable.cpp" "$ROOT/engine/platform/Profiler.cpp")
TOOLS+=("fuzz_server=tools/fuzz/server_fuzz.cpp")
