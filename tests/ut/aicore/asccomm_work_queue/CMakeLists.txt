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
        asccomm_jetty_test_suite.AIV_JETTY_PEER_RESOLVES_REMOTE_METADATA
        asccomm_jetty_test_suite.AIV_JETTY_INFO_SPLITS_PACKED_HEAD
        asccomm_jetty_test_suite.AIV_JETTY_ADVANCE_SQ_AND_RING_DOORBELL
        asccomm_jetty_test_suite.AIV_JETTY_ADVANCE_SQ_WRAPS_HEAD
        asccomm_jetty_test_suite.AIV_JETTY_WRITE_WITH_NOTIFY_DELAYED_COMMIT
        asccomm_jetty_test_suite.AIV_JETTY_DRAIN_NO_PENDING_COMPLETIONS
        asccomm_jetty_test_suite.SIMT_JETTY_INLINE_COMMIT_PRESERVES_HEADER
        asccomm_jetty_test_suite.SIMT_JETTY_NOTIFY_OPCODE_AND_COMMIT
        asccomm_jetty_test_suite.SIMT_JETTY_RESERVE_CROSSES_UINT32_MAX
        asccomm_jetty_test_suite.SIMT_JETTY_ZERO_SGE_DWQE
        asccomm_jetty_test_suite.SIMT_JETTY_SCALAR_DEFERRED_DOORBELL
        asccomm_jetty_test_suite.SIMT_JETTY_EMPTY_DOORBELL
)
