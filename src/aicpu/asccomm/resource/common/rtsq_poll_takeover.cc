/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "rtsq_poll_takeover.h"

#include <chrono>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "asccomm_launch.h"
#include "asccomm_log.h"
#include "asccomm_primitives.h"
#include "asccomm_runtime.h"
#include "ascend_hal.h"
#include "hccl/hccl_types.h"
#include "../stream/sqe_v82.h"

#ifndef ASCCOMM_ENABLE_INTERNAL_APIS
#define ASCCOMM_ENABLE_INTERNAL_APIS
#endif
#include "asccomm_primitives_internal.h"

// 方案 A：运行时从 hcomm 解析轮询完成回调符号，回调 ABI 仅在本单元本地声明，不新增 pkg_inc 头。
// 第一参数为共享 HcommThreadEntity 地址（即 asc-comm 的 ThreadHandle），用于选择 per-thread 账本，
// 并非 hcomm 内部的 compatThreadHandle。
typedef void (*HcommThreadPollCompletionCallback)(ThreadHandle threadHandle, uint32_t curHead);
extern "C" {
int32_t HcommThreadRegisterPollCompletionCallback(ThreadHandle thread, HcommThreadPollCompletionCallback callback);
int32_t HcommThreadUnregisterPollCompletionCallback(ThreadHandle thread);
}

namespace {
using Asc::AscDbSendSlot;
using Asc::AscJettyCiLedger;
using Asc::RtsqTakeoverLedger;
using Asc::RtsqTakeoverMode;

constexpr uint32_t WrapMaxOfDepth(uint32_t depth) { return (UINT32_MAX / depth) * depth - depth; }
// 门铃记录环深度为硬件深度的倍数：记录与硬件深度解耦，避免一批已暂存门铃在发射前排空前撑爆环。
constexpr uint32_t DB_SEND_DEPTH_MULTIPLE = 8;

using HcommRegisterCallbackFunc = int32_t (*)(ThreadHandle, HcommThreadPollCompletionCallback);
using HcommUnregisterCallbackFunc = int32_t (*)(ThreadHandle);

thread_local Asc::RtsqPollSymbolState g_callbackSymbolState = Asc::RtsqPollSymbolState::UNKNOWN;
thread_local HcommRegisterCallbackFunc g_registerCallback = nullptr;
thread_local HcommUnregisterCallbackFunc g_unregisterCallback = nullptr;

std::mutex g_ledgerMutex;
// 进程级账本表：key 为共享 HcommThreadEntity 地址；可同时接管多个线程/RTSQ，查不到的 handle 直接忽略。
std::unordered_map<uint64_t, std::shared_ptr<RtsqTakeoverLedger>> g_ledgers;
// 已成功注册的 handle：账本先入 g_ledgers 再 Register()，此集合记录注册结果，
// 并决定销毁账本前是否需要先 Unregister()。
std::set<uint64_t> g_registeredHandles;
// 注销失败的 handle：账本已摘除但 hcomm 侧注册残留，留待下次退役重试。
std::set<uint64_t> g_pendingUnregisters;
uint32_t g_generation = 0;
// 测试钩子：回调通过全部门禁、即将产生副作用前的停点；生产环境恒为空，仅供并发用例制造确定性交错。
void (*g_pollCheckpointForTest)() = nullptr;

// 粘性接管错误集合：一旦置毒即停止提交，且跨账本重建保持（按 (dev, sq) 与队列绑定），
// 防止重建账本时清掉 errorState 把出错上下文悄悄复活。
struct RtsqTakeoverPoisonKey {
    uint32_t localDevId;
    uint32_t sqId;
};

struct RtsqTakeoverPoisonLess {
    bool operator()(const RtsqTakeoverPoisonKey& a, const RtsqTakeoverPoisonKey& b) const
    {
        if (a.localDevId != b.localDevId) {
            return a.localDevId < b.localDevId;
        }
        return a.sqId < b.sqId;
    }
};
std::set<RtsqTakeoverPoisonKey, RtsqTakeoverPoisonLess> g_poisonedSet;
// 建账前置毒尚无账本，按句柄记录归属，供退役清除。
std::unordered_map<uint64_t, RtsqTakeoverPoisonKey> g_preLedgerPoisons;

uint64_t HandleOf(const ThreadEntity& thread) { return reinterpret_cast<uint64_t>(&thread); }

void resolve_callback_symbols()
{
    if (g_callbackSymbolState != Asc::RtsqPollSymbolState::UNKNOWN) {
        return;
    }
    dlerror();
    auto* reg =
        reinterpret_cast<HcommRegisterCallbackFunc>(dlsym(RTLD_DEFAULT, "HcommThreadRegisterPollCompletionCallback"));
    const char* regErr = dlerror();
    dlerror();
    auto* unreg = reinterpret_cast<HcommUnregisterCallbackFunc>(
        dlsym(RTLD_DEFAULT, "HcommThreadUnregisterPollCompletionCallback"));
    const char* unregErr = dlerror();
    if (reg == nullptr || regErr != nullptr || unreg == nullptr || unregErr != nullptr) {
        g_registerCallback = nullptr;
        g_unregisterCallback = nullptr;
        g_callbackSymbolState = Asc::RtsqPollSymbolState::MISSING;
        ASCCOMM_WARNING("[RTSQ_TAKEOVER] callback symbols missing; legacy hcomm wait path remains active.");
        return;
    }
    g_registerCallback = reg;
    g_unregisterCallback = unreg;
    g_callbackSymbolState = Asc::RtsqPollSymbolState::AVAILABLE;
}

RtsqTakeoverLedger* find_ledger_by_handle(uint64_t threadHandle)
{
    std::lock_guard<std::mutex> lock(g_ledgerMutex);
    auto it = g_ledgers.find(threadHandle);
    return (it == g_ledgers.end()) ? nullptr : it->second.get();
}

// 按线程 handle 查账本；若 entity 地址被复用到另一条 RTSQ（sqId 变化），视为过期映射返回空。
RtsqTakeoverLedger* find_ledger_for_thread(ThreadEntity& thread)
{
    RtsqTakeoverLedger* ledger = find_ledger_by_handle(HandleOf(thread));
    if (ledger == nullptr || thread.sqContextAddr == nullptr) {
        return nullptr;
    }
    return (ledger->sqId == thread.sqContextAddr->contextInfo.rtsqContext.sqId) ? ledger : nullptr;
}

// 从表中摘除 handle 的账本并移交所有权，同时回报该 handle 是否曾注册（调用方据此决定是否等回调屏障）。
std::shared_ptr<RtsqTakeoverLedger> detach_ledger_locked(uint64_t threadHandle, bool& wasRegistered)
{
    wasRegistered = g_registeredHandles.erase(threadHandle) != 0;
    auto it = g_ledgers.find(threadHandle);
    if (it == g_ledgers.end()) {
        return nullptr;
    }
    auto ledger = std::move(it->second);
    g_ledgers.erase(it);
    return ledger;
}

bool is_unregister_pending_locked(uint64_t threadHandle)
{
    return g_pendingUnregisters.find(threadHandle) != g_pendingUnregisters.end();
}

bool is_poisoned_locked(uint32_t localDevId, uint32_t sqId)
{
    return g_poisonedSet.find(RtsqTakeoverPoisonKey{localDevId, sqId}) != g_poisonedSet.end();
}

bool is_poisoned(uint32_t localDevId, uint32_t sqId)
{
    std::lock_guard<std::mutex> lock(g_ledgerMutex);
    return is_poisoned_locked(localDevId, sqId);
}

void mark_poisoned_locked(uint32_t localDevId, uint32_t sqId)
{
    (void)g_poisonedSet.insert(RtsqTakeoverPoisonKey{localDevId, sqId});
}

void mark_poisoned(uint32_t localDevId, uint32_t sqId)
{
    std::lock_guard<std::mutex> lock(g_ledgerMutex);
    mark_poisoned_locked(localDevId, sqId);
}

// 建账前置毒：同时记录句柄归属，否则退役取不到键，该 SQ 将永久拒绝接管。
void mark_poisoned_before_ledger(uint64_t threadHandle, uint32_t localDevId, uint32_t sqId)
{
    std::lock_guard<std::mutex> lock(g_ledgerMutex);
    mark_poisoned_locked(localDevId, sqId);
    g_preLedgerPoisons[threadHandle] = RtsqTakeoverPoisonKey{localDevId, sqId};
}

asccomm_result query_sq_register(uint32_t localDevId, uint32_t sqId, drvSqCqPropType_t property, uint32_t& value)
{
    halSqCqQueryInfo queryInfo{};
    queryInfo.tsId = 0;
    queryInfo.sqId = sqId;
    queryInfo.cqId = 0;
    queryInfo.type = DRV_NORMAL_TYPE;
    queryInfo.prop = property;
    drvError_t ret = halSqCqQuery(localDevId, &queryInfo);
    if (ret != 0) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] query SQ register failed, dev[%u] sq[%u] prop[%u] ret[%d].", localDevId, sqId,
            static_cast<uint32_t>(property), static_cast<int32_t>(ret));
        return ASCCOMM_E_INTERNAL;
    }
    value = queryInfo.value[0];
    return ASCCOMM_SUCCESS;
}

