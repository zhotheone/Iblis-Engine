# Iblis 64: Diablo II 1.14d from Iblis Codex's source, built as a 64-bit program.
#
# The game: x64/tree, which is Source/ with x64/patches applied by tools/x64_apply.py.
#   python3 tools/x64_apply.py
#   cmake -G "Visual Studio 17 2022" -A x64 -S . -B build
#   cmake --build build --config Release
#   State of the link: docs/X64_LINK.md.
#
# The 32-bit 1:1 port (x86/build.cmake): Source/ unpatched, linked in 1.14d's layout, with the replay oracle
# (tools/oracle), which runs the replay cases on the player's stock 1.14d Game.exe (docs/X64_REPLAY.md).
#   cmake -G "Visual Studio 17 2022" -A Win32 -S . -B build32
#   cmake --build build32 --config Release                          (the port)
#   cmake --build build32 --config Release --target replay_oracle   (the oracle alone)
#   State of the port: docs/PORT_LINK.md.
#
# Each needs Visual Studio 2022 (v143) for its target, and nothing else: no game files, no Iblis Codex.
cmake_minimum_required(VERSION 3.21)
project(Iblis64 C CXX)

if(NOT MSVC)
  message(FATAL_ERROR "Iblis 64 builds with MSVC (Visual Studio 2022): -A x64, or -A Win32 for the 32-bit port.")
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  include(x86/build.cmake)
  return()
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Iblis 64 builds for x64 (-A x64) or 32-bit x86 (-A Win32).")
endif()

set(IBLIS_TREE "${CMAKE_SOURCE_DIR}/x64/tree")
if(NOT EXISTS "${IBLIS_TREE}/Source/Main/Main.cpp")
  message(FATAL_ERROR "x64/tree is missing: run python3 tools/x64_apply.py first.")
endif()

# The static runtime, as the original links it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# Each game source file carries its original optimiser options (cmake/Sources.cmake); CMake's per-configuration
# defaults would override them.
foreach(_lang C CXX)
  foreach(_cfg RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_${_lang}_FLAGS_${_cfg} "")
  endforeach()
endforeach()

# What the game's 2005 code needs from a current compiler (as Iblis-Engine's build, less /arch:IA32: x64 has SSE2
# floating point only).
set(IBLIS_MSVC2005_COMPAT /permissive /Zc:threadSafeInit- /Zc:sizedDealloc- /Zc:wchar_t /Zc:forScope)

# The 64-bit widths of the patch layer's macros (docs/X64_PATCHES.md). Layout checks on structures that only live in
# memory are off; every other check (packets, saves, files) is on.
set(IBLIS_X64_DEFINITIONS
  "D2_SIZE_T=unsigned __int64" D2_INTPTR=__int64 "D2_UINTPTR=unsigned __int64" D2_LONGPTR=__int64
  "D2_ULONGPTR=unsigned __int64" D2_MEM_LAYOUT_CHECK_FAIL=1)

set(IBLIS_COMMON_OPTIONS ${IBLIS_MSVC2005_COMPAT} /Gw /Z7 /W1 /bigobj "/FI${IBLIS_TREE}/Source/Runtime/runtime2005.h")
set(IBLIS_COMMON_DEFINITIONS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE ${IBLIS_X64_DEFINITIONS})

include(cmake/Sources.cmake)

find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
  message(WARNING "Python 3 not found: the link lists (x64/link) aren't applied, and the link fails")
endif()

# Engine-only code in the original module folders (from Iblis-Engine): Storm's PKWARE routines.
set(IBLIS_PKLIB_SOURCES
  ${IBLIS_TREE}/Source/Storm/pklib/explode.cpp
  ${IBLIS_TREE}/Source/Storm/pklib/implode.cpp
  ${IBLIS_TREE}/Source/Storm/pklib/tables.cpp
  ${IBLIS_TREE}/Source/Storm/pklib/codex_names.cpp)
list(APPEND IBLIS_Storm_SOURCES ${IBLIS_PKLIB_SOURCES})
set_source_files_properties(${IBLIS_PKLIB_SOURCES} PROPERTIES COMPILE_OPTIONS "/O2;/GS-")

