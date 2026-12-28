cmake_minimum_required(VERSION 3.20)

project(
  SuperCharm
  VERSION 0.1.0
  LANGUAGES CXX)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
foreach(_supercharm_config Debug Release RelWithDebInfo MinSizeRel)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_supercharm_config}
      "${CMAKE_BINARY_DIR}/bin")
endforeach()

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
option(SUPERCHARM_ENABLE_CUDA
       "Enable the Insight7 CUDA backend when a CUDA toolkit is available" ON)
option(SUPERCHARM_ENABLE_IXUCA
       "Enable the Insight7 IXUCA backend (Iluvatar CoreX GPU)" OFF)
option(SUPERCHARM_ENABLE_TLS
       "Build built-in HTTPS/TLS support (requires OpenSSL)" ON)

if(SUPERCHARM_ENABLE_TLS)
  find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS SSL Crypto)
  message(STATUS "Built-in TLS enabled with OpenSSL ${OPENSSL_VERSION}")
else()
  message(STATUS "Built-in TLS disabled (SUPERCHARM_ENABLE_TLS=OFF)")
endif()

set(SUPERCHARM_INSIGHT7_DIR
    ""
    CACHE PATH "Path to the Insight7 source checkout")
if(NOT SUPERCHARM_INSIGHT7_DIR AND DEFINED ENV{INSIGHT7_ROOT})
  set(SUPERCHARM_INSIGHT7_DIR "$ENV{INSIGHT7_ROOT}")
elseif(NOT SUPERCHARM_INSIGHT7_DIR
       AND EXISTS
           "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Insight7/CMakeLists.txt")
  set(SUPERCHARM_INSIGHT7_DIR
      "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Insight7")
endif()
if(NOT EXISTS "${SUPERCHARM_INSIGHT7_DIR}/CMakeLists.txt")
  message(
    FATAL_ERROR
      "Insight7 is a required dependency. Set SUPERCHARM_INSIGHT7_DIR to an Insight7 checkout."
  )
endif()

set(INSIGHT_BUILD_TESTS
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_BUILD_BINDINGS
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_BUILD_DEMOS
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_USE_MATPLOT
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_USE_OPENBLAS
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_USE_FFTW3
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_USE_SNDFILE
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_WITH_ROCM
    OFF
    CACHE BOOL "" FORCE)
set(INSIGHT_WITH_SDAA
    OFF
    CACHE STRING "" FORCE)
if(SUPERCHARM_ENABLE_IXUCA)
  set(INSIGHT_WITH_IXUCA
      ON
      CACHE STRING "" FORCE)
else()
  set(INSIGHT_WITH_IXUCA
      OFF
      CACHE STRING "" FORCE)
endif()
if(SUPERCHARM_ENABLE_CUDA)
  set(INSIGHT_WITH_CUDA
      ON
      CACHE BOOL "" FORCE)
else()
  set(INSIGHT_WITH_CUDA
      OFF
      CACHE BOOL "" FORCE)
endif()
add_subdirectory("${SUPERCHARM_INSIGHT7_DIR}" "${CMAKE_BINARY_DIR}/insight7"
                 EXCLUDE_FROM_ALL)

add_library(
  supercharm_core STATIC
  src/core/base64.cpp
  src/core/version.cpp
  src/engine/assets.cpp
  src/engine/buildplan.cpp
  src/engine/device_batcher.cpp
  src/engine/device_selection.cpp
  src/engine/envelope.cpp
  src/engine/expand.cpp
  src/engine/foundation.cpp
  src/engine/fricative_timbre_generator.cpp
  src/engine/inflate.cpp
  src/engine/laneenv.cpp
  src/engine/lanes.cpp
  src/engine/pitch.cpp
  src/engine/planning.cpp
  src/engine/primitives.cpp
  src/engine/raster.cpp
  src/engine/render.cpp
  src/engine/renderdeps.cpp
  src/engine/resampler.cpp
  src/engine/scoreplan.cpp
  src/engine/spectral_parameters.cpp
  src/engine/stage_type.cpp
  src/engine/stagelayout.cpp
  src/engine/synthesis.cpp
  src/engine/synthesis_json.cpp
  src/engine/timbre_curves.cpp
  src/engine/timbre_model.cpp
  src/engine/recorded_timbre.cpp
  src/engine/vocal_timbre_generator.cpp
  src/engine/voicedchain.cpp
  src/io/wav.cpp
  src/net/http_client.cpp
  src/net/http_server.cpp
  src/ops/timbre_ops.cpp
  src/ops/cpu/timbre_ops_cpu.cpp)