// 前向推进 entity 的 u16 jetty CI（sqTail）：仅允许前进且不越过当前 PI 镜像。
void advance_entity_ci_forward(HcommJfsContext& jfs, uint16_t candidateCi)
{
    const uint16_t current = LoadUbCi(jfs);
    const uint16_t pi = LoadUbPi(jfs);
    const uint16_t toCandidate = static_cast<uint16_t>(candidateCi - current);
    if (toCandidate == 0 || toCandidate >= 0x8000U) {
        return;
    }
    const uint16_t toPi = static_cast<uint16_t>(pi - current);
    if (toPi >= 0x8000U || toCandidate > toPi) {
        return;
    }
    StoreUbCi(jfs, candidateCi);
}

// 刷新提交侧 head 镜像：先在展开序列域核验前进，再映射到硬件槽位。
// 硬件 head 只保留 depth 内槽位，7->0 是正常回绕；不能在槽位域使用 u16 半程比较。
void sync_sq_head_mirror(RtsqTakeoverLedger& ledger, uint32_t absoluteHead)
{
    if (ledger.sqDepth == 0) {
        return;
    }
    const uint32_t current = ledger.rtsqHeadSeq.load(std::memory_order_acquire);
    const uint32_t advance = Asc::RtsqSeqDistance(absoluteHead, current, ledger.wrapMax);
    if (advance == 0 || advance >= ledger.wrapMax / 2U) {
        return;
    }
    ledger.rtsqHeadSeq.store(absoluteHead, std::memory_order_release);
    if (ledger.rtsq != nullptr) {
        __atomic_store_n(&ledger.rtsq->sqHead, absoluteHead % ledger.sqDepth, __ATOMIC_RELEASE);
    }
}

// 按 HcommJfsContext*（channel+jetty）查 per-jetty 解释器；表在 ensure() 建好后只读，
// 提交线程与回调线程可无锁线性扫描。
AscJettyCiLedger* find_jetty_ledger(RtsqTakeoverLedger& ledger, const HcommJfsContext* jfs)
{
    for (auto& entry : ledger.jettyLedgers) {
        if (entry.jfs == jfs) {
            return &entry;
        }
    }
    return nullptr;
}

// 按 jfs 指针增量登记 per-jetty 解释器：已登记的 jetty（含旧 Channel 留下的在途记录）原样保留，
// 仅缺失时追加。调用方必须保证追加发生在账本发布（入 g_ledgers）之前，或在锁保护下进行，
// 使提交线程与回调线程在发布后仍可无锁读取。
bool register_jetty_ledgers_locked(RtsqTakeoverLedger& ledger, ChannelEntity& channel)
{
    for (uint32_t index = 0; index < channel.sqNum; ++index) {
        if (channel.sqContextAddr[index].type != HCOMM_SQ_CONTEXT_TYPE_UB_JFS) {
            continue;
        }
        auto* jfs = &channel.sqContextAddr[index].contextInfo.ubJfs;
        if (find_jetty_ledger(ledger, jfs) != nullptr) {
            continue; // 已登记：保留 dbDoneSeq / outOfOrderCis
        }
        AscJettyCiLedger jetty{};
        jetty.dieId = channel.devInfo.dieId;
        jetty.funcId = channel.devInfo.funcId;
        jetty.jfs = jfs;
        jetty.jettyId = jfs->jfsID;
        const uint32_t slot = ledger.jettyLedgers.count.load(std::memory_order_acquire);
        if (slot >= Asc::RTSQ_TAKEOVER_MAX_JETTIES) {
            // 达到上限：保留已登记表项，拒绝本次增量，调用方按“jetty 未登记”报错。
            return false;
        }
        ledger.jettyLedgers.entries[slot] = std::move(jetty);
        ledger.jettyLedgers.count.store(slot + 1U, std::memory_order_release);
    }
    return true;
}

// 对齐 hcomm UbConnLite::UpdateCi 语义：按 seqIdx 连续推进、乱序缓存、缺口补齐后统一排空；
// CI 仅由 advance_entity_ci_forward 前向更新，不越过 PI。
void apply_completed_ci(RtsqTakeoverLedger& ledger, const AscDbSendSlot& slot)
{
    if (slot.jfs == nullptr) {
        return;
    }
    AscJettyCiLedger* jetty = find_jetty_ledger(ledger, slot.jfs);
    if (jetty == nullptr) {
        // 找不到对应 per-jetty 序列时，退回带保护的单步 CI 更新，不丢弃该完成。
        advance_entity_ci_forward(*slot.jfs, slot.piValue);
        return;
    }

    uint16_t seqIdx = jetty->dbDoneSeq;
    if (slot.seqIdx != seqIdx) {
        // 已并入 CI 的 seqIdx 视为过期重复，直接丢弃。
        const uint16_t behind = static_cast<uint16_t>(seqIdx - slot.seqIdx);
        if (behind != 0 && behind < 0x8000U) {
            return;
        }
        // 乱序完成先缓存，等缺口补齐。
        jetty->outOfOrderCis.emplace_back(slot.seqIdx, slot.piValue);
        return;
    }

    // 连续的记录直接推进。
    uint16_t lastCi = slot.piValue;
    ++seqIdx;

    // 按 seqIdx 顺序排空乱序缓存。
    bool progressed = true;
    while (progressed) {
        progressed = false;
        for (auto it = jetty->outOfOrderCis.begin(); it != jetty->outOfOrderCis.end(); ++it) {
            if (it->first != seqIdx) {
                continue;
            }
            lastCi = it->second;
            *it = std::move(jetty->outOfOrderCis.back());
            jetty->outOfOrderCis.pop_back();
            ++seqIdx;
            progressed = true;
            break;
        }
    }
    jetty->dbDoneSeq = seqIdx;
    advance_entity_ci_forward(*slot.jfs, lastCi);
}