# One static library per original module folder, and the program from Source/Main. Bare-name headers resolve in
# the file's own module folder first, then in Source/Include.
foreach(_module IN LISTS IBLIS_MODULES)
  if(_module STREQUAL "Main")
    continue()
  endif()
  add_library(${_module} STATIC ${IBLIS_${_module}_SOURCES})
  target_compile_options(${_module} PRIVATE ${IBLIS_COMMON_OPTIONS})
  target_compile_definitions(${_module} PRIVATE ${IBLIS_COMMON_DEFINITIONS})
  target_include_directories(${_module} PRIVATE ${IBLIS_TREE}/Source/${_module} ${IBLIS_TREE}/Source/Include ${IBLIS_TREE})
  list(APPEND IBLIS_LIBRARIES ${_module})
  # The link lists (x64/link, docs/X64_LINK.md) applied to the objects before the library is archived:
  # tools/comdat_any.py folds identical copies, drops and localises others, exports statics, retargets and lays out
  # data (it also reads x64/link/link_retarget.txt, link_layout.txt and link_bss.txt next to the list).
  if(Python3_Interpreter_FOUND)
    add_custom_command(TARGET ${_module} PRE_LINK
      COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/comdat_any.py ${CMAKE_SOURCE_DIR}/x64/link/comdat_any.txt
              ${CMAKE_CURRENT_BINARY_DIR}/${_module}.dir
      VERBATIM)
  endif()
endforeach()

# The C runtime functions whose results differ from the 2005 libcmt 1.14d carries (Iblis-Engine's docs/RUNTIME.md).
set(IBLIS_RUNTIME2005_SOURCES ${IBLIS_TREE}/Source/Runtime/runtime2005.cpp ${IBLIS_TREE}/Source/Runtime/runtime2005_c.c)
set_source_files_properties(${IBLIS_RUNTIME2005_SOURCES} PROPERTIES COMPILE_OPTIONS "/O2;/GS-")

# The movie player behind 1.14d's binkw32, smackw32 and ijl11 imports, which have no x64 DLLs (docs/X64_VIDEO.md).
# Modern code with its own options: the game's 2005 options and the link lists don't apply to it.
add_library(IblisVideo STATIC ${CMAKE_SOURCE_DIR}/x64/video/BinkDecoder.cpp ${CMAKE_SOURCE_DIR}/x64/video/SmackerDecoder.cpp ${CMAKE_SOURCE_DIR}/x64/video/BinkApi.cpp
  ${CMAKE_SOURCE_DIR}/x64/video/JpegApi.cpp)
