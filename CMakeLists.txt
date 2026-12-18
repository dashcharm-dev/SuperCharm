cmake_minimum_required(VERSION 3.20)

project(SuperCharm VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()

function(supercharm_enable_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

option(SUPERCHARM_BUILD_TESTS "Build SuperCharm tests" ON)

set(SUPERCHARM_ASSET_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/assets/manifest.json"
    CACHE FILEPATH "Asset manifest path")
set(SUPERCHARM_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/cache"
    CACHE PATH "Local asset cache directory")
set(SUPERCHARM_AI_STUDIO_REPO ""
    CACHE STRING "AI Studio dataset git repository URL; empty disables fetching")

include(cmake/EnsureAssets.cmake)

set(SUPERCHARM_INSIGHT7_DIR "" CACHE PATH "Path to the Insight7 source checkout")
if(NOT SUPERCHARM_INSIGHT7_DIR AND DEFINED ENV{INSIGHT7_ROOT})
  set(SUPERCHARM_INSIGHT7_DIR "$ENV{INSIGHT7_ROOT}")
elseif(NOT SUPERCHARM_INSIGHT7_DIR
       AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Insight7/CMakeLists.txt")
  set(SUPERCHARM_INSIGHT7_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Insight7")
endif()
if(NOT EXISTS "${SUPERCHARM_INSIGHT7_DIR}/CMakeLists.txt")
  message(FATAL_ERROR
    "Insight7 is a required dependency. Set SUPERCHARM_INSIGHT7_DIR to an Insight7 checkout.")
endif()

set(INSIGHT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(INSIGHT_BUILD_BINDINGS OFF CACHE BOOL "" FORCE)
set(INSIGHT_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(INSIGHT_USE_MATPLOT OFF CACHE BOOL "" FORCE)
add_subdirectory("${SUPERCHARM_INSIGHT7_DIR}" "${CMAKE_BINARY_DIR}/insight7" EXCLUDE_FROM_ALL)

add_library(supercharm_core STATIC
  src/core/version.cpp
  src/engine/assets.cpp
  src/engine/buildplan.cpp
  src/engine/compact_timbre_model.cpp
  src/engine/device_selection.cpp
  src/engine/envelope.cpp
  src/engine/expand.cpp
  src/engine/foundation.cpp
  src/engine/inflate.cpp
  src/engine/laneenv.cpp
  src/engine/lanes.cpp
  src/engine/pitch.cpp
  src/engine/planning.cpp
  src/engine/primitives.cpp
  src/engine/raster.cpp
  src/engine/render.cpp
  src/engine/renderdeps.cpp
  src/engine/scoreplan.cpp
  src/engine/sf2player.cpp
  src/engine/spectral_parameters.cpp
  src/engine/stagelayout.cpp
  src/engine/synthesis.cpp
  src/engine/synthesis_json.cpp
  src/engine/voicedchain.cpp
  src/io/wav.cpp
  src/net/http_client.cpp
  src/net/http_server.cpp)
target_include_directories(supercharm_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(supercharm_core PUBLIC insight_core)
if(WIN32)
  target_link_libraries(supercharm_core PUBLIC ws2_32)
endif()
supercharm_enable_warnings(supercharm_core)

add_executable(SuperCharm src/cli/main.cpp)
target_link_libraries(SuperCharm PRIVATE supercharm_core)
supercharm_enable_warnings(SuperCharm)

if(SUPERCHARM_BUILD_TESTS)
  enable_testing()
  add_executable(compact_timbre_model_test tests/compact_timbre_model_test.cpp)
  target_link_libraries(compact_timbre_model_test PRIVATE supercharm_core)
  supercharm_enable_warnings(compact_timbre_model_test)
  add_test(NAME compact_timbre_model_test COMMAND compact_timbre_model_test)
  add_executable(synthesis_smoke_test tests/synthesis_smoke_test.cpp)
  target_link_libraries(synthesis_smoke_test PRIVATE supercharm_core)
  supercharm_enable_warnings(synthesis_smoke_test)
endif()
