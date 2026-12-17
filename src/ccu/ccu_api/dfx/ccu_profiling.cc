/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_api/dfx/ccu_profiling.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>
#include <string>

#include "base/dlog_pub.h"
#include "common/dfx/ccu_profiling_broker.h"
#include "common/dfx/ccu_profiling_values.h"

#include <cxxabi.h>

#include <profiling/aprof_pub.h>
#include <runtime/rt_external_base.h>

namespace asc::ccu_profiling {
namespace {

constexpr int32_t CCU_LOG_MODULE_ID = 5;

#define ASCCOMM_CCU_LOG_ERROR(...)                      \
    do {                                                \
        if (DlogRecord != nullptr) {                    \
            dlog_error(CCU_LOG_MODULE_ID, __VA_ARGS__); \
        }                                               \
    } while (0)

#define ASCCOMM_CCU_LOG_INFO(...)                                  \
    do {                                                           \
        if (DlogRecord != nullptr) {                               \
            DlogRecord(CCU_LOG_MODULE_ID, DLOG_INFO, __VA_ARGS__); \
        }                                                          \
    } while (0)

// ---------------------------------------------------------------------------
// CCU 数据面 Profiling
// ---------------------------------------------------------------------------

// Profapi 上报结构定义。明细类型编号统一来自 ccu_profiling_values.h，与 2.0 runtime 共用。
constexpr uint32_t MSPROF_REPORT_CCU_TASK_INFO = common::kCcuTaskInfo;
constexpr uint32_t MSPROF_REPORT_CCU_WAIT_SIGNAL_INFO = common::kCcuWaitSignalInfo;
constexpr uint32_t MSPROF_REPORT_CCU_GROUP_INFO = common::kCcuGroupInfo;
constexpr uint32_t MSPROF_REPORT_HCCL_TASK_INFO_TYPE = common::kHcclTaskInfo; // "hccl_info"
constexpr uint16_t CCU_MAX_CHANNEL_NUM = 16U;
constexpr uint8_t INVALID_TYPE_VALUE = 0xFF; // reduceOpType、inputDataType、outputDataType非法值

struct msprof_ccu_task_info {
    uint8_t version;
    uint8_t workFlowMode;
    uint64_t itemId;    // CCU任务名 hash id
    uint64_t groupName; // 通信域 hash id
    uint32_t rankId;
    uint32_t ranksize; // CCU任务设计的Chip数目

    uint16_t streamId;
    uint32_t taskId;
    uint8_t dieId;     // CCU任务执行的DieId
    uint8_t missionId; // CCU任务执行的MissionId
    uint16_t instrId;
};

struct msprof_ccu_group_info {
    uint8_t version;
    uint64_t itemId;    // CCU任务名 hash id
    uint64_t groupName; // 通信域 hash id
    uint32_t rankId;
    uint32_t ranksize; // CCU任务设计的Chip数目
    uint8_t workFlowMode;

    uint16_t streamId;
    uint32_t taskId;
    uint8_t dieId; // CCU任务执行的DieId
    uint16_t instrId;
    uint8_t missionId; // CCU任务执行的MissionId

    uint8_t reduceOpType;   // 与HcclReduceOp类型保持一致
    uint8_t inputDataType;  // 与HcclDataType类型保持一致
    uint8_t outputDataType; // 与HcclDataType类型保持一致
    uint64_t dataSize;      // 输入数据大小

    uint16_t channelId[CCU_MAX_CHANNEL_NUM];    // LoopGroup所包含的搬运指令使用的ChannelId
    uint32_t remoteRankId[CCU_MAX_CHANNEL_NUM]; // LoopGroup所包含的搬运指令的对端
};

struct msprof_ccu_wait_signal_info {
    uint8_t version;
    uint64_t itemId;    // CCU任务名 hash id
    uint64_t groupName; // 通信域 hash id
    uint32_t rankId;
    uint32_t ranksize; // CCU任务设计的Chip数目
    uint8_t workFlowMode;

    uint16_t streamId;
    uint32_t taskId;
    uint8_t dieId; // CCU任务执行的DieId
    uint16_t instrId;
    uint8_t missionId; // CCU任务执行的MissionId

