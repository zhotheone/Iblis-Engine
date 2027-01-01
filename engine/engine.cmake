# Iblis Engine's own build pieces, included by the top-level CMakeLists.txt (Iblis-64's) when this file exists.

# The platform layer itself (SDL 3 video, settings) is Iblis-64's (its CMakeLists.txt builds IblisPlatform from
# engine/platform/SdlVideo.cpp and Settings.cpp); the engine adds its mod support to it.
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/Mods.cpp ${CMAKE_SOURCE_DIR}/engine/platform/ItemFilter.cpp)
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/VideoOptions.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Looks.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Effects.cpp ${CMAKE_SOURCE_DIR}/engine/platform/HdText.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Portable.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Profiler.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Smooth.cpp)
# Controller play (docs/CONTROLLER.md): the gamepad, read through SDL 3, for engine/patches/0125-controller.patch.
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/Gamepad.cpp ${CMAKE_SOURCE_DIR}/engine/platform/TouchControls.cpp
    ${CMAKE_SOURCE_DIR}/engine/platform/TouchUi.cpp ${CMAKE_SOURCE_DIR}/engine/platform/TouchScript.cpp)
# Crossroads in the game (docs/CROSSROADS.md, C5): the server list, the status queries, the rename.
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/CrossroadsClient.cpp)
# Crossroads' game server (C8): the game's -server module (engine/patches/0104-game-server.patch).
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/GameServer.cpp)
# The game server's security fixes (docs/SECURITY.md)
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/Security.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Desync.cpp)
# The player's game files looked for before the game starts (docs/ROADMAP.md, M8; engine/patches/0441).
target_sources(IblisPlatform PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/GameFiles.cpp)
target_link_libraries(IblisPlatform PRIVATE ws2_32)
target_compile_features(IblisPlatform PRIVATE cxx_std_17)   # as tools/linux_build.sh builds these files
# The engine's own crash log (docs/ENGINE_CRASHLOG.md): a static object that installs itself, so it goes into the exe
# directly (in a library nothing would pull it in).
target_sources(Game PRIVATE ${CMAKE_SOURCE_DIR}/engine/platform/CrashLog.cpp)
set_source_files_properties(${CMAKE_SOURCE_DIR}/engine/platform/CrashLog.cpp PROPERTIES COMPILE_OPTIONS "/O2;/EHsc;/W3")

# The native mod interface (docs/MODDING.md, "Native mods"): the public header, and the test mod's library, built
# twice: as itself and as a library that answers the wrong interface (the engine must refuse it). Copy the one to
# test into tests/mods/test-native/native/test_native.dll in the game's mods folder (never into the repo).
add_library(test_native SHARED ${CMAKE_SOURCE_DIR}/tests/mods/test-native/src/test_native.c)
target_include_directories(test_native PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_library(test_native_wrong SHARED ${CMAKE_SOURCE_DIR}/tests/mods/test-native/src/test_native.c)
target_include_directories(test_native_wrong PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_definitions(test_native_wrong PRIVATE IBLIS_TEST_WRONG_INTERFACE)
add_library(test_ui SHARED ${CMAKE_SOURCE_DIR}/tests/mods/test-ui/src/test_ui.c)
target_include_directories(test_ui PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
# The generated-level test mod's library (tests/mods/test-generate; it needs the Darkening's converted files).
add_library(test_generate SHARED ${CMAKE_SOURCE_DIR}/tests/mods/test-generate/src/test_generate.c)
target_include_directories(test_generate PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)

# Crossroads, the lobby server (docs/CROSSROADS.md): its own program, crossroads.exe, beside the game.
add_subdirectory(${CMAKE_SOURCE_DIR}/engine/crossroads ${CMAKE_BINARY_DIR}/crossroads)
