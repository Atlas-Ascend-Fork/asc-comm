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
# CCU 数据面接口时延/带宽打点样例（双卡跨卡）：编译 + msprof 采集执行 + trace 导出
# 两条正交选择轴（均为编译期注入）：
# - SCENARIO_NUM 测量模式：
#   1（默认）mem2mem 被测原语串行打点（探针夹 CCU_PROF_REPEAT 次循环）；
#   2 read 等 buffer 形态经 1 个 config-based loop + loop_group 克隆展开 16 个并发
#     clone 覆盖整个搬运窗口，不加探针，耗时取 type16 "LoopGroup" trace 事件的 dur；
# - CCU_API 被测原语（经 CMake 映射为 CCU_API_ID 注入）：
#   场景 1（Mem2Mem 家族，默认 ReadMem2Mem，即原 read mem2mem 流程）：
#     ReadMem2Mem        ：read(ch, local, remote)            对端 -> 本端
#     LocalMem2Mem       ：local_copy(local, local)           本端原地拷贝
#     LocalReduceMem2Mem ：local_reduce(local, local)         本端原地归约（FP32 SUM）
#     WriteMem2Mem       ：write(ch, remote, local)           本端 -> 对端
#     WriteReduceMem2Mem ：write_reduce(ch, remote, local)    本端 -> 对端归约写
#     ReadReduceMem2Mem ：read_reduce(ch, local, remote)     对端 -> 本端归约读
#   场景 2（ccu_buffer 家族，默认 ReadMem2Buf，即原 read 到 ccu_buffer 流程）：
#     LocalMem2Buf       ：local_copy(ccu_buffer, local)       本端片上内存 -> 本端 CCU Buffer
#     LocalBuf2Mem       ：local_copy(local, ccu_buffer)      本端 CCU Buffer -> 本端片上内存
#     ReadMem2Buf        ：read(ch, ccu_buffer, remote)       对端片上内存 -> 本端 CCU Buffer
#     WriteBuf2Mem       ：write(ch, remote, ccu_buffer)      本端 CCU Buffer -> 对端片上内存
#
# 用法:
#   bash run.sh                    # 编译 → msprof 采集（task-time=l1 + hccl）→ 导出 trace JSON
#   BUILD_ONLY=1 bash run.sh       # 仅编译（无卡/单卡环境也可编译验证）
#   EXEC_ONLY=1 bash run.sh        # 跳过编译，直接采集（产物已存在时）
#   SCENARIO_NUM=2 bash run.sh     # 选择场景（默认 1）；build/prof 目录按场景与 API 独立
#   CCU_API=WriteMem2Mem bash run.sh  # 被测原语（默认随场景：1=ReadMem2Mem / 2=ReadMem2Buf）
#   CCU_PROF_BYTES=2097152 bash run.sh  # 搬运字节数（默认 1MB）：场景 1 为单次搬运长度，
#                                       # 场景 2 为 16 并发 clone 覆盖的总窗口；可扫尺寸看带宽
#   CCU_PROF_REPEAT=500 bash run.sh     # 被测原语循环次数（默认 100，编译期注入，仅场景 1）
#   PROF_DIR=xxx bash run.sh       # 自定义采集输出目录（默认 ./prof_data_s<场景>_<API>）
#   MSPROF_BIN=xxx bash run.sh     # 显式指定 msprof（默认 PATH 或 ${ASCEND_HOME_PATH}/bin/msprof）
#   MSPROF_EXTRA_ARGS="..." bash run.sh  # 追加 msprof 采集参数
#
# 前置:
#   1. source ${ASCEND_HOME_PATH}/set_env.sh
#   2. 实际运行需 950PR/950DT 双卡环境；无论环境多少卡，样例固定只用 device 0/1
#
# CCU 实例：样例不走 HcclCommQueryCcuIns 自动创建，而是显式创建——
#   HcommCcuInsResDescSetNum 逐类设置资源数量（CCU_BUF/memory slice=1536，
#   其余默认比例）-> HcommCcuInsCreate -> HcclCommAssignCcuIns 绑定通信域；
#   运行时打屏回读各 die 实际资源数（"ccu ins on die N, res: ... CCU_BUF=1536"）可确认生效。
#
# 采集原理:
#   --task-time=l1 对应 profapi 的 PROF_TASK_TIME_L1_MASK：asc-comm ccu_profiling 收到
#   START 命令后注册 type14/15/16 并放行上报；kernel 内 event_wait 探针在 trace 中呈现为
#   CCU 泳道 "Wait" 事件（含 Notify Instruction ID/Mask；实测 trace 中另有缺 Mask 的
#   同名背景事件）。采集导出 trace 后，本脚本自动调用同目录 ccu_marker.py --summary
#   （场景 1 按 Mask 甄别探针并配对，场景 2 提取 type16 "LoopGroup" 事件），打屏
#   循环次数 / interval_us 总耗时 / 平均单次循环耗时，并按提取结果打屏 test pass /
#   test fail——冒烟脚本 scripts/run_presmoke.sh 据此（console 匹配 "test pass"）判定
#   样例通过。
#
# 本样例 trace 解读（打点只在 rank0 读取侧的 CCU 泳道；rank1 源侧无带 Mask 的 Wait）:
#   - 场景 1：markers[i].interval_us（mask 1->2）= read 全流程耗时（下发 + 跨卡搬运 +
#     完成确认）；mask=0x4 的 Wait 自身 dur ≈ 跨卡搬运等待耗时（ccu_marker.py 将其列为
#     mask_4_not_start_or_end 未配对，属预期；其个数即循环次数）；mask=0x6 的 Wait =
#     前同步 notify_wait（起点探针之前，不计入 interval）；
#   - 场景 2：无 mask 1/2 探针（loop 体内的 event_wait 不产生 type15 打点），取
#     "LoopGroup" 事件的 dur 作为整个 16 并发 clone 搬运耗时，带宽 = CCU_PROF_BYTES / dur。
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