    uint32_t ckeId;
    uint32_t mask;
    uint16_t channelId[CCU_MAX_CHANNEL_NUM];    // LoopGroup所包含的搬运指令使用的ChannelId
    uint32_t remoteRankId[CCU_MAX_CHANNEL_NUM]; // LoopGroup所包含的搬运指令的对端
};

struct msprof_hccl_info {
    uint64_t itemId;
    uint64_t cclTag;
    uint64_t groupName;
    uint32_t localRank;
    uint32_t remoteRank;
    uint32_t rankSize;
    uint32_t workFlowMode;
    uint32_t planeID;
    uint32_t ctxId;
    uint64_t notifyID;
    uint32_t stage;
    uint32_t role; // role {0: dst, 1:src}
    double durationEstimated;
    uint64_t srcAddr;
    uint64_t dstAddr;
    uint64_t dataSize;      // bytes
    uint32_t opType;        // {0: sum, 1: mul, 2: max, 3: min}
    uint32_t dataType;      // data type {0: INT8, 1: INT16, 2: INT32, 3: FP16, 4:FP32, 5:INT64, 6:UINT64}
    uint32_t linkType;      // link type {0: 'OnChip', 1: 'HCCS', 2: 'PCIe', 3: 'RoCE'}
    uint32_t transportType; // transport type {0: SDMA, 1: RDMA, 2:LOCAL}
    uint32_t rdmaType;      // RDMA type {0: RDMASendNotify, 1:RDMASendPayload}
    uint32_t reserve2;
};

static_assert(sizeof(msprof_ccu_task_info) <= MSPROF_ADDTIONAL_INFO_DATA_LENGTH);
static_assert(sizeof(msprof_ccu_group_info) <= MSPROF_ADDTIONAL_INFO_DATA_LENGTH);
static_assert(sizeof(msprof_ccu_wait_signal_info) <= MSPROF_ADDTIONAL_INFO_DATA_LENGTH);
static_assert(sizeof(msprof_hccl_info) <= MSPROF_ADDTIONAL_INFO_DATA_LENGTH);

// 协议无效值与 workFlowMode 统一定义在 ccu_profiling_values.h，与 2.0 runtime 共用。
constexpr uint32_t INVALID_UINT = common::kInvalidU32;                      // 无来源 uint32 字段
constexpr uint64_t DFX_INVALID_U64 = common::kInvalidU64;                   // 无来源 uint64 字段
constexpr uint32_t INVALID_VALUE_RANKID = common::kInvalidU32;              // 无 rank 上下文
constexpr uint32_t INVALID_VALUE_RANKSIZE = common::kInvalidU32;            // 无通信域上下文
constexpr uint16_t INVALID_VALUE_CHANNELID = common::kInvalidU16;           // 无 channel 上下文
constexpr uint8_t HCCL_WORKFLOW_MODE_OP_BASE = common::kWorkFlowModeOpBase; // 单算子直调模式
constexpr uint8_t CCU_PROF_INVALID_MISSION_ID = INVALID_TYPE_VALUE;         // 无来源 mission 的非法值
constexpr uint16_t CCU_PROF_INVALID_INSTR_ID = INVALID_VALUE_CHANNELID;     // 无来源 instruction 的非法值

std::atomic<bool> attached{false};

int32_t onDataPlaneCommand(uint32_t, void* data, uint32_t)
{
    const auto& cmd = *static_cast<const rtProfCommandHandle_t*>(data);
    if (cmd.type == PROF_COMMANDHANDLE_TYPE_START && (cmd.profSwitch & PROF_TASK_TIME_L1_MASK)) {
        (void)common::ProfilingBroker::instance().prepareTypes(true);
    }
    return 0;
}
} // namespace

bool init_ccu_profiling_once()
{
    if (!attached.load(std::memory_order_acquire)) {
        // Publish only after successful attach and replay. A transient failure
        // can be retried by the next registration or launch.
        if (!common::ProfilingBroker::instance().attach("ccu-data-plane", onDataPlaneCommand)) {
            return false;
        }
        attached.store(true, std::memory_order_release);
    }
    return true;
}

bool data_plane_active()
{
    // Kernel registration retries attach. Never reload a missing library on
    // every cached launch. Rejoin immediately if the runtime recovered it.
    return common::ProfilingBroker::collecting() &&
           (attached.load(std::memory_order_acquire) || init_ccu_profiling_once());
}

uint64_t data_plane_session(uint32_t device)
{
    return init_ccu_profiling_once() ? common::ProfilingBroker::instance().sessionFor(device, true) : 0;
}

// Demangle 编译器符号名，去掉函数参数和 namespace 前缀
void get_display_kernel_name(
    const char* kernel_name, char (&display_name)[ccu_prof_report_context::max_kernel_name_length])
{
    if (kernel_name == nullptr || kernel_name[0] == '\0' || kernel_name[0] != '_') {
        (void)snprintf(
            display_name, ccu_prof_report_context::max_kernel_name_length, "%s",
            kernel_name == nullptr ? "" : kernel_name);
        return;
    }

    int status = 0;
    char* demangled_name = abi::__cxa_demangle(kernel_name, nullptr, nullptr, &status);
    if (status != 0 || demangled_name == nullptr) {
        (void)snprintf(display_name, ccu_prof_report_context::max_kernel_name_length, "%s", kernel_name);
        return;
    }

    std::string name(demangled_name);
    free(demangled_name);

    const size_t parameter_pos = name.find('(');
    if (parameter_pos != std::string::npos) {
        name = name.substr(0, parameter_pos);
    }

    const size_t function_pos = name.rfind("::");
    if (function_pos != std::string::npos) {
        name = name.substr(function_pos + 2);
    }

    (void)snprintf(display_name, ccu_prof_report_context::max_kernel_name_length, "%s", name.c_str());
}

// 将 kernel_name 转为 itemId；kernel_name 为空时使用函数地址字符串生成 itemId。
uint64_t get_item_id(const ccu_prof_report_context& ctx)
{
    char display_name[ccu_prof_report_context::max_kernel_name_length] = {};
    const size_t nameLength = strnlen(ctx.kernel_name, ccu_prof_report_context::max_kernel_name_length);
    if (nameLength != 0) {
        get_display_kernel_name(ctx.kernel_name, display_name);
    } else {
        (void)snprintf(display_name, sizeof(display_name), "%p", ctx.kernel_func);
    }

    return common::ProfilingBroker::instance().str2Id(display_name, static_cast<size_t>(std::strlen(display_name)));
}

uint64_t get_item_id(const profiling_detail& detail)
{
    const size_t nameLength = strnlen(detail.name, profiling_detail::max_name_length);
    if (nameLength == 0) {
        return DFX_INVALID_U64;
    }
    char display_name[profiling_detail::max_name_length] = {};
    get_display_kernel_name(detail.name, display_name);
    return common::ProfilingBroker::instance().str2Id(display_name, std::strlen(display_name));
}

// 上报 ccu_task_info 附加信息
bool report_ccu_task_info(
    const ccu_prof_report_context& ctx, const profiling_detail& detail, uint32_t stream_id, uint32_t task_id,
    uint32_t thread_id)
{
    MsprofAdditionalInfo reporterData{};
    reporterData.level = MSPROF_REPORT_HCCL_NODE_LEVEL;
    reporterData.type = MSPROF_REPORT_CCU_TASK_INFO;
    reporterData.threadId = thread_id;
    reporterData.dataLen = sizeof(msprof_ccu_task_info);
    reporterData.timeStamp = ctx.end_time;

    auto* ccuTaskInfo = reinterpret_cast<msprof_ccu_task_info*>(reporterData.data);
    ccuTaskInfo->version = 0;
    ccuTaskInfo->workFlowMode = HCCL_WORKFLOW_MODE_OP_BASE;
    ccuTaskInfo->itemId = get_item_id(detail);
    // 数据面无通信域/rank上下文, 按协议填非法值, 不得伪造
    ccuTaskInfo->groupName = DFX_INVALID_U64;
    ccuTaskInfo->rankId = INVALID_VALUE_RANKID;
    ccuTaskInfo->ranksize = INVALID_VALUE_RANKSIZE;
    ccuTaskInfo->streamId = static_cast<uint16_t>(stream_id);
    ccuTaskInfo->taskId = task_id;
    ccuTaskInfo->dieId = detail.die_id;
    ccuTaskInfo->missionId = detail.mission_id;
    ccuTaskInfo->instrId = detail.instr_id;

    const bool ret = common::ProfilingBroker::instance().reportAdditionalInfo(reporterData);
    if (!ret) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportAdditionalInfo failed.");
        return false;
    }
    return true;
}

