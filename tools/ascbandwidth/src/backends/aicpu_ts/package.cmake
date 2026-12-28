# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

# Follow the CANN perftest bin_hash.cfg format. Emit only a staging archive.
cmake_minimum_required(VERSION 3.18)
if(NOT EXISTS "${KERNEL}" OR NOT IS_ABSOLUTE "${KERNEL}")
    message(FATAL_ERROR "Expected an absolute path to the built TS kernel")
endif()
set(name libascbandwidth_ts.so)
get_filename_component(input_name "${KERNEL}" NAME)
if(NOT input_name STREQUAL name)
    message(FATAL_ERROR "Expected the kernel file ${name}")
endif()
set(dir aicpu_kernels_device)
set(archive aicpu_ascbandwidth_ts.tar.gz)
string(RANDOM LENGTH 16 suffix)
set(stage "${CMAKE_CURRENT_BINARY_DIR}/abw-stage-${suffix}")
file(MAKE_DIRECTORY "${stage}/${dir}")
configure_file("${KERNEL}" "${stage}/${dir}/${name}" COPYONLY)
file(SHA256 "${stage}/${dir}/${name}" digest)
file(WRITE "${stage}/${dir}/bin_hash.cfg" "${name}=${digest}\n")
find_program(ABW_TAR NAMES gtar tar REQUIRED)
# Repacking an unchanged kernel must not require replacing a deployed package.
execute_process(COMMAND "${ABW_TAR}" --sort=name --mtime=@0 --mode=750 --owner=0 --group=0 --numeric-owner
    -czf "${archive}" "${dir}" WORKING_DIRECTORY "${stage}" RESULT_VARIABLE rc)
if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "Cannot create TS package. Use GNU tar. Staging directory: ${stage}")
endif()
file(RENAME "${stage}/${archive}" "${CMAKE_CURRENT_BINARY_DIR}/${archive}")
file(REMOVE_RECURSE "${stage}")
message(STATUS "Unsigned staging archive: ${CMAKE_CURRENT_BINARY_DIR}/${archive} (kernel SHA256 ${digest}). No installation performed.")
