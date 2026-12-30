/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file asccomm_work_queue_simt.h
 * \brief Low-level SIMT work-queue primitives for URMA point-to-point communication.
 */
#ifndef INCLUDE_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_ASCCOMM_ASCCOMM_WORK_QUEUE_SIMT_H
#define INCLUDE_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_ASCCOMM_ASCCOMM_WORK_QUEUE_SIMT_H

#include <cstddef>
#include <cstdint>

#include "asccomm_work_queue.h"
#include "../../../impl/comm_api/aicore/asccomm_work_queue/impl/asccomm_simt_work_queue_impl_def.h"

namespace asc::simt {

// One contiguous local source segment. Multi-segment WRITE users pass an array;
// the single-segment API uses src/num_bytes directly, matching the SIMD API.
struct asccomm_sge {
    uint64_t addr = 0U;
    uint32_t len = 0U;
};

using asc::ASCCOMM_DEFAULT_WQE_CFG;
using asc::ASCCOMM_DEFAULT_WRITE_CFG;
using asc::wqe_config;
using asc::write_config;

template <>
struct asccomm_peer<COMM_PROTOCOL_UB_CTP> {
    static constexpr CommProtocol protocol = COMM_PROTOCOL_UB_CTP;
    using peer_entity = asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>;

    __ubuf__ peer_entity* entity = nullptr;
    bool valid = false;

    /*!
     * @brief Load peer addressing and protection metadata from a channel.
     * @ingroup jetty_metadata
     * @override_id wq.simt.peer_init
     * @archs 3510
     * @param [out] entity: Caller-owned UB peer descriptor.
     * @param [in] channels: Device-side channel handle table.
     * @param [in] channel_idx: Remote channel index.
     */
    __simt_callee__ __forceinline__ asccomm_peer(__ubuf__ peer_entity* entity, GM_ADDR channels, uint32_t channel_idx);

