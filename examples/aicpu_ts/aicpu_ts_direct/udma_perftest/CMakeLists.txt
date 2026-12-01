# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.16.0)

project(asccomm_custom_udma_perftest LANGUAGES CXX)

set(ASCCOMM_CUSTOM_OPS_INCLUDE_LIST
    ${HCOMM_POD_INCLUDE_DIRS}
    ${CMAKE_CURRENT_SOURCE_DIR}/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/../utils

    # CANN Toolkit头文件
    ${ASCEND_CANN_PACKAGE_PATH}/include
    ${ASCEND_CANN_PACKAGE_PATH}/include/hccl
    ${ASCEND_CANN_PACKAGE_PATH}/asc/include/comm_api/aicpu_ts
    ${ASCEND_CANN_PACKAGE_PATH}/asc/include/comm_api/cpu_ts
    ${ASCEND_CANN_PACKAGE_PATH}/pkg_inc
    ${ASCEND_CANN_PACKAGE_PATH}/pkg_inc/base  # log_weak.h 内部以 "dlog_pub.h" 引用
    ${HCOMM_SOURCE_DIR}/include
)

# Host 动态链接库
add_library(asccomm_custom_udma_perftest SHARED op_host/udma_perftest.cc)
# 明确指定host库使用CXX编译
set_target_properties(asccomm_custom_udma_perftest PROPERTIES LINKER_LANGUAGE CXX)
target_include_directories(asccomm_custom_udma_perftest PRIVATE
    ${ASCCOMM_CUSTOM_OPS_INCLUDE_LIST}
)
target_compile_options(asccomm_custom_udma_perftest PRIVATE
    -U_FORTIFY_SOURCE
    -Werror
    -fno-common
    -fno-strict-aliasing
    -pipe
    -g -O0
    -std=c++17
    -fstack-protector-all
)
target_compile_definitions(asccomm_custom_udma_perftest PRIVATE
    _GLIBCXX_USE_CXX11_ABI=0
    -DHOST_COMPILE
    ${ASCCOMM_SOURCE_COMPILE_DEFINITION}
)
target_link_options(asccomm_custom_udma_perftest PRIVATE
    -Wl,-z,relro
    -Wl,-z,now
    -Wl,-z,noexecstack
)
target_link_directories(asccomm_custom_udma_perftest PRIVATE
    ${ASCEND_CANN_PACKAGE_PATH}/lib64
    ${ASCEND_CANN_PACKAGE_PATH}/asc/lib64
)
target_link_libraries(asccomm_custom_udma_perftest PRIVATE
    hcomm
    "${ASCCOMM_CPU_LIBRARY}"
    c_sec
    unified_dlog

    profapi
    ascendalog
    ascendcl
    runtime
    error_manager
    ascend_dump
)
install(TARGETS asccomm_custom_udma_perftest
    LIBRARY DESTINATION ${CUSTOM_OPS_OPP_LIB_PATH}
    COMPONENT hccl
)
install(FILES
    inc/asccomm_custom_udma_perftest.h
    DESTINATION ${CUSTOM_OPS_OPP_INC_PATH}
    COMPONENT hccl
)

if(KERNEL_MODE)
    # AICPU Kernel 动态链接库
    add_library(custom_udma_perftest_kernel SHARED op_kernel_aicpu/aicpu_kernel.cc)
    target_include_directories(custom_udma_perftest_kernel PRIVATE
        ${ASCCOMM_CUSTOM_OPS_INCLUDE_LIST}
    )
    target_compile_definitions(custom_udma_perftest_kernel PRIVATE
        -DAICPU_COMPILE
        ${ASCCOMM_SOURCE_COMPILE_DEFINITION}
    )
    target_compile_options(custom_udma_perftest_kernel PRIVATE
        -g
        -O0
    )
    # Runtime/HCOMM provides the device-side dependencies; do not embed build-host paths.
    set_target_properties(custom_udma_perftest_kernel PROPERTIES SKIP_BUILD_RPATH TRUE)
    target_link_directories(custom_udma_perftest_kernel PRIVATE
        ${ASCEND_CANN_PACKAGE_PATH}/lib64/device/lib64
        ${ASCEND_CANN_PACKAGE_PATH}/devlib/device
    )
    target_link_libraries(custom_udma_perftest_kernel PRIVATE
        ${ASCCOMM_DATA_PLANE_LIBRARY}
        ${HCOMM_POD_DEVICE_LIBRARY}
        ascend_hal
    )

    # 打包：AICPU Kernel tar 包
    cann_pack_targets_and_files(
        OUTPUT_TARGET "package_aicpu_asccomm_custom_udma_perftest"
        OUTPUT "aicpu_asccomm_custom_udma_perftest.tar.gz"
        TARGETS custom_udma_perftest_kernel
        MANIFEST "bin_hash.cfg"
        TAR_ROOT_DIR "aicpu_kernels_device"
    )

    # 对 AICPU Kernel tar 包签名，设备侧加载流程要求使用签名包。
    add_cann_sign_file(
        INPUT "aicpu_asccomm_custom_udma_perftest.tar.gz"
        CONFIG ${CMAKE_CURRENT_SOURCE_DIR}/scripts/asccomm_custom_udma_perftest_aicpu_check_cfg.xml
        VERSION "9.2.0"
        RESULT_VAR "sign_aicpu_asccomm_custom_udma_perftest_result"
        DEPENDS package_aicpu_asccomm_custom_udma_perftest
    )

    # 注册签名目标，确保设备构建阶段产出签名包。
    register_custom_aicpu_target(sign_aicpu_asccomm_custom_udma_perftest)
else()
    # 安装
    file(RELATIVE_PATH _custom_ops_binary_subdir "${CMAKE_BINARY_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    set(_signed_aicpu_package
        "${BUILD_DEVICE_DIR}/${_custom_ops_binary_subdir}/signatures_aicpu_asccomm_custom_udma_perftest_tar_gz/aicpu_asccomm_custom_udma_perftest.tar.gz"
    )
    if(NOT EXISTS "${_signed_aicpu_package}")
        set(_signed_aicpu_package "${BUILD_DEVICE_DIR}/signatures/aicpu_asccomm_custom_udma_perftest.tar.gz")
    endif()
    install(FILES
        ${_signed_aicpu_package}
        DESTINATION ${CUSTOM_OPS_OPP_AICPU_KERNEL_PATH}
        COMPONENT hccl
    )
    install(FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/op_kernel_aicpu/libcustom_udma_perftest_kernel.json
        DESTINATION ${CUSTOM_OPS_OPP_AICPU_CONFIG_PATH}
        COMPONENT hccl
    )
endif()
