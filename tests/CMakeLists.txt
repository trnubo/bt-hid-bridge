cmake_minimum_required(VERSION 3.13)
project(bridge_host_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(BRIDGE_SANITIZE "Build host tests with ASan + UBSan" ON)

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
include(${REPO_ROOT}/firmware/core_sources.cmake)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(BRIDGE_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_library(unity STATIC ${REPO_ROOT}/external/unity/src/unity.c)
target_include_directories(unity PUBLIC ${REPO_ROOT}/external/unity/src)

# core/ under test, built with the same strict warnings as the firmware.
add_library(core STATIC ${BRIDGE_CORE_SOURCES})
target_include_directories(core PUBLIC ${REPO_ROOT}/firmware/src)
target_compile_options(core PRIVATE -Wall -Wextra -Werror -Wshadow -Wconversion)

# Shared protocol test vectors -> C header.
set(VECTORS_JSON ${REPO_ROOT}/protocol/test_vectors.json)
set(VECTORS_H ${CMAKE_CURRENT_BINARY_DIR}/generated/test_vectors.h)
add_custom_command(
    OUTPUT ${VECTORS_H}
    COMMAND ${Python3_EXECUTABLE} -I ${REPO_ROOT}/protocol/gen_c_vectors.py ${VECTORS_JSON} ${VECTORS_H}
    DEPENDS ${VECTORS_JSON} ${REPO_ROOT}/protocol/gen_c_vectors.py
    COMMENT "Generating test_vectors.h")
add_custom_target(test_vectors_h DEPENDS ${VECTORS_H})

enable_testing()

function(bridge_test name)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE core unity)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(${name} test_vectors_h)
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

bridge_test(test_log)
bridge_test(test_proto_vectors)
bridge_test(test_frame_queue)
bridge_test(test_log_stream)
bridge_test(test_usb_state)
bridge_test(test_cmd)
bridge_test(test_devices)
bridge_test(test_kb_merge)
bridge_test(test_hub)
bridge_test(test_inject)
bridge_test(test_bt_report)
bridge_test(test_bonds)
bridge_test(test_pairing)
bridge_test(test_bt_conn)
bridge_test(test_bt_adv)
bridge_test(test_loop_stats)
bridge_test(test_reconnect)
bridge_test(test_hid_desc)
bridge_test(test_apple_fn)
bridge_test(test_hid_dev)
bridge_test(test_button)
bridge_test(test_battery)
bridge_test(test_magic_mouse)
bridge_test(test_presence)
bridge_test(test_link_sec)
bridge_test(test_auth_backoff)


# Descriptor check: dump report descriptors, decode with hid-decode, diff
# against the checked-in expected output (SPEC §8.1).
add_executable(dump_report_desc tools/dump_report_desc.c
               ${REPO_ROOT}/firmware/src/usb/hid_report_desc.c)
target_include_directories(dump_report_desc PRIVATE ${REPO_ROOT}/firmware/src)

find_program(HID_DECODE hid-decode HINTS ${REPO_ROOT}/.venv/bin)
if(HID_DECODE)
    add_test(NAME descriptors
             COMMAND ${CMAKE_CURRENT_LIST_DIR}/desc/check_descriptors.sh
                     $<TARGET_FILE:dump_report_desc> ${HID_DECODE}
                     ${CMAKE_CURRENT_LIST_DIR}/desc/expected)
else()
    message(WARNING "hid-decode not found (pip install hid-tools): descriptor check skipped")
endif()