// 上报 node-level 数据：launch API 耗时条，节点基础信息。
bool report_ccu_node_api_and_basic_info(const ccu_prof_report_context& ctx, uint32_t thread_id)
{
    const uint64_t itemId = get_item_id(ctx);

    // 1. launch API耗时条，上报开始时间、结束时间和节点名。
    MsprofApi apiData{};
    apiData.level = static_cast<uint16_t>(MSPROF_REPORT_NODE_LEVEL);
    apiData.type = MSPROF_REPORT_NODE_LAUNCH_TYPE;
    apiData.threadId = thread_id;
    apiData.beginTime = ctx.begin_time;
    apiData.endTime = ctx.end_time;
    apiData.itemId = itemId;
    const bool apiRet = common::ProfilingBroker::instance().reportApi(apiData);
    if (!apiRet) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportApi(NodeApi) failed.");
    }

    // 2. 节点基础信息，上报 opName/opType/taskType/blockDim/opFlag。
    MsprofCompactInfo compactData{};
    compactData.level = static_cast<uint16_t>(MSPROF_REPORT_NODE_LEVEL);
    compactData.type = MSPROF_REPORT_NODE_BASIC_INFO_TYPE;
    compactData.threadId = thread_id;
    compactData.dataLen = sizeof(MsprofNodeBasicInfo);
    compactData.timeStamp = ctx.end_time;
    compactData.data.nodeBasicInfo.opName = itemId;
    compactData.data.nodeBasicInfo.taskType = static_cast<uint32_t>(MSPROF_GE_TASK_TYPE_HCCL);
    compactData.data.nodeBasicInfo.opType = itemId;
    compactData.data.nodeBasicInfo.blockDim = 0;
    compactData.data.nodeBasicInfo.opFlag = 0;
    const bool compactRet = common::ProfilingBroker::instance().reportCompactInfo(compactData);
    if (!compactRet) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportCompactInfo(NodeBasicInfo) failed.");
    }
    return apiRet && compactRet;
}

