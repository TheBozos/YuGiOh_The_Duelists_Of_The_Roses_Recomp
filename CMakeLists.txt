cmake_minimum_required(VERSION 3.21)
project(YuGiOh_The_Duelists_Of_The_Roses_Recomp LANGUAGES CXX)

# Yu-Gi-Oh! The Duelists of the Roses (NTSC-U, SLUS-20515) on BozoEngine: the game's EE code recompiled by bozo-recomp, every library and kernel
# call answered natively by the engine's runtime. No PS2 hardware model.
# The ELF comes from the player's own disc (scripts/extract_iso.sh puts it in game/).
#
# A SKELETON: it imports the engine and checks the ELF. The rest (the prepared image, the externals list, bozo-recomp's
# translation, the port's runtime and the executables dotr-headless and duelists) is this port's own work: copy
# it from a finished port (Onimusha_Recomp, Shinobido_WOTN_Recomp or Amplitude_Recomp) and rename.

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(DOTR_GAME_DIR "${CMAKE_SOURCE_DIR}/game" CACHE PATH "User-owned extracted disc files")
# The engine: the BozoEngine release cmake/bozo_engine.json pins, fetched into BozoEngine/ (SHA-256 checked; a release zip
# ships it, so a player's build is offline). -DBOZO_ENGINE_DIR=<tree> builds on another engine tree instead.
set(BOZO_ENGINE_DIR "" CACHE PATH "Another BozoEngine tree (default: the pinned release in BozoEngine/)")
if(NOT BOZO_ENGINE_DIR)
  include("${CMAKE_SOURCE_DIR}/cmake/bozo_engine_fetch.cmake")
  set(BOZO_ENGINE_DIR "${CMAKE_SOURCE_DIR}/BozoEngine" CACHE PATH "" FORCE)
endif()
option(DOTR_WINDOW "Build the SDL3 native game window (duelists) next to dotr-headless" ON)
set(BOZO_APP ${DOTR_WINDOW} CACHE BOOL "" FORCE)
set(BOZO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
add_subdirectory("${BOZO_ENGINE_DIR}" BozoEngine)

set(dotr_elf ${DOTR_GAME_DIR}/SLUS_205.15)
if(NOT EXISTS ${dotr_elf})
  message(FATAL_ERROR "${dotr_elf} not found: run scripts/extract_iso.sh <iso> first")
endif()