target_compile_options(IblisVideo PRIVATE /O2 /EHsc /W3)
target_compile_definitions(IblisVideo PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(IblisVideo PUBLIC winmm windowscodecs ole32 oleaut32)

# Source/Main/link_aliases.cpp is Iblis-Engine's (x86 symbol names); the x64 link uses x64/link/link_aliases.cpp,
# written by tools/link_aliases.py for the x64 names.
add_executable(Game WIN32 ${IBLIS_Main_SOURCES} ${CMAKE_SOURCE_DIR}/x64/link/link_aliases.cpp ${CMAKE_SOURCE_DIR}/x64/link/shims.cpp
  ${IBLIS_TREE}/Source/Main/res/Game.rc ${IBLIS_RUNTIME2005_SOURCES})
target_compile_options(Game PRIVATE ${IBLIS_COMMON_OPTIONS})
target_compile_definitions(Game PRIVATE ${IBLIS_COMMON_DEFINITIONS})
target_include_directories(Game PRIVATE ${IBLIS_TREE}/Source/Main ${IBLIS_TREE}/Source/Include ${IBLIS_TREE})
target_link_libraries(Game PRIVATE ${IBLIS_LIBRARIES})
# Every object of every module goes into the program, as in the original link.
foreach(_lib IN LISTS IBLIS_LIBRARIES)
  target_link_options(Game PRIVATE "/WHOLEARCHIVE:${_lib}.lib")
endforeach()
if(Python3_Interpreter_FOUND)
  add_custom_command(TARGET Game PRE_LINK
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/comdat_any.py ${CMAKE_SOURCE_DIR}/x64/link/comdat_any.txt
            ${CMAKE_CURRENT_BINARY_DIR}/Game.dir
    VERBATIM)
endif()

# /OPT:NOREF,NOICF: every global stays, and none folds into another, as Iblis-Engine links.
target_link_options(Game PRIVATE /MANIFEST:NO /OPT:NOREF /OPT:NOICF /MAP)
target_link_libraries(Game PRIVATE IblisVideo)
target_link_libraries(Game PRIVATE kernel32 user32 gdi32 advapi32 shell32 ole32 oleaut32 comctl32 comdlg32
  winmm wsock32 ws2_32 wintrust version imm32 ddraw dsound dxguid psapi crypt32 legacy_stdio_definitions)

# The x64 replay runner (docs/X64_REPLAY.md): Iblis-Engine's replay cases run against the x64 game, linked as Game
# links, with a console main in place of the game's start. Its outputs are compared with stock 1.14d's (the
# 32-bit oracle's) by tools/replay/compare.py.
option(IBLIS_REPLAY "Build the x64 replay runner (docs/X64_REPLAY.md)" ON)
if(IBLIS_REPLAY)
  add_executable(replay_engine ${CMAKE_SOURCE_DIR}/tools/replay/engine.cpp ${CMAKE_SOURCE_DIR}/tools/replay/engine_crash.cpp
    ${CMAKE_SOURCE_DIR}/tools/replay/cases.cpp
    ${IBLIS_Main_SOURCES} ${CMAKE_SOURCE_DIR}/x64/link/link_aliases.cpp ${CMAKE_SOURCE_DIR}/x64/link/shims.cpp
    ${IBLIS_RUNTIME2005_SOURCES})
  target_compile_options(replay_engine PRIVATE ${IBLIS_COMMON_OPTIONS})
  target_compile_definitions(replay_engine PRIVATE ${IBLIS_COMMON_DEFINITIONS})
  target_include_directories(replay_engine PRIVATE ${IBLIS_TREE}/Source/Main ${IBLIS_TREE}/Source/Include ${IBLIS_TREE})
  target_link_libraries(replay_engine PRIVATE ${IBLIS_LIBRARIES})
  foreach(_lib IN LISTS IBLIS_LIBRARIES)
    target_link_options(replay_engine PRIVATE "/WHOLEARCHIVE:${_lib}.lib")
  endforeach()
  if(Python3_Interpreter_FOUND)
    add_custom_command(TARGET replay_engine PRE_LINK
      COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/comdat_any.py ${CMAKE_SOURCE_DIR}/x64/link/comdat_any.txt
              ${CMAKE_CURRENT_BINARY_DIR}/replay_engine.dir
      VERBATIM)
  endif()
  target_link_options(replay_engine PRIVATE /SUBSYSTEM:CONSOLE /MANIFEST:NO /OPT:NOREF /OPT:NOICF /MAP)
  target_link_libraries(replay_engine PRIVATE IblisVideo kernel32 user32 gdi32 advapi32 shell32 ole32 oleaut32 comctl32
    comdlg32 winmm wsock32 ws2_32 wintrust version imm32 ddraw dsound dxguid psapi crypt32 legacy_stdio_definitions)
endif()

# The platform layer (docs/ENGINE_SDL.md, docs/ENGINE_SETTINGS.md): SDL 3 presentation for -sdl (fullscreen, -hud's
# scaled HUD, -hudlayer) and IblisEngine.ini's start-up flags. Modern code with its own options: the game's 2005
# options and the link lists don't apply to it. The game source reaches it through Source/Include/IblisPlatform.h
# (x64/patches/0054-native-resolution.patch). SDL 3 (zlib licence) is built from source as a static library;
# IBLIS_SDL3_SOURCE_DIR uses a local checkout instead of fetching the pinned release.
include(FetchContent)
set(IBLIS_SDL3_SOURCE_DIR "" CACHE PATH "A local SDL 3 source tree (empty: fetch the pinned release)")
if(IBLIS_SDL3_SOURCE_DIR)
  set(FETCHCONTENT_SOURCE_DIR_SDL3 ${IBLIS_SDL3_SOURCE_DIR})
endif()
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.22 GIT_SHALLOW TRUE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(SDL3)

add_library(IblisPlatform STATIC ${CMAKE_SOURCE_DIR}/engine/platform/SdlVideo.cpp ${CMAKE_SOURCE_DIR}/engine/platform/Settings.cpp)
target_compile_options(IblisPlatform PRIVATE /O2 /EHsc /W3)
target_link_libraries(IblisPlatform PUBLIC SDL3::SDL3-static)
target_link_libraries(Game PRIVATE IblisPlatform)
if(TARGET replay_engine)
  target_link_libraries(replay_engine PRIVATE IblisPlatform)
endif()

# A project built on this repo (Iblis Engine) adds its own build pieces (its platform layer, its libraries) here.
include(${CMAKE_SOURCE_DIR}/engine/engine.cmake OPTIONAL)