    /*!
     * @brief Attach to a peer descriptor previously initialized and made visible to the calling lane.
     * @ingroup jetty_metadata
     * @override_id wq.simt.peer_attach
     * @archs 3510
     * @param [in] entity: Caller-owned UB descriptor. A null pointer creates an invalid peer.
     */
    __simt_callee__ __forceinline__ explicit asccomm_peer(__ubuf__ peer_entity* entity);
};

/**
 * @brief SIMT work queue owned by one AIV at a time.
 * @note For every post, including SQ-indexed writes, the caller must supply a valid peer
 *       whose initialized descriptor is visible to all participating lanes.
 * @note write_nbi publishes by default. Deferred posts require all producers to finish
 *       before tail finalization and publication. Positioned write_nbi never publishes.
 *       Keep the UB queue descriptor and separate batch state alive for all users.
 *       Do not run concurrent CQ consumers or SIMD and SIMT producers on this queue.
 *       A group synchronization does not join producers outside that group.
 *       Registered payload buffers must remain valid through completion. Cursor getters
 *       neither poll nor reserve space; SQ positions use WQEBBs and CQ positions use CQEs.
 *       Unsigned cursor differences require outstanding work to remain within queue depth.
 * @tparam comm_protocol: The communication protocol to use. UB_CTP is the default
 *                        and currently the only supported protocol.
 */
template <CommProtocol comm_protocol = COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue {
public:
    static constexpr CommProtocol protocol = comm_protocol;
    using peer_info = asccomm_peer<comm_protocol>;
    using work_queue = asccomm_work_queue_info<comm_protocol>;
    // Allocate sizeof(batch_state) bytes aligned to alignof(batch_state), separately
    // from SIMD WQE staging, and zero-initialize before the first attach.
    using batch_state = typename asccomm_work_queue_impl<comm_protocol>::batch_state;

    /*!
     * @brief Initialize a SIMT queue descriptor from a host-created channel.
     * @ingroup jetty_metadata
     * @override_id wq.simt.init
     * @archs 3510
     * @param [out] wq_buff: Caller-owned UB queue descriptor.
     * @param [in,out] wqe_buff: Independent UB batch_state buffer, zeroed before first use.
     * @param [in] channels: Device-side channel handle table.
     * @param [in] channel_idx: Channel index in the table.
     */
    __simt_callee__ __forceinline__ asccomm_work_queue(
        __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);

    /*!
     * @brief Attach to initialized queue metadata and independent SIMT batch state.
     * @ingroup jetty_metadata
     * @override_id wq.simt.attach
     * @archs 3510
     * @param [in,out] wq_buff: Initialized caller-owned UB queue descriptor.
     * @param [in,out] wqe_buff: Separate UB buffer of sizeof(batch_state), aligned to
     *                         alignof(batch_state), zeroed before first use.
     * @note Initialize the shared descriptor once and synchronize with all producers before attach.
     *       Attach preserves the batch state and performs no synchronization.
     *       Empty batches skip publication.
     */
    __simt_callee__ __forceinline__ asccomm_work_queue(__ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff);

    /*!
     * @brief Return WQEBBs for an SGE-based operation; excludes the two WQEBBs used for publication.
     * @ingroup jetty_cursor
     * @override_id wq.simt.num_slots_sge
     * @archs 3510
     * @tparam op: WRITE (default), READ, WRITE_WITH_NOTIFY or WRITE_WITH_REDUCE.
     * @param [in] num_sges: Valid SGE count after compaction: 1..13, or 1..11 with notify.
     * @return 64-byte slot count; zero for an invalid count or a WQE exceeding 256 bytes.
     * @note Describes layout size only; it does not add submission support for an opcode.
     */
    template <
        asccomm_urma_op_code op = asccomm_urma_op_code::WRITE,
        std::enable_if_t<asc::detail::is_work_queue_sge_op<op>, int> = 0>
    __simt_callee__ static constexpr uint32_t num_slots(uint32_t num_sges)
    {
        return asccomm_work_queue_impl<comm_protocol>::template num_slots<op>(num_sges);
    }

    /*!
     * @brief Return WQEBBs for a fixed-size operation.
     * @ingroup jetty_cursor
     * @override_id wq.simt.num_slots_fixed
     * @archs 3510
     * @tparam op: FAA/CAS occupy two slots; NOP occupies one slot.
     * @return Fixed slot count, excluding the two WQEBBs used for publication.
     */
    template <asccomm_urma_op_code op, std::enable_if_t<asc::detail::is_work_queue_fixed_op<op>, int> = 0>
    __simt_callee__ static constexpr uint32_t num_slots()
    {
        return asccomm_work_queue_impl<comm_protocol>::template num_slots<op>();
    }

    /*!
     * @brief Return WQEBBs for an inline WRITE value.
     * @ingroup jetty_cursor
     * @override_id wq.simt.num_slots_inline
     * @archs 3510
     * @tparam op: WRITE; inline values use the WRITE opcode without an SGE list.
     * @tparam T: Trivially copyable value type of at most 16 bytes, as in write_value_nbi.
     * @return Slot count including the inline bytes and the WQE header.
     */
    template <
        asccomm_urma_op_code op, typename T,
        std::enable_if_t<
            op == asccomm_urma_op_code::WRITE && std::is_trivially_copyable_v<T> && (sizeof(T) <= 16U), int> = 0>
    __simt_callee__ static constexpr uint32_t num_slots()
    {
        return asccomm_work_queue_impl<comm_protocol>::template num_slots<op, T>();
    }

    /*!
     * @brief Return the software SQ publication position in WQEBBs.
     * @ingroup jetty_cursor
     * @override_id wq.simt.get_sq_pi
     * @archs 3510
     */
    __simt_callee__ __forceinline__ uint32_t get_sq_pi() const;

    /*!
     * @brief Return the reclaimed SQ position in WQEBBs without polling.
     * @ingroup jetty_cursor
     * @override_id wq.simt.get_sq_ci
     * @archs 3510
     */
    __simt_callee__ __forceinline__ uint32_t get_sq_ci() const;

    /*!
     * @brief Return the SQ capacity in WQEBBs.
     * @ingroup jetty_cursor
     * @override_id wq.simt.get_sq_depth
     * @archs 3510
     */
    __simt_callee__ __forceinline__ uint32_t get_sq_depth() const;

    /*!
     * @brief Return the cumulative software expected CQ position, not hardware readiness.
     * @ingroup jetty_cursor
     * @override_id wq.simt.get_cq_pi
     * @archs 3510
     */
    __simt_callee__ __forceinline__ uint32_t get_cq_pi() const;

    /*!
     * @brief Return the consumed CQ position without polling.
     * @ingroup jetty_cursor
     * @override_id wq.simt.get_cq_ci
     * @archs 3510
     */
    __simt_callee__ __forceinline__ uint32_t get_cq_ci() const;

    /*!
     * @brief Return the CQ capacity in entries.
     * @ingroup jetty_cursor
     * @override_id wq.simt.get_cq_depth
     * @archs 3510
     */
    __simt_callee__ __forceinline__ uint32_t get_cq_depth() const;

    /*!
     * @brief Encode a positioned WRITE from a dense prefix of source lanes.
     * @ingroup jetty_write
     * @override_id wq.simt.write_positioned_nbi
     * @archs 3510
     * @publish_mode manual
     * @completion async:none
     * @wqe_cost 1..4
     * @paired_api wq.simt.ring_doorbell_prefix
     * @tparam config: WQE flags for SQ-indexed WRITE. The caller accounts for CQEs at publication.
     *       Set cqe to 1 to request one local completion (default 0).
     *       SGE WRITE requires inline_en = 0 and caller-managed polling (auto_poll_cq = 0).
     * @tparam coop_group: One full 32-lane warp per WQE; all lanes participate.
     * @param [in] group: All lanes use the same queue, sq_pi, peer, dst_addr and num_valid_sges.
     * @param [in] sq_pi: Start of the disjoint WQEBBs reserved by the caller.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Remote destination address.
     * @param [in] num_valid_sges: Runtime SGE count, identical across the warp (1 to 13).
     * @param [in] sge: Descriptor supplied by this lane. Lanes [0, num_valid_sges)
     *       supply their respective valid source address/byte-length pairs in transmission order.
     *       Other lanes participate with initialized descriptors whose values are ignored.
     * @return 0 on success, or -1 for an out-of-range count before any SQ write.
     * @note In logical SQ order, the next WQE starts at sq_pi + num_slots(num_valid_sges)
     *       modulo 2^32. Assign disjoint ranges to concurrent warps and leave no gaps in
     *       the published prefix. Join its producers and count its signaled WQEs before
     *       publishing. A failed WRITE leaves its range unpublished until filled.
     */
    template <auto const& config = ASCCOMM_DEFAULT_WQE_CFG, typename coop_group = asccomm_coop_warp>
    __simt_callee__ __forceinline__ int32_t write_nbi(
        const coop_group& group, uint32_t sq_pi, const peer_info& peer, GM_ADDR dst_addr, uint32_t num_valid_sges,
        const asccomm_sge& sge) const;

    /*!
     * @brief Publish an explicitly constructed SQ prefix without finalizing a batch.
     * @ingroup jetty_doorbell
     * @override_id wq.simt.ring_doorbell_prefix
     * @archs 3510
     * @tparam coop_group: Publishing cooperation group.
     * @param [in] group: All members participate; join other producers before calling.
     * @param [in] end_sq_pi: Exclusive end position of fully written requests in WQEBBs.
     * @param [in] num_cqe: Number of CQE requests in this prefix, accounted at publication.
     * @note The first warp must have lanes 0 through 15 active together: each supplies one
     *       word of the aligned 128-byte DWQE in a single coalesced store. Group sizes below 16 trap.
     *       One group publishes each queue. Reserve two extra WQEBBs for DWQE publication.
     *       The leader adds num_cqe to the expected CQ head and persists both cursors. Count only
     *       successful CQE-requesting WRITEs in this interval. The two padding WQEBBs request
     *       no CQE. Start the next interval after those WQEBBs; publish each interval once.
     *       Do not mix pending automatic reservations with explicit publication.
     *       An empty prefix skips publication and requires num_cqe == 0, or the call traps.
     */
    template <typename coop_group>
    __simt_callee__ __forceinline__ void ring_doorbell(
        const coop_group& group, uint32_t end_sq_pi, uint32_t num_cqe) const;

    /*!
     * @brief Reclaim published work until both free-capacity targets are satisfied.
     * @ingroup jetty_completion
     * @override_id wq.simt.drain_until
     * @archs 3510
     * @tparam timeout_cycles: Per-CQE polling bound.
     * @tparam coop_group: One thread or one warp; one group consumes each queue.
     * @param [in] group: Uniformly participating group; its leader consumes CQEs.
     *                     For asccomm_coop_thread, the caller must be physical lane 0
     *                     of its warp because the result is shuffled from lane 0.
     * @param [in] free_sqes: Required payload capacity in 64-byte WQEBBs. Pass the payload count alone:
     *                         for a nonzero target this function checks for two additional free WQEBBs
     *                         for the next SIMT DWQE publication. Zero skips the SQ capacity requirement.
     * @param [in] free_cqes: Required free CQ entries.
     * @return 0 on success; -1 for invalid capacity, timeout, CQE error, unsupported group size or no
     *         remaining expected CQE capable of satisfying the targets.
     * @note Returns -1 if payload plus publication reserve exceeds SQ depth or the CQ
     *       target exceeds CQ depth. Capacity is not reserved by this call; the caller
     *       must prevent competing reservations and use one CQ consumer.
     * @note The two padding WQEBBs appended by a SIMT doorbell do not request a CQE. If the last available CQE
     *       covers only the preceding payload, those two WQEBBs remain occupied until a later completion
     *       covers them. For SQ depth 32768, the maximum payload target is 32766 on an empty SQ or 32764
     *       with just those two WQEBBs outstanding. A SIMD scalar doorbell adds no padding, but this
     *       SIMT capacity check still includes the two extra slots for every nonzero SQ target.
     */
    template <uint64_t timeout_cycles, typename coop_group>
    __simt_callee__ __forceinline__ int32_t
    drain_until(const coop_group& group, uint32_t free_sqes, uint32_t free_cqes) const;

    /*!
     * @brief Request one tail completion for the pending writes without publishing.
     * @ingroup jetty_completion
     * @override_id wq.simt.enforce_tail_ack
     * @archs 3510
     * @return 0 on success or an empty batch; -1 if a batch reservation failed.
     * @note Join all producers first, then call from one thread. Patches the last
     *       request with odr bit 2, fence and cqe set; does not add padding. Publish before drain.
     */
    __simt_callee__ __forceinline__ int32_t enforce_tail_ack() const;

    /*!
     * @brief Enqueue one contiguous source segment.
     * @ingroup jetty_write
     * @override_id wq.simt.write_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1
     * @max_bytes 256MiB
     * @paired_api wq.simt.ring_doorbell
     * @tparam do_commit: Immediate publication requires 16 to 32 participating lanes.
     * @tparam config: WQE flags. Requires inline_en = 0. For deferred requests, cqe=1 requests a completion.
     *                 Immediate requests and batch tails always request exactly one CQE, even with cqe=0.
     *                 Finalization sets fence, cqe and odr bit 2 while preserving odr bits 0 and 1.
     *                 auto_poll_cq=1 requires do_commit=true and drains all expected CQEs after publication.
     *                 A polling failure returns -1 after the WQE has been published.
     * @tparam coop_group: Cooperating thread or warp group.
     * @param [in] group: Participating group; every member must call uniformly.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Remote destination address.
     * @param [in] src_addr: Local source address.
     * @param [in] num_bytes: Transfer size in bytes, from 1 through 256 MiB.
     * @return 0 on success; -1 on invalid size or reservation failure.
     */
    template <
        bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t write_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;

    /*!
     * @brief Enqueue a warp scatter/gather WRITE, compacting invalid SGEs in input order.
     * @ingroup jetty_write
     * @override_id wq.simt.write_sges_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1..4
     * @paired_api wq.simt.ring_doorbell
     * @tparam sge_num: Maximum SGE count, from 1 through 13.
     * @tparam do_commit: Immediate publication requires 16 to 32 participating lanes.
     * @tparam config: WQE flags. Requires inline_en = 0. For deferred requests, cqe=1 requests a completion.
     *                 Immediate requests and batch tails always request exactly one CQE, even with cqe=0.
     *                 Finalization sets fence, cqe and odr bit 2 while preserving odr bits 0 and 1.
     *                 auto_poll_cq=1 requires do_commit=true and drains all expected CQEs after publication.
     *                 A polling failure returns -1 after the WQE has been published.
     * @tparam coop_group: Cooperating warp group.
     * @param [in] group: Participating warp; all lanes must call uniformly.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Remote destination address.
     * @param [in] sges: Source array; lane i reads sges[i] when i < sge_num.
     * @return 0 on success; -1 for an empty warp or reservation failure.
     * @note A valid SGE has nonzero address and length. Reserve actual WQEBBs:
     *       1/2/6/12 valid SGEs require 1/2/3/4 WQEBBs. Deferred producers join before finalization.
     *       Publish pending deferred warp writes before switching to immediate writes;
     *       an immediate request rejects a pending batch rather than overwriting it.
     */
    template <
        uint32_t sge_num, bool do_commit = true, typename coop_group = asccomm_coop_thread,
        auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t
    write_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, const asccomm_sge* sges) const;

