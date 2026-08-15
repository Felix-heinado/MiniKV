cmake_minimum_required(VERSION 3.16)
project(minikv VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MINIKV_ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)

add_library(minikv
    src/crc32.cpp
    src/log_format.cpp
    src/kv_store.cpp
)
target_include_directories(minikv PUBLIC include)
if(MSVC)
    # Source files contain Chinese teaching comments; parse source and diagnostics as UTF-8.
    target_compile_options(minikv PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(minikv PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
endif()

if(MINIKV_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(minikv PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    # minikv is a static library, so its final sanitizer runtime is linked by consumers.
    target_link_options(minikv PUBLIC -fsanitize=address,undefined)
endif()

add_executable(minikv_cli src/main.cpp)
target_link_libraries(minikv_cli PRIVATE minikv)

add_executable(minikv_tests tests/kv_store_tests.cpp)
target_link_libraries(minikv_tests PRIVATE minikv)

add_executable(minikv_benchmark benchmark/benchmark.cpp)
target_link_libraries(minikv_benchmark PRIVATE minikv)

if(MSVC)
    target_compile_options(minikv_cli PRIVATE /utf-8)
    target_compile_options(minikv_tests PRIVATE /utf-8)
    target_compile_options(minikv_benchmark PRIVATE /utf-8)
endif()

if(UNIX)
    add_executable(minikv_server src/server.cpp)
    target_link_libraries(minikv_server PRIVATE minikv pthread)
endif()

enable_testing()
add_test(NAME minikv_tests COMMAND minikv_tests)
