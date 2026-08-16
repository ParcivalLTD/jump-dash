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

# --- OpenCV ----------------------------------------------------------------
# The official Windows release is a 7-Zip self-extracting .exe, which libarchive
# (and therefore file(ARCHIVE_EXTRACT)) cannot read, so it is asked to extract
# itself. It is cached outside the build tree so wiping build/ does not cost
# another 185 MB download.
option(JUMPDASH_FETCH_OPENCV "Download a pinned prebuilt OpenCV if none is configured" ON)
set(JUMPDASH_OPENCV_CACHE "$ENV{LOCALAPPDATA}/jumpdash/opencv"
    CACHE PATH "Where the downloaded OpenCV is kept between builds")

if(WIN32 AND JUMPDASH_FETCH_OPENCV AND NOT OpenCV_DIR)
  set(_ocv_root "${JUMPDASH_OPENCV_CACHE}/opencv/build")
  if(NOT EXISTS "${_ocv_root}/OpenCVConfig.cmake")
    set(_ocv_exe "${JUMPDASH_OPENCV_CACHE}/opencv-4.13.0-windows.exe")
    if(NOT EXISTS "${_ocv_exe}")
      message(STATUS "Downloading OpenCV 4.13.0 (~185 MB, one time)...")
      file(DOWNLOAD
        "https://github.com/opencv/opencv/releases/download/4.13.0/opencv-4.13.0-windows.exe"
        "${_ocv_exe}"
        EXPECTED_HASH SHA256=f0e98c302464d6860777a7015065e11b9b271b5394e6ba92663f0cf1fc303f2c
        SHOW_PROGRESS)
    endif()
    message(STATUS "Extracting OpenCV to ${JUMPDASH_OPENCV_CACHE}...")
    execute_process(COMMAND "${_ocv_exe}" "-o${JUMPDASH_OPENCV_CACHE}" -y
                    RESULT_VARIABLE _ocv_rc)
    if(NOT _ocv_rc EQUAL 0)
      message(FATAL_ERROR "OpenCV self-extraction failed (${_ocv_rc})")
    endif()
  endif()
  set(OpenCV_DIR "${_ocv_root}" CACHE PATH "OpenCV build directory" FORCE)
endif()

# The prebuilt release ships Release and Debug binaries only; make sure
# RelWithDebInfo picks up the Release ones rather than failing to resolve.
set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release "")
set(CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL Release "")

find_package(OpenCV REQUIRED COMPONENTS core imgproc video videoio)

add_executable(jumpdash
  src/main.cpp
  src/game/app.cpp
  src/game/json.cpp
  src/game/level.cpp
  src/game/renderer.cpp
  src/game/sim.cpp
  src/input/calibration.cpp
  src/input/camera.cpp
  src/input/input_pipeline.cpp
  src/input/scene_monitor.cpp
  src/input/silhouette.cpp
  src/telemetry/telemetry.cpp
)

target_include_directories(jumpdash PRIVATE src)
target_link_libraries(jumpdash PRIVATE SDL2::SDL2 SDL2::SDL2main ${OpenCV_LIBS})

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

# Same for the OpenCV runtime (a single opencv_world DLL in the prebuilt release).
if(WIN32)
  foreach(_ocv_target IN LISTS OpenCV_LIBS)
    if(TARGET ${_ocv_target})
      add_custom_command(TARGET jumpdash POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:${_ocv_target}> $<TARGET_FILE_DIR:jumpdash>
        VERBATIM)
    endif()
  endforeach()
endif()
