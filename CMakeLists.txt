cmake_minimum_required(VERSION 3.20)
project(edgemind_runtime VERSION 0.1.0 LANGUAGES CXX)

option(EDGEMIND_BUILD_TESTS "Build EdgeMind unit tests" ON)
option(EDGEMIND_WITH_LLAMA_CPP "Build the llama.cpp inference engine adapter" OFF)
set(EDGEMIND_LLAMA_CPP_SOURCE_DIR "" CACHE PATH "Optional local llama.cpp source directory (pinned v1.3.0)")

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

if(EDGEMIND_BUILD_TESTS OR EDGEMIND_WITH_LLAMA_CPP)
    find_package(Threads REQUIRED)
endif()

if(EDGEMIND_BUILD_TESTS)
    enable_testing()
    add_executable(runtime_contract_test tests/unit/runtime_contract_test.cpp)
    target_link_libraries(runtime_contract_test PRIVATE edgemind_core)
    add_test(NAME runtime_contract_test COMMAND runtime_contract_test)

    add_executable(runtime_lifecycle_test tests/unit/runtime_lifecycle_test.cpp)
    target_link_libraries(runtime_lifecycle_test PRIVATE edgemind_core Threads::Threads)
    add_test(NAME runtime_lifecycle_test COMMAND runtime_lifecycle_test)

    set_tests_properties(runtime_contract_test runtime_lifecycle_test PROPERTIES TIMEOUT 60)
endif()

if(EDGEMIND_WITH_LLAMA_CPP)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_COMMON OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_APP OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_MTMD OFF CACHE BOOL "" FORCE)
    set(LLAMA_OPENSSL OFF CACHE BOOL "" FORCE)
    set(GGML_METAL OFF CACHE BOOL "" FORCE)
    set(GGML_CUDA OFF CACHE BOOL "" FORCE)
    set(GGML_VULKAN OFF CACHE BOOL "" FORCE)
    set(GGML_SYCL OFF CACHE BOOL "" FORCE)
    set(GGML_RPC OFF CACHE BOOL "" FORCE)

    if(EDGEMIND_LLAMA_CPP_SOURCE_DIR)
        add_subdirectory("${EDGEMIND_LLAMA_CPP_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/llama_cpp" EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(llama_cpp
            GIT_REPOSITORY https://github.com/ggml-org/llama.cpp.git
            GIT_TAG v1.3.0
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(llama_cpp)
    endif()

    add_library(edgemind_llama_cpp STATIC
        engines/llama_cpp/src/llama_cpp_engine.cpp
    )
    target_include_directories(edgemind_llama_cpp PUBLIC
        engines/llama_cpp/include
    )
    target_compile_features(edgemind_llama_cpp PUBLIC cxx_std_17)
    target_link_libraries(edgemind_llama_cpp PUBLIC edgemind_core PRIVATE llama)
    if(MSVC)
        target_compile_options(edgemind_llama_cpp PRIVATE /W4)
    else()
        target_compile_options(edgemind_llama_cpp PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_library(edgemind::llama_cpp ALIAS edgemind_llama_cpp)

    add_executable(edgemind_macos_local_runtime examples/macos_local_runtime/main.cpp)
    target_compile_features(edgemind_macos_local_runtime PRIVATE cxx_std_17)
    target_link_libraries(edgemind_macos_local_runtime PRIVATE edgemind_llama_cpp Threads::Threads)
    if(MSVC)
        target_compile_options(edgemind_macos_local_runtime PRIVATE /W4)
    else()
        target_compile_options(edgemind_macos_local_runtime PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    if(EDGEMIND_BUILD_TESTS)
        add_library(edgemind_llama_cpp_testable STATIC
            engines/llama_cpp/src/llama_cpp_engine.cpp
        )
        target_include_directories(edgemind_llama_cpp_testable PUBLIC
            engines/llama_cpp/include
        )
        target_include_directories(edgemind_llama_cpp_testable PRIVATE
            engines/llama_cpp/src
        )
        target_compile_features(edgemind_llama_cpp_testable PUBLIC cxx_std_17)
        target_compile_definitions(edgemind_llama_cpp_testable PRIVATE
            EDGEMIND_LLAMA_CPP_TEST_HOOKS=1
        )
        target_link_libraries(edgemind_llama_cpp_testable PUBLIC edgemind_core PRIVATE llama)
        if(MSVC)
            target_compile_options(edgemind_llama_cpp_testable PRIVATE /W4)
        else()
            target_compile_options(edgemind_llama_cpp_testable PRIVATE -Wall -Wextra -Wpedantic)
        endif()

        add_executable(llama_cpp_engine_unit_test tests/unit/llama_cpp_engine_unit_test.cpp)
        target_include_directories(llama_cpp_engine_unit_test PRIVATE
            tests/unit
            engines/llama_cpp/src
        )
        target_link_libraries(llama_cpp_engine_unit_test PRIVATE edgemind_llama_cpp_testable Threads::Threads)
        add_test(NAME llama_cpp_engine_unit_test COMMAND llama_cpp_engine_unit_test)
        set_tests_properties(llama_cpp_engine_unit_test PROPERTIES TIMEOUT 60)

        add_executable(llama_cpp_engine_integration_test tests/integration/llama_cpp_engine_integration_test.cpp)
        target_include_directories(llama_cpp_engine_integration_test PRIVATE tests/unit)
        target_link_libraries(llama_cpp_engine_integration_test PRIVATE edgemind_llama_cpp Threads::Threads)
        add_test(NAME llama_cpp_engine_integration_test COMMAND llama_cpp_engine_integration_test)
        set_tests_properties(llama_cpp_engine_integration_test PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)

        add_executable(day4_macos_local_runtime_integration_test tests/integration/day4_macos_local_runtime_integration_test.cpp)
        target_include_directories(day4_macos_local_runtime_integration_test PRIVATE tests/unit)
        target_link_libraries(day4_macos_local_runtime_integration_test PRIVATE edgemind_llama_cpp Threads::Threads)
        add_test(NAME day4_macos_local_runtime_integration_test COMMAND day4_macos_local_runtime_integration_test)
        set_tests_properties(day4_macos_local_runtime_integration_test PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    endif()
endif()
