# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

add_executable(asccomm_ut_cpu_primitives test_asccomm_cpu_primitives.cc)
target_include_directories(asccomm_ut_cpu_primitives PRIVATE ${ASCCOMM_ROOT}/include/cpu_ts)
target_compile_features(asccomm_ut_cpu_primitives PRIVATE cxx_std_17)
target_link_libraries(asccomm_ut_cpu_primitives PRIVATE intf_llt_pub_basic dl pthread)
target_link_options(asccomm_ut_cpu_primitives PRIVATE
    -Wl,--wrap=dlopen
    -Wl,--wrap=dlsym
    -Wl,--wrap=dlclose
)
run_llt_test(TARGET asccomm_ut_cpu_primitives TASK_NUM 1 FILTERS AsccommCpuPrimitivesTest.*)
