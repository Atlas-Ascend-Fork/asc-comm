# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.16.0)
find_package(ASC REQUIRED)
project(asccomm_examples_ccu_prof LANGUAGES CXX ASC)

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

# 被测原语循环次数：run.sh 用 -DCCU_PROF_REPEAT 覆盖，默认 100（编译期宏注入 main.asc/kernel 头）
set(CCU_PROF_REPEAT "100" CACHE STRING "Repeat count of the measured ccu::read loop")
if(NOT CCU_PROF_REPEAT MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "CCU_PROF_REPEAT must be a positive integer")
endif()

# 被测 read 的目的形态：run.sh 用 -DSCENARIO_NUM 覆盖，默认 1
# 1 read(local_addr, remote_addr) mem2mem（探针测时延/带宽）；
# 2 read(ccu_buffer, remote_addr) loop_group 16 并发 clone（LoopGroup trace 事件测带宽）
set(SCENARIO_NUM "1" CACHE STRING "Profiling scenario: 1 read mem2mem, 2 read to ccu_buffer")
if(NOT SCENARIO_NUM MATCHES "^[1-2]$")
    message(FATAL_ERROR "SCENARIO_NUM must be 1 or 2")
endif()

add_executable(ccu_prof_probe
    main.asc
)

target_include_directories(ccu_prof_probe PRIVATE
    # CANN Toolkit头文件（hccl_channel.h 提供 HcclChannelAcquire，ccu_res.h 提供 HcommCcuGetMemToken）
    ${ASCEND_CANN_PACKAGE_PATH}/include
    ${ASCEND_CANN_PACKAGE_PATH}/include/hccl
    ${ASCEND_CANN_PACKAGE_PATH}/include/hcomm/ccu
    ${ASCEND_CANN_PACKAGE_PATH}/asc/include/comm_api
    ${ASCEND_CANN_PACKAGE_PATH}/pkg_inc
    # 样例公共辅助头（ccu_instance.h、ccu_sample_cleanup.h）
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common
    # Kernel header in the same directory as main.asc
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(ccu_prof_probe PRIVATE cxx_std_17)
target_compile_options(ccu_prof_probe PRIVATE
    -Werror
    -fstack-protector-strong
    -fPIE
    -O2
)
set(CMAKE_ASC_ARCHITECTURES "dav-3510" CACHE STRING "CMAKE_ASC_ARCHITECTURES, e.g. dav-3510")
target_compile_options(ccu_prof_probe PRIVATE
    $<$<COMPILE_LANGUAGE:ASC>:--npu-arch=${CMAKE_ASC_ARCHITECTURES}>
)

target_compile_definitions(ccu_prof_probe PRIVATE
    _GLIBCXX_USE_CXX11_ABI=0
    CCU_PROF_REPEAT=${CCU_PROF_REPEAT}
    SCENARIO_NUM=${SCENARIO_NUM}
)
target_link_options(ccu_prof_probe PRIVATE
    -pie
    -Wl,-z,relro
    -Wl,-z,now
    -Wl,-z,noexecstack
    -Wl,-rpath,${ASCEND_CANN_PACKAGE_PATH}/lib64
)
target_link_directories(ccu_prof_probe PRIVATE
    ${ASCEND_CANN_PACKAGE_PATH}/lib64
)
target_link_libraries(ccu_prof_probe PRIVATE
    asccomm_ccu_headers
    hcomm
    asccomm_ccu
    c_sec
    ascendcl
    acl_rt
    ascendc_runtime
    pthread
)
