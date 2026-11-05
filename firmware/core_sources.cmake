# core/ sources: portable C, built into the firmware and the host tests.
set(BRIDGE_CORE_DIR ${CMAKE_CURRENT_LIST_DIR}/src/core)
set(BRIDGE_CORE_SOURCES
    ${BRIDGE_CORE_DIR}/bonds.c
    ${BRIDGE_CORE_DIR}/bt_adv.c
    ${BRIDGE_CORE_DIR}/bt_conn.c
    ${BRIDGE_CORE_DIR}/bt_report.c
    ${BRIDGE_CORE_DIR}/cmd.c
    ${BRIDGE_CORE_DIR}/devices.c
    ${BRIDGE_CORE_DIR}/frame_queue.c
    ${BRIDGE_CORE_DIR}/hub.c
    ${BRIDGE_CORE_DIR}/inject.c
    ${BRIDGE_CORE_DIR}/kb_merge.c
    ${BRIDGE_CORE_DIR}/leds.c
    ${BRIDGE_CORE_DIR}/log.c
    ${BRIDGE_CORE_DIR}/log_stream.c
    ${BRIDGE_CORE_DIR}/loop_stats.c
    ${BRIDGE_CORE_DIR}/pairing.c
    ${BRIDGE_CORE_DIR}/proto.c
    ${BRIDGE_CORE_DIR}/reconnect.c
    ${BRIDGE_CORE_DIR}/proto_bt.c
    ${BRIDGE_CORE_DIR}/proto_payload.c
    ${BRIDGE_CORE_DIR}/router.c
    ${BRIDGE_CORE_DIR}/settings.c
    ${BRIDGE_CORE_DIR}/usb_state.c
)
