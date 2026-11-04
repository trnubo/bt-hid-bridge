cmake_minimum_required(VERSION 3.13)

# Pinned SDK lives in external/pico-sdk (git submodule, tag 2.2.0).
if(NOT DEFINED PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../external/pico-sdk)
endif()
set(PICO_BOARD pico2_w CACHE STRING "Board type")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(pico_sdk_import.cmake)

project(bt_hid_bridge C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

if(PICO_SDK_VERSION_STRING VERSION_LESS "2.2.0")
    message(FATAL_ERROR "pico-sdk 2.2.0 or later required")
endif()

pico_sdk_init()

option(BRIDGE_ENABLE_RESET_IFACE "Expose the picotool USB reset interface" ON)
set(BRIDGE_USB_PID "0xFF01" CACHE STRING "USB PID (placeholder until allocated by Raspberry Pi)")
set(BRIDGE_VERSION "0.0.1")

execute_process(
    COMMAND git describe --always --dirty --abbrev=12
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE BRIDGE_GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT BRIDGE_GIT_HASH)
    set(BRIDGE_GIT_HASH "unknown")
endif()

set(BRIDGE_SOURCES
    src/app/main.c
    src/app/app.c
    src/core/log.c
    src/usb/usb_descriptors.c
    src/usb/usb_reset_iface.c
    src/platform/status_led.c
    src/platform/reset_reason.c
)

add_executable(bridge ${BRIDGE_SOURCES})

# Strict warnings on our own code only; SDK/vendor sources compiled into the
# target are left alone.
set_source_files_properties(${BRIDGE_SOURCES} PROPERTIES COMPILE_OPTIONS
    "-Wall;-Wextra;-Werror;-Wshadow;-Wconversion")

target_include_directories(bridge PRIVATE
    src
    src/usb   # tusb_config.h
)

target_compile_definitions(bridge PRIVATE
    BRIDGE_VERSION="${BRIDGE_VERSION}"
    BRIDGE_GIT_HASH="${BRIDGE_GIT_HASH}"
    BRIDGE_USB_PID=${BRIDGE_USB_PID}
    BRIDGE_ENABLE_RESET_IFACE=$<BOOL:${BRIDGE_ENABLE_RESET_IFACE}>
    $<$<CONFIG:Release>:BRIDGE_LOG_COMPILE_MIN=1>
    PICO_DEFAULT_UART_BAUD_RATE=115200
    CYW43_LWIP=0   # poll arch without lwIP: Wi-Fi is never used
)

target_link_libraries(bridge PRIVATE
    pico_stdlib
    pico_unique_id
    pico_cyw43_arch_poll
    hardware_watchdog
    tinyusb_device
    pico_usb_reset_interface_headers
)

# Logs over UART (GP0/GP1). USB is ours: no CDC stdio.
pico_enable_stdio_uart(bridge 1)
pico_enable_stdio_usb(bridge 0)

pico_set_program_name(bridge "bt-hid-bridge")
pico_set_program_version(bridge "${BRIDGE_VERSION}")
pico_add_extra_outputs(bridge)

# Size report after every build.
get_filename_component(_tc_dir ${CMAKE_C_COMPILER} DIRECTORY)
find_program(ARM_SIZE arm-none-eabi-size HINTS ${_tc_dir} REQUIRED)
add_custom_command(TARGET bridge POST_BUILD
    COMMAND ${ARM_SIZE} --format=berkeley $<TARGET_FILE:bridge>
    VERBATIM)