    /*!
     * @brief Enqueue a READ from remote src_addr to local dst_addr (1 through 256 MiB).
     * @ingroup jetty_read
     * @override_id wq.simt.read_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1
     * @max_bytes 256MiB
     * @paired_api wq.simt.ring_doorbell
     * @tparam do_commit: Publish immediately with a group of 16 to 32 lanes, or defer publication.
     * @tparam config: WQE flags. Requires inline_en = 0. For deferred requests, cqe=1 requests a completion.
     *                 Immediate requests and batch tails always request exactly one CQE, even with cqe=0.
     *                 Finalization sets fence, cqe and odr bit 2 while preserving odr bits 0 and 1.
     *                 auto_poll_cq=1 requires do_commit=true and drains all expected CQEs after publication.
     *                 A polling failure returns -1 after the WQE has been published.
     * @tparam coop_group: Participating group. All group members pass uniform arguments.
     * @param [in] group: Participating group; every member must call uniformly.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Local destination address receiving the remote data.
     * @param [in] src_addr: Remote source address to read from.
     * @param [in] num_bytes: Transfer size in bytes, from 1 through 256 MiB.
     * @return 0 on success; -1 on invalid group or transfer size, or reservation failure.
     * @note A valid peer and registered GM buffers are required. For deferred submissions, each
     *       participating warp enqueues one READ. An asccomm_coop_thread can enqueue alongside
     *       single-thread deferred WRITEs and FAAs on the same queue instance. Use a group
     *       of at least 16 lanes to ring_doorbell after producers join, then drain.
     */
    template <
        bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t read_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;

