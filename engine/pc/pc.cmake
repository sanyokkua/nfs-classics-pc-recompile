# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
#
# pc.cmake: the PC runtime's part of a port's build (Win32, Glide, the Mac host with the settings overlay). include() it from the port's
# CMakeLists.txt after find_package(SDL3):
#
#   set(PC_PREFIX "MYPORT")               # the name every environment variable and settings key starts with
#   include(engine/pc/pc.cmake)            # gives the library pc_runtime
#   pc_game(<target> <lifted code folder> <the game's own C files>...)
#
# PC_BUILD_TESTS=ON adds the tests (ctest).
if(NOT PC_PREFIX)
  message(FATAL_ERROR "set PC_PREFIX before including pc.cmake")
endif()
enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 17)
set(PC_DIR ${CMAKE_CURRENT_LIST_DIR})

file(GLOB PC_WIN32 CONFIGURE_DEPENDS ${PC_DIR}/win32/*.c)
list(REMOVE_ITEM PC_WIN32 ${PC_DIR}/win32/main.c)
set(PC_HOST_MM ${PC_DIR}/glide/glide_metal.mm ${PC_DIR}/host/window.mm ${PC_DIR}/host/picture.mm ${PC_DIR}/host/rows.mm)
add_library(pc_runtime STATIC ${PC_DIR}/x86/x86_rt.c ${PC_WIN32}
  ${PC_DIR}/glide/glide.c ${PC_DIR}/glide/glide_raster.c
  ${PC_HOST_MM} ${PC_DIR}/host/input.cpp ${PC_DIR}/host/sound.cpp ${PC_DIR}/host/player.cpp)
set_source_files_properties(${PC_HOST_MM} PROPERTIES COMPILE_OPTIONS -fobjc-arc)

if(NOT OVERLAY_DIR)
  set(OVERLAY_DIR ${PROJECT_SOURCE_DIR}/overlay)
endif()
set(OVERLAY_BACKEND metal)
set(OVERLAY_SDL 3)
set(OVERLAY_TARGET pc_runtime)
set(OVERLAY_OPTIONS_SRC ${PC_DIR}/host/settings.cpp)
include(${OVERLAY_DIR}/overlay.cmake)

target_include_directories(pc_runtime PUBLIC ${PC_DIR}/x86 ${PC_DIR} ${OVERLAY_DIR})
target_compile_definitions(pc_runtime PUBLIC PC_PREFIX="${PC_PREFIX}" PRIVATE OVERLAY_PREFIX="${PC_PREFIX}")
target_link_libraries(pc_runtime PUBLIC SDL3::SDL3 "-framework Cocoa" "-framework Metal" "-framework QuartzCore")
file(GLOB PC_IMGUI ${OVERLAY_DIR}/third_party/imgui/*.cpp)
set_source_files_properties(${PC_IMGUI} PROPERTIES COMPILE_OPTIONS -w)
target_compile_options(pc_runtime PRIVATE -Wall -Wextra)

# The game: the lifter's output (rec_*.c, one folder mod_* per further module), made from the player's own executable, and the port's files.
function(pc_game target gen)
  file(GLOB sources ${gen}/rec_*.c ${gen}/mod_*/*.c)
  if(NOT sources)
    message(FATAL_ERROR "no lifted code in ${gen}")
  endif()
  file(GLOB modules LIST_DIRECTORIES true ${gen}/mod_*)
  add_library(${target}_rec STATIC ${sources})
  target_include_directories(${target}_rec PRIVATE ${PC_DIR}/x86 ${gen} ${modules})
  target_compile_options(${target}_rec PRIVATE -O1 -w)
  add_executable(${target} ${PC_DIR}/win32/main.c ${ARGN})
  target_link_libraries(${target} PRIVATE ${target}_rec pc_runtime)
endfunction()

if(PC_BUILD_TESTS)
  enable_testing()
  add_executable(pc_host_test ${PC_DIR}/tests/host_test.mm)
  target_compile_options(pc_host_test PRIVATE -fobjc-arc -Wall -Wextra)
  target_link_libraries(pc_host_test PRIVATE pc_runtime)
  add_test(NAME pc_host_test COMMAND pc_host_test)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME x87_difftest COMMAND ${Python3_EXECUTABLE} ${PC_DIR}/tests/x87_difftest.py)
endif()
