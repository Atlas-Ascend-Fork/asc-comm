#!/usr/bin/env bash
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
set -euo pipefail

SCRIPT_DIR=$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")
INSTALL_PATH=""
TEST_TYPE="all"
MEMORY_TYPE="device"
TARGET="peer"
MIN_EXP=3
MAX_EXP=17
WARMUP=100
LOOP=1000
DRAIN=0
PERF_ARGS=()

usage() {
    echo "Run AICPU SDMA local performance sample"
    echo "Usage: bash run.sh --install-path=<PATH> [options]"
    echo "  --install-path=<PATH>  CANN installation path (required)"
    echo "  -t, --test-type <type> copy|reduce|all (default: all)"
    echo "  --memory-type <type>    device|host (default: device)"
    echo "  --target <type>        local|peer|mte, only for host memory (default: peer)"
    echo "  --exponent-range <min> <max> Payload size range, 2^min to 2^max bytes (exponents 2..28, default: 3 17)"
    echo "  --warmup <count>       Warmup iterations per data point (default: 100)"
    echo "  --loop-count <count>   Timed iterations per data point (default: 1000)"
    echo "  --drain                 Include completion wait and report bandwidth (default: off)"
    echo "  -h, --help             Show this help"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --install-path=*)
            INSTALL_PATH="${1#*=}"
            shift
            ;;
        -t|--test-type)
            [ $# -ge 2 ] || { usage; exit 1; }
            TEST_TYPE="$2"
            shift 2
            ;;
        --memory-type)
            [ $# -ge 2 ] || { usage; exit 1; }
            MEMORY_TYPE="$2"
            shift 2
            ;;
        --target)
            [ $# -ge 2 ] || { usage; exit 1; }
            TARGET="$2"
            shift 2
            ;;
        --exponent-range)
            [ $# -ge 3 ] || { usage; exit 1; }
            MIN_EXP="$2"
            MAX_EXP="$3"
            shift 3
            ;;
        --warmup)
            [ $# -ge 2 ] || { usage; exit 1; }
            WARMUP="$2"
            shift 2
            ;;
        --loop-count)
            [ $# -ge 2 ] || { usage; exit 1; }
            LOOP="$2"
            shift 2
            ;;
        --drain)
            DRAIN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage
            exit 1
            ;;
    esac
done

[ -n "${INSTALL_PATH}" ] || { usage; exit 1; }
case "${TEST_TYPE}" in
    copy|reduce|all) ;;
    *) echo "Invalid test type: ${TEST_TYPE}" >&2; exit 1 ;;
esac
case "${MEMORY_TYPE}" in
    device|host) ;;
    *) echo "Invalid memory type: ${MEMORY_TYPE}" >&2; exit 1 ;;
esac
case "${TARGET}" in
    local|peer|mte) ;;
    *) echo "Invalid target: ${TARGET}" >&2; exit 1 ;;
esac

source "${INSTALL_PATH}/cann/set_env.sh"
cd "${SCRIPT_DIR}/.."
bash build.sh --vendor=cust --ops=sdma_perftest_aicpu \
    --custom_ops_path="${SCRIPT_DIR}"
"./build_out/cann-custom_sdma_perftest_aicpu_linux-$(uname -m).run" \
    --install --install-path="${INSTALL_PATH}" --quiet

# AICPU only loads packages listed in ascend_package_load.ini.
ini_file="${INSTALL_PATH}/cann/conf/ascend_package_load.ini"
if ! grep -q "^name:aicpu_asccomm_custom_sdma_perftest.tar.gz$" "${ini_file}"; then
    if [ ! -w "${ini_file}" ]; then
        echo "No write permission for ${ini_file}. Append manually:" >&2
        echo "name:aicpu_asccomm_custom_sdma_perftest.tar.gz" >&2
        echo "install_path:2" >&2
        echo "optional:true" >&2
        echo "package_path:opp/vendors/cust/aicpu/kernel" >&2
        echo "load_as_per_soc:false" >&2
        exit 1
    fi
    {
        [ "$(tail -c1 "${ini_file}")" ] && echo
        echo "name:aicpu_asccomm_custom_sdma_perftest.tar.gz"
        echo "install_path:2"
        echo "optional:true"
        echo "package_path:opp/vendors/cust/aicpu/kernel"
        printf "load_as_per_soc:false\n"
    } >> "${ini_file}"
fi

cd "${SCRIPT_DIR}/testcase"
make clean
make
export LD_LIBRARY_PATH="${ASCEND_HOME_PATH}/opp/vendors/cust/lib64:${ASCEND_HOME_PATH}/asc/lib64:${LD_LIBRARY_PATH}"
if [ "${DRAIN}" -eq 1 ]; then
    PERF_ARGS+=(--drain)
fi
./custom_sdma_perftest -t "${TEST_TYPE}" --memory-type "${MEMORY_TYPE}" --target "${TARGET}" \
    --exponent-range "${MIN_EXP}" "${MAX_EXP}" \
    --warmup "${WARMUP}" --loop-count "${LOOP}" "${PERF_ARGS[@]}"