// 将 asc-comm 头游标逐槽推进到 targetCursor（对齐 hcomm RtsqA5::PollCompletion）：
//   1. 记录环空：游标直接跳到 target；
//   2. wrapSlotIdx != cursor：他方引擎槽位，跳过；
//   3. wrapSlotIdx == cursor：消费自有门铃并推进对应 per-jetty CI。
void consume_to_cursor_locked(RtsqTakeoverLedger& ledger, uint32_t targetCursor)
{
    uint32_t cursor = ledger.ascHeadCursor.load(std::memory_order_acquire);
    uint32_t head = ledger.dbSendHead.load(std::memory_order_acquire);
    while (cursor != targetCursor) {
        // 每轮重新读取生产者 tail。
        if (head == ledger.dbSendTail.load(std::memory_order_acquire)) {
            cursor = targetCursor;
            break;
        }
        AscDbSendSlot& slot = ledger.dbSendSlots[head];
        if (slot.wrapSlotIdx != cursor) {
            cursor = Asc::WrapAdd(cursor, 1U, ledger.wrapMax);
            continue;
        }
        apply_completed_ci(ledger, slot);
        head = (head + 1U == ledger.dbSendDepth) ? 0U : (head + 1U);
        cursor = Asc::WrapAdd(cursor, 1U, ledger.wrapMax);
    }
    ledger.dbSendHead.store(head, std::memory_order_release);
    ledger.ascHeadCursor.store(cursor, std::memory_order_release);
}

// 将提交侧 tail 绝对镜像重新对齐到共享已发布边界。sqTotalTail 是唯一权威：
// hcomm 与 asc-comm 的每一条发布路径都在 ConfigSqTail 成功后推进它；只要它与共享
// 槽位一致，就直接采用绝对域。仅当两者暂时不一致（并发采样或旧版本发布者）时，
// 才按环上前向距离补齐本地镜像，绝不用硬件槽位重建绝对域或回写共享字段。
void resync_tail_total_from_shared(RtsqTakeoverLedger& ledger)
{
    if (ledger.rtsq == nullptr) {
        return;
    }
    const uint32_t sharedTail = __atomic_load_n(&ledger.rtsq->sqTail, __ATOMIC_ACQUIRE);
    if (sharedTail >= ledger.sqDepth) {
        return;
    }
    const uint32_t sharedTailTotal = __atomic_load_n(&ledger.rtsq->sqTotalTail, __ATOMIC_ACQUIRE);
    if (sharedTailTotal == UINT32_MAX) {
        return;
    }
    if (sharedTailTotal % ledger.sqDepth == sharedTail) {
        ledger.submittedTailAbs = sharedTailTotal;
        return;
    }
    const uint32_t ringPos = ledger.submittedTailAbs % ledger.sqDepth;
    if (sharedTail == ringPos) {
        return;
    }
    const uint32_t delta = (sharedTail + ledger.sqDepth - ringPos) % ledger.sqDepth;
    ledger.submittedTailAbs = Asc::WrapAdd(ledger.submittedTailAbs, delta, ledger.wrapMax);
}

// Jetty 层反压（对齐 hcomm UbConnLite::CheckOverflow）：PI/CI 为 entity jetty 的 u16 尾值，
// 以 Jetty 的 sqDepth 为上限；仅当 inflight + wqeCount 严格大于深度时判满。
bool jetty_sq_overflow(const HcommJfsContext& jfs, uint32_t wqeCount)
{
    const uint16_t pi = LoadUbPi(jfs);
    const uint16_t ci = LoadUbCi(jfs);
    const uint16_t inflight = static_cast<uint16_t>(pi - ci);
    return (static_cast<uint32_t>(inflight) + wqeCount) > jfs.sqDepth;
}

// RTSQ 空闲空间（对齐 hcomm RtsqA5::GetTailToHeadDist）：head == tail 表示整圈空闲，否则为环上前向距离。
uint32_t rtsq_available_space(const RtsqTakeoverLedger& ledger)
{
    if (ledger.rtsq == nullptr || ledger.sqDepth == 0) {
        return 0;
    }
    const uint32_t sqHead = ledger.rtsqHeadSeq.load(std::memory_order_acquire) % ledger.sqDepth;
    const HcommRtsqContext& rtsq = *ledger.rtsq;
    const uint32_t sqTail = __atomic_load_n(&rtsq.sqTail, __ATOMIC_ACQUIRE);
    if (sqHead == sqTail) {
        return ledger.sqDepth;
    }
    return (sqTail < sqHead) ? (sqHead - sqTail) : (ledger.sqDepth - (sqTail - sqHead));
}

// 重读硬件 head 刷新镜像（对齐 hcomm RtsqA5::RefreshSqHead）。硬件只给槽位，
// 先基于展开序列推导前进步数，再回到序列域核验，避免把正常回绕当作旧值。
void refresh_rtsq_head(RtsqTakeoverLedger& ledger)
{
    if (ledger.rtsq == nullptr || ledger.sqDepth == 0) {
        return;
    }
    uint32_t hwHead = __atomic_load_n(&ledger.rtsq->sqHead, __ATOMIC_ACQUIRE);
    if (query_sq_register(ledger.localDevId, ledger.sqId, DRV_SQCQ_PROP_SQ_HEAD, hwHead) != ASCCOMM_SUCCESS) {
        return;
    }
    const uint32_t current = ledger.rtsqHeadSeq.load(std::memory_order_acquire);
    const uint32_t currentSlot = current % ledger.sqDepth;
    const uint32_t step = (hwHead + ledger.sqDepth - currentSlot) % ledger.sqDepth;
    const uint32_t candidate = Asc::WrapAdd(current, step, ledger.wrapMax);
    sync_sq_head_mirror(ledger, candidate);
}

// 以硬件寄存器为准校正 head 镜像：先读 DRV_SQCQ_PROP_SQ_HEAD，仅当镜像确实落后时才前移。
// 不能用 rtsq->sqHead 判断是否落后——它本身是待校正的软件镜像，可能长期停在旧值。
void sync_stale_rtsq_head(RtsqTakeoverLedger& ledger)
{
    if (ledger.rtsq == nullptr || ledger.sqDepth == 0) {
        return;
    }
    uint32_t hwHead = 0;
    if (query_sq_register(ledger.localDevId, ledger.sqId, DRV_SQCQ_PROP_SQ_HEAD, hwHead) != ASCCOMM_SUCCESS) {
        return;
    }
    if (hwHead >= ledger.sqDepth) {
        return;
    }
    const uint32_t currentSlot = ledger.rtsqHeadSeq.load(std::memory_order_acquire) % ledger.sqDepth;
    if (currentSlot == hwHead) {
        return;
    }
    const uint32_t step = (hwHead + ledger.sqDepth - currentSlot) % ledger.sqDepth;
    if (step == 0) {
        return;
    }
    const uint32_t current = ledger.rtsqHeadSeq.load(std::memory_order_acquire);
    sync_sq_head_mirror(ledger, Asc::WrapAdd(current, step, ledger.wrapMax));
}

// 门禁分类结果：owned 为已登记账本记录覆盖的门铃（其回调会按序消费），unknown 为无人负责的门铃。
struct InflightDoorbellClass {
    uint32_t owned{0};
    uint32_t unknown{0};
};

