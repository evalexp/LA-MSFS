cmake_minimum_required(VERSION 3.20)
project(LA_MSFS VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(la_core STATIC
  core/src/detector.cpp
  core/src/json.cpp
  core/src/rating.cpp
  core/src/record.cpp
  core/src/runway.cpp
  core/src/store.cpp
)

target_include_directories(la_core
  PUBLIC  core/include
  PRIVATE third_party
)

if(MSVC)
  target_compile_options(la_core PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(la_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(la_core_tests tests/test_core.cpp)
  target_link_libraries(la_core_tests PRIVATE la_core)
  target_include_directories(la_core_tests PRIVATE third_party)
  target_include_directories(la_core_tests SYSTEM PRIVATE third_party/doctest)
  if(MSVC)
    target_compile_options(la_core_tests PRIVATE /W4 /permissive- /utf-8)
  else()
    target_compile_options(la_core_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME la_core_tests COMMAND la_core_tests)

  add_executable(la_detector_bench tests/bench_detector.cpp)
  target_link_libraries(la_detector_bench PRIVATE la_core)

  # Module logic against native SimConnect/CommBus stubs (no SDK needed).
  add_executable(la_module_tests tests/test_module.cpp sim/src/module.cpp)
  target_link_libraries(la_module_tests PRIVATE la_core)
  target_include_directories(la_module_tests PRIVATE tests/sim_stubs third_party)
  target_compile_definitions(la_module_tests PRIVATE
    LA_HISTORY_PATH="module-test-landings.jsonl"
    LA_DIAG_PATH="module-test-diagnostics.log"
    LA_CONFIG_PATH="module-test-config.json")
  add_test(NAME la_module_tests COMMAND la_module_tests)
endif()