log() { printf '[ccu_prof_probe] %s\n' "$*"; }
fatal() { printf '[ccu_prof_probe][ERROR] %s\n' "$*" >&2; exit 2; }

# 场景选择（与 10_ccu_transfer 一致）：环境变量 SCENARIO_NUM > 默认 1；
# 被测原语选择：环境变量 CCU_API > 按场景默认（1=ReadMem2Mem / 2=ReadMem2Buf），
# 并按 API 家族校验与场景的匹配；build/prof 目录按场景与 API 独立，避免多配置产物互相覆盖
SCENARIO="${SCENARIO_NUM:-1}"
[[ "${SCENARIO}" =~ ^[1-2]$ ]] || fatal "SCENARIO_NUM must be 1 or 2, got: ${SCENARIO}"
if [[ "${SCENARIO}" == "1" ]]; then
    CCU_API="${CCU_API:-ReadMem2Mem}"
    case "${CCU_API}" in
        ReadMem2Mem | LocalMem2Mem | LocalReduceMem2Mem | WriteMem2Mem | WriteReduceMem2Mem | ReadReduceMem2Mem) ;;
        *)
            fatal "CCU_API='${CCU_API}' is not a Mem2Mem API; SCENARIO_NUM=1 accepts: ReadMem2Mem, LocalMem2Mem, LocalReduceMem2Mem, WriteMem2Mem, WriteReduceMem2Mem, ReadReduceMem2Mem"
            ;;
    esac
else
    CCU_API="${CCU_API:-ReadMem2Buf}"
    case "${CCU_API}" in
        LocalMem2Buf | LocalBuf2Mem | ReadMem2Buf | WriteBuf2Mem) ;;
        *)
            fatal "CCU_API='${CCU_API}' is not a ccu_buffer API; SCENARIO_NUM=2 accepts: LocalMem2Buf, LocalBuf2Mem, ReadMem2Buf, WriteBuf2Mem"
            ;;
    esac
fi
BUILD_DIR="${BUILD_DIR:-${SCRIPT_DIR}/build-s${SCENARIO}_${CCU_API}}"
PROF_DIR="${PROF_DIR:-${SCRIPT_DIR}/prof_data_s${SCENARIO}_${CCU_API}}"
APP_BIN="${BUILD_DIR}/ccu_prof_probe"
MARKER_SCRIPT="${SCRIPT_DIR}/ccu_marker.py"

if [[ -z "${ASCEND_HOME_PATH:-}" ]]; then
    fatal "ASCEND_HOME_PATH is not set; source CANN set_env.sh first."
fi

# The CCU dataplane only works when HCCL builds the communicator on the CCU
# scheduling path. Without this HcclCommAssignCcuIns cannot bind the instance.
export HCCL_OP_EXPANSION_MODE="${HCCL_OP_EXPANSION_MODE:-CCU_SCHED}"

# Redirect CANN process logs (plog) into this sample's ./log instead of the
# default /root/ascend/log. Structure under it is still debug/plog/plog-*.log.
export ASCEND_PROCESS_LOG_PATH="${ASCEND_PROCESS_LOG_PATH:-${SCRIPT_DIR}/log}"
mkdir -p "${ASCEND_PROCESS_LOG_PATH}"

jobs=4
if command -v nproc >/dev/null 2>&1; then
    jobs="$(nproc)"
fi

# 解析 msprof：MSPROF_BIN > PATH > CANN 安装目录
resolve_msprof() {
    if [[ -n "${MSPROF_BIN:-}" ]]; then
        [[ -x "${MSPROF_BIN}" ]] || fatal "MSPROF_BIN is not executable: ${MSPROF_BIN}"
        return
    fi
    if command -v msprof >/dev/null 2>&1; then
        MSPROF_BIN="$(command -v msprof)"
        return
    fi
    local candidate="${ASCEND_HOME_PATH}/bin/msprof"
    if [[ -x "${candidate}" ]]; then
        MSPROF_BIN="${candidate}"
        return
    fi
    candidate="${ASCEND_HOME_PATH}/tools/profiler/bin/msprof"
    [[ -x "${candidate}" ]] || fatal "msprof not found; add it to PATH or set MSPROF_BIN."
    MSPROF_BIN="${candidate}"
}

