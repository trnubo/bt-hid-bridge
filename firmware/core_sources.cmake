# core/ sources: portable C, built into the firmware and the host tests.
set(BRIDGE_CORE_DIR ${CMAKE_CURRENT_LIST_DIR}/src/core)
set(BRIDGE_CORE_SOURCES
    ${BRIDGE_CORE_DIR}/cmd.c
    ${BRIDGE_CORE_DIR}/frame_queue.c
    ${BRIDGE_CORE_DIR}/log.c
    ${BRIDGE_CORE_DIR}/log_stream.c
    ${BRIDGE_CORE_DIR}/proto.c
    ${BRIDGE_CORE_DIR}/proto_payload.c
    ${BRIDGE_CORE_DIR}/settings.c
    ${BRIDGE_CORE_DIR}/usb_state.c
)
