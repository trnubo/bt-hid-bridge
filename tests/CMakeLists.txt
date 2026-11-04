cmake_minimum_required(VERSION 3.13)
project(bridge_host_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(BRIDGE_SANITIZE "Build host tests with ASan + UBSan" ON)

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
set(CORE_DIR ${REPO_ROOT}/firmware/src/core)

if(BRIDGE_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_library(unity STATIC ${REPO_ROOT}/external/unity/src/unity.c)
target_include_directories(unity PUBLIC ${REPO_ROOT}/external/unity/src)

# core/ under test, built with the same strict warnings as the firmware.
add_library(core STATIC
    ${CORE_DIR}/log.c
)
target_include_directories(core PUBLIC ${REPO_ROOT}/firmware/src)
target_compile_options(core PRIVATE -Wall -Wextra -Werror -Wshadow -Wconversion)

enable_testing()

function(bridge_test name)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE core unity)
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

bridge_test(test_log)
