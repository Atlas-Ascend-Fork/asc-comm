# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
cmake_minimum_required(VERSION 3.18)
option(ABW_ENABLE_CANN "Enable Runtime and HCOMM (Linux, CANN Toolkit)" OFF)
option(ABW_ENABLE_DIRECT "Build SIMT and MTE kernels" ${ABW_ENABLE_CANN})
option(ABW_ENABLE_NBI "Build AIV UB_CTP and work queue kernels" ${ABW_ENABLE_CANN})
option(ABW_ENABLE_CCU "Build CCU direct backend" ${ABW_ENABLE_CANN})
option(ABW_ENABLE_AICPU_TS "Include AICPU_TS in CANN builds" ON)
set(ASCEND_CANN_PACKAGE_PATH "$ENV{ASCEND_HOME_PATH}" CACHE PATH "CANN installation")
set(CMAKE_ASC_ARCHITECTURES dav-3510 CACHE STRING "Ascend device architecture")
set(ABW_CANN_VERSION "offline")
if((ABW_ENABLE_NBI OR ABW_ENABLE_CCU OR ABW_ENABLE_DIRECT) AND NOT ABW_ENABLE_CANN)
  message(FATAL_ERROR "Device backends require ABW_ENABLE_CANN=ON")
endif()
if(ABW_ENABLE_DIRECT OR ABW_ENABLE_NBI OR ABW_ENABLE_CCU)
  find_package(ASC REQUIRED)
  project(ascbandwidth VERSION 1.0.0 LANGUAGES CXX ASC)
else()
  project(ascbandwidth VERSION 1.0.0 LANGUAGES CXX)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_library(abw_core STATIC
  src/backends/registry.cpp
  src/execution/scheduler.cpp
  src/test_settings.cpp
  src/common/plan.cpp
  src/common/environment.cpp
  src/output/output.cpp
  src/output/csv_output.cpp
  src/output/json_output.cpp
  src/testcases/testcase.cpp
  src/testcases/testcases.cpp
  src/testcases/host.cpp
  src/testcases/local.cpp
  src/testcases/p2p.cpp
  src/testcases/queue.cpp
  src/testcases/multi.cpp
  src/testcases/latency.cpp
  src/testcases/comparison.cpp
  src/planner/planner.cpp
  src/planner/topology.cpp
  src/measurement/statistics.cpp)
target_include_directories(abw_core PUBLIC
  ${CMAKE_CURRENT_BINARY_DIR} src src/common src/output src/testcases src/resource src/backends
  src/backends/aicore/common src/backends/aicore/direct src/backends/ccu)
target_compile_options(abw_core PRIVATE -Wall -Wextra -Wpedantic)
add_executable(ascbandwidth src/ascbandwidth.cpp src/execution/runner.cpp)
target_link_libraries(ascbandwidth PRIVATE abw_core)
target_compile_options(ascbandwidth PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>)
include(cmake/cann.cmake)
configure_file(src/ascbandwidth_version.h.in ascbandwidth_version.h @ONLY)
install(TARGETS ascbandwidth RUNTIME DESTINATION bin)
install(FILES LICENSE README.md README_en.md NOTICE.md NOTICE_en.md CHANGELOG.md CHANGELOG_en.md DESTINATION share/ascbandwidth)
install(DIRECTORY docs DESTINATION share/ascbandwidth)
include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