// 扫描硬件在途区间 [hwHead, hwTail) 内的 UBDMA doorbell SQE，并按绝对环槽位判断归属：
//   - 能在已登记账本的 dbSendSlots 中匹配到：本引擎自有在途，回调会按序消费，允许接管；
//   - 匹配不到：注册前由旧路径或他方引擎提交，无人推进其 CI，不能接管；
//   - 非门铃 SQE（等待栅格、SDMA 拷贝）不推进 CI，可安全退休，不计入。
// 发射路径始终预留至少一个空槽，故 head == tail 只表示硬件队列空。
InflightDoorbellClass classify_inflight_doorbells(
    const std::vector<RtsqTakeoverLedger*>& ledgers, uint64_t sqBaseAddr, uint32_t sqDepth, uint32_t hwHead,
    uint32_t hwTail)
{
    InflightDoorbellClass result;
    if (sqBaseAddr == 0 || sqDepth == 0 || hwHead >= sqDepth || hwTail >= sqDepth || hwHead == hwTail) {
        return result;
    }
    const uint32_t count = hwTail > hwHead ? hwTail - hwHead : sqDepth - (hwHead - hwTail);
    for (uint32_t step = 0; step < count; ++step) {
        const uint32_t slot = (hwHead + step) % sqDepth;
        const uint64_t sqeAddr = sqBaseAddr + static_cast<uint64_t>(slot) * HCOMM_RESOURCE_RTSQ_SQE_SIZE;
        const auto* sqe =
            reinterpret_cast<const volatile Asc::Rt91095StarsUbdmaDBmodeSqe*>(static_cast<uintptr_t>(sqeAddr));
        if (sqe->header.type != static_cast<uint8_t>(Asc::Rt91095StarsSqeType::RT_91095_SQE_TYPE_UBDMA) ||
            sqe->mode != Asc::Rt91095UbDmaSqeMode::RT_91095_SQE_DOORBELL_MODE) {
            continue;
        }
        bool owned = false;
        for (const RtsqTakeoverLedger* ledger : ledgers) {
            if (ledger == nullptr || ledger->dbSendDepth == 0) {
                continue;
            }
            const uint32_t head = ledger->dbSendHead.load(std::memory_order_acquire);
            const uint32_t tail = ledger->dbSendTail.load(std::memory_order_acquire);
            for (uint32_t index = head; index != tail;
                 index = (index + 1U == ledger->dbSendDepth) ? 0U : (index + 1U)) {
                if (ledger->dbSendSlots[index].wrapSlotIdx % sqDepth == slot) {
                    owned = true;
                    break;
                }
            }
            if (owned) {
                break;
            }
        }
        if (owned) {
            ++result.owned;
        } else {
            ++result.unknown;
        }
    }
    return result;
}

} // namespace

void asccomm_rtsq_takeover_poll_callback(uint64_t threadHandle, uint32_t curHead)
{
    // 退役可能与回调并发摘除账本：持锁复制所有权，保证回调期间账本对象存活。
    std::shared_ptr<RtsqTakeoverLedger> owner;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        auto it = g_ledgers.find(threadHandle);
        if (it == g_ledgers.end()) {
            // 未接管/已注销：不碰任何账本，直接忽略。
            return;
        }
        owner = it->second;
    }
    RtsqTakeoverLedger* ledger = owner.get();
    if (ledger->errorState.load(std::memory_order_acquire) != 0) {
        return;
    }
    // hcomm 回调传入的 head 始终是共享绝对域，首次与后续回调处理完全相同：
    // 从注册时建立的本地绝对锚点消费到该 head，不丢弃注册后、首回调前提交的门铃。
    const uint32_t newCursor = curHead;
    const uint32_t cursor = ledger->ascHeadCursor.load(std::memory_order_acquire);
    if (newCursor == cursor) {
        return;
    }
    if (g_pollCheckpointForTest) {
        g_pollCheckpointForTest();
    }
    // 退役可能与本回调并发且注销不是回调屏障：写入实体前须在锁内核对账本未换代，
    // 否则会误毒新账本或用旧代记录改写复位后的镜像与 CI。
    std::lock_guard<std::mutex> lock(g_ledgerMutex);
    auto it = g_ledgers.find(threadHandle);
    if (it == g_ledgers.end() || it->second.get() != ledger) {
        return;
    }
    if (Asc::RtsqSeqDistance(newCursor, cursor, ledger->wrapMax) >= ledger->wrapMax / 2U) {
        // 半个展开域以上的单轮前向距离不可信；一次或多次硬件整圈在合法范围内。
        ledger->errorState.store(-1, std::memory_order_release);
        mark_poisoned_locked(ledger->localDevId, ledger->sqId);
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] head advanced a full lap in one round, poison context; sq[%u] cursor[%u] new[%u] "
            "depth[%u].",
            ledger->sqId, cursor, newCursor, ledger->sqDepth);
        return;
    }
    consume_to_cursor_locked(*ledger, newCursor);
    if (ledger->rtsq != nullptr) {
        sync_sq_head_mirror(*ledger, newCursor);
    }
}

void asccomm_rtsq_takeover_reset_for_test()
{
    std::vector<uint64_t> registered;
    std::vector<std::shared_ptr<RtsqTakeoverLedger>> dropped;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        registered.assign(g_registeredHandles.begin(), g_registeredHandles.end());
        registered.insert(registered.end(), g_pendingUnregisters.begin(), g_pendingUnregisters.end());
        dropped.reserve(g_ledgers.size());
        for (auto& entry : g_ledgers) {
            consume_to_cursor_locked(*entry.second, entry.second->phaseSubmittedSeq.load(std::memory_order_acquire));
            dropped.push_back(std::move(entry.second));
        }
        g_ledgers.clear();
        g_registeredHandles.clear();
        g_pendingUnregisters.clear();
    }
    // 销毁账本前，先把所有已接管 handle 注销掉（回调屏障）。
    if (g_unregisterCallback != nullptr) {
        for (uint64_t threadHandle : registered) {
            (void)g_unregisterCallback(threadHandle);
        }
    }
    dropped.clear();
    std::lock_guard<std::mutex> lock(g_ledgerMutex);
    g_poisonedSet.clear();
    g_preLedgerPoisons.clear();
    ++g_generation;
}

int32_t asccomm_rtsq_takeover_retire(ThreadHandle* threads, uint32_t threadNum)
{
    if (threads == nullptr || threadNum == 0) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER][RETIRE] invalid thread list, threads[%p], threadNum[%u].",
            static_cast<const void*>(threads), threadNum);
        return static_cast<int32_t>(ASCCOMM_E_PARA);
    }
    resolve_callback_symbols();
    struct RetiredContext {
        bool registered;
        std::shared_ptr<RtsqTakeoverLedger> ledger;
    };
    std::vector<RetiredContext> retired;
    std::vector<uint64_t> unregisterHandles;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        bool tracked = false;
        for (uint32_t index = 0; index < threadNum; ++index) {
            if (g_ledgers.find(threads[index]) != g_ledgers.end() ||
                g_registeredHandles.find(threads[index]) != g_registeredHandles.end() ||
                g_pendingUnregisters.find(threads[index]) != g_pendingUnregisters.end()) {
                tracked = true;
                break;
            }
        }
        // 注销回调不可用时不动任何账本：否则 hcomm 侧注册残留，之后无法重新注册。
        if (tracked && g_unregisterCallback == nullptr) {
            ASCCOMM_ERROR("[RTSQ_TAKEOVER][RETIRE] unregister callback unavailable, refuse to retire.");
            return static_cast<int32_t>(ASCCOMM_E_UNAVAIL);
        }
        std::set<uint64_t> toUnregister;
        for (uint32_t index = 0; index < threadNum; ++index) {
            // 建账前置毒没有账本，按句柄记录清除。
            auto poisoned = g_preLedgerPoisons.find(threads[index]);
            if (poisoned != g_preLedgerPoisons.end()) {
                g_poisonedSet.erase(poisoned->second);
                g_preLedgerPoisons.erase(poisoned);
            }
            // 上次注销失败的句柄，本次重试。
            if (g_pendingUnregisters.find(threads[index]) != g_pendingUnregisters.end()) {
                toUnregister.insert(threads[index]);
            }
            bool registered = false;
            auto ledger = detach_ledger_locked(threads[index], registered);
            if (ledger == nullptr) {
                continue;
            }
            g_poisonedSet.erase(RtsqTakeoverPoisonKey{ledger->localDevId, ledger->sqId});
            if (registered) {
                toUnregister.insert(threads[index]);
            }
            retired.push_back(RetiredContext{registered, std::move(ledger)});
        }
        // 出锁前登记为待注销：注销失败的句柄留待下次退役重试。
        g_pendingUnregisters.insert(toUnregister.begin(), toUnregister.end());
        unregisterHandles.assign(toUnregister.begin(), toUnregister.end());
    }
    bool unregisterFailed = false;
    for (uint64_t threadHandle : unregisterHandles) {
        const int32_t ret = g_unregisterCallback(threadHandle);
        if (ret != HCCL_SUCCESS) {
            // 注销失败不能视为已注销：保留待注销状态并向上报错。
            unregisterFailed = true;
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER][RETIRE] unregister callback failed ret[%d] handle[0x%llx]; keep pending for retry.",
                ret, static_cast<unsigned long long>(threadHandle));
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(g_ledgerMutex);
            g_pendingUnregisters.erase(threadHandle);
        }
    }
    for (const RetiredContext& item : retired) {
        if (!item.registered) {
            continue;
        }
        ASCCOMM_INFO(
            "[RTSQ_TAKEOVER][RETIRE] context retired, dev[%u] stream[%u] sq[%u] handle[0x%llx].",
            item.ledger->localDevId, item.ledger->streamId, item.ledger->sqId,
            static_cast<unsigned long long>(item.ledger->threadHandle));
    }
    return unregisterFailed ? static_cast<int32_t>(ASCCOMM_E_UNAVAIL) : static_cast<int32_t>(ASCCOMM_SUCCESS);
}

