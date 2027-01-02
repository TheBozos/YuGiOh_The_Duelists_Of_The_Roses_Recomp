cmake_minimum_required(VERSION 3.21)
project(YuGiOh_The_Duelists_Of_The_Roses_Recomp LANGUAGES CXX)

# Yu-Gi-Oh! The Duelists of the Roses (NTSC-U, SLUS-20515) on BozoEngine: the game's EE code recompiled by bozo-recomp, every library and kernel
# call answered natively by the engine's runtime. No PS2 hardware model.
# The ELF comes from the player's own disc (scripts/extract_iso.sh puts it in game/).
#
# Laid out as Call_Of_Duty_World_At_War_Recomp's (a stripped executable: recomp/dotr_symbols.txt names its libraries),
# with Jade Cocoon 2's scheme for the code overlays (CodeWarrior modules, each compiled as an image of its own).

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
option(DOTR_GUI_SUBSYSTEM "duelists.exe without a console window (the release's build, tools/dotr_build.py)" OFF)
set(BOZO_APP ${DOTR_WINDOW} CACHE BOOL "" FORCE)
set(BOZO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
# The movies' decoder (libmpeg's, FFmpeg's MPEG-2 video): a minimal static FFmpeg in DOTR_FFMPEG_ROOT when there is one
# (the build kit's, or scripts/build_ffmpeg.sh's in build/ffmpeg), handed to BozoEngine as BOZO_FFMPEG_ROOT. Without
# it the system's FFmpeg through pkg-config (MSYS2's: its DLLs beside the game).
set(DOTR_FFMPEG_ROOT "${CMAKE_SOURCE_DIR}/build/ffmpeg" CACHE PATH "Minimal static FFmpeg (the build kit's, scripts/build_ffmpeg.sh)")
if(DOTR_FFMPEG_ROOT AND EXISTS "${DOTR_FFMPEG_ROOT}/lib/libavcodec.a")
  set(BOZO_FFMPEG_ROOT "${DOTR_FFMPEG_ROOT}" CACHE PATH "FFmpeg folder (include/, lib/) for libmpeg's decoder" FORCE)
  message(STATUS "Duelists of the Roses: the movies' FFmpeg from ${DOTR_FFMPEG_ROOT} (static, MPEG-2 only)")
else()
  set(BOZO_FFMPEG_ROOT "" CACHE PATH "FFmpeg folder (include/, lib/) for libmpeg's decoder" FORCE)
endif()
add_subdirectory("${BOZO_ENGINE_DIR}" BozoEngine)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(DOTR_ISO "${CMAKE_SOURCE_DIR}/Yu-Gi-Oh! The Duelists of the Roses (USA).iso" CACHE FILEPATH "User-owned NTSC-U disc image")

set(dotr_elf ${DOTR_GAME_DIR}/SLUS_205.15)
set(dotr_symbols ${CMAKE_SOURCE_DIR}/recomp/dotr_symbols.txt)
# dotr_prep: the lists made before translation; dotr_gen: bozo-recomp's output only (it removes any other dotr_* file).
set(dotr_prep ${CMAKE_BINARY_DIR}/dotr_prep)
set(dotr_gen ${CMAKE_BINARY_DIR}/dotr_gen)
file(MAKE_DIRECTORY ${dotr_prep} ${dotr_gen})
if(NOT EXISTS ${dotr_elf})
  message(FATAL_ERROR "${dotr_elf} not found: run scripts/extract_iso.sh <iso> first")
endif()
file(GLOB dotr_port_sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/runtime/dotr_*.cpp)

# The image bozo-recomp translates and the runner loads (tools/dotr_prepare.py: the SHA-1 checked, the main program only,
# its code, VU microcode and data told apart).
set(dotr_image ${dotr_prep}/dotr.elf)
add_custom_command(OUTPUT ${dotr_image}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/dotr_prepare.py ${dotr_elf} ${dotr_image}
  DEPENDS ${dotr_elf} ${CMAKE_SOURCE_DIR}/tools/dotr_prepare.py
  COMMENT "Preparing SLUS_205.15")

# The externals: library and kernel functions named by the symbol map become stubs the runtime answers; every address
# the port registers (tools/dotr_overrides_list.py scans runtime/) becomes an override or a native site. The names the
# game's own code keeps (recomp/dotr_guest_names.txt) are left out of the map it reads.
set(dotr_externals ${dotr_prep}/dotr_externals.txt)
set(dotr_guest_names ${CMAKE_SOURCE_DIR}/recomp/dotr_guest_names.txt)
set(dotr_symbols_native ${dotr_prep}/dotr_symbols_native.txt)
add_custom_command(OUTPUT ${dotr_externals}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/dotr_overrides_list.py ${CMAKE_SOURCE_DIR}/runtime ${dotr_prep}/dotr_overrides.txt
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/dotr_symbols_native.py ${dotr_symbols} ${dotr_guest_names} ${dotr_symbols_native}
  COMMAND bozo-externals ${dotr_image} ${dotr_externals}.new --symbols ${dotr_symbols_native} --overrides ${dotr_prep}/dotr_overrides.txt
  # (only when it changed: a port source edited without a new override leaves the game's code as it was built)
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${dotr_externals}.new ${dotr_externals}
  DEPENDS bozo-externals ${dotr_image} ${dotr_symbols} ${dotr_guest_names} ${CMAKE_SOURCE_DIR}/tools/dotr_symbols_native.py
          ${CMAKE_SOURCE_DIR}/tools/dotr_overrides_list.py ${dotr_port_sources}
  COMMENT "Listing the externals of SLUS_205.15")

set(dotr_chunks 32)
set(dotr_sources ${dotr_gen}/dotr_functions.h ${dotr_gen}/dotr_table.cpp)
math(EXPR dotr_last "${dotr_chunks} - 1")
foreach(i RANGE ${dotr_last})
  if(i LESS 10)
    list(APPEND dotr_sources ${dotr_gen}/dotr_00${i}.cpp)
  else()
    list(APPEND dotr_sources ${dotr_gen}/dotr_0${i}.cpp)
  endif()
endforeach()
add_custom_command(OUTPUT ${dotr_sources}
  COMMAND bozo-recomp ${dotr_image} ${dotr_gen} --prefix dotr --files ${dotr_chunks} --no-comments
          --externals ${dotr_externals} --symbols ${dotr_symbols} --report ${dotr_prep}/dotr_report.txt
  DEPENDS bozo-recomp ${dotr_image} ${dotr_externals} ${dotr_symbols}
  COMMENT "Recompiling SLUS_205.15")

# The VU1 microcode of .vutext as C++ (tools/dotr_vu1_gen.py; runtime/dotr_vu1.cpp runs it). Not bozo-recomp's output,
# so it lives in dotr_prep.
set(dotr_vu1_cpp ${dotr_prep}/dotr_vu1_programs.cpp)
add_custom_command(OUTPUT ${dotr_vu1_cpp}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/dotr_vu1_gen.py ${dotr_image} ${dotr_vu1_cpp}
  DEPENDS ${dotr_image} ${CMAKE_SOURCE_DIR}/tools/dotr_vu1_gen.py ${CMAKE_SOURCE_DIR}/tools/dotr_vu0_pairs.py
  COMMENT "Translating the VU1 microcode")
list(APPEND dotr_sources ${dotr_vu1_cpp})
# (hot: the generated game code's -O1 is not enough for it)
set_source_files_properties(${dotr_vu1_cpp} PROPERTIES COMPILE_OPTIONS "-O2;-msse4.1")
add_custom_target(dotr_generate DEPENDS ${dotr_sources})

add_library(dotr_game STATIC ${dotr_sources})
target_link_libraries(dotr_game PUBLIC bozo_runtime_headers)
target_include_directories(dotr_game PUBLIC ${dotr_gen} PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_compile_options(dotr_game PRIVATE -O1 -w -ffp-contract=off)

# The code overlays (762 CodeWarrior modules in DATA/*MODULE.MRG, all loaded at 0x1e00000), each compiled as an image of
# its own, in batches; dotr_overlays.cpp registers them by their 64-byte header (tools/dotr_overlays.py).
set(dotr_overlay_gen ${CMAKE_BINARY_DIR}/dotr_overlays)
# (the compiler takes 3.5 GB for a sixteenth of them: small batches, or a PC of many cores runs out of memory)
set(dotr_overlay_batches 96)
set(dotr_overlay_sources ${dotr_overlay_gen}/dotr_overlays.cpp)
math(EXPR dotr_overlay_last "${dotr_overlay_batches} - 1")
foreach(i RANGE ${dotr_overlay_last})
  if(i LESS 10)
    list(APPEND dotr_overlay_sources ${dotr_overlay_gen}/dotr_overlays_0${i}.cpp)
  else()
    list(APPEND dotr_overlay_sources ${dotr_overlay_gen}/dotr_overlays_${i}.cpp)
  endif()
endforeach()
add_custom_command(OUTPUT ${dotr_overlay_sources}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/dotr_overlays.py ${DOTR_GAME_DIR} ${dotr_overlay_gen}
          $<TARGET_FILE:bozo-recomp> ${dotr_externals} ${dotr_overlay_batches}
  DEPENDS bozo-recomp ${dotr_externals} ${CMAKE_SOURCE_DIR}/tools/dotr_overlays.py
          ${DOTR_GAME_DIR}/DATA/CMODULE.MRG ${DOTR_GAME_DIR}/DATA/BMODULE.MRG ${DOTR_GAME_DIR}/DATA/MMODULE.MRG
  COMMENT "Compiling the code overlays (bozo-recomp, one image per module)")
add_library(dotr_overlays STATIC ${dotr_overlay_sources})
target_link_libraries(dotr_overlays PUBLIC bozo_runtime_headers)
target_include_directories(dotr_overlays PRIVATE ${dotr_overlay_gen}/gen ${CMAKE_SOURCE_DIR}/runtime)
target_compile_options(dotr_overlays PRIVATE -O1 -w -ffp-contract=off)

# The IOP sound modules (LIBSD.IRX, Konami's KCEJEAST.IRX, SDRDRV.IRX), statically compiled from the player's disc by BozoEngine's
# offline IRX tools (tools/dotr_bozo_audio.py; runtime/dotr_audio.cpp runs them). Derived from the disc: build tree only.
set(dotr_audio_gen ${CMAKE_BINARY_DIR}/dotr_audio_gen)
set(dotr_audio_code ${dotr_audio_gen}/libsd_iop.cpp ${dotr_audio_gen}/kcejeast_iop.cpp
    ${dotr_audio_gen}/sdrdrv_iop.cpp)
add_custom_command(OUTPUT ${dotr_audio_gen}/dotr_audio_modules.h ${dotr_audio_code}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/dotr_bozo_audio.py ${DOTR_GAME_DIR} ${dotr_audio_gen} ${BOZO_ENGINE_DIR}
  DEPENDS ${DOTR_GAME_DIR}/IOP/LIBSD.IRX ${DOTR_GAME_DIR}/IOP/KCEJEAST.IRX ${DOTR_GAME_DIR}/IOP/SDRDRV.IRX ${CMAKE_SOURCE_DIR}/tools/dotr_bozo_audio.py
  COMMENT "Compiling the IOP sound modules"
  VERBATIM)
add_custom_target(dotr_native_audio DEPENDS ${dotr_audio_gen}/dotr_audio_modules.h)
add_library(dotr_audio_code OBJECT ${dotr_audio_code})
target_link_libraries(dotr_audio_code PRIVATE bozo_runtime_headers)
target_compile_options(dotr_audio_code PRIVATE -O1 -w)

set(dotr_runtime_sources ${dotr_port_sources} $<TARGET_OBJECTS:dotr_audio_code>)
list(FILTER dotr_runtime_sources EXCLUDE REGEX "dotr_main\\.cpp$")
set(dotr_defs DOTR_DEFAULT_ELF="${dotr_image}" DOTR_DEFAULT_ISO="${DOTR_ISO}" DOTR_SYMBOL_MAP="${dotr_symbols}")

add_executable(dotr-headless runtime/dotr_main.cpp ${dotr_runtime_sources})
target_link_libraries(dotr-headless PRIVATE dotr_game dotr_overlays bozo_host)
target_include_directories(dotr-headless PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${dotr_audio_gen})
add_dependencies(dotr-headless dotr_native_audio)
target_compile_definitions(dotr-headless PRIVATE ${dotr_defs})
if(MINGW)
  target_link_options(dotr-headless PRIVATE -static)
endif()

# The game in a window (SDL3, OpenGL 3.3): the same port, the PC's pads and sound.
if(DOTR_WINDOW)
  add_executable(duelists runtime/dotr_main.cpp ${dotr_runtime_sources})
  target_link_libraries(duelists PRIVATE dotr_game dotr_overlays bozo_host bozo_app)
  target_include_directories(duelists PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${dotr_audio_gen})
  add_dependencies(duelists dotr_native_audio)
  target_compile_definitions(duelists PRIVATE DOTR_WITH_WINDOW ${dotr_defs})
  if(DOTR_GUI_SUBSYSTEM)
    # The release's build (tools/dotr_build.py): no console window (the launcher starts it).
    set_target_properties(duelists PROPERTIES WIN32_EXECUTABLE TRUE)
  endif()
  if(WIN32)
    enable_language(RC)
    set_source_files_properties(runtime/app/duelists.rc PROPERTIES OBJECT_DEPENDS
      "${CMAKE_SOURCE_DIR}/runtime/app/duelists.ico;${CMAKE_SOURCE_DIR}/runtime/app/duelists.manifest")
    target_sources(duelists PRIVATE runtime/app/duelists.rc)
  endif()
  if(MINGW)
    target_link_options(duelists PRIVATE -static)
    get_filename_component(dotr_toolchain_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    add_custom_command(TARGET duelists POST_BUILD
      COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:duelists> -DSEARCH=${dotr_toolchain_bin}
              -P ${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake)
  endif()
endif()
