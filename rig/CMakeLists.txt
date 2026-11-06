# Latency test rig (LATENCY.md §5): presses a key through a photo-MOSFET relay
# when the host says so, and times relays in a calibration jig. Runs on a
# spare Pico 2 W; the radio is unused.
cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../external/pico-sdk)
endif()
set(PICO_BOARD pico2_w CACHE STRING "Board type")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(pico_sdk_import.cmake)
project(latency_rig C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(RIG_VERSION "0.1.0")
execute_process(COMMAND git describe --always --dirty
                WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
                OUTPUT_VARIABLE RIG_GIT_HASH OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

add_executable(rig src/main.c src/usb_descriptors.c)
target_include_directories(rig PRIVATE src)
target_compile_options(rig PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(rig PRIVATE
    RIG_VERSION="${RIG_VERSION}"
    RIG_GIT_HASH="${RIG_GIT_HASH}"
)
target_link_libraries(rig PRIVATE pico_stdlib pico_unique_id pico_rand pico_bootrom tinyusb_device)
# USB is ours (a CDC interface polled in the main loop for the lowest
# reaction time); no stdio.
pico_enable_stdio_usb(rig 0)
pico_enable_stdio_uart(rig 0)
pico_set_program_name(rig "latency-rig")
pico_set_program_version(rig "${RIG_VERSION}")
pico_add_extra_outputs(rig)
