cmake_minimum_required(VERSION 3.20)
project(edgemind_runtime VERSION 0.1.0 LANGUAGES CXX)

option(EDGEMIND_BUILD_TESTS "Build EdgeMind unit tests" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(edgemind_core
    core/src/runtime.cpp
)
target_include_directories(edgemind_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core/include>
)
target_compile_features(edgemind_core PUBLIC cxx_std_17)

if(MSVC)
    target_compile_options(edgemind_core PRIVATE /W4)
else()
    target_compile_options(edgemind_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(EDGEMIND_BUILD_TESTS)
    enable_testing()
    find_package(Threads REQUIRED)
    add_executable(runtime_contract_test tests/unit/runtime_contract_test.cpp)
    target_link_libraries(runtime_contract_test PRIVATE edgemind_core)
    add_test(NAME runtime_contract_test COMMAND runtime_contract_test)

    add_executable(runtime_lifecycle_test tests/unit/runtime_lifecycle_test.cpp)
    target_link_libraries(runtime_lifecycle_test PRIVATE edgemind_core Threads::Threads)
    add_test(NAME runtime_lifecycle_test COMMAND runtime_lifecycle_test)
endif()
