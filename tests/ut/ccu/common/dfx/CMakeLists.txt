# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

set(ASCCOMM_UT_CCU_COMMON_DFX_BINARY ${CMAKE_CURRENT_BINARY_DIR})

add_library(asccomm_ut_fake_profapi SHARED
    fake_profapi.cc
)
set_target_properties(asccomm_ut_fake_profapi PROPERTIES
    OUTPUT_NAME profapi
    LIBRARY_OUTPUT_DIRECTORY ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)
target_compile_features(asccomm_ut_fake_profapi PRIVATE cxx_std_17)
target_include_directories(asccomm_ut_fake_profapi SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_options(asccomm_ut_fake_profapi PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)

add_library(asccomm_ut_fake_runtime SHARED
    fake_runtime.cc
)
set_target_properties(asccomm_ut_fake_runtime PROPERTIES
    OUTPUT_NAME runtime
    LIBRARY_OUTPUT_DIRECTORY ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)
target_compile_features(asccomm_ut_fake_runtime PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_fake_runtime PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)

add_executable(asccomm_ut_ccu_profiling_broker
    ut_ccu_profiling_broker.cc
)
target_sources(asccomm_ut_ccu_profiling_broker PRIVATE
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc
)
target_include_directories(asccomm_ut_ccu_profiling_broker PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_profiling_broker SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_features(asccomm_ut_ccu_profiling_broker PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_profiling_broker PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_profiling_broker PRIVATE
    intf_llt_pub_basic
    ${CMAKE_DL_LIBS}
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
)

add_executable(asccomm_ut_ccu_profiling_broker_failure_retry
    ut_ccu_profiling_broker_failure_retry.cc
)
target_sources(asccomm_ut_ccu_profiling_broker_failure_retry PRIVATE
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc
)
target_include_directories(asccomm_ut_ccu_profiling_broker_failure_retry PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_profiling_broker_failure_retry SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_features(asccomm_ut_ccu_profiling_broker_failure_retry PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_profiling_broker_failure_retry PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_profiling_broker_failure_retry PRIVATE
    intf_llt_pub_basic
    ${CMAKE_DL_LIBS}
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
)
set_target_properties(asccomm_ut_ccu_profiling_broker_failure_retry PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_profiling_broker_failure_retry
    TASK_NUM 1
    FILTERS ProfilingBrokerFailureRetry.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)

add_executable(asccomm_ut_ccu_profiling_broker_concurrency
    ut_ccu_profiling_broker_concurrency.cc
)
target_sources(asccomm_ut_ccu_profiling_broker_concurrency PRIVATE
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc
)
target_include_directories(asccomm_ut_ccu_profiling_broker_concurrency PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_profiling_broker_concurrency SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_features(asccomm_ut_ccu_profiling_broker_concurrency PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_profiling_broker_concurrency PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_profiling_broker_concurrency PRIVATE
    intf_llt_pub_basic
    ${CMAKE_DL_LIBS}
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
    pthread
)
set_target_properties(asccomm_ut_ccu_profiling_broker_concurrency PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_profiling_broker_concurrency
    TASK_NUM 1
    FILTERS ProfilingBrokerConcurrency.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)

add_executable(asccomm_ut_ccu_profiling_broker_init_race
    ut_ccu_profiling_broker_init_race.cc
)
target_sources(asccomm_ut_ccu_profiling_broker_init_race PRIVATE
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc
)
target_include_directories(asccomm_ut_ccu_profiling_broker_init_race PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_profiling_broker_init_race SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_features(asccomm_ut_ccu_profiling_broker_init_race PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_profiling_broker_init_race PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_profiling_broker_init_race PRIVATE
    intf_llt_pub_basic
    ${CMAKE_DL_LIBS}
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
    pthread
)
set_target_properties(asccomm_ut_ccu_profiling_broker_init_race PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_profiling_broker_init_race
    TASK_NUM 1
    FILTERS ProfilingBrokerInitRace.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)

# 模拟 libasccomm_ccu.so 侧：broker 编进一个 shared library。
add_library(asccomm_ut_ccu_profiling_broker_dso SHARED
    ut_ccu_profiling_broker_dso_side.cc
    ${ASCCOMM_ROOT}/src/ccu/ccu_api/dfx/ccu_profiling.cc
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc
)
set_target_properties(asccomm_ut_ccu_profiling_broker_dso PROPERTIES
    OUTPUT_NAME ccu_profiling_broker_dso
    LIBRARY_OUTPUT_DIRECTORY ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)
target_include_directories(asccomm_ut_ccu_profiling_broker_dso PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_profiling_broker_dso SYSTEM PRIVATE
    ${ASCCOMM_ROOT}/src
    ${ASCCOMM_ROOT}/pkg_inc
    ${ASCCOMM_ROOT}/pkg_inc/hcomm
    ${ASCCOMM_ROOT}/include
    ${ASCEND_CANN_ARCH_DIR}/asc
    ${ASCENDC_DIR}
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_features(asccomm_ut_ccu_profiling_broker_dso PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_profiling_broker_dso PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_profiling_broker_dso PRIVATE
    ${CMAKE_DL_LIBS}
)

# Resolve the same API from an RTLD_LOCAL DSO as the static runtime does.
add_executable(asccomm_ut_ccu_profiling_broker_shared_state
    ut_ccu_profiling_broker_shared_state.cc
)
add_dependencies(asccomm_ut_ccu_profiling_broker_shared_state asccomm_ut_ccu_profiling_broker_dso)
target_include_directories(asccomm_ut_ccu_profiling_broker_shared_state PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_profiling_broker_shared_state SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
)
target_compile_features(asccomm_ut_ccu_profiling_broker_shared_state PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_profiling_broker_shared_state PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_profiling_broker_shared_state PRIVATE
    intf_llt_pub_basic
    ${CMAKE_DL_LIBS}
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
    pthread
)
set_target_properties(asccomm_ut_ccu_profiling_broker_shared_state PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_profiling_broker_shared_state
    TASK_NUM 1
    FILTERS ProfilingBrokerSharedState.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)

add_executable(asccomm_ut_ccu_data_plane_profiling
    ut_ccu_data_plane_profiling.cc
)
target_sources(asccomm_ut_ccu_data_plane_profiling PRIVATE
    ${ASCCOMM_ROOT}/src/ccu/ccu_api/dfx/ccu_profiling.cc
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc
)
target_include_directories(asccomm_ut_ccu_data_plane_profiling PRIVATE
    ${ASCCOMM_ROOT}/src
    ${ASCCOMM_ROOT}/src/ccu
)
target_include_directories(asccomm_ut_ccu_data_plane_profiling SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc
    ${ASCEND_CANN_ARCH_DIR}/asc
    ${ASCCOMM_ROOT}/pkg_inc
    ${ASCCOMM_ROOT}/pkg_inc/hcomm
    ${ASCCOMM_ROOT}/include
)
target_compile_features(asccomm_ut_ccu_data_plane_profiling PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_data_plane_profiling PRIVATE
    -fvisibility=hidden
    -Wall
    -Wextra
    -Werror
)
target_link_libraries(asccomm_ut_ccu_data_plane_profiling PRIVATE
    intf_llt_pub_basic
    ${CMAKE_DL_LIBS}
    asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime
)
set_target_properties(asccomm_ut_ccu_data_plane_profiling PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_data_plane_profiling
    TASK_NUM 1
    FILTERS DataPlaneProfiling.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)
set_target_properties(asccomm_ut_ccu_profiling_broker PROPERTIES
    BUILD_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
    INSTALL_RPATH "${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}"
)

run_llt_test(
    TARGET asccomm_ut_ccu_profiling_broker
    TASK_NUM 1
    FILTERS ProfilingBroker.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY}
)

add_executable(asccomm_ut_ccu_mixed_profiling
    ut_ccu_mixed_profiling.cc
    ${ASCCOMM_ROOT}/src/ccu/experimental/ccu_launch_profiling.cc)
target_include_directories(asccomm_ut_ccu_mixed_profiling PRIVATE
    ${ASCCOMM_ROOT}/src/ccu
    ${ASCCOMM_ROOT}/src/ccu/experimental)
target_include_directories(asccomm_ut_ccu_mixed_profiling SYSTEM PRIVATE
    ${ASCEND_CANN_ARCH_DIR}/include
    ${ASCEND_CANN_ARCH_DIR}/pkg_inc)
target_compile_features(asccomm_ut_ccu_mixed_profiling PRIVATE cxx_std_17)
target_compile_options(asccomm_ut_ccu_mixed_profiling PRIVATE -Wall -Wextra -Werror -fvisibility=hidden)
target_compile_definitions(asccomm_ut_ccu_mixed_profiling PRIVATE
    ASCCOMM_CCU_PROFILING_LIB="$<TARGET_FILE:asccomm_ut_ccu_profiling_broker_dso>")
target_link_libraries(asccomm_ut_ccu_mixed_profiling PRIVATE
    intf_llt_pub_basic asccomm_ut_ccu_profiling_broker_dso asccomm_ut_fake_profapi
    asccomm_ut_fake_runtime ${CMAKE_DL_LIBS} pthread)
run_llt_test(
    TARGET asccomm_ut_ccu_mixed_profiling
    TASK_NUM 1
    FILTERS MixedProfiling.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY})

add_library(ccu_early_owner SHARED
    ${ASCCOMM_ROOT}/src/ccu/common/dfx/ccu_profiling_broker.cc)
add_executable(asccomm_ut_ccu_early_profiling
    ut_ccu_early_profiling.cc
    ${ASCCOMM_ROOT}/src/ccu/experimental/ccu_launch_profiling.cc)
foreach(target ccu_early_owner asccomm_ut_ccu_early_profiling)
    target_include_directories(${target} PRIVATE ${ASCCOMM_ROOT}/src/ccu
        ${ASCCOMM_ROOT}/src/ccu/experimental ${ASCEND_CANN_ARCH_DIR}/include ${ASCEND_CANN_ARCH_DIR}/pkg_inc)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_definitions(${target} PRIVATE ASCCOMM_CCU_EARLY_PROFILING)
    target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS} pthread)
endforeach()
add_dependencies(asccomm_ut_ccu_early_profiling ccu_early_owner)
target_compile_definitions(asccomm_ut_ccu_early_profiling PRIVATE
    ASCCOMM_CCU_PROFILING_LIB="$<TARGET_FILE:ccu_early_owner>")
target_link_libraries(asccomm_ut_ccu_early_profiling PRIVATE intf_llt_pub_basic asccomm_ut_fake_profapi)
run_llt_test(
    TARGET asccomm_ut_ccu_early_profiling
    TASK_NUM 1
    FILTERS EarlyProfiling.*
    RUNTIME_DIRS ${ASCCOMM_UT_CCU_COMMON_DFX_BINARY})
