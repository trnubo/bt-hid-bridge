# libFuzzer harnesses for every parser that reads host or radio data.
# Requires clang:  CC=clang cmake -S fuzz -B fuzz/build -G Ninja
cmake_minimum_required(VERSION 3.13)
project(bridge_fuzz C)

set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "fuzz harnesses need clang (libFuzzer)")
endif()

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
include(${REPO_ROOT}/firmware/core_sources.cmake)

set(FUZZ_FLAGS -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -g -O1)

function(bridge_fuzzer name)
    add_executable(${name} ${name}.c ${BRIDGE_CORE_SOURCES})
    target_include_directories(${name} PRIVATE ${REPO_ROOT}/firmware/src)
    target_compile_options(${name} PRIVATE ${FUZZ_FLAGS} -Wall -Wextra -Werror)
    target_link_options(${name} PRIVATE ${FUZZ_FLAGS})
endfunction()

bridge_fuzzer(fuzz_config)
bridge_fuzzer(fuzz_bt)
bridge_fuzzer(fuzz_hid)
