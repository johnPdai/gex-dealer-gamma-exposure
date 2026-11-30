cmake_minimum_required(VERSION 3.16)
project(marketmaker LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(mmlib src/order_book.cpp src/simulator.cpp)
target_include_directories(mmlib PUBLIC include)
target_compile_options(mmlib PRIVATE -Wall -Wextra -pedantic)

add_executable(ob_bench bench/bench_order_book.cpp)
target_link_libraries(ob_bench PRIVATE mmlib)

enable_testing()
add_executable(ob_tests tests/test_order_book.cpp)
target_link_libraries(ob_tests PRIVATE mmlib)
add_test(NAME ob_tests COMMAND ob_tests)
add_executable(sim_tests tests/test_simulator.cpp)
target_link_libraries(sim_tests PRIVATE mmlib)
add_test(NAME sim_tests COMMAND sim_tests)

add_executable(sim apps/sim_main.cpp)
target_link_libraries(sim PRIVATE mmlib)
