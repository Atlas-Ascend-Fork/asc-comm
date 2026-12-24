# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.16)

set(CMAKE_ASC_ARCHITECTURES "dav-3510" CACHE STRING "NPU architecture: dav-3510 (Ascend 950PR/950DT) or dav-9201 (Ascend 960DT)")

find_package(ASC REQUIRED)
project(asccomm_work_queue LANGUAGES ASC CXX)

add_executable(asccomm_work_queue
    asccomm_work_queue.asc
)

option(ASCCOMM_EXAMPLE_AUTO_POLL_CQ "Drain on the final inline write" OFF)
target_compile_definitions(asccomm_work_queue PRIVATE ASCCOMM_EXAMPLE_AUTO_POLL_CQ=$<BOOL:${ASCCOMM_EXAMPLE_AUTO_POLL_CQ}>)

set_target_properties(asccomm_work_queue PROPERTIES
    LINKER_LANGUAGE ASC
)

target_include_directories(asccomm_work_queue PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    $ENV{ASCEND_HOME_PATH}/asc/include/comm_api/aicore
)

target_link_directories(asccomm_work_queue PRIVATE
    $ENV{ASCEND_HOME_PATH}/lib64
    $ENV{ASCEND_HOME_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux/lib64
)

target_link_libraries(asccomm_work_queue PRIVATE
    hcomm
    hccl
)

target_compile_options(asccomm_work_queue PRIVATE
    $<$<COMPILE_LANGUAGE:ASC>:--npu-arch=${CMAKE_ASC_ARCHITECTURES}>
)