    /*!
     * @brief Add add_val to remote dst_addr and fetch its old value to local fetch_addr.
     * @ingroup jetty_atomic
     * @override_id wq.simt.atomic_faa_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 2
     * @paired_api wq.simt.ring_doorbell
     * @tparam T: int32_t, uint32_t, int64_t or uint64_t. Both addresses must be aligned to sizeof(T).
     * @tparam do_commit: Publish immediately with a group of 16 to 32 lanes, or defer publication.
     * @tparam config: WQE flags. Requires inline_en = 0. For deferred requests, cqe=1 requests a completion.
     *                 Immediate requests and batch tails always request exactly one CQE, even with cqe=0.
     *                 Finalization sets fence, cqe and odr bit 2 while preserving odr bits 0 and 1.
     *                 auto_poll_cq=1 requires do_commit=true and drains all expected CQEs after publication.
     *                 A polling failure returns -1 after the WQE has been published.
     * @tparam coop_group: At most one warp per request. All group members pass uniform arguments.
     * @param [in] group: Participating group; every member must call uniformly.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Remote address holding the value to update.
     * @param [out] fetch_addr: Local address receiving the value read before the update.
     * @param [in] add_val: Value added to the remote operand; T selects 32-bit or 64-bit arithmetic.
     * @return 0 on success; -1 on invalid group or reservation failure.
     * @note A valid peer and registered GM buffers are required. For multi-warp deferred submission,
     *       have each warp call separately. An asccomm_coop_thread can enqueue alongside
     *       single-thread deferred WRITEs and READs on the same queue instance. Use a group of at least
     *       16 lanes to ring_doorbell after producers join, then drain.
     */
    template <
        typename T, bool do_commit = true, typename coop_group = asccomm_coop_thread,
        auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t atomic_faa_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR fetch_addr, T add_val) const;

    /*!
     * @brief Enqueue an inline WRITE value.
     * @ingroup jetty_write
     * @override_id wq.simt.write_value_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:inline
     * @wqe_cost 1
     * @paired_api wq.simt.ring_doorbell
     * @tparam T: Value type, at most 16 bytes.
     * @tparam do_commit: Immediate publication requires 16 to 32 participating lanes.
     * @tparam config: WQE flags. Requires inline_en = 1. For deferred requests, cqe=1 requests a completion.
     *                 Immediate requests and batch tails always request exactly one CQE, even with cqe=0.
     *                 Finalization sets fence, cqe and odr bit 2 while preserving odr bits 0 and 1.
     *                 auto_poll_cq=1 requires do_commit=true and drains all expected CQEs after publication.
     *                 A polling failure returns -1 after the WQE has been published.
     * @tparam coop_group: Participating cooperation group.
     * @param [in] group: Group whose members call uniformly.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Remote destination address.
     * @param [in] value: Inline value copied into the WQE.
     * @return 0 on success; -1 on reservation failure.
     */
    template <
        typename T, bool do_commit = true, typename coop_group = asccomm_coop_thread,
        auto const& config = ASCCOMM_SIMT_INLINE_CFG>
    __simt_callee__ __forceinline__ int32_t
    write_value_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, T value) const;

    /*!
     * @brief Enqueue a WRITE with a remote notification value.
     * @ingroup jetty_write
     * @override_id wq.simt.write_with_notify_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:separate
     * @wqe_cost 2
     * @max_bytes 256MiB
     * @paired_api wq.simt.ring_doorbell
     * @tparam do_commit: Immediate publication requires 16 to 32 participating lanes.
     * @tparam config: WQE flags. Requires inline_en = 0. For deferred requests, cqe=1 requests a completion.
     *                 Immediate requests and batch tails always request exactly one CQE, even with cqe=0.
     *                 Finalization sets fence, cqe and odr bit 2 while preserving odr bits 0 and 1.
     *                 auto_poll_cq=1 requires do_commit=true and drains all expected CQEs after publication.
     *                 A polling failure returns -1 after the WQE has been published.
     * @tparam coop_group: Participating cooperation group.
     * @param [in] group: Group whose members call uniformly.
     * @param [in] peer: Initialized remote peer.
     * @param [out] dst_addr: Remote payload destination.
     * @param [in] src_addr: Local payload source.
     * @param [in] num_bytes: Payload size in bytes, from 1 through 256 MiB.
     * @param [out] notify_addr: Remote notification address.
     * @param [in] notify_value: 64-bit notification value.
     * @return 0 on success; -1 on invalid size or reservation failure.
     */
    template <
        bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t write_with_notify_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes,
        GM_ADDR notify_addr, uint64_t notify_value) const;

    /*!
     * @brief Finalize pending requests and publish the SQ.
     * @ingroup jetty_doorbell
     * @override_id wq.simt.ring_doorbell
     * @archs 3510
     * @tparam coop_group: Group participating in publication.
     * @param [in] group: Publishing group; all producers must have joined beforehand.
     * @note The first warp must have lanes 0 through 15 active together: each supplies one
     *       word of the aligned 128-byte DWQE in a single coalesced store. Group sizes below 16 trap.
     *       A nonempty batch uses two extra padding WQEBBs. Neither requests a CQE.
     *       An empty batch skips publication and leaves both PIs unchanged. One group publishes each queue.
     *       Call only after all producers have succeeded. If a write fails, skip
     *       publication and use enforce_tail_ack() to discard the failed deferred
     *       reservation before replaying the batch. This void API assumes success.
     */
    template <typename coop_group>
    __simt_callee__ __forceinline__ void ring_doorbell(const coop_group& group) const;

    /*!
     * @brief Consume CQEs until the expected completion position is reached.
     * @ingroup jetty_completion
     * @override_id wq.simt.drain
     * @archs 3510
     * @tparam timeout_cycles: Polling retry bound used by the SIMT implementation.
     * @tparam coop_group: Group participating in completion polling.
     * @param [in] group: Polling group; publish pending requests before calling.
     *                     For asccomm_coop_thread, the caller must be physical lane 0
     *                     of its warp; group-local thread_rank() == 0 is not sufficient.
     * @return 0 on success; -1 on unavailable or erroneous CQEs.
     */
    template <uint64_t timeout_cycles, typename coop_group>
    __simt_callee__ __forceinline__ int32_t drain(const coop_group& group) const;

private:
    asccomm_work_queue_impl<comm_protocol> impl;
};

/*!
 * @brief Alias for the URMA work queue.
 * @tparam comm_protocol: Communication protocol forwarded to asccomm_work_queue.
 */
template <CommProtocol comm_protocol = COMM_PROTOCOL_UB_CTP>
using urma_jetty = asccomm_work_queue<comm_protocol>;

} // namespace asc::simt

// Must stay after class asccomm_work_queue: it defines the member functions declared above.
#include "../../../impl/comm_api/aicore/asccomm_work_queue/impl/asccomm_simt_work_queue_impl.h"

#endif // INCLUDE_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_ASCCOMM_ASCCOMM_WORK_QUEUE_SIMT_H
