# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

include(${ASCCOMM_UT_ROOT}/aicore/asccomm_ut_common.cmake)

add_asccomm_ut(
    asccomm_ut_asccomm_ascend950pr_9599_AIV_work_queue
    ascend950pr_9599_AIV
    Ascend950PR_9599
    SOURCES test_asccomm_work_queue_950.cpp
    FILTERS
        asccomm_jetty_test_suite.SIMT_GM_REBIND_PUBLISH_TAIL_ONCE
        asccomm_jetty_test_suite.SIMT_CONFIG_NOTIFY_AND_MULTI_SGE
        asccomm_jetty_test_suite.SIMT_FETCH_WORDS_MATCH_ACROSS_WRAP
        asccomm_jetty_test_suite.SIMT_IMMEDIATE_WITHOUT_BATCH_BUFFER
        asccomm_jetty_test_suite.SIMT_IMMEDIATE_TAIL_PRESERVES_DEFERRED_SCALAR_CQE
        asccomm_jetty_test_suite.SIMT_CONFIG_AUTO_POLL_DRAINS_PREVIOUS_CQES
        asccomm_jetty_test_suite.SIMT_CONFIG_SCALAR_TAIL_ACK
        asccomm_jetty_test_suite.SIMT_SCALAR_INLINE_NOTIFY_AND_MULTI_SGE_ACROSS_WRAP
        asccomm_jetty_test_suite.SIMT_SCALAR_BATCH_CONCURRENT_FAA_ACROSS_WRAP
        asccomm_jetty_test_suite.SIMT_SCALAR_AND_WARP_SHARE_BATCH_ACROSS_HANDLES
        asccomm_jetty_test_suite.SIMT_SCALAR_BATCH_MIXED_AND_OVERFLOW
        asccomm_jetty_test_suite.SIMT_INDEXED_CONFIG_CALLER_OWNS_PUBLICATION
        asccomm_jetty_test_suite.SIMT_CONFIG_DEFAULTS_PRESERVE_LEGACY_SUBMISSION
        asccomm_jetty_test_suite.SIMT_JETTY_COMPLETE_DWQE
        asccomm_jetty_test_suite.SIMT_ATTACH_IMMEDIATE_USES_PEER
        asccomm_jetty_test_suite.SIMT_EMPTY_PUBLICATION_SKIPS_DOORBELL
        asccomm_jetty_test_suite.SIMT_NEW_BATCH_AFTER_SIMD_HANDOFF
        asccomm_jetty_test_suite.SIMT_EMPTY_AFTER_SIMD_HANDOFF
        asccomm_jetty_test_suite.SIMT_IMMEDIATE_SPARSE_TAIL_ACROSS_PI_WRAP
        asccomm_jetty_test_suite.INDEXED_WRITE_REJECTS_INVALID_SGE_COUNT
        asccomm_jetty_test_suite.INDEXED_WRITE_PUBLISH_AND_RECLAIM_ACROSS_WRAP
        asccomm_jetty_test_suite.INDEXED_NOP_AND_UNREACHABLE_CAPACITY
        asccomm_jetty_test_suite.INDEXED_PADDING_FOLLOWS_REBOUND_QUEUE
        asccomm_jetty_test_suite.AIV_JETTY_PEER_RESOLVES_REMOTE_METADATA
        asccomm_jetty_test_suite.AIV_JETTY_INFO_SPLITS_PACKED_HEAD
        asccomm_jetty_test_suite.AIV_JETTY_ADVANCE_SQ_AND_RING_DOORBELL
        asccomm_jetty_test_suite.AIV_JETTY_ADVANCE_SQ_WRAPS_HEAD
        asccomm_jetty_test_suite.AIV_JETTY_WRITE_WITH_NOTIFY_DELAYED_COMMIT
        asccomm_jetty_test_suite.AIV_JETTY_DRAIN_NO_PENDING_COMPLETIONS
        asccomm_jetty_test_suite.AIV_JETTY_CONFIG_AND_BATCH_DRAIN
        asccomm_jetty_test_suite.AIV_JETTY_DRAIN_RETURNS_CQE_ERROR_AND_TRAPS_ON_TIMEOUT
        asccomm_jetty_test_suite.AIV_JETTY_NOTIFY_DRAIN
        asccomm_jetty_test_suite.AIV_JETTY_BATCH_DRAIN_TRAPS_ON_EARLIER_CQE
        asccomm_jetty_test_suite.AIV_JETTY_RECLAIM_FAILURE_STOPS_WRITE
        asccomm_jetty_test_suite.AIV_JETTY_SQE_OWNER_STAYS_ZERO_ACROSS_WRAP
        asccomm_jetty_test_suite.SIMT_JETTY_SPARSE_WRITE_AND_TAIL_ACK_ACROSS_WRAP
        asccomm_jetty_test_suite.SIMT_JETTY_INLINE_COMMIT_PRESERVES_HEADER
        asccomm_jetty_test_suite.SIMT_JETTY_NOTIFY_OPCODE_AND_COMMIT
        asccomm_jetty_test_suite.SIMT_JETTY_RESERVE_CROSSES_UINT32_MAX
)

# CPU simulation cannot exercise device-side static_assert failures.
if(TARGET asccomm_ut_asccomm_ascend950pr_9599_AIV_work_queue_run)
    find_program(ASCCOMM_BISHENG bisheng HINTS "${ASCEND_CANN_PACKAGE_PATH}/bin")
    if(ASCCOMM_BISHENG)
        set(config_stamp "${CMAKE_CURRENT_BINARY_DIR}/config_constraints.stamp")
        add_custom_command(
            OUTPUT "${config_stamp}"
            COMMAND ${CMAKE_COMMAND} -E env "BISHENG=${ASCCOMM_BISHENG}"
                bash "${CMAKE_CURRENT_SOURCE_DIR}/check_config_constraints.sh" "${ASCCOMM_UT_STAGE_INCLUDE_DIR}"
            COMMAND ${CMAKE_COMMAND} -E touch "${config_stamp}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/check_config_constraints.sh" "${ASCCOMM_UT_STAGE_STAMP}"
            VERBATIM
        )
        add_custom_target(asccomm_work_queue_config_checks DEPENDS "${config_stamp}")
        add_dependencies(asccomm_work_queue_config_checks prepare_asccomm_ut_header_layout)
        add_dependencies(asccomm_ut_asccomm_ascend950pr_9599_AIV_work_queue_run asccomm_work_queue_config_checks)
    else()
        message(STATUS "Skipping WorkQueue device configuration checks: bisheng not found")
    endif()
endif()
