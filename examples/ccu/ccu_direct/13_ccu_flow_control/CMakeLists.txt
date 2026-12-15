# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.16.0)
find_package(ASC REQUIRED)
project(asccomm_examples_ccu_flow_control LANGUAGES CXX ASC)

set(SCENARIO_NUM "1" CACHE STRING "Flow control scenario: 1 control-flow macros + local notify, 2 config-based loop, 3 call_func function block, 4 variable comparison (dav-9201 only)")
if(NOT SCENARIO_NUM MATCHES "^[1-4]$")
    message(FATAL_ERROR "SCENARIO_NUM must be 1, 2, 3, or 4")
endif()

if(NOT DEFINED ASCEND_CANN_PACKAGE_PATH)
    if(DEFINED ENV{ASCEND_HOME_PATH})
        set(ASCEND_CANN_PACKAGE_PATH $ENV{ASCEND_HOME_PATH})
    elseif(DEFINED ENV{ASCEND_OPP_PATH})
        get_filename_component(ASCEND_CANN_PACKAGE_PATH "$ENV{ASCEND_OPP_PATH}/.." ABSOLUTE)
    else()
        message(FATAL_ERROR "ASCEND_CANN_PACKAGE_PATH or ASCEND_HOME_PATH must be set")
    endif()
endif()

find_package(asccomm REQUIRED)

add_executable(ccu_flow_control
    main.asc
)

target_include_directories(ccu_flow_control PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common
    # Kernel header in the same directory as main.asc
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${ASCEND_CANN_PACKAGE_PATH}/asc/include/comm_api
    ${ASCEND_CANN_PACKAGE_PATH}/include
    ${ASCEND_CANN_PACKAGE_PATH}/include/hccl
    ${ASCEND_CANN_PACKAGE_PATH}/include/hcomm/ccu
    ${ASCEND_CANN_PACKAGE_PATH}/pkg_inc
)

target_compile_features(ccu_flow_control PRIVATE cxx_std_17)
target_compile_options(ccu_flow_control PRIVATE
    -Werror
    -fstack-protector-strong
    -fPIE
    -O2
)
set(CMAKE_ASC_ARCHITECTURES "dav-3510" CACHE STRING "CMAKE_ASC_ARCHITECTURES, e.g. dav-3510")
target_compile_options(ccu_flow_control PRIVATE
    $<$<COMPILE_LANGUAGE:ASC>:--npu-arch=${CMAKE_ASC_ARCHITECTURES}>
)

target_compile_definitions(ccu_flow_control PRIVATE
    _GLIBCXX_USE_CXX11_ABI=0
    SCENARIO_NUM=${SCENARIO_NUM}
)
# 场景4（variable间比较）仅 dav-9201 支持：CMake 侧完成字符串比较，
# 代码侧仅消费布尔宏，避免在 #if 中比较架构字符串 token
if(CMAKE_ASC_ARCHITECTURES STREQUAL "dav-9201")
    target_compile_definitions(ccu_flow_control PRIVATE ASC_ARCH_DAV_9201=1)
endif()
target_link_options(ccu_flow_control PRIVATE
    -pie
    -Wl,-z,relro
    -Wl,-z,now
    -Wl,-z,noexecstack
)
target_link_directories(ccu_flow_control PRIVATE
    ${ASCEND_CANN_PACKAGE_PATH}/lib64
)
target_link_libraries(ccu_flow_control PRIVATE
    asccomm_ccu_headers
    -Wl,--no-as-needed
    hcomm
    asccomm_ccu
    -Wl,--as-needed
    c_sec
    ascendcl
    acl_rt
    ascendc_runtime
    pthread
)