Asc::RtsqTakeoverMode asccomm_rtsq_takeover_ensure(ThreadEntity& thread, ChannelEntity& channel)
{
    resolve_callback_symbols();
    if (g_callbackSymbolState != Asc::RtsqPollSymbolState::AVAILABLE) {
        return RtsqTakeoverMode::LEGACY;
    }
    if (channel.sqNum == 0 || channel.sqContextAddr == nullptr ||
        channel.sqContextAddr[0].type != HCOMM_SQ_CONTEXT_TYPE_UB_JFS) {
        return RtsqTakeoverMode::LEGACY;
    }
    if (thread.sqContextAddr == nullptr || asccomm_resolve_thread_rtsq(&thread) != ASCCOMM_SUCCESS) {
        return RtsqTakeoverMode::LEGACY;
    }
    const HcommRtsqContext& rtsq = thread.sqContextAddr->contextInfo.rtsqContext;
    if (rtsq.sqDepth == 0 || rtsq.sqBaseAddr == 0) {
        return RtsqTakeoverMode::LEGACY;
    }
    uint32_t localDevId = 0;
    if (drvGetLocalDevIDByHostDevID(thread.devInfo.devPhyId, &localDevId) != 0) {
        return RtsqTakeoverMode::LEGACY;
    }
    const uint64_t threadHandle = HandleOf(thread);
    // 快路径：账本跨多次 preflight 复用，避免丢失已就绪绝对 head 域和待消费门铃记录；
    // 账本身份只取 (ThreadHandle, sqId)：同一 ThreadEntity/RTSQ 上切换 Channel 时复用账本，
    // 旧 Channel 的在途门铃记录与 per-jetty 状态全部保留。
    std::shared_ptr<RtsqTakeoverLedger> stale;
    {
        bool staleRegistered = false;
        RtsqTakeoverLedger* existing = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_ledgerMutex);
            // 注销失败的句柄在 hcomm 侧仍残留注册，重建账本会重复 Register，须先重试退役。
            if (is_unregister_pending_locked(threadHandle)) {
                ASCCOMM_ERROR(
                    "[RTSQ_TAKEOVER] handle has pending unregister, refuse re-register; dev[%u] stream[%u] sq[%u].",
                    localDevId, rtsq.streamId, rtsq.sqId);
                return RtsqTakeoverMode::NOT_RESOLVED;
            }
            auto it = g_ledgers.find(threadHandle);
            if (it != g_ledgers.end()) {
                existing = it->second.get();
                if (existing->sqId == rtsq.sqId) {
                    // 同一 RTSQ 换 Channel：只增量登记新 jetty，不重建账本。
                    if (!register_jetty_ledgers_locked(*existing, channel)) {
                        ASCCOMM_ERROR(
                            "[RTSQ_TAKEOVER] jetty ledger table full; refuse incremental register, sq[%u].",
                            existing->sqId);
                        return RtsqTakeoverMode::NOT_RESOLVED;
                    }
                } else {
                    // entity 地址被复用到另一条 RTSQ：摘除旧账本，但保留注册标记以便先等回调屏障。
                    stale = detach_ledger_locked(threadHandle, staleRegistered);
                    existing = nullptr;
                }
            }
        }
        if (existing != nullptr) {
            // 镜像落后于硬件 head 时先校正一次，避免用失配数据做后续流控判断（HAL 查询放在表锁外）。
            sync_stale_rtsq_head(*existing);
            return (existing->errorState.load(std::memory_order_acquire) != 0) ? RtsqTakeoverMode::NOT_RESOLVED :
                                                                                 RtsqTakeoverMode::ACTIVE;
        }
        if (!staleRegistered) {
            // 无存活注册，无需等待屏障。
            stale.reset();
        }
        if (stale != nullptr) {
            // 插入新账本前必须先注销旧注册，否则旧 RTSQ 还在途中的回调可能给新域做锚定。
            if (g_unregisterCallback != nullptr) {
                (void)g_unregisterCallback(threadHandle); // 回调屏障
            }
            stale.reset();
        }
    }
    if (is_poisoned(localDevId, rtsq.sqId)) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] context poisoned by prior error, refuse re-register; dev[%u] stream[%u] sq[%u].",
            localDevId, rtsq.streamId, rtsq.sqId);
        return RtsqTakeoverMode::NOT_RESOLVED;
    }
    // 静默门禁以硬件为准：仅凭 pendingSqeCnt 或 per-entity head/tail 镜像不可靠（v2 布局下多个
    // ThreadEntity 共享同一硬件 SQ）。直接查 head/tail 寄存器判断在途区间 [hwHead, hwTail)：
    //   - 区间为空：此前消费已在旧解释器下退休，可以注册；
    //   - 在途为非门铃 SQE：不推进 entity CI，可安全退休，仍算静默；
    //   - 在途门铃已登记在共享该硬件 SQ 的某本账本中：本引擎自有在途，允许注册并由回调消费；
    //   - 在途门铃未登记：注册前由旧路径提交，PI 无人接管，注册会卡死 entity CI，
    //     有界等待硬件 head 前进，超时后置毒并拒绝。
    uint32_t hwHead = rtsq.sqHead;
    uint32_t hwTail = rtsq.sqTail;
    if (query_sq_register(localDevId, rtsq.sqId, DRV_SQCQ_PROP_SQ_HEAD, hwHead) != ASCCOMM_SUCCESS ||
        query_sq_register(localDevId, rtsq.sqId, DRV_SQCQ_PROP_SQ_TAIL, hwTail) != ASCCOMM_SUCCESS) {
        // 寄存器查询失败是终止性的：直接置毒，避免下次 preflight 反复重试。
        mark_poisoned_before_ledger(threadHandle, localDevId, rtsq.sqId);
        return RtsqTakeoverMode::NOT_RESOLVED;
    }
    // 门禁按归属分类：共享同一硬件 SQ 的各 ThreadEntity 账本都参与匹配，避免把本引擎上一 Channel
    // 的合法在途门铃误判为未知在途；仅对匹配不到记录的门铃有界等待硬件 head 前进。
    std::vector<RtsqTakeoverLedger*> siblingLedgers;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        for (const auto& entry : g_ledgers) {
            if (entry.second != nullptr && entry.second->sqBaseAddr == rtsq.sqBaseAddr) {
                siblingLedgers.push_back(entry.second.get());
            }
        }
    }
    InflightDoorbellClass doorbells =
        classify_inflight_doorbells(siblingLedgers, rtsq.sqBaseAddr, rtsq.sqDepth, hwHead, hwTail);
    if (doorbells.unknown > 0) {
        ASCCOMM_WARNING(
            "[RTSQ_TAKEOVER] RTSQ not settled: unknown in-flight doorbell SQE present, hwHead[%u] hwTail[%u] "
            "depth[%u] owned[%u] unknown[%u] pending[%u] mirrorHead[%u] mirrorTail[%u].",
            hwHead, hwTail, rtsq.sqDepth, doorbells.owned, doorbells.unknown, rtsq.pendingSqeCnt, rtsq.sqHead,
            rtsq.sqTail);
    }
    const auto settleStart = std::chrono::steady_clock::now();
    // 未知在途门铃的有界等待复用 SQ 满超时口径：timeout==0 与 asccomm_get_sq_full_timeout() 语义一致，
    // 表示无限等待；否则按秒计。默认 1856s 对门禁过长，这里再施加 1s 上限，避免长时间占住提交线程。
    const uint32_t sqFullTimeout = asccomm_get_sq_full_timeout();
    const uint32_t settleTimeoutMs = (sqFullTimeout == 0) ? 0U : std::min(sqFullTimeout, 1U) * 1000U;
    while (doorbells.unknown > 0) {
        if (is_poisoned(localDevId, rtsq.sqId)) {
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        if (query_sq_register(localDevId, rtsq.sqId, DRV_SQCQ_PROP_SQ_HEAD, hwHead) != ASCCOMM_SUCCESS ||
            query_sq_register(localDevId, rtsq.sqId, DRV_SQCQ_PROP_SQ_TAIL, hwTail) != ASCCOMM_SUCCESS) {
            mark_poisoned_before_ledger(threadHandle, localDevId, rtsq.sqId);
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        doorbells = classify_inflight_doorbells(siblingLedgers, rtsq.sqBaseAddr, rtsq.sqDepth, hwHead, hwTail);
        if (doorbells.unknown == 0) {
            break;
        }
        if (settleTimeoutMs != 0 &&
            std::chrono::steady_clock::now() - settleStart >= std::chrono::milliseconds(settleTimeoutMs)) {
            mark_poisoned_before_ledger(threadHandle, localDevId, rtsq.sqId);
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] RTSQ not settled after bounded wait; unknown in-flight doorbell SQE present, "
                "dev[%u] sqId[%u] settleTimeout/ms[%u] hwHead[%u] hwTail[%u] depth[%u] owned[%u] unknown[%u].",
                localDevId, rtsq.sqId, settleTimeoutMs, hwHead, hwTail, rtsq.sqDepth, doorbells.owned,
                doorbells.unknown);
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        (void)asccomm_try_launch_registered_threads();
        std::this_thread::yield();
    }

    // 竞态保护：daemon 轮询可能在上面的门禁和下面建账本之间就把这条队列 poison 了。
    if (is_poisoned(localDevId, rtsq.sqId)) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] context poisoned by prior error, refuse re-register; dev[%u] stream[%u] sq[%u].",
            localDevId, rtsq.streamId, rtsq.sqId);
        return RtsqTakeoverMode::NOT_RESOLVED;
    }

    RtsqTakeoverLedger* inserted = nullptr;
    bool needRegister = false;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        // 门禁执行期间，可能已有另一个线程注册了同一上下文，或 retire 注销失败留下待注销态。
        if (is_unregister_pending_locked(threadHandle)) {
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] handle has pending unregister, refuse re-register; dev[%u] stream[%u] sq[%u].",
                localDevId, rtsq.streamId, rtsq.sqId);
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        auto it = g_ledgers.find(threadHandle);
        if (it != g_ledgers.end()) {
            RtsqTakeoverLedger* existing = it->second.get();
            if (existing->sqId == rtsq.sqId) {
                if (!register_jetty_ledgers_locked(*existing, channel)) {
                    ASCCOMM_ERROR(
                        "[RTSQ_TAKEOVER] jetty ledger table full; refuse incremental register, sq[%u].",
                        existing->sqId);
                    return RtsqTakeoverMode::NOT_RESOLVED;
                }
                return (existing->errorState.load(std::memory_order_acquire) != 0) ? RtsqTakeoverMode::NOT_RESOLVED :
                                                                                     RtsqTakeoverMode::ACTIVE;
            }
            // 同一个 handle 并发重建不是支持的用法；直接拒绝，避免在表锁里把活着的回调注销掉。
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] handle reused concurrently for a different RTSQ, refuse; sq[%u] current[%u].",
                rtsq.sqId, existing->sqId);
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        auto ledger = std::make_shared<RtsqTakeoverLedger>();
        ledger->threadHandle = threadHandle;
        ledger->devPhyId = thread.devInfo.devPhyId;
        ledger->streamId = rtsq.streamId;
        ledger->sqId = rtsq.sqId;
        ledger->channel = &channel;
        ledger->rtsq = &thread.sqContextAddr->contextInfo.rtsqContext;
        ledger->context = thread.sqContextAddr;
        ledger->dieId = channel.devInfo.dieId;
        ledger->funcId = channel.devInfo.funcId;
        ledger->localDevId = localDevId;
        ledger->sqBaseAddr = rtsq.sqBaseAddr;
        ledger->sqDepth = rtsq.sqDepth;
        ledger->wrapMax = WrapMaxOfDepth(rtsq.sqDepth);
        // 以注册时共享 tail 为序列锚点；若硬件还有在途 SQE，按前向距离回推实际 head。
        // hcomm 回调传入的 head 与本锚点同属共享绝对域，任意一次回调都可直接从该 head 消费。
        uint32_t initialHeadSeq = hwTail;
        if (hwHead != hwTail) {
            const uint32_t inflight = (hwTail + rtsq.sqDepth - hwHead) % rtsq.sqDepth;
            initialHeadSeq = Asc::WrapAdd(hwTail, ledger->wrapMax - inflight, ledger->wrapMax);
        }
        ledger->ascHeadCursor.store(initialHeadSeq, std::memory_order_release);
        ledger->phaseSubmittedSeq.store(hwTail, std::memory_order_release);
        ledger->rtsqHeadSeq.store(initialHeadSeq, std::memory_order_release);
        ledger->submittedTailAbs = hwTail;
        // 共享累计 tail 由 hcomm 播种、由发布路径推进；这里只在它与硬件槽位失配时
        // 做一次非破坏性锚定，避免用槽位值覆盖已经有效的绝对域。
        const uint32_t sharedTotal =
            __atomic_load_n(&ledger->context->contextInfo.rtsqContext.sqTotalTail, __ATOMIC_ACQUIRE);
        if (sharedTotal == UINT32_MAX || sharedTotal % rtsq.sqDepth != hwTail) {
            __atomic_store_n(&ledger->context->contextInfo.rtsqContext.sqTotalTail, hwTail, __ATOMIC_RELEASE);
        }
        ledger->dbSendDepth = rtsq.sqDepth * DB_SEND_DEPTH_MULTIPLE;
        ledger->dbSendSlots.assign(ledger->dbSendDepth, AscDbSendSlot{});
        ledger->dbSendHead.store(0, std::memory_order_release);
        ledger->dbSendTail.store(0, std::memory_order_release);
        // Register() 前按 jfs 增量登记 per-jetty 序列表（key 为稳定的 ChannelEntity ubJfs 指针），
        // 必须在账本入 g_ledgers 之前完成；入表后提交与回调只读访问，无需加锁。
        if (!register_jetty_ledgers_locked(*ledger, channel)) {
            ASCCOMM_ERROR("[RTSQ_TAKEOVER] jetty ledger table full; refuse register, sq[%u].", ledger->sqId);
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        ledger->errorState.store(0, std::memory_order_release);
        ledger->generation = ++g_generation;
        inserted = ledger.get();
        // 先入表再 Register()：回调到来时账本已就绪；Register() 放在释放表锁后执行，
        // 避免 hcomm mtx_ -> g_ledgerMutex 的反向加锁。
        g_ledgers.emplace(threadHandle, std::move(ledger));
        needRegister = (g_registeredHandles.find(threadHandle) == g_registeredHandles.end());
    }
    if (needRegister) {
        int32_t ret = g_registerCallback(threadHandle, &asccomm_rtsq_takeover_poll_callback);
        if (ret != HCCL_SUCCESS) {
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] register callback failed ret[%d] handle[0x%llx].", static_cast<int32_t>(ret),
                static_cast<unsigned long long>(threadHandle));
            // 回滚表项，好让后续 ensure() 能干净地重试。
            std::shared_ptr<RtsqTakeoverLedger> rolledBack;
            {
                std::lock_guard<std::mutex> lock(g_ledgerMutex);
                auto it = g_ledgers.find(threadHandle);
                if (it != g_ledgers.end() && it->second.get() == inserted) {
                    rolledBack = std::move(it->second);
                    g_ledgers.erase(it);
                }
                g_registeredHandles.erase(threadHandle);
            }
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        g_registeredHandles.insert(threadHandle);
    }
    ASCCOMM_INFO(
        "[RTSQ_TAKEOVER] context registered, dev[%u] stream[%u] sq[%u] depth[%u] base[0x%llx] anchor[%u] "
        "headSeq[%u] hwHead[%u] jettyNum[%u] handle[0x%llx].",
        thread.devInfo.devPhyId, rtsq.streamId, rtsq.sqId, rtsq.sqDepth,
        static_cast<unsigned long long>(rtsq.sqBaseAddr), hwTail, inserted->rtsqHeadSeq.load(std::memory_order_acquire),
        hwHead, static_cast<uint32_t>(inserted->jettyLedgers.size()), static_cast<unsigned long long>(threadHandle));
    return RtsqTakeoverMode::ACTIVE;
}

