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

# Debug-only features (SPEC §7, M10; SECURITY.md SEC-33, SEC-37, SEC-38):
# INJECT (virtual devices), the picotool reset interface (any host program
# could reboot a Release bridge into BOOTSEL and flash it) and logging of
# input report contents (keystrokes). scripts/ci.sh checks Release has none.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_debug_default ON)
else()
    set(_debug_default OFF)
endif()
option(BRIDGE_ENABLE_RESET_IFACE "Expose the picotool USB reset interface" ${_debug_default})
option(BRIDGE_ENABLE_INJECT "Compile the INJECT config command" ${_debug_default})
option(BRIDGE_DEBUG_LOG_REPORTS "Log the first input reports of each connection" ${_debug_default})
set(BRIDGE_USB_PID "0xFF01" CACHE STRING "USB PID (placeholder until allocated by Raspberry Pi)")
# Concurrent devices (SPEC §6.1); sizes every per-device pool. 1..8.
set(BRIDGE_MAX_DEVICES 4 CACHE STRING "Concurrent Bluetooth/virtual devices")
set(BRIDGE_VERSION_MAJOR 0)
set(BRIDGE_VERSION_MINOR 11)
set(BRIDGE_VERSION_PATCH 0)
set(BRIDGE_VERSION "${BRIDGE_VERSION_MAJOR}.${BRIDGE_VERSION_MINOR}.${BRIDGE_VERSION_PATCH}")

execute_process(
    COMMAND git describe --always --dirty --abbrev=12
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE BRIDGE_GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT BRIDGE_GIT_HASH)
    set(BRIDGE_GIT_HASH "unknown")
endif()

# Portable core, shared with the host tests (tests/CMakeLists.txt).
include(core_sources.cmake)

set(BRIDGE_SOURCES
    ${BRIDGE_CORE_SOURCES}
    src/app/main.c
    src/app/app.c
    src/app/app_config.c
    src/bt/bt_cmds.c
    src/bt/bt_gap.c
    src/bt/bt_classic_connect.c
    src/bt/bt_classic_hid.c
    src/bt/bt_classic_report.c
    src/bt/bt_le_hids.c
    src/bt/bt_le_link.c
    src/bt/bt_le_sm.c
    src/bt/bt_security.c
    src/bt/bt_info.c
    src/bt/bt_dump.c
    src/usb/hid_report_desc.c
    src/usb/usb_descriptors.c
    src/usb/usb_hid.c
    src/usb/usb_reset_iface.c
    src/platform/reboot.c
    src/platform/status_led.c
    src/platform/bootsel.c
    src/platform/reset_reason.c
    src/platform/storage.c
)

add_executable(bridge ${BRIDGE_SOURCES})

# GATT server database (GAP name only) -> generated bt_gatt_db.h.
pico_btstack_make_gatt_header(bridge PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src/bt/bt_gatt_db.gatt")

# Strict warnings on our own code only; SDK/vendor sources compiled into the
# target are left alone.
set_source_files_properties(${BRIDGE_SOURCES} PROPERTIES COMPILE_OPTIONS
    "-Wall;-Wextra;-Werror;-Wshadow;-Wconversion")

target_include_directories(bridge PRIVATE
    src
    src/usb   # tusb_config.h
    src/bt    # btstack_config.h
)

target_compile_definitions(bridge PRIVATE
    BRIDGE_VERSION="${BRIDGE_VERSION}"
    BRIDGE_VERSION_MAJOR=${BRIDGE_VERSION_MAJOR}
    BRIDGE_VERSION_MINOR=${BRIDGE_VERSION_MINOR}
    BRIDGE_VERSION_PATCH=${BRIDGE_VERSION_PATCH}
    BRIDGE_GIT_HASH="${BRIDGE_GIT_HASH}"
    BRIDGE_USB_PID=${BRIDGE_USB_PID}
    BRIDGE_MAX_DEVICES=${BRIDGE_MAX_DEVICES}
    BRIDGE_ENABLE_RESET_IFACE=$<BOOL:${BRIDGE_ENABLE_RESET_IFACE}>
    BRIDGE_ENABLE_INJECT=$<BOOL:${BRIDGE_ENABLE_INJECT}>
    BRIDGE_DEBUG_LOG_REPORTS=$<BOOL:${BRIDGE_DEBUG_LOG_REPORTS}>
    $<$<CONFIG:Release>:BRIDGE_LOG_COMPILE_MIN=1>
    PICO_DEFAULT_UART_BAUD_RATE=115200
    CYW43_LWIP=0   # poll arch without lwIP: Wi-Fi is never used
)

target_link_libraries(bridge PRIVATE
    pico_stdlib
    pico_unique_id
    pico_cyw43_arch_poll
    hardware_watchdog
    pico_rand
    tinyusb_device
    pico_usb_reset_interface_headers
    pico_btstack_classic
    pico_btstack_ble
    pico_btstack_cyw43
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
