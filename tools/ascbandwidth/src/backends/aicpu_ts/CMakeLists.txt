# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
set(cann "${ASCEND_CANN_PACKAGE_PATH}")
if(NOT cann)
    set(cann "$ENV{ASCEND_HOME_PATH}")
endif()
set(device_lib "${cann}/devlib/device")
set(asc_api "${cann}/asc/include/comm_api")

if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(ts_cxx "${CMAKE_CXX_COMPILER}")
else()
    set(ts_cxx "${cann}/toolkit/toolchain/hcc/bin/aarch64-target-linux-gnu-g++")
endif()

foreach(required IN ITEMS "${ts_cxx}" "${asc_api}/aicpu_ts/asccomm/asccomm_primitives.h"
    "${cann}/pkg_inc/hcomm/hcomm_res_entity_defs.h"
    "${cann}/include/driver/ascend_hal.h" "${device_lib}/libasccomm_aicpu.so"
    "${device_lib}/libascend_hal.so" "${cann}/lib64/device/lib64/libasccomm_aicpu.so")
    if(NOT EXISTS "${required}")
        message(FATAL_ERROR "AICPU_TS missing dependency ${required}. Disable ABW_ENABLE_AICPU_TS or use a compatible CANN package.")
    endif()
endforeach()

set(kernel_so "${CMAKE_CURRENT_BINARY_DIR}/libascbandwidth_ts.so")
set(kernel_json "${CMAKE_CURRENT_BINARY_DIR}/libascbandwidth_ts.json")
configure_file(libascbandwidth_ts.json "${kernel_json}" COPYONLY)
file(READ "${kernel_json}" ts_descriptor)
string(REPLACE "CUSTAICPUKernel" "AICPUKernel" ts_standard_descriptor "${ts_descriptor}")
set(standard_json "${CMAKE_CURRENT_BINARY_DIR}/standard/libascbandwidth_ts.json")
file(GENERATE OUTPUT "${standard_json}" CONTENT "${ts_standard_descriptor}")
add_custom_command(OUTPUT "${kernel_so}"
    COMMAND "${ts_cxx}" -std=c++17 -O2 -D_GLIBCXX_USE_CXX11_ABI=0
        -fPIC -fvisibility=hidden -fstack-protector-strong -fno-exceptions -fno-rtti
        -shared -Wl,--as-needed,-z,defs,-z,relro,-z,now,-z,noexecstack
        -isystem "${cann}/include" -isystem "${cann}/include/hcomm"
        -isystem "${cann}/pkg_inc" -isystem "${asc_api}/aicpu_ts"
        "${CMAKE_CURRENT_SOURCE_DIR}/kernel.cpp" "-L${device_lib}" -lasccomm_aicpu -lascend_hal -o "${kernel_so}"
    DEPENDS kernel.cpp compat.h kernel_args.h schedule.h "${cann}/pkg_inc/hcomm/hcomm_res_entity_defs.h"
        "${asc_api}/aicpu_ts/asccomm/asccomm_primitives.h" "${device_lib}/libasccomm_aicpu.so"
        "${device_lib}/libascend_hal.so"
    VERBATIM)
add_custom_target(abw_ts_kernel DEPENDS "${kernel_so}")

add_library(abw_aicpu_ts STATIC aicpu_ts.cpp)
add_dependencies(abw_aicpu_ts abw_ts_kernel)
target_compile_features(abw_aicpu_ts PRIVATE cxx_std_17)
target_compile_definitions(abw_aicpu_ts PRIVATE _GLIBCXX_USE_CXX11_ABI=0)
target_include_directories(abw_aicpu_ts PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_SOURCE_DIR}/../../common" "${CMAKE_CURRENT_SOURCE_DIR}/../.." "${CMAKE_CURRENT_SOURCE_DIR}/../../resource")
target_include_directories(abw_aicpu_ts SYSTEM PRIVATE "${cann}/include")
target_link_libraries(abw_aicpu_ts PUBLIC "${cann}/lib64/libhccl.so"
    "${cann}/lib64/libhcomm.so" "${cann}/lib64/libascendcl.so" "${cann}/lib64/libc_sec.so")

install(FILES "${kernel_so}" "${kernel_json}" DESTINATION bin/aicpu_ts)
install(FILES "${standard_json}" DESTINATION bin/aicpu_ts/standard)
install(FILES "${PROJECT_SOURCE_DIR}/scripts/deploy_aicpu_ts.py" DESTINATION share/ascbandwidth/scripts)

# Explicit packaging only. Normal builds and installation never alter the Toolkit.
add_custom_target(abw_ts_package
    COMMAND "${CMAKE_COMMAND}" "-DKERNEL=${kernel_so}" -P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    VERBATIM)
add_dependencies(abw_ts_package abw_ts_kernel)
