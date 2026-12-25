cmake_minimum_required(VERSION 3.16)
project(orderbook_mm CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
add_compile_options(-Wall -Wextra -Wpedantic)

add_library(ob src/order_book.cpp)
target_include_directories(ob PUBLIC include)

add_executable(tests tests/tests.cpp)
target_link_libraries(tests ob)

add_executable(bench bench/bench.cpp)
target_link_libraries(bench ob)

add_executable(mm_sim src/mm_sim.cpp)
target_link_libraries(mm_sim ob)

enable_testing()
add_test(NAME tests COMMAND tests)