target_include_directories(supercharm_core
                           PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(supercharm_core
                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/ops")
target_link_libraries(supercharm_core PUBLIC insight_core)
if(SUPERCHARM_ENABLE_TLS)
  target_link_libraries(supercharm_core PUBLIC OpenSSL::SSL OpenSSL::Crypto)
  target_compile_definitions(supercharm_core PUBLIC SUPERCHARM_HAS_OPENSSL=1)
endif()
if(WIN32)
  target_link_libraries(supercharm_core PUBLIC ws2_32)
endif()
supercharm_enable_warnings(supercharm_core)

add_executable(SuperCharm src/cli/main.cpp)
target_link_libraries(SuperCharm PRIVATE supercharm_core)
supercharm_enable_warnings(SuperCharm)

if(SUPERCHARM_BUILD_TESTS)
  include(FetchContent)
  set(INSTALL_GTEST
      OFF
      CACHE BOOL "" FORCE)
  set(BUILD_GMOCK
      OFF
      CACHE BOOL "" FORCE)
  set(gtest_force_shared_crt
      ON
      CACHE BOOL "" FORCE)
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(googletest)
  include(GoogleTest)
  enable_testing()
  include_directories(${CMAKE_CURRENT_SOURCE_DIR})
  add_executable(timbre_ops_test tests/timbre_ops_test.cpp)
  target_link_libraries(timbre_ops_test PRIVATE supercharm_core
                                                GTest::gtest_main)
  supercharm_enable_warnings(timbre_ops_test)
  gtest_discover_tests(timbre_ops_test DISCOVERY_MODE PRE_TEST)
  add_executable(vocal_timbre_generator_test
                 tests/vocal_timbre_generator_test.cpp)
  target_link_libraries(vocal_timbre_generator_test PRIVATE supercharm_core
                                                            GTest::gtest_main)
  target_compile_definitions(
    vocal_timbre_generator_test
    PRIVATE SUPERCHARM_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
  )
  supercharm_enable_warnings(vocal_timbre_generator_test)
  gtest_discover_tests(vocal_timbre_generator_test DISCOVERY_MODE PRE_TEST)
  add_executable(timbre_model_test tests/timbre_model_test.cpp)
  target_link_libraries(timbre_model_test PRIVATE supercharm_core
                                                  GTest::gtest_main)
  supercharm_enable_warnings(timbre_model_test)
  gtest_discover_tests(timbre_model_test DISCOVERY_MODE PRE_TEST)
  add_executable(resampler_test tests/resampler_test.cpp)
  target_link_libraries(resampler_test PRIVATE supercharm_core
                                               GTest::gtest_main)
  supercharm_enable_warnings(resampler_test)
  gtest_discover_tests(resampler_test DISCOVERY_MODE PRE_TEST)
  add_executable(device_batcher_test tests/device_batcher_test.cpp)
  target_link_libraries(device_batcher_test PRIVATE supercharm_core
                                                    GTest::gtest_main)
  supercharm_enable_warnings(device_batcher_test)
  gtest_discover_tests(device_batcher_test DISCOVERY_MODE PRE_TEST)
  add_executable(synthesis_smoke_test tests/synthesis_smoke_test.cpp)
  target_link_libraries(synthesis_smoke_test PRIVATE supercharm_core)
  supercharm_enable_warnings(synthesis_smoke_test)
  add_executable(synthesis_request_test tests/synthesis_request_test.cpp)
  target_link_libraries(synthesis_request_test PRIVATE supercharm_core
                                                       GTest::gtest_main)
  supercharm_enable_warnings(synthesis_request_test)
  gtest_discover_tests(synthesis_request_test DISCOVERY_MODE PRE_TEST)
  find_package(
    Python3
    COMPONENTS Interpreter
    QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME daemon_integration_test
      COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/daemon_integration_test.py"
        "$<TARGET_FILE:SuperCharm>")
    set_tests_properties(daemon_integration_test PROPERTIES TIMEOUT 60)
    add_test(
      NAME dsc_parity_test
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/dsc_parity_test.py"
    )
    add_test(
      NAME note_audit_test
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/note_audit_test.py"
    )
    add_test(
      NAME dsc_project_smoke_test
      COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/project_regression_test.py"
        --exe "$<TARGET_FILE:SuperCharm>" --voicebank
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/voicebank" --projects-dir
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/projects" --output-dir
        "${CMAKE_BINARY_DIR}/test-output/smoke" --match "还房贷 (87)" --paths http
        --device cpu:0 --audit-notes)
    set_tests_properties(dsc_project_smoke_test PROPERTIES TIMEOUT 180)
    include(ProcessorCount)
    ProcessorCount(_supercharm_render_jobs)
    if(_supercharm_render_jobs EQUAL 0)
      set(_supercharm_render_jobs 1)
    elseif(_supercharm_render_jobs GREATER 16)
      set(_supercharm_render_jobs 16)
    endif()
    add_test(
      NAME dsc_projects_full_render_test
      COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/project_regression_test.py"
        --exe "$<TARGET_FILE:SuperCharm>" --voicebank
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/voicebank" --projects-dir
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/projects" --output-dir
        "${CMAKE_BINARY_DIR}/test-output/wav" --paths http --device auto --jobs
        ${_supercharm_render_jobs} --batch-size 16 --clean-output)
    set_tests_properties(dsc_projects_full_render_test
                         PROPERTIES TIMEOUT 0 LABELS "full-render")
  endif()
endif()

set(_supercharm_runtime_targets SuperCharm)
if(SUPERCHARM_BUILD_TESTS)
  list(
    APPEND
    _supercharm_runtime_targets
    timbre_ops_test
    vocal_timbre_generator_test
    timbre_model_test
    resampler_test
    device_batcher_test
    synthesis_smoke_test
    synthesis_request_test)
endif()

if(TARGET insight_cpu_backend)
  foreach(_target IN LISTS _supercharm_runtime_targets)
    add_dependencies(${_target} insight_cpu_backend)
    add_custom_command(
      TARGET ${_target}
      POST_BUILD
      COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:insight_cpu_backend>" "$<TARGET_FILE_DIR:${_target}>")
  endforeach()
endif()

if(TARGET insight_cuda_backend)
  foreach(_target IN LISTS _supercharm_runtime_targets)
    add_dependencies(${_target} insight_cuda_backend)
    add_custom_command(
      TARGET ${_target}
      POST_BUILD
      COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:insight_cuda_backend>" "$<TARGET_FILE_DIR:${_target}>")
  endforeach()
endif()

if(TARGET insight_ixuca_backend)
  foreach(_target IN LISTS _supercharm_runtime_targets)
    add_dependencies(${_target} insight_ixuca_backend)
    add_custom_command(
      TARGET ${_target}
      POST_BUILD
      COMMAND
        ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:insight_ixuca_backend>" "$<TARGET_FILE_DIR:${_target}>")
  endforeach()
endif()