asccomm_result asccomm_rtsq_takeover_wait_space(ThreadEntity& thread, ChannelEntity& channel, uint32_t wqeCount)
{
    RtsqTakeoverLedger* ledger = find_ledger_for_thread(thread);
    if (ledger == nullptr) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] no context for thread; refuse submission, dev[%u], sqContextAddrIsNull[%d].",
            thread.devInfo.devPhyId, thread.sqContextAddr == nullptr ? 1 : 0);
        return ASCCOMM_E_UNAVAIL;
    }
    if (ledger->errorState.load(std::memory_order_acquire) != 0) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] context in error state[%d]; refuse submission, sq[%u].",
            ledger->errorState.load(std::memory_order_acquire), ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    // 复核 entity：Jetty 层需 channel 的 UB JFS 上下文，RTSQ 层需 thread 的 RTSQ 上下文，
    // 防止用过期 channel 驱动账本。
    if (channel.sqNum == 0 || channel.sqContextAddr == nullptr ||
        channel.sqContextAddr[0].type != HCOMM_SQ_CONTEXT_TYPE_UB_JFS || ledger->rtsq == nullptr) {
        const bool hasSqCtx = (channel.sqContextAddr != nullptr);
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] invalid UB JFS/RTSQ context; refuse submission, sq[%u], sqNum[%u], "
            "sqContextAddrIsNull[%d], sqCtxType[%d], rtsqSet[%d].",
            ledger->sqId, channel.sqNum, hasSqCtx ? 0 : 1,
            hasSqCtx ? static_cast<int32_t>(channel.sqContextAddr[0].type) : -1, ledger->rtsq != nullptr ? 1 : 0);
        return ASCCOMM_E_UNAVAIL;
    }
    const HcommJfsContext& jfs = channel.sqContextAddr[0].contextInfo.ubJfs;
    if (jfs.sqDepth == 0 || ledger->rtsq->sqDepth == 0) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] invalid SQ depth; refuse submission, sq[%u], jettyDepth[%u], rtsqDepth[%u].", ledger->sqId,
            jfs.sqDepth, ledger->rtsq->sqDepth);
        return ASCCOMM_E_UNAVAIL;
    }

    // 双层反压（对齐 hcomm）：
    //   Jetty 层：inflight(PI-CI) + wqeCount > jfs.sqDepth 判满；
    //   RTSQ  层：availableSpace <= pendingSqeCnt 判满；
    // 均用严格边界，不额外预留槽位。
    const auto startTime = std::chrono::steady_clock::now();
    constexpr auto printInterval = std::chrono::seconds(5); // hcomm SQ_FULL_PRINT_INTERVAL
    auto lastPrint = startTime - printInterval;
    const uint32_t timeout = asccomm_get_sq_full_timeout();
    while (true) {
        if (ledger->errorState.load(std::memory_order_acquire) != 0) {
            return ASCCOMM_E_UNAVAIL;
        }
        const bool jettyFull = jetty_sq_overflow(jfs, wqeCount);
        uint32_t availableSpace = rtsq_available_space(*ledger);
        bool rtsqFull = availableSpace <= ledger->rtsq->pendingSqeCnt;
        if (!jettyFull && !rtsqFull) {
            return ASCCOMM_SUCCESS;
        }
        if (rtsqFull) {
            // 仅当缓存值判满时重读硬件 head；仅 Jetty 层等待时保持纯自旋。
            refresh_rtsq_head(*ledger);
            availableSpace = rtsq_available_space(*ledger);
            rtsqFull = availableSpace <= ledger->rtsq->pendingSqeCnt;
        }
        if (!jettyFull && !rtsqFull) {
            return ASCCOMM_SUCCESS;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - lastPrint >= printInterval) {
            ASCCOMM_INFO(
                "[RTSQ_TAKEOVER][WAIT] sq[%u] jetty[%u] pi[%u] ci[%u] jettyDepth[%u] rtsqAvail[%u] pending[%u] "
                "rtsqDepth[%u] need[%u].",
                ledger->sqId, jfs.jfsID, LoadUbPi(jfs), LoadUbCi(jfs), jfs.sqDepth, availableSpace,
                ledger->rtsq->pendingSqeCnt, ledger->rtsq->sqDepth, wqeCount);
            lastPrint = now;
        }
        if (timeout != 0 && now - startTime >= std::chrono::seconds(timeout)) {
            // 超时为终止性错误：置毒并停止提交，ensure() 无法复活该上下文。
            ledger->errorState.store(-1, std::memory_order_release);
            mark_poisoned(ledger->localDevId, ledger->sqId);
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] wait timeout[%us], poison context; sq[%u] jetty[%u] pi[%u] ci[%u] jettyDepth[%u] "
                "rtsqAvail[%u] pending[%u] rtsqDepth[%u] need[%u].",
                timeout, ledger->sqId, jfs.jfsID, LoadUbPi(jfs), LoadUbCi(jfs), jfs.sqDepth, availableSpace,
                ledger->rtsq->pendingSqeCnt, ledger->rtsq->sqDepth, wqeCount);
            return ASCCOMM_E_TIMEOUT;
        }
        if (rtsqFull) {
            // 等 RTSQ head 前进时顺带调度已注册线程（等价 hcomm 调度所有 stream）。
            (void)asccomm_try_launch_registered_threads();
        }
        std::this_thread::yield();
    }
}

