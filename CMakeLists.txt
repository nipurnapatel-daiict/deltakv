cmake_minimum_required(VERSION 3.16)
project(DeltaKV LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_options(-Wall -Wextra -Wpedantic -O3)

add_executable(deltakv_server
    src/main.cpp
    src/protocol_parser.cpp
    src/storage_engine.cpp
    src/disk_logger.cpp
    src/network_gateway.cpp
)
target_include_directories(deltakv_server PRIVATE include)

add_executable(benchmark_harness
    tests/benchmark_harness.cpp
    src/storage_engine.cpp
)
target_include_directories(benchmark_harness PRIVATE include)
