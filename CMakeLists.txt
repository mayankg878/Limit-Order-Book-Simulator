cmake_minimum_required(VERSION 3.16)
project(LimitOrderBookSimulator CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_CXX_FLAGS_RELEASE "-O2")
add_compile_options(-Wall -Wextra -Wpedantic)

option(ENABLE_SANITIZERS "Build with -fsanitize=address,undefined" OFF)
if(ENABLE_SANITIZERS)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

add_library(lob_core STATIC
  src/OrderBook.cpp
  src/MatchingEngine.cpp
  src/NoiseTraderGenerator.cpp
  src/MarketMaker.cpp
  src/Simulator.cpp
  src/BatchRunner.cpp
)
target_include_directories(lob_core PUBLIC include)
target_link_libraries(lob_core PUBLIC Threads::Threads)

add_executable(lob_sim src/main.cpp)
target_link_libraries(lob_sim PRIVATE lob_core)

add_executable(lob_bench bench/bench_main.cpp)
target_link_libraries(lob_bench PRIVATE lob_core)

enable_testing()
add_executable(lob_tests
  tests/test_main.cpp
  tests/test_orderbook.cpp
  tests/test_matching.cpp
  tests/test_noise_generator.cpp
  tests/test_marketmaker.cpp
  tests/test_simulator.cpp
)
target_link_libraries(lob_tests PRIVATE lob_core)
add_test(NAME lob_tests COMMAND lob_tests)
