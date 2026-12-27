# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.24)
project(nfs_classics_pc C CXX OBJCXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 17)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# SDL3: the folder tools/build_deps.sh --sdl3-only made (releases), or an installed one.
set(NFSPC_DEPS "" CACHE PATH "folder with lib/libSDL3.0.dylib and include/SDL3")
if(NFSPC_DEPS)
  add_library(SDL3::SDL3 SHARED IMPORTED)
  set_target_properties(SDL3::SDL3 PROPERTIES IMPORTED_LOCATION ${NFSPC_DEPS}/lib/libSDL3.0.dylib INTERFACE_INCLUDE_DIRECTORIES ${NFSPC_DEPS}/include)
else()
  find_package(SDL3 REQUIRED CONFIG)
endif()

# The kit's PC layer (Win32, Glide, the Mac host with the settings overlay): no game code.
set(PC_PREFIX "NFSPC")
include(engine/pc/pc.cmake)

# The game: NFSPC_GEN is the lifter's output (rec_*.c, rec_table.c), made from the player's own executable and never committed.
set(NFSPC_GEN "" CACHE PATH "folder with the lifter's output")
set(NFSPC_GAME "nfs1" CACHE STRING "game id")
set(NFSPC_GAME_DEFS "" CACHE STRING "the variant's definitions for the game's own files (game.json \"variants\" \"define\")")
if(NFSPC_GEN)
  file(GLOB GAME_SRC ${CMAKE_SOURCE_DIR}/games/${NFSPC_GAME}/*.c)
  pc_game(${NFSPC_GAME} ${NFSPC_GEN} ${GAME_SRC})
  if(NFSPC_GAME_DEFS)
    target_compile_definitions(${NFSPC_GAME} PRIVATE ${NFSPC_GAME_DEFS})
  endif()
endif()
