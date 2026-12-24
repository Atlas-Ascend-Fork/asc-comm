# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.16)

set(CMAKE_ASC_ARCHITECTURES "dav-3510" CACHE STRING "NPU architecture: dav-3510 (Ascend 950PR/950DT) or dav-9201 (Ascend 960DT)")

find_package(ASC REQUIRED)
project(simt_work_queue_api_perf LANGUAGES ASC CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_source_files_properties(op_kernel.cpp PROPERTIES LANGUAGE ASC)

add_executable(simt_work_queue_api_perf
    simt_work_queue_api_perf.asc
    op_kernel.cpp
)

set_target_properties(simt_work_queue_api_perf PROPERTIES
    LINKER_LANGUAGE ASC
)

# asc-comm 仓库根目录（本示例位于 <repo>/examples/aicore/asccomm_work_queue/04_simt_asccomm_work_queue_perf）
get_filename_component(ASC_COMM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)

# asccomm内核侧头文件目录（包含asccomm/asccomm.h与asccomm_work_queue/...），按优先级查找：
#   1. cmake -DASC_COMM_INCLUDE=<dir> 手动指定
#   2. CANN内已安装asc-comm补丁（$ASCEND_HOME_PATH/asc/include/comm_api/aicore/asccomm/asccomm.h）
#   3. 仓内构建产物（先在仓库根目录执行 ./build.sh 得到 build/package/asc-comm/payload/...）
set(ASC_COMM_INCLUDE "" CACHE PATH "Directory containing asccomm/asccomm.h")
if(NOT ASC_COMM_INCLUDE)
    if(EXISTS "$ENV{ASCEND_HOME_PATH}/asc/include/comm_api/aicore/asccomm/asccomm.h")
        set(ASC_COMM_INCLUDE "$ENV{ASCEND_HOME_PATH}/asc/include/comm_api/aicore")
        message(STATUS "asccomm headers: from installed CANN patch")
    elseif(EXISTS "${ASC_COMM_ROOT}/build/package/asc-comm/payload/asc/include/comm_api/aicore/asccomm/asccomm.h")
        set(ASC_COMM_INCLUDE "${ASC_COMM_ROOT}/build/package/asc-comm/payload/asc/include/comm_api/aicore")
        message(STATUS "asccomm headers: from repo build output ${ASC_COMM_INCLUDE}")
    else()
        message(FATAL_ERROR
            "找不到 asccomm/asccomm.h。请任选其一：\n"
            "  1) 在仓库根目录执行 ./build.sh 生成 build/package 产物；\n"
            "  2) 将asc-comm补丁安装进CANN；\n"
            "  3) cmake -DASC_COMM_INCLUDE=<包含asccomm/asccomm.h的目录>")
    endif()
endif()

target_include_directories(simt_work_queue_api_perf PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    ${ASC_COMM_INCLUDE}
    $ENV{ASCEND_HOME_PATH}/asc/include/comm_api/aicore
    $ENV{ASCEND_HOME_PATH}/asc/include/comm_api
    $ENV{ASCEND_HOME_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux/pkg_inc
    $ENV{ASCEND_HOME_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux/include
    $ENV{ASCEND_HOME_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux/include/hcomm
)

target_link_directories(simt_work_queue_api_perf PRIVATE
    $ENV{ASCEND_HOME_PATH}/lib64
    $ENV{ASCEND_HOME_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux/lib64
)

# 部分 CANN 版本由 libhcomm 直接导出 HCCL 接口，仅在当前安装提供独立库时追加链接。
target_link_libraries(simt_work_queue_api_perf PRIVATE hcomm ${CMAKE_DL_LIBS})
if(EXISTS "$ENV{ASCEND_HOME_PATH}/lib64/libhccl.so" OR
   EXISTS "$ENV{ASCEND_HOME_PATH}/${CMAKE_SYSTEM_PROCESSOR}-linux/lib64/libhccl.so")
    target_link_libraries(simt_work_queue_api_perf PRIVATE hccl)
endif()
target_link_libraries(simt_work_queue_api_perf PRIVATE ascendcl)

target_compile_options(simt_work_queue_api_perf PRIVATE
    $<$<COMPILE_LANGUAGE:ASC>:--npu-arch=${CMAKE_ASC_ARCHITECTURES}>
    $<$<COMPILE_LANGUAGE:ASC>:--cce-auto-infer-kernel-type=false>
)

# 环境兼容：Ubuntu 24.10+/26.04（glibc >= 2.42）的 bits/floatn.h 检测到 __clang__ 后
# 会无条件启用 __float128/__mode__(__TC__)，而ASC设备编译目标不支持，导致编译失败
# （报错 "unsupported machine mode __TC__"）。预定义这两个宏让glibc特性探测判定
# “编译器不支持Float128”从而跳过该分支。只影响glibc头文件的探测结果，不影响代码生成。
target_compile_options(simt_work_queue_api_perf PRIVATE
    $<$<COMPILE_LANGUAGE:ASC>:-D__INTEL_LLVM_COMPILER>
    $<$<COMPILE_LANGUAGE:ASC>:-DSYCL_LANGUAGE_VERSION=1>
)
