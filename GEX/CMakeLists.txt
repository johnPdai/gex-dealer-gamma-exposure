cmake_minimum_required(VERSION 3.16)
project(gex LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
find_package(Threads REQUIRED)

add_library(gexlib src/black_scholes.cpp src/chain.cpp src/gex.cpp)
target_include_directories(gexlib PUBLIC include)
target_compile_options(gexlib PRIVATE -Wall -Wextra -pedantic)

add_executable(gex src/main.cpp)
target_link_libraries(gex PRIVATE gexlib)

add_executable(gex_batch src/batch.cpp)
target_link_libraries(gex_batch PRIVATE gexlib Threads::Threads)

enable_testing()
add_executable(gex_tests tests/test_main.cpp)
target_link_libraries(gex_tests PRIVATE gexlib)
add_test(NAME gex_tests COMMAND gex_tests)
