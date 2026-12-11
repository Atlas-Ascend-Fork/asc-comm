/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_RTSQ_POLL_TAKEOVER_H
#define ASCCOMM_RTSQ_POLL_TAKEOVER_H

#include <array>
#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

#include "asccomm_res_defs.h"
#include "hcomm_res_entity_defs.h"
#include "asccomm_result.h"

// HcommJfsContext ABI exposes PI/CI as plain uint32_t slots. The RTSQ completion
// callback writes CI while submission threads read it, so asc-comm accesses use
// atomic builtins. Release stores and acquire loads establish the required
// synchronization without changing the shared entity ABI.
inline uint16_t LoadUbPi(const HcommJfsContext& jfs)
{
    return static_cast<uint16_t>(__atomic_load_n(&jfs.sqHead, __ATOMIC_ACQUIRE));
}

inline uint16_t LoadUbCi(const HcommJfsContext& jfs)
{
    return static_cast<uint16_t>(__atomic_load_n(&jfs.sqTail, __ATOMIC_ACQUIRE));
}

inline void StoreUbPi(HcommJfsContext& jfs, uint16_t pi)
{
    __atomic_store_n(&jfs.sqHead, static_cast<uint32_t>(pi), __ATOMIC_RELEASE);
}

inline void StoreUbCi(HcommJfsContext& jfs, uint16_t ci)
{
    __atomic_store_n(&jfs.sqTail, static_cast<uint32_t>(ci), __ATOMIC_RELEASE);
}

namespace Asc {

// 计算 u32 展开槽位域内的前向距离。内部用 u64 运算，避免接近 wrapMax 时的 u32 溢出偏差。
inline uint32_t RtsqSeqDistance(uint32_t a, uint32_t b, uint32_t wrapMax)
{
    const uint64_t from = static_cast<uint64_t>(b) % wrapMax;
    const uint64_t to = static_cast<uint64_t>(a) % wrapMax;
    const uint64_t distance = (to + wrapMax - from) % wrapMax;
    return static_cast<uint32_t>(distance);
}

// 同一域内的绝对槽位加法：单步不超过 wrapMax，折叠一次即可，内部用 u64 计算。
inline uint32_t WrapAdd(uint32_t value, uint32_t step, uint32_t wrapMax)
{
    const uint64_t sum = static_cast<uint64_t>(value) + step;
    return (sum >= wrapMax) ? static_cast<uint32_t>(sum - wrapMax) : static_cast<uint32_t>(sum);
}

// 门铃记录，等价于 hcomm DbSendSlotMeta。共享 RTSQ 由多引擎共同写入，需在提交时抓取绝对环槽位；
// seqIdx 用于按序更新各 jetty 的 CI，不同 jetty 之间不会互相阻塞队头。
struct AscDbSendSlot {
    uint32_t wrapSlotIdx{0};
    uint16_t seqIdx{0};
    uint16_t piValue{0};
    HcommJfsContext* jfs{nullptr};
};

// 单个 ThreadEntity/RTSQ 上允许挂接的 UB jetty 上限（同一通信域可连续切换多个 Channel）。
constexpr uint32_t RTSQ_TAKEOVER_MAX_JETTIES = 64;

// per-jetty CI 解释器，承载 dbSendSeq/dbDoneSeq/outOfOrderCis。每个 ChannelEntity ubJfs 一条表项
//（key 为稳定的 HcommJfsContext*）。表项地址在账本生命周期内保持稳定，提交线程与回调线程
// 可无锁读取；运行期增量登记通过 count 的 release 发布，读者以 acquire 读取。
struct AscJettyCiLedger {
    uint32_t dieId{0};
    uint32_t funcId{0};
    uint32_t jettyId{0};
    HcommJfsContext* jfs{nullptr};
    uint16_t dbSendSeq{0};                                    // 仅生产者：对应 hcomm UbConnLite::dbSendSeq_
    uint16_t dbDoneSeq{0};                                    // 仅消费者：对应 hcomm UbConnLite::dbDoneSeq_
    std::vector<std::pair<uint16_t, uint16_t>> outOfOrderCis; // 仅消费者：对应 hcomm outOfOrderCis_
};

// 固定容量 per-jetty 表：避免 vector 扩容搬移导致已发布指针失效。
struct AscJettyCiLedgerTable {
    std::array<AscJettyCiLedger, RTSQ_TAKEOVER_MAX_JETTIES> entries{};
    std::atomic<uint32_t> count{0};

