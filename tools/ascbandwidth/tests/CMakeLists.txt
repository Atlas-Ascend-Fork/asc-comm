# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
add_library(abw_queue_capacity OBJECT ut/queue_capacity_test.cpp)
target_include_directories(abw_queue_capacity PRIVATE ../src/backends/aicore/common)
add_executable(abw_scheduler ut/scheduler_test.cpp)
target_link_libraries(abw_scheduler PRIVATE abw_core)
add_test(NAME scheduler COMMAND abw_scheduler)
add_executable(abw_statistics ut/statistics_test.cpp)
target_link_libraries(abw_statistics PRIVATE abw_core)
target_compile_options(abw_statistics PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME statistics COMMAND abw_statistics)
add_executable(abw_ts_schedule ../src/backends/aicpu_ts/test_schedule.cpp)
add_test(NAME ts_schedule COMMAND abw_ts_schedule)
if(ABW_ENABLE_CANN)
  # Compile the real process runner with SDK declarations but no device libraries.
  add_executable(abw_workers ut/worker_test.cpp ../src/execution/runner.cpp ../src/execution/scheduler.cpp ../src/backends/registry.cpp
                 ../src/common/plan.cpp ../src/measurement/statistics.cpp)
  target_include_directories(abw_workers PRIVATE ../src ../src/common ../src/backends)
  target_include_directories(abw_workers SYSTEM PRIVATE ${cann}/include ${cann}/include/hccl)
  target_compile_definitions(abw_workers PRIVATE ABW_ENABLE_CANN ABW_ENABLE_DIRECT ABW_ENABLE_NBI _GLIBCXX_USE_CXX11_ABI=0)
  target_link_libraries(abw_workers PRIVATE pthread)
  add_test(NAME workers COMMAND abw_workers)
  set_tests_properties(workers PROPERTIES TIMEOUT 30)
endif()
if(ABW_ENABLE_NBI)
  add_executable(abw_channel ut/channel_test.cpp)
  target_include_directories(abw_channel PRIVATE ../src/resource ../src/common ../src ../src/backends)
  target_include_directories(abw_channel SYSTEM PRIVATE ${cann}/include ${cann}/include/hccl)
  target_compile_definitions(abw_channel PRIVATE _GLIBCXX_USE_CXX11_ABI=0)
  add_test(NAME channel COMMAND abw_channel)
endif()
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
add_test(NAME cli COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/ut/test_cli.py
         $<TARGET_FILE:ascbandwidth> $<TARGET_FILE:abw_statistics>)
set_tests_properties(cli PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" TIMEOUT 300)

if(ABW_ENABLE_CANN AND ABW_ENABLE_AICPU_TS)
  add_test(NAME ts_package COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/package/test_ts_package.py
           ${CMAKE_COMMAND})
endif()

if(UNIX)
  add_test(NAME ts_deploy COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/package/test_deploy.py)
endif()
