# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

cmake_minimum_required(VERSION 3.16)
project(sdma_perftest_regressions LANGUAGES CXX)
enable_testing()
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(cann "$ENV{ASCEND_HOME_PATH}" CACHE PATH "CANN toolkit")
set(hcomm "$ENV{HCOMM_SOURCE_DIR}" CACHE PATH "Matching HCOMM source headers")
if(NOT EXISTS "${cann}/include/acl/acl_rt.h" OR NOT EXISTS "${hcomm}/include/hccl/hccl_res.h")
    message(FATAL_ERROR "Set ASCEND_HOME_PATH and HCOMM_SOURCE_DIR to the matching CANN/HCOMM headers")
endif()
set(sample "${root}/examples/aicpu_ts/aicpu_ts_direct/sdma_perftest")
add_executable(resource_context_test resource_context_test.cc)
target_compile_features(resource_context_test PRIVATE cxx_std_17)
target_compile_definitions(resource_context_test PRIVATE HOST_COMPILE)
target_compile_options(resource_context_test PRIVATE -UNDEBUG -Werror)
target_include_directories(resource_context_test PRIVATE
    "${hcomm}/include" "${cann}/include" "${root}/pkg_inc" "${root}/pkg_inc/hcomm"
    "${root}/include/aicpu_ts" "${sample}/inc" "${sample}/op_host"
    "${sample}/../utils")
add_test(NAME sdma_resource_context COMMAND resource_context_test)

add_executable(cleanup_test cleanup_test.cc)
target_compile_features(cleanup_test PRIVATE cxx_std_17)
target_compile_definitions(cleanup_test PRIVATE HOST_COMPILE)
target_compile_options(cleanup_test PRIVATE -UNDEBUG -Werror -ffunction-sections -fdata-sections)
target_link_options(cleanup_test PRIVATE -Wl,--gc-sections)
target_include_directories(cleanup_test PRIVATE "${hcomm}/include" "${cann}/include"
    "${root}/pkg_inc/hcomm" "${sample}/inc" "${sample}/../utils")
find_package(Threads REQUIRED)
target_link_libraries(cleanup_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
add_test(NAME sdma_cleanup COMMAND cleanup_test)

set_tests_properties(sdma_resource_context sdma_cleanup PROPERTIES TIMEOUT 30)