// 上报一条 type 15 ccu_wait_signal_info，
bool report_ccu_wait_signal_info(
    const ccu_prof_report_context& ctx, const profiling_detail& detail, uint32_t stream_id, uint32_t task_id,
    uint32_t thread_id)
{
    MsprofAdditionalInfo reporterData{};
    reporterData.level = MSPROF_REPORT_HCCL_NODE_LEVEL;
    reporterData.type = MSPROF_REPORT_CCU_WAIT_SIGNAL_INFO;
    reporterData.threadId = thread_id;
    reporterData.dataLen = sizeof(msprof_ccu_wait_signal_info);
    reporterData.timeStamp = ctx.end_time;

    auto* waitSignalInfo = reinterpret_cast<msprof_ccu_wait_signal_info*>(reporterData.data);
    waitSignalInfo->version = 0;
    waitSignalInfo->itemId = get_item_id(detail);
    waitSignalInfo->groupName = DFX_INVALID_U64; // 无通信域上下文 → 非法值
    waitSignalInfo->rankId = INVALID_VALUE_RANKID;
    waitSignalInfo->ranksize = INVALID_VALUE_RANKSIZE;
    waitSignalInfo->workFlowMode = HCCL_WORKFLOW_MODE_OP_BASE;
    waitSignalInfo->streamId = static_cast<uint16_t>(stream_id);
    waitSignalInfo->taskId = task_id;
    waitSignalInfo->dieId = detail.die_id;
    waitSignalInfo->instrId = detail.instr_id;
    waitSignalInfo->missionId = detail.mission_id;
    waitSignalInfo->ckeId = detail.cke_id;
    waitSignalInfo->mask = detail.mask;
    (void)std::memcpy(waitSignalInfo->channelId, detail.channel_id, sizeof(waitSignalInfo->channelId));
    (void)std::memcpy(waitSignalInfo->remoteRankId, detail.remote_rank_id, sizeof(waitSignalInfo->remoteRankId));

    const bool ret = common::ProfilingBroker::instance().reportAdditionalInfo(reporterData);
    if (!ret) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportAdditionalInfo(WaitSignal) failed.");
        return false;
    }
    return true;
}