asccomm_result asccomm_rtsq_takeover_submitted(
    ThreadEntity& thread, ChannelEntity& channel, const HcommJfsContext& jfs, uint16_t piValue)
{
    (void)channel;
    RtsqTakeoverLedger* ledger = find_ledger_for_thread(thread);
    if (ledger == nullptr || ledger->rtsq == nullptr) {
        // 未接管（LEGACY）或上下文不完整：没有要记的，流控交给调用方的 legacy 路径。
        return ASCCOMM_SUCCESS;
    }
    if (ledger->errorState.load(std::memory_order_acquire) != 0) {
        ASCCOMM_ERROR("[RTSQ_TAKEOVER] context poisoned; refuse doorbell record, sq[%u].", ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    AscJettyCiLedger* jetty = find_jetty_ledger(*ledger, &jfs);
    if (jetty == nullptr) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] no per-jetty sequence for jetty[%u]; refuse doorbell record, sq[%u].", jfs.jfsID,
            ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    // 用已发布绝对 tail + pendingSqeCnt 预测门铃 SQE 的绝对环槽位（对齐 hcomm RecordDbSendSlot）；
    // 必须在 SQE 被消费前记账，否则快速完成会被误判为他方槽位；槽位在环满等待前快照。
    // 共享 sqTotalTail 由发布路径在 ConfigSqTail 成功后推进，此处只读不写，避免提前于硬件发布。
    resync_tail_total_from_shared(*ledger);
    const uint32_t pending = ledger->rtsq->pendingSqeCnt;
    const uint32_t slotAbs = Asc::WrapAdd(ledger->submittedTailAbs, pending, ledger->wrapMax);

    // 记录环满时在此等待消费者（对齐 hcomm RecordDbSendSlot/CheckLaunchTaskStatus），
    // 等待期间调度待发批次，并沿用相同超时。
    uint32_t tail = ledger->dbSendTail.load(std::memory_order_acquire);
    const uint32_t nextTail = (tail + 1U == ledger->dbSendDepth) ? 0U : (tail + 1U);
    if (nextTail == ledger->dbSendHead.load(std::memory_order_acquire)) {
        const auto startTime = std::chrono::steady_clock::now();
        constexpr auto printInterval = std::chrono::seconds(5); // hcomm PRINT_INTERVAL
        auto lastPrint = startTime - printInterval;
        const uint32_t timeout = asccomm_get_sq_full_timeout();
        while (nextTail == ledger->dbSendHead.load(std::memory_order_acquire)) {
            if (ledger->errorState.load(std::memory_order_acquire) != 0) {
                return ASCCOMM_E_UNAVAIL;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now - lastPrint >= printInterval) {
                ASCCOMM_INFO(
                    "[RTSQ_TAKEOVER][DB_SEND] ring full, waiting consumer; sq[%u] head[%u] tail[%u] depth[%u].",
                    ledger->sqId, ledger->dbSendHead.load(std::memory_order_acquire), tail, ledger->dbSendDepth);
                lastPrint = now;
            }
            if (timeout != 0 && now - startTime >= std::chrono::seconds(timeout)) {
                // 超时则在建 SQE 前返回错误并置毒，调用方中止发门铃。
                ledger->errorState.store(-1, std::memory_order_release);
                mark_poisoned(ledger->localDevId, ledger->sqId);
                ASCCOMM_ERROR(
                    "[RTSQ_TAKEOVER] dbSendSlots full timeout[%us], poison context; sq[%u] head[%u] tail[%u] "
                    "depth[%u].",
                    timeout, ledger->sqId, ledger->dbSendHead.load(std::memory_order_acquire), tail,
                    ledger->dbSendDepth);
                return ASCCOMM_E_TIMEOUT;
            }
            (void)asccomm_try_launch_registered_threads();
            std::this_thread::yield();
        }
    }
    AscDbSendSlot& slot = ledger->dbSendSlots[tail];
    slot.wrapSlotIdx = slotAbs;
    slot.seqIdx = jetty->dbSendSeq++;
    slot.piValue = piValue;
    slot.jfs = const_cast<HcommJfsContext*>(&jfs);
    ledger->dbSendTail.store(nextTail, std::memory_order_release);
    ledger->phaseSubmittedSeq.store(Asc::WrapAdd(slotAbs, 1U, ledger->wrapMax), std::memory_order_release);
    return ASCCOMM_SUCCESS;
}

asccomm_result asccomm_rtsq_takeover_record_at(
    ThreadEntity& thread, ChannelEntity& channel, const HcommJfsContext& jfs, uint16_t piValue, uint32_t slotOffset)
{
    RtsqTakeoverLedger* ledger = find_ledger_for_thread(thread);
    if (ledger == nullptr || ledger->rtsq == nullptr) {
        // 未接管：没有消费者，direct 回放沿用 legacy 路径。
        return ASCCOMM_SUCCESS;
    }
    if (ledger->errorState.load(std::memory_order_acquire) != 0) {
        ASCCOMM_ERROR("[RTSQ_TAKEOVER] context poisoned; refuse direct doorbell record, sq[%u].", ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    AscJettyCiLedger* jetty = find_jetty_ledger(*ledger, &jfs);
    if (jetty == nullptr) {
        // 同一 ThreadEntity 切换 Channel 时补登记新 jetty；登记只发布只读表项，无需等待回调。
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        auto it = g_ledgers.find(HandleOf(thread));
        if (it == g_ledgers.end() || it->second.get() != ledger || !register_jetty_ledgers_locked(*ledger, channel)) {
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] no per-jetty sequence for direct jetty[%u]; refuse doorbell record, sq[%u].",
                jfs.jfsID, ledger->sqId);
            return ASCCOMM_E_UNAVAIL;
        }
        jetty = find_jetty_ledger(*ledger, &jfs);
        if (jetty == nullptr) {
            return ASCCOMM_E_UNAVAIL;
        }
    }
    const uint32_t publishedTail = __atomic_load_n(&ledger->rtsq->sqTotalTail, __ATOMIC_ACQUIRE);
    if (publishedTail == UINT32_MAX) {
        ASCCOMM_ERROR("[RTSQ_TAKEOVER] invalid published tail; refuse direct doorbell record, sq[%u].", ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    const uint32_t slotAbs = Asc::WrapAdd(publishedTail, slotOffset, ledger->wrapMax);

    uint32_t tail = ledger->dbSendTail.load(std::memory_order_acquire);
    const uint32_t nextTail = (tail + 1U == ledger->dbSendDepth) ? 0U : (tail + 1U);
    if (nextTail == ledger->dbSendHead.load(std::memory_order_acquire)) {
        const auto startTime = std::chrono::steady_clock::now();
        const uint32_t timeout = asccomm_get_sq_full_timeout();
        while (nextTail == ledger->dbSendHead.load(std::memory_order_acquire)) {
            if (ledger->errorState.load(std::memory_order_acquire) != 0) {
                return ASCCOMM_E_UNAVAIL;
            }
            if (timeout != 0 && std::chrono::steady_clock::now() - startTime >= std::chrono::seconds(timeout)) {
                ledger->errorState.store(-1, std::memory_order_release);
                mark_poisoned(ledger->localDevId, ledger->sqId);
                ASCCOMM_ERROR(
                    "[RTSQ_TAKEOVER] direct dbSendSlots full timeout[%us], poison context; sq[%u] head[%u] tail[%u] "
                    "depth[%u].",
                    timeout, ledger->sqId, ledger->dbSendHead.load(std::memory_order_acquire), tail,
                    ledger->dbSendDepth);
                return ASCCOMM_E_TIMEOUT;
            }
            std::this_thread::yield();
        }
    }
    AscDbSendSlot& slot = ledger->dbSendSlots[tail];
    slot.wrapSlotIdx = slotAbs;
    slot.seqIdx = jetty->dbSendSeq++;
    slot.piValue = piValue;
    slot.jfs = const_cast<HcommJfsContext*>(&jfs);
    ledger->dbSendTail.store(nextTail, std::memory_order_release);
    ledger->phaseSubmittedSeq.store(Asc::WrapAdd(slotAbs, 1U, ledger->wrapMax), std::memory_order_release);
    return ASCCOMM_SUCCESS;
}