    AscJettyCiLedger* begin() { return entries.data(); }
    AscJettyCiLedger* end() { return entries.data() + count.load(std::memory_order_acquire); }
    const AscJettyCiLedger* begin() const { return entries.data(); }
    const AscJettyCiLedger* end() const { return entries.data() + count.load(std::memory_order_acquire); }
    uint32_t size() const { return count.load(std::memory_order_acquire); }
};

struct RtsqTakeoverLedger {
    uint32_t generation{0};
    // 所属共享 HcommThreadEntity 地址（asc-comm ThreadHandle），作为全局账本表 key，
    // 使多个线程/RTSQ 同时接管时各自独占游标。
    uint64_t threadHandle{0};
    uint64_t sqBaseAddr{0};
    uint32_t sqDepth{0};
    uint32_t wrapMax{0};

    uint32_t devPhyId{0};
    uint32_t streamId{0};
    uint32_t sqId{0};

    HcommRtsqContext* rtsq{nullptr};

    // hcomm 回调传入的 head 始终是共享绝对域；账本在注册时已用共享 tail 建立同域锚点，
    // 因此任意一次回调（含首次）都直接按绝对 head 消费，无需等待首轮回调。
    std::atomic<uint32_t> ascHeadCursor{0};
    std::atomic<uint32_t> phaseSubmittedSeq{0};
    // RTSQ head 的展开序列镜像。硬件只提供 depth 内槽位，流控必须在展开域校验前进，
    // 再映射回槽位；直接比较槽位会把 7->0 的正常回绕误判为回退。
    std::atomic<uint32_t> rtsqHeadSeq{0};
    uint32_t submittedTailAbs{0};           // 仅生产者：共享 tail 的绝对镜像
    HcommThreadSqContext* context{nullptr}; // 公共 sqTotalTail 所在共享实体

    // 门铃账本：dbSendTail 归生产者、dbSendHead 归消费者，以原子量做 SPSC 交接，无需持有 g_ledgerMutex。
    std::vector<AscDbSendSlot> dbSendSlots;
    uint32_t dbSendDepth{0};
    std::atomic<uint32_t> dbSendHead{0};
    std::atomic<uint32_t> dbSendTail{0};

    // per-jetty CI 状态（dbSendSeq/dbDoneSeq/outOfOrderCis），每个 ChannelEntity ubJfs 一条；
    // 表项地址稳定，增量登记后只读。
    AscJettyCiLedgerTable jettyLedgers;

    std::atomic<int32_t> errorState{0};

    ChannelEntity* channel{nullptr};
    uint32_t localDevId{0};
    uint32_t dieId{0};
    uint32_t funcId{0};
};

enum class RtsqTakeoverMode { NOT_RESOLVED, ACTIVE, LEGACY };
enum class RtsqPollSymbolState { UNKNOWN, AVAILABLE, MISSING };

} // namespace Asc

Asc::RtsqTakeoverMode asccomm_rtsq_takeover_ensure(ThreadEntity& thread, ChannelEntity& channel);
asccomm_result asccomm_rtsq_takeover_wait_space(ThreadEntity& thread, ChannelEntity& channel, uint32_t wqeCount);
asccomm_result asccomm_rtsq_takeover_submitted(
    ThreadEntity& thread, ChannelEntity& channel, const HcommJfsContext& jfs, uint16_t piValue);
// Record a compiled-replay UbEnd doorbell at an explicit absolute slot. The slot is
// published tail + slotOffset and must be registered before the hardware tail advances.
asccomm_result asccomm_rtsq_takeover_record_at(
    ThreadEntity& thread, ChannelEntity& channel, const HcommJfsContext& jfs, uint16_t piValue, uint32_t slotOffset);

void asccomm_rtsq_takeover_poll_callback(uint64_t threadHandle, uint32_t curHead);
void asccomm_rtsq_takeover_reset_for_test(void);

#endif /* ASCCOMM_RTSQ_POLL_TAKEOVER_H */
