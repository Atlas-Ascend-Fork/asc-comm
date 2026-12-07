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

add_library(asccomm_ut_hcomm_mock SHARED hcomm_channel_mock.cpp)
target_include_directories(asccomm_ut_hcomm_mock PRIVATE
    ${ASCCOMM_ROOT}/include
    ${ASCCOMM_CANN_INCLUDE_DIRS}
)
set_target_properties(asccomm_ut_hcomm_mock PROPERTIES
    OUTPUT_NAME hcomm
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/mock_hcomm"
)

set(ASCCOMM_COMM_910B1_TEST_FILTERS
    asccomm_common_test_suite.AIV_READ
    asccomm_common_test_suite.AIV_WRITE
    asccomm_common_test_suite.AIV_WRITE_WITH_NOTIFY_NBI
    asccomm_host_cleanup_test.*
)

set(ASCCOMM_URMA_950_TEST_FILTERS
    asccomm_urma_test_suite.AIV_URMA_LOCK_UNLOCK
    asccomm_urma_test_suite.AIV_URMA_UNLOCK_WITHOUT_LOCK
    asccomm_urma_test_suite.AIV_URMA_READ
    asccomm_urma_test_suite.AIV_URMA_WRITE
    asccomm_urma_test_suite.AIV_URMA_WRITE_REDUCE_MAX_INT8
    asccomm_urma_test_suite.AIV_URMA_WRITE_REDUCE_MIN_HALF
    asccomm_urma_test_suite.AIV_URMA_WRITE_REDUCE_SUM_FLOAT
    asccomm_urma_test_suite.AIV_URMA_WRITE_WITH_NOTIFY
    asccomm_urma_test_suite.AIV_URMA_WRITE_WITH_VALUE
    asccomm_urma_test_suite.AIV_URMA_WRITE_WITH_VALUE_DELAYED_COMMIT
    asccomm_urma_test_suite.AIV_URMA_WRITE_WITH_VALUE_WQEBB_CNT
    asccomm_urma_test_suite.AIV_URMA_WRITE_WITH_NOTIFY_WQEBB_CNT
    asccomm_urma_test_suite.AIV_URMA_BATCH_COMMIT_DRAIN
    asccomm_urma_test_suite.AIV_URMA_INIT_UB_POINTER
    asccomm_urma_test_suite.AIV_URMA_MAKE_BATCH_HANDLE_UB_POINTER
    asccomm_urma_test_suite.AIV_URMA_MULTI_CHANNEL_BATCH_USES_OUTER_HANDLE_FOR_COMMIT_AND_DRAIN
    asccomm_urma_test_suite.AIV_URMA_BATCH_WRITE_NBI
    asccomm_urma_test_suite.AIV_URMA_BATCH_WRITE_NBI_MULTI_SGE
    asccomm_urma_test_suite.AIV_URMA_BATCH_WRITE_WITH_NOTIFY_NBI_MULTI_SGE
    asccomm_urma_test_suite.AIV_URMA_BATCH_READ_NBI
    asccomm_urma_test_suite.AIV_URMA_BATCH_WRITE_WITH_NOTIFY_NBI_MIXED
    asccomm_urma_test_suite.AIV_URMA_BATCH_WRITE_WITH_NOTIFY_ENCODES64_BIT_ADDRESSES
    asccomm_urma_test_suite.AIV_URMA_BATCH_READ_WRITE_NOTIFY_MIXED_COMMIT
    asccomm_urma_test_suite.AIV_URMA_BATCH_HANDLE_COMMIT_WRAP_AND_REUSE
    asccomm_urma_test_suite.AIV_URMA_BATCH_WRITE_WITH_NOTIFY_COMMIT_WRAPS_SINGLE_WQE
    asccomm_urma_test_suite.AIV_URMA_BATCH_ALL_NO_CQE_COMMIT_AND_DRAIN
    asccomm_urma_test_suite.AIV_URMA_BATCH_MULTIPLE_COMMITS_SINGLE_DRAIN
    asccomm_urma_test_suite.AIV_URMA_BATCH_DRAIN_WITHOUT_INIT
    asccomm_urma_test_suite.AIV_URMA_DUMP_HELPERS_VALID
    asccomm_urma_test_suite.AIV_URMA_DUMP_AMO_CTX_FAA
    asccomm_urma_test_suite.AIV_URMA_DUMP_AMO_CTX_CAS
)

foreach(product_type ${PRODUCT_TYPE_LIST})
    if(product_type STREQUAL "ascend910B1_AIC")
        add_asccomm_ut(
            asccomm_ut_asccomm_ascend910B1_AIC
            ascend910B1_AIC
            Ascend910B1
            SOURCES test_asccomm.cpp test_asccomm_host_cleanup.cpp
            FILTERS ${ASCCOMM_COMM_910B1_TEST_FILTERS}
        )
    elseif(product_type STREQUAL "ascend950pr_9599_AIV")
        add_asccomm_ut(
            asccomm_ut_asccomm_ascend950pr_9599_AIV_roce
            ascend950pr_9599_AIV
            Ascend950PR_9599
            SOURCES test_asccomm_roce_950.cpp
            FILTERS asccomm_roce_test_suite.*
        )
        add_asccomm_ut(
            asccomm_ut_asccomm_ascend950pr_9599_AIV_roce_mlx5
            ascend950pr_9599_AIV
            Ascend950PR_9599
            SOURCES test_asccomm_roce_mlx5_950.cpp
            FILTERS AsccommMlx5RoCETestSuite.*
        )
        add_asccomm_ut(
            asccomm_ut_asccomm_ascend950pr_9599_AIV_urma
            ascend950pr_9599_AIV
            Ascend950PR_9599
            SOURCES test_asccomm_urma_950.cpp
            FILTERS ${ASCCOMM_URMA_950_TEST_FILTERS}
        )
        add_asccomm_ut(
            asccomm_ut_asccomm_ascend950pr_9599_AIV_simt_urma
            ascend950pr_9599_AIV
            Ascend950PR_9599
            SOURCES test_asccomm_simt_urma_950.cpp
            FILTERS asccomm_simt_urma_test_suite.*
        )
        target_include_directories(asccomm_ut_asccomm_ascend950pr_9599_AIV_simt_urma
            BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/simt_stub"
        )
        add_asccomm_ut(
            asccomm_ut_asccomm_ascend950pr_9599_AIV_simt_urma_debug
            ascend950pr_9599_AIV
            Ascend950PR_9599
            SOURCES test_asccomm_simt_urma_950.cpp
            FILTERS asccomm_simt_urma_debug_test_suite.*
        )
        target_include_directories(asccomm_ut_asccomm_ascend950pr_9599_AIV_simt_urma_debug
            BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/simt_stub"
        )
        target_compile_definitions(asccomm_ut_asccomm_ascend950pr_9599_AIV_simt_urma_debug
            PRIVATE ASCCOMM_SIMT_UT_DEBUG
        )
    endif()
endforeach()