// 上报一条 type 16 ccu_group_info
bool report_ccu_group_info(
    const ccu_prof_report_context& ctx, const profiling_detail& detail, uint32_t stream_id, uint32_t task_id,
    uint32_t thread_id)
{
    MsprofAdditionalInfo reporterData{};
    reporterData.level = MSPROF_REPORT_HCCL_NODE_LEVEL;
    reporterData.type = MSPROF_REPORT_CCU_GROUP_INFO;
    reporterData.threadId = thread_id;
    reporterData.dataLen = sizeof(msprof_ccu_group_info);
    reporterData.timeStamp = ctx.end_time;

    auto* ccuGroupInfo = reinterpret_cast<msprof_ccu_group_info*>(reporterData.data);
    ccuGroupInfo->version = 0;
    ccuGroupInfo->itemId = get_item_id(detail);
    ccuGroupInfo->groupName = DFX_INVALID_U64; // 无通信域上下文 → 非法值
    ccuGroupInfo->rankId = INVALID_VALUE_RANKID;
    ccuGroupInfo->ranksize = INVALID_VALUE_RANKSIZE;
    ccuGroupInfo->workFlowMode = HCCL_WORKFLOW_MODE_OP_BASE;
    ccuGroupInfo->streamId = static_cast<uint16_t>(stream_id);
    ccuGroupInfo->taskId = task_id;
    ccuGroupInfo->dieId = detail.die_id;
    ccuGroupInfo->instrId = detail.instr_id;
    ccuGroupInfo->missionId = detail.mission_id;
    ccuGroupInfo->reduceOpType = detail.reduce_op_type;
    ccuGroupInfo->inputDataType = detail.input_data_type;
    ccuGroupInfo->outputDataType = detail.output_data_type;
    ccuGroupInfo->dataSize = detail.data_size;
    (void)std::memcpy(ccuGroupInfo->channelId, detail.channel_id, sizeof(ccuGroupInfo->channelId));
    (void)std::memcpy(ccuGroupInfo->remoteRankId, detail.remote_rank_id, sizeof(ccuGroupInfo->remoteRankId));

    const bool ret = common::ProfilingBroker::instance().reportAdditionalInfo(reporterData);
    if (!ret) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportAdditionalInfo(GroupInfo) failed.");
        return false;
    }
    return true;
}

// 上报 hccl-level 数据：任务 API 耗时条，hccl_info 明细。
bool report_ccu_hccl_task_api_and_info(const ccu_prof_report_context& ctx, uint32_t thread_id)
{
    constexpr char CCU_TASK_OP_NAME[] = "ccu";
    const size_t opNameLen = std::strlen(CCU_TASK_OP_NAME);
    const uint64_t itemId = common::ProfilingBroker::instance().str2Id(CCU_TASK_OP_NAME, opNameLen);

    // 1. 任务API耗时条，上报开始时间、结束时间和任务名 "Ccu"。
    MsprofApi apiData{};
    apiData.level = static_cast<uint16_t>(MSPROF_REPORT_HCCL_NODE_LEVEL);
    apiData.type = MSPROF_REPORT_HCCL_MASTER_TYPE;
    apiData.threadId = thread_id;
    apiData.beginTime = ctx.begin_time;
    apiData.endTime = ctx.end_time;
    apiData.itemId = itemId;
    const bool apiRet = common::ProfilingBroker::instance().reportApi(apiData);
    if (!apiRet) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportApi(HcclTaskApi) failed.");
    }

    // 2. hccl_info 明细，上报 itemId
    MsprofAdditionalInfo reporterData{};
    reporterData.level = MSPROF_REPORT_HCCL_NODE_LEVEL;
    reporterData.type = MSPROF_REPORT_HCCL_TASK_INFO_TYPE;
    reporterData.threadId = thread_id;
    reporterData.dataLen = sizeof(msprof_hccl_info);
    reporterData.timeStamp = ctx.end_time;

    auto* hcclInfo = reinterpret_cast<msprof_hccl_info*>(reporterData.data);
    hcclInfo->itemId = itemId;
    hcclInfo->cclTag = DFX_INVALID_U64;    // 无通信算子上下文 → 非法值
    hcclInfo->groupName = DFX_INVALID_U64; // 无通信域上下文 → 非法值
    hcclInfo->localRank = INVALID_VALUE_RANKID;
    hcclInfo->remoteRank = INVALID_VALUE_RANKID;
    hcclInfo->rankSize = INVALID_VALUE_RANKSIZE;
    hcclInfo->workFlowMode = HCCL_WORKFLOW_MODE_OP_BASE;
    hcclInfo->planeID = 0;                // 无来源 → 空值
    hcclInfo->ctxId = 0;                  // 无来源 → 空值
    hcclInfo->notifyID = DFX_INVALID_U64; // 无来源 → 非法值
    hcclInfo->stage = 0;                  // 无来源 → 空值
    hcclInfo->role = 0xFFFFFFFF;          // 无来源，填非法值
    hcclInfo->durationEstimated = 0.0;    // 无来源 → 空值
    hcclInfo->srcAddr = 0xFFFFFFFF;       // 无来源，填非法值
    hcclInfo->dstAddr = 0xFFFFFFFF;       // 无来源，填非法值
    hcclInfo->dataSize = 0;               // 无来源，填空值
    hcclInfo->opType = 0xFFFFFFFF;        // 无来源，填非法值
    hcclInfo->dataType = 0xFFFFFFFF;      // 无来源，填非法值
    hcclInfo->linkType = 0xFFFFFFFF;      // 无来源，填非法值
    hcclInfo->transportType = 0xFFFFFFFF; // 无来源，填非法值
    hcclInfo->rdmaType = 0xFFFFFFFF;      // 无来源，填非法值
    hcclInfo->reserve2 = 0;

    const bool infoRet = common::ProfilingBroker::instance().reportAdditionalInfo(reporterData);
    if (!infoRet) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] MsprofReportAdditionalInfo(HcclInfo) failed.");
    }
    return apiRet && infoRet;
}

