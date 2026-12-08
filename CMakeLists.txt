cmake_minimum_required(VERSION 3.16)
project(fastlog VERSION 1.0.0 LANGUAGES CXX DESCRIPTION "Low-latency asynchronous C++20 logging library")

set(FASTLOG_DEFAULT_BUILD OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(FASTLOG_DEFAULT_BUILD ON)
endif()

option(FASTLOG_BUILD_TESTS "Build tests" ${FASTLOG_DEFAULT_BUILD})
option(FASTLOG_BUILD_BENCH "Build benchmarks" ${FASTLOG_DEFAULT_BUILD})
option(FASTLOG_BUILD_EXAMPLES "Build examples" ${FASTLOG_DEFAULT_BUILD})
option(FASTLOG_INSTALL "Generate install target" ${FASTLOG_DEFAULT_BUILD})
option(FASTLOG_ENABLE_COVERAGE "Enable GCC/Clang code coverage instrumentation" OFF)
set(FASTLOG_SANITIZE "" CACHE STRING "Sanitizer to enable for tests: thread | address | undefined")

if(FASTLOG_SANITIZE AND NOT FASTLOG_SANITIZE MATCHES "^(thread|address|undefined)$")
  message(FATAL_ERROR "FASTLOG_SANITIZE must be thread, address, or undefined")
endif()
if(FASTLOG_SANITIZE AND MSVC)
  message(FATAL_ERROR "FASTLOG_SANITIZE currently requires GCC or Clang; MSVC is unsupported")
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

find_package(Threads REQUIRED)

# ---- header-only interface library -------------------------------------------------------------
add_library(fastlog INTERFACE)
add_library(fastlog::fastlog ALIAS fastlog)
target_compile_features(fastlog INTERFACE cxx_std_20)
target_include_directories(fastlog INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_link_libraries(fastlog INTERFACE Threads::Threads)

# ---- helper: warnings + optional sanitizer ----------------------------------------------------
function(fastlog_configure target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    if(FASTLOG_ENABLE_COVERAGE)
      target_compile_options(${target} PRIVATE --coverage)
      target_link_options(${target} PRIVATE --coverage)
    endif()
  endif()
  if(FASTLOG_SANITIZE AND NOT MSVC)
    target_compile_options(${target} PRIVATE -fsanitize=${FASTLOG_SANITIZE} -fno-omit-frame-pointer -g -O1)
    target_link_options(${target} PRIVATE -fsanitize=${FASTLOG_SANITIZE})
  endif()
endfunction()

if(FASTLOG_BUILD_TESTS OR FASTLOG_BUILD_EXAMPLES)
  enable_testing()
endif()

if(FASTLOG_BUILD_TESTS)
  add_executable(fastlog_tests tests/test_main.cpp)
  target_link_libraries(fastlog_tests PRIVATE fastlog::fastlog)
  fastlog_configure(fastlog_tests)
  add_test(NAME fastlog_tests COMMAND fastlog_tests)
endif()

if(FASTLOG_BUILD_EXAMPLES)
  set(FASTLOG_EXAMPLES
    01_hello_default 02_levels 03_named_loggers 04_sinks 05_custom_sink
    06_patterns_and_formats 07_multithreaded 08_short_lived_threads
    09_backpressure 10_low_latency_config 11_flush_shutdown_crash
    12_trading_engine_sim 13_integration)
  foreach(example ${FASTLOG_EXAMPLES})
    if(example STREQUAL "13_integration")
      set(example_source examples/integration/main.cpp)
    else()
      set(example_source examples/${example}.cpp)
    endif()
    add_executable(example_${example} ${example_source})
    target_link_libraries(example_${example} PRIVATE fastlog::fastlog)
    fastlog_configure(example_${example})
    add_test(NAME example_${example} COMMAND example_${example})
  endforeach()
endif()

if(FASTLOG_BUILD_BENCH)
  add_executable(bench_latency benchmarks/bench_latency.cpp)
  target_link_libraries(bench_latency PRIVATE fastlog::fastlog)
  if(NOT MSVC)
    target_compile_options(bench_latency PRIVATE -O3 -march=native)
  endif()
  find_package(spdlog QUIET)           # optional comparison target
  if(spdlog_FOUND)
    message(STATUS "fastlog: spdlog found, benchmark will include it")
    target_compile_definitions(bench_latency PRIVATE FASTLOG_BENCH_SPDLOG)
    target_link_libraries(bench_latency PRIVATE spdlog::spdlog)
  endif()
endif()

# ---- install / find_package support ---------------------------------------------------------------
if(FASTLOG_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)
  install(TARGETS fastlog EXPORT fastlogTargets)
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(EXPORT fastlogTargets NAMESPACE fastlog:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fastlog)
  configure_package_config_file(cmake/fastlogConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/fastlogConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fastlog)
  write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/fastlogConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion ARCH_INDEPENDENT)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/fastlogConfig.cmake
                ${CMAKE_CURRENT_BINARY_DIR}/fastlogConfigVersion.cmake
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fastlog)
endif()
