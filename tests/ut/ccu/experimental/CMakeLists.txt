#[[
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
]]

set(ASCCOMM_UT_CCU_EXPERIMENTAL_BINARY ${CMAKE_CURRENT_BINARY_DIR})

add_executable(asccomm_ut_ccu_launch_profiling
    ut_ccu_launch_profiling.cc
    ${ASCCOMM_ROOT}/src/ccu/experimental/ccu_launch_profiling.cc
    ${ASCCOMM_ROOT}/src/ccu/experimental/ccu_runtime.cpp
    ${ASCCOMM_ROOT}/src/ccu/experimental/ccu_runtime_backend.cpp
)
target_include_directories(asccomm_ut_ccu_launch_profiling PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
    ${ASCCOMM_ROOT}/src/ccu/experimental
    ${ASCCOMM_ROOT}/include
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
    ${ASCCOMM_ROOT}/pkg_inc
)
target_include_directories(asccomm_ut_ccu_launch_profiling SYSTEM PRIVATE
    ${ASCCOMM_CANN_BASE_INCLUDE_DIRS}
    ${ASCCOMM_CANN_HEADER_DIRS}
)
add_dependencies(asccomm_ut_ccu_launch_profiling asccomm_ut_ccu_profiling_broker_dso)
target_compile_definitions(asccomm_ut_ccu_launch_profiling PRIVATE
    ASCCOMM_CCU_PROFILING_LIB="$<TARGET_FILE:asccomm_ut_ccu_profiling_broker_dso>")
target_compile_features(asccomm_ut_ccu_launch_profiling PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_launch_profiling PRIVATE
    -Wall -Wextra -Werror
)
target_link_libraries(asccomm_ut_ccu_launch_profiling PRIVATE
    intf_llt_pub_basic
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
    ${CMAKE_DL_LIBS}
)
set_target_properties(asccomm_ut_ccu_launch_profiling PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}:${ASCCOMM_UT_CCU_EXPERIMENTAL_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}:${ASCCOMM_UT_CCU_EXPERIMENTAL_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_launch_profiling
    TASK_NUM 1
    FILTERS CcuLaunchProfiling.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY} ${ASCCOMM_UT_CCU_EXPERIMENTAL_BINARY}
)
