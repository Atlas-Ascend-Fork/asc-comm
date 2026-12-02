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
#include "asccomm_runtime.h"
#include "ascend_hal.h"
#include "hccl/hccl_types.h"
#include "../stream/sqe_v82.h"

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
std::unordered_map<uint64_t, std::unique_ptr<RtsqTakeoverLedger>> g_ledgers;
// 已成功注册的 handle：账本先入 g_ledgers 再 Register()，此集合记录注册结果，
// 并决定销毁账本前是否需要先 Unregister()。
std::set<uint64_t> g_registeredHandles;
uint32_t g_generation = 0;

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
std::unique_ptr<RtsqTakeoverLedger> detach_ledger_locked(uint64_t threadHandle, bool& wasRegistered)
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
    if (advance == 0 || advance >= ledger.sqDepth) {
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

// 将提交侧 tail 绝对镜像重新对齐到共享 tail（对齐 hcomm RtsqA5::ResyncTailTotalFromShared）；
// 镜像过期会使 wrapSlotIdx 落到完成游标永远到不了的位置。
void resync_tail_total_from_shared(RtsqTakeoverLedger& ledger)
{
    if (ledger.rtsq == nullptr) {
        return;
    }
    const uint32_t sharedTail = __atomic_load_n(&ledger.rtsq->sqTail, __ATOMIC_ACQUIRE);
    if (sharedTail >= ledger.sqDepth) {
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

// 扫描硬件在途区间 [head, tail) 是否存在未消费的 UBDMA 门铃 SQE。门铃 SQE 携带 jetty PI，
// 其 CI 更新需由完成解释器接管；非门铃 SQE（等待栅格、SDMA 拷贝）不推进 CI，可安全退休。
// 发射路径始终预留至少一个空槽，故 head == tail 只表示硬件队列空。
bool inflight_range_has_pending_doorbell(uint64_t sqBaseAddr, uint32_t sqDepth, uint32_t hwHead, uint32_t hwTail)
{
    if (hwHead >= sqDepth || hwTail >= sqDepth || hwHead == hwTail) {
        return false;
    }
    const uint32_t count = hwTail > hwHead ? hwTail - hwHead : sqDepth - (hwHead - hwTail);
    for (uint32_t step = 0; step < count; ++step) {
        const uint32_t slot = (hwHead + step) % sqDepth;
        const uint64_t sqeAddr = sqBaseAddr + static_cast<uint64_t>(slot) * HCOMM_RESOURCE_RTSQ_SQE_SIZE;
        const auto* sqe =
            reinterpret_cast<const volatile Asc::Rt91095StarsUbdmaDBmodeSqe*>(static_cast<uintptr_t>(sqeAddr));
        if (sqe->header.type == static_cast<uint8_t>(Asc::Rt91095StarsSqeType::RT_91095_SQE_TYPE_UBDMA) &&
            sqe->mode == Asc::Rt91095UbDmaSqeMode::RT_91095_SQE_DOORBELL_MODE) {
            return true;
        }
    }
    return false;
}

} // namespace

void asccomm_rtsq_takeover_poll_callback(uint64_t threadHandle, uint32_t curHead)
{
    RtsqTakeoverLedger* ledger = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        auto it = g_ledgers.find(threadHandle);
        if (it == g_ledgers.end()) {
            // 未接管/已注销：不碰任何账本，直接忽略。
            return;
        }
        ledger = it->second.get();
    }
    if (ledger->errorState.load(std::memory_order_acquire) != 0) {
        return;
    }
    if (!ledger->headDomainReady.load(std::memory_order_acquire)) {
        // 首次回调仅建立域映射；注册到首次回调之间的完成（无 asc-comm 门铃）被有意忽略。
        ledger->firstHcommHead = curHead;
        ledger->headDomainReady.store(true, std::memory_order_release);
        return;
    }
    const uint32_t advance = Asc::RtsqSeqDistance(curHead, ledger->firstHcommHead, ledger->wrapMax);
    const uint32_t newCursor = Asc::WrapAdd(ledger->headBaseSeq, advance, ledger->wrapMax);
    const uint32_t cursor = ledger->ascHeadCursor.load(std::memory_order_acquire);
    if (newCursor == cursor) {
        return;
    }
    if (Asc::RtsqSeqDistance(newCursor, cursor, ledger->wrapMax) >= ledger->sqDepth) {
        // 单轮推进整圈说明映射不再可信：置毒并停止提交。
        ledger->errorState.store(-1, std::memory_order_release);
        mark_poisoned(ledger->localDevId, ledger->sqId);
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
    std::vector<std::unique_ptr<RtsqTakeoverLedger>> dropped;
    {
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        registered.assign(g_registeredHandles.begin(), g_registeredHandles.end());
        dropped.reserve(g_ledgers.size());
        for (auto& entry : g_ledgers) {
            consume_to_cursor_locked(*entry.second, entry.second->phaseSubmittedSeq.load(std::memory_order_acquire));
            dropped.push_back(std::move(entry.second));
        }
        g_ledgers.clear();
        g_registeredHandles.clear();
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
    ++g_generation;
}

Asc::RtsqTakeoverMode asccomm_rtsq_takeover_ensure(ThreadEntity& thread, ChannelEntity& channel)
{
    return RtsqTakeoverMode::LEGACY;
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
    // 快路径：账本跨多次 preflight 复用，避免丢失 headBaseSeq/firstHcommHead 锚点和待消费门铃记录；
    // 仅当 (channel, sq) 变化或已置毒时才重建。
    std::unique_ptr<RtsqTakeoverLedger> stale;
    {
        bool staleRegistered = false;
        std::lock_guard<std::mutex> lock(g_ledgerMutex);
        auto it = g_ledgers.find(threadHandle);
        if (it != g_ledgers.end()) {
            RtsqTakeoverLedger* existing = it->second.get();
            if (existing->channel == &channel && existing->sqId == rtsq.sqId) {
                return (existing->errorState.load(std::memory_order_acquire) != 0) ? RtsqTakeoverMode::NOT_RESOLVED :
                                                                                     RtsqTakeoverMode::ACTIVE;
            }
            // entity 地址被复用到另一条 RTSQ：摘除旧账本，但保留注册标记以便先等回调屏障。
            stale = detach_ledger_locked(threadHandle, staleRegistered);
            if (!staleRegistered) {
                // 无存活注册，无需等待屏障。
                stale.reset();
            }
        }
    }
    if (stale != nullptr) {
        // 插入新账本前必须先注销旧注册，否则旧 RTSQ 还在途中的回调可能给新域做锚定。
        if (g_unregisterCallback != nullptr) {
            (void)g_unregisterCallback(threadHandle); // 回调屏障
        }
        stale.reset();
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
    //   - 在途为 UBDMA 门铃 SQE：PI 无人接管，注册会卡死 entity CI，拒绝。
    uint32_t hwHead = rtsq.sqHead;
    uint32_t hwTail = rtsq.sqTail;
    if (query_sq_register(localDevId, rtsq.sqId, DRV_SQCQ_PROP_SQ_HEAD, hwHead) != ASCCOMM_SUCCESS ||
        query_sq_register(localDevId, rtsq.sqId, DRV_SQCQ_PROP_SQ_TAIL, hwTail) != ASCCOMM_SUCCESS) {
        // 寄存器查询失败是终止性的：直接置毒，避免下次 preflight 反复重试。
        mark_poisoned(localDevId, rtsq.sqId);
        return RtsqTakeoverMode::NOT_RESOLVED;
    }
    if (inflight_range_has_pending_doorbell(rtsq.sqBaseAddr, rtsq.sqDepth, hwHead, hwTail)) {
        ASCCOMM_WARNING(
            "[RTSQ_TAKEOVER] RTSQ not settled: in-flight doorbell SQE present, hwHead[%u] hwTail[%u] depth[%u] "
            "pending[%u] mirrorHead[%u] mirrorTail[%u].",
            hwHead, hwTail, rtsq.sqDepth, rtsq.pendingSqeCnt, rtsq.sqHead, rtsq.sqTail);
        return RtsqTakeoverMode::NOT_RESOLVED;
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
        // 门禁执行期间，可能已有另一个线程注册了同一上下文。
        auto it = g_ledgers.find(threadHandle);
        if (it != g_ledgers.end()) {
            RtsqTakeoverLedger* existing = it->second.get();
            if (existing->channel == &channel && existing->sqId == rtsq.sqId) {
                return (existing->errorState.load(std::memory_order_acquire) != 0) ? RtsqTakeoverMode::NOT_RESOLVED :
                                                                                     RtsqTakeoverMode::ACTIVE;
            }
            // 同一个 handle 并发重建不是支持的用法；直接拒绝，避免在表锁里把活着的回调注销掉。
            ASCCOMM_ERROR(
                "[RTSQ_TAKEOVER] handle reused concurrently for a different RTSQ, refuse; sq[%u] current[%u].",
                rtsq.sqId, existing->sqId);
            return RtsqTakeoverMode::NOT_RESOLVED;
        }
        auto ledger = std::make_unique<RtsqTakeoverLedger>();
        ledger->threadHandle = threadHandle;
        ledger->devPhyId = thread.devInfo.devPhyId;
        ledger->streamId = rtsq.streamId;
        ledger->sqId = rtsq.sqId;
        ledger->channel = &channel;
        ledger->rtsq = &thread.sqContextAddr->contextInfo.rtsqContext;
        ledger->dieId = channel.devInfo.dieId;
        ledger->funcId = channel.devInfo.funcId;
        ledger->localDevId = localDevId;
        ledger->sqBaseAddr = rtsq.sqBaseAddr;
        ledger->sqDepth = rtsq.sqDepth;
        ledger->wrapMax = WrapMaxOfDepth(rtsq.sqDepth);
        // 以注册时的硬件 tail 作为 asc-comm 绝对域锚点；首次回调记录 firstHcommHead 后才映射
        // hcomm 域，此前退休的非门铃区间被忽略，PRIMING 期间禁止提交。
        ledger->headBaseSeq = hwTail;
        ledger->firstHcommHead = 0;
        ledger->headDomainReady.store(false, std::memory_order_release);
        ledger->ascHeadCursor.store(hwTail, std::memory_order_release);
        ledger->phaseSubmittedSeq.store(hwTail, std::memory_order_release);
        // 以注册时共享 tail 为序列锚点；若硬件还有非门铃在途，按前向距离回推实际 head。
        uint32_t initialHeadSeq = hwTail;
        if (hwHead != hwTail) {
            const uint32_t inflight = (hwTail + rtsq.sqDepth - hwHead) % rtsq.sqDepth;
            initialHeadSeq = Asc::WrapAdd(hwTail, ledger->wrapMax - inflight, ledger->wrapMax);
        }
        ledger->rtsqHeadSeq.store(initialHeadSeq, std::memory_order_release);
        ledger->submittedTailAbs = hwTail;
        ledger->dbSendDepth = rtsq.sqDepth * DB_SEND_DEPTH_MULTIPLE;
        ledger->dbSendSlots.assign(ledger->dbSendDepth, AscDbSendSlot{});
        ledger->dbSendHead.store(0, std::memory_order_release);
        ledger->dbSendTail.store(0, std::memory_order_release);
        // Register() 前建好 per-jetty 序列表（key 为稳定的 ChannelEntity ubJfs 指针），之后只读，
        // 提交与回调查表无需加锁。
        ledger->jettyLedgers.clear();
        for (uint32_t index = 0; index < channel.sqNum; ++index) {
            if (channel.sqContextAddr[index].type != HCOMM_SQ_CONTEXT_TYPE_UB_JFS) {
                continue;
            }
            AscJettyCiLedger jetty{};
            jetty.dieId = channel.devInfo.dieId;
            jetty.funcId = channel.devInfo.funcId;
            jetty.jfs = &channel.sqContextAddr[index].contextInfo.ubJfs;
            jetty.jettyId = jetty.jfs->jfsID;
            ledger->jettyLedgers.push_back(std::move(jetty));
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
            std::unique_ptr<RtsqTakeoverLedger> rolledBack;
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
        "handle[0x%llx].",
        thread.devInfo.devPhyId, rtsq.streamId, rtsq.sqId, rtsq.sqDepth,
        static_cast<unsigned long long>(rtsq.sqBaseAddr), hwTail, static_cast<unsigned long long>(threadHandle));
    return RtsqTakeoverMode::ACTIVE;
}

asccomm_result asccomm_rtsq_takeover_wait_space(ThreadEntity& thread, ChannelEntity& channel, uint32_t wqeCount)
{
    RtsqTakeoverLedger* ledger = find_ledger_for_thread(thread);
    if (ledger == nullptr) {
        ASCCOMM_ERROR("[RTSQ_TAKEOVER] no context for thread; refuse submission.");
        return ASCCOMM_E_UNAVAIL;
    }
    if (ledger->errorState.load(std::memory_order_acquire) != 0) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] context in error state[%d]; refuse submission, sq[%u].",
            ledger->errorState.load(std::memory_order_acquire), ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    if (!ledger->headDomainReady.load(std::memory_order_acquire)) {
        // PRIMING：hcomm 注册后需一次轮询回调建立域映射，期间提交会让门铃落入被忽略的 gap。
        // 上层 AICPU 调用方不会重试 E_AGAIN，故此处有界等待首个回调；超时视为终止性错误，置毒并拒绝提交。
        const auto primeStart = std::chrono::steady_clock::now();
        while (!ledger->headDomainReady.load(std::memory_order_acquire)) {
            if (ledger->errorState.load(std::memory_order_acquire) != 0) {
                return ASCCOMM_E_UNAVAIL;
            }
            if (std::chrono::steady_clock::now() - primeStart >= std::chrono::seconds(1)) {
                ASCCOMM_ERROR("[RTSQ_TAKEOVER] head domain not ready after wait; sq[%u].", ledger->sqId);
                ledger->errorState.store(-3, std::memory_order_release);
                mark_poisoned(ledger->localDevId, ledger->sqId);
                return ASCCOMM_E_TIMEOUT;
            }
            std::this_thread::yield();
        }
    }
    // 复核 entity：Jetty 层需 channel 的 UB JFS 上下文，RTSQ 层需 thread 的 RTSQ 上下文，
    // 防止用过期 channel 驱动账本。
    if (channel.sqNum == 0 || channel.sqContextAddr == nullptr ||
        channel.sqContextAddr[0].type != HCOMM_SQ_CONTEXT_TYPE_UB_JFS || ledger->rtsq == nullptr) {
        ASCCOMM_ERROR("[RTSQ_TAKEOVER] invalid UB JFS/RTSQ context; refuse submission, sq[%u].", ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    const HcommJfsContext& jfs = channel.sqContextAddr[0].contextInfo.ubJfs;
    if (jfs.sqDepth == 0 || ledger->rtsq->sqDepth == 0) {
        ASCCOMM_ERROR("[RTSQ_TAKEOVER] invalid SQ depth; refuse submission, sq[%u].", ledger->sqId);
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
        if (!ledger->headDomainReady.load(std::memory_order_acquire)) {
            return ASCCOMM_E_AGAIN;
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
                "[RTSQ_TAKEOVER] wait timeout[%us], poison context; sq[%u] jetty[%u] pi[%u] ci[%u] rtsqAvail[%u] "
                "pending[%u].",
                timeout, ledger->sqId, jfs.jfsID, LoadUbPi(jfs), LoadUbCi(jfs), availableSpace,
                ledger->rtsq->pendingSqeCnt);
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
    if (!ledger->headDomainReady.load(std::memory_order_acquire)) {
        // PRIMING 期间禁止提交；此时记账也没有消费者来映射。
        return ASCCOMM_E_AGAIN;
    }
    AscJettyCiLedger* jetty = find_jetty_ledger(*ledger, &jfs);
    if (jetty == nullptr) {
        ASCCOMM_ERROR(
            "[RTSQ_TAKEOVER] no per-jetty sequence for jetty[%u]; refuse doorbell record, sq[%u].", jfs.jfsID,
            ledger->sqId);
        return ASCCOMM_E_UNAVAIL;
    }
    // 用共享 tail + pendingSqeCnt 预测门铃 SQE 的绝对环槽位（对齐 hcomm RecordDbSendSlot）；
    // 必须在 SQE 被消费前记账，否则快速完成会被误判为他方槽位；槽位在环满等待前快照。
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