# BUILD_ONLY=1: configure and compile only, skip the msprof collect step.
# EXEC_ONLY=1: run the msprof collect step only, skip configure and compile.
if [[ "${EXEC_ONLY:-0}" != "1" ]]; then
    # CCU_PROF_REPEAT 为编译期宏：先归一化兜底，再校验为正整数，
    # 防止把任意文本注入编译定义
    CCU_PROF_REPEAT="${CCU_PROF_REPEAT:-100}"
    [[ "${CCU_PROF_REPEAT}" =~ ^[1-9][0-9]*$ ]] || fatal "CCU_PROF_REPEAT must be a positive integer, got: ${CCU_PROF_REPEAT}"
    log "build: cmake configure + make (${BUILD_DIR}), scenario=${SCENARIO}, api=${CCU_API}, repeat=${CCU_PROF_REPEAT} (可调)"
    cmake -S "${SCRIPT_DIR}" -B "${BUILD_DIR}" \
        -DASCEND_CANN_PACKAGE_PATH="${ASCEND_HOME_PATH}" \
        -DCMAKE_ASC_ARCHITECTURES="${CMAKE_ASC_ARCHITECTURES:-dav-3510}" \
        -DCCU_PROF_REPEAT="${CCU_PROF_REPEAT}" \
        -DSCENARIO_NUM="${SCENARIO}" \
        -DCCU_API="${CCU_API}"
    cmake --build "${BUILD_DIR}" -j"${jobs}"
    [[ -x "${APP_BIN}" ]] || fatal "build output missing: ${APP_BIN}"
    log "build ok: ${APP_BIN}"

    if [[ "${BUILD_ONLY:-0}" == "1" ]]; then
        exit 0
    fi
fi

# ---------------------------------------------------------------------------
# 1. 采集执行（msprof 包裹应用；单进程双线程，两个 rank 的 CCU 轨道都会采集）
# ---------------------------------------------------------------------------
resolve_msprof
log "msprof: ${MSPROF_BIN}"
log "scenario: ${SCENARIO} (1 mem2mem 串行探针 / 2 loop_group 16 并发 clone), api: ${CCU_API}"
log "bytes: ${CCU_PROF_BYTES:-1048576} (CCU_PROF_BYTES 可调：场景 1 单次搬运长度，场景 2 总窗口)"
log "repeat: ${CCU_PROF_REPEAT:-100} (CCU_PROF_REPEAT 编译期生效，默认 100，仅场景 1)"

log "collect: task-time=l1 hccl=on, output=${PROF_DIR}"
mkdir -p "${PROF_DIR}"
# shellcheck disable=SC2086
"${MSPROF_BIN}" \
    --output="${PROF_DIR}" \
    --task-time=l1 \
    --hccl=on \
    ${MSPROF_EXTRA_ARGS:-} \
    "${APP_BIN}"

# ---------------------------------------------------------------------------
# 2. 导出 Chrome trace JSON（msprof_*.json）
# ---------------------------------------------------------------------------
shopt -s nullglob
prof_dirs=("${PROF_DIR}"/PROF_*)
shopt -u nullglob
[[ ${#prof_dirs[@]} -gt 0 ]] || fatal "no PROF_* directory produced under ${PROF_DIR}; check msprof output above."

trace_json=""
for prof in "${prof_dirs[@]}"; do
    if ! ls "${prof}"/mindstudio_profiler_output/msprof_*.json >/dev/null 2>&1; then
        log "export: ${prof}"
        "${MSPROF_BIN}" --export=on --output="${prof}"
    fi
    # 取最新一份 trace JSON：PROF_* 目录按 glob 字典序遍历（时间戳命名，最旧在前），
    # 须跨目录按修改时间（-nt）比较——否则 PROF_DIR 复用多次采集时会选中上一次的
    # 旧 trace，汇总出过期统计并假判 test pass
    candidate="$(ls -t "${prof}"/mindstudio_profiler_output/msprof_*.json 2>/dev/null | head -1 || true)"
    if [[ -n "${candidate}" ]] && { [[ -z "${trace_json}" ]] || [[ "${candidate}" -nt "${trace_json}" ]]; }; then
        trace_json="${candidate}"
    fi
done

log "done. trace: ${trace_json:-<none>}"

# ---------------------------------------------------------------------------
# 3. 探针汇总（自动执行 ccu_marker.py --summary：打屏循环次数 / interval_us 总耗时 /
#    平均单次循环耗时，并按配对结果打屏 test pass / test fail 供冒烟判定；
#    如需逐对明细或 marker 泳道，可手动不带 --summary 运行）
# ---------------------------------------------------------------------------
if [[ -n "${trace_json}" && -f "${MARKER_SCRIPT}" ]]; then
    log "marker summary: ${trace_json}"
    if ! python3 "${MARKER_SCRIPT}" "${trace_json}" --summary; then
        log "marker summary failed；可手动排查: python3 ${MARKER_SCRIPT} ${trace_json}"
    fi
fi
