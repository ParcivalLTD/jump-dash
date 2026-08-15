cmake_minimum_required(VERSION 3.24)
project(jumpdash LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# We measure latency, so the default build must be optimised. RelWithDebInfo keeps
# symbols for profiling without costing throughput.
option(JUMPDASH_FETCH_SDL2 "Download a pinned prebuilt SDL2 instead of using a system one" ON)

if(JUMPDASH_FETCH_SDL2 AND MSVC)
  include(FetchContent)
  FetchContent_Declare(sdl2_prebuilt
    URL      https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-VC.zip
    URL_HASH SHA256=af347939395a58b365846aaea27391e69f9ec9d4dd650d6ac40802159b418a6e
  )
  FetchContent_MakeAvailable(sdl2_prebuilt)
  list(APPEND CMAKE_PREFIX_PATH "${sdl2_prebuilt_SOURCE_DIR}/cmake")
endif()

find_package(SDL2 REQUIRED)

add_executable(jumpdash
  src/main.cpp
  src/game/app.cpp
  src/game/json.cpp
  src/game/level.cpp
  src/game/renderer.cpp
  src/game/sim.cpp
  src/telemetry/telemetry.cpp
)

target_include_directories(jumpdash PRIVATE src)
target_link_libraries(jumpdash PRIVATE SDL2::SDL2 SDL2::SDL2main)

if(MSVC)
  target_compile_options(jumpdash PRIVATE /W4 /permissive-)
  # Console subsystem: the game prints its own latency distribution on exit.
  set_target_properties(jumpdash PROPERTIES LINK_FLAGS "/SUBSYSTEM:CONSOLE")
else()
  target_compile_options(jumpdash PRIVATE -Wall -Wextra)
endif()

# SDL2 is a DLL on Windows; put it beside the executable so the game is runnable
# straight out of the build directory.
if(WIN32 AND TARGET SDL2::SDL2)
  add_custom_command(TARGET jumpdash POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:jumpdash>
    VERBATIM)
endif()