// launch 后上报入口：先上报 Node 和 hccl 层数据，再按明细类型上报
// ccu_task_info、ccu_wait_signal_info、ccu_group_info。
void report_ccu_data_plane_after_launch(
    const ccu_prof_report_context& ctx, const std::vector<profiling_detail>& details)
{
    auto& broker = common::ProfilingBroker::instance();
    if (!broker.beginReport(ctx.device, ctx.session)) {
        return;
    }
    struct ReportGuard {
        common::ProfilingBroker& owner;
        uint32_t device;
        ~ReportGuard() { owner.endReport(device); }
    } guard{broker, ctx.device};
    // 1. 上报 launch API耗时条和节点基础信息；二者不依赖 taskId/streamId。
    const uint32_t threadId = static_cast<uint32_t>(syscall(SYS_gettid));
    (void)report_ccu_node_api_and_basic_info(ctx, threadId);
    // 2. 上报任务API耗时条和hccl_info；二者不依赖 taskId/streamId。
    (void)report_ccu_hccl_task_api_and_info(ctx, threadId);
    if (!ctx.task_info_valid) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] task info is invalid, skip data-plane report.");
        return;
    }
    const uint32_t taskId = ctx.task_id;
    const uint32_t streamId = ctx.stream_id;
    for (const auto& detail : details) {
        switch (detail.type) {
            case detail_type::task:
                (void)report_ccu_task_info(ctx, detail, streamId, taskId, threadId);
                break;
            case detail_type::wait_signal:
                (void)report_ccu_wait_signal_info(ctx, detail, streamId, taskId, threadId);
                break;
            case detail_type::group:
                (void)report_ccu_group_info(ctx, detail, streamId, taskId, threadId);
                break;
            default:
                ASCCOMM_CCU_LOG_ERROR(
                    "[CcuProfiling] unsupported detail type[%u].", static_cast<uint32_t>(detail.type));
                break;
        }
    }
}

bool query_ccu_task_id_and_stream_id(uint32_t& task_id, uint32_t& stream_id)
{
    task_id = INVALID_UINT;
    stream_id = INVALID_UINT;
    if (!common::ProfilingBroker::instance().queryTaskAndStreamId(task_id, stream_id)) {
        ASCCOMM_CCU_LOG_ERROR("[CcuProfiling] rtGetTaskIdAndStreamID failed.");
        return false;
    }
    return true;
}

uint64_t msprof_sys_cycle_time() { return common::ProfilingBroker::instance().sysCycleTime(); }

} // namespace asc::ccu_profiling
