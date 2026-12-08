cmake_minimum_required(VERSION 3.16)
project(fastlog_integration_example LANGUAGES CXX)

if(FASTLOG_USE_FETCHCONTENT)
  include(FetchContent)
  FetchContent_Declare(fastlog
    SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../..")
  FetchContent_MakeAvailable(fastlog)
else()
  find_package(fastlog REQUIRED)
endif()

add_executable(fastlog_integration main.cpp)
target_link_libraries(fastlog_integration PRIVATE fastlog::fastlog)
