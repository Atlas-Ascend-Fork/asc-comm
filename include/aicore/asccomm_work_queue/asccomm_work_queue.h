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
 * \file asccomm_work_queue.h
 * \brief Low-level AIV work-queue primitives for point-to-point writes.
 */
#ifndef INCLUDE_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_ASCCOMM_WORK_QUEUE_H
#define INCLUDE_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_ASCCOMM_WORK_QUEUE_H

#include <cstddef>

#include "kernel_basic_intf.h"
#include "../asccomm/asccomm_common.h"

namespace asc {

/*!
 * @brief Compile-time WQE flags and software polling control for Jetty writes.
 * @note For positioned writes, the caller owns SQ and CQ capacity. Their default configuration requests no CQE.
 */
struct wqe_config {
    uint32_t odr : 3;          ///< Execution ordering in bits 0:1, completion ordering in bit 2.
    uint32_t fence : 1;        ///< Wait for prior WQEs to complete before executing this request.
    uint32_t se : 1;           ///< Request remote event notification.
    uint32_t cqe : 1;          ///< Local completion request bit: 0 skips the CQE, 1 requests one CQE.
    uint32_t inline_en : 1;    ///< Channel WQE inline-data bit. SGE WRITE and padding require zero.
    uint32_t auto_poll_cq : 1; ///< Poll after publication. Positioned WRITE and padding require zero.
} __attribute__((packed));
inline constexpr wqe_config ASCCOMM_DEFAULT_WQE_CFG{1U, 0U, 0U, 0U, 0U, 0U};

// Ordinary writes request a CQE and leave post-publication polling disabled by default.
inline constexpr wqe_config ASCCOMM_JETTY_DEFAULT_CFG{5U, 1U, 0U, 1U, 0U, 0U};
inline constexpr wqe_config ASCCOMM_JETTY_INLINE_CFG{5U, 1U, 0U, 1U, 1U, 0U};

// Source compatibility for existing SQ-indexed WRITE callers.
using write_config = wqe_config;
inline constexpr auto const& ASCCOMM_DEFAULT_WRITE_CFG = ASCCOMM_DEFAULT_WQE_CFG;

// Protocol-specific peer metadata. The primary template is intentionally undefined so an
// unsupported protocol fails at compile time. The protocol-specific layout is defined by the
// implementation definition included below.
template <CommProtocol comm_protocol>
struct asccomm_peer_entity;

template <CommProtocol comm_protocol>
struct asccomm_work_queue_info;

template <CommProtocol comm_protocol>
struct asccomm_peer;

template <>
struct asccomm_peer<COMM_PROTOCOL_UB_CTP> {
    static constexpr CommProtocol protocol = COMM_PROTOCOL_UB_CTP;
    using peer_entity = asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>;

    __ubuf__ peer_entity* entity = nullptr;
    bool valid = false;

    /*!
     * @brief Resolve the remote peer metadata of a channel into user-allocated UB memory.
     * @ingroup jetty_metadata
     * @override_id wq.simd.peer_init
     * @archs 3510
     * @param [out] entity: The user-allocated 48-byte UB_CTP peer descriptor in UB.
     * @param [in] channels: The device-side channel table published by the host.
     * @param [in] channel_idx: The index of the channel in the table.
     * @note Must be called after the channel is initialized; violations trap in debug builds.
     */
    __aicore__ inline asccomm_peer(__ubuf__ peer_entity* entity, GM_ADDR channels, uint32_t channel_idx);
};

// Compatibility aliases for the pre-rename spellings.

} // namespace asc

// asccomm_work_queue holds its protocol impl by value, so the impl declaration must come after
// the public structs it depends on and before class asccomm_work_queue; its definitions follow below.
#if !defined(ASCCOMM_INCLUDE_INTERNAL_HEADERS)
#define ASCCOMM_INCLUDE_INTERNAL_HEADERS
#define ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_WORK_QUEUE_H
#endif
#include "../../../impl/comm_api/aicore/asccomm_work_queue/impl/asccomm_work_queue_impl_def.h"

namespace asc {

/*!
 * @brief SIMD work queue owned by one AIV at a time.
 * @tparam comm_protocol: Communication protocol; UB_CTP is supported.
 * @note Queue metadata and staging must remain alive throughout all queue operations.
 *       The staging buffer contains only WQE bytes; the event ID belongs to this object.
 *       SIMD and SIMT may share the initialized metadata but must not produce or consume
 *       CQEs concurrently. Complete the VF-to-scalar event before reading SIMT updates.
 *       Join deferred SIMT producers and call enforce_tail_ack before SIMD publication.
 *       Allocate SIMT batch_state separately; SIMD staging is not batch bookkeeping.
 *       Keep registered payload buffers valid until completion and publish deferred work
 *       before polling it. Software cursors are AIV-owned; CQEs are hardware-written.
 *       Cursor getters neither poll nor reserve capacity. Cursor arithmetic is unsigned
 *       and valid only while outstanding work is bounded by the queue depth.
 */
template <CommProtocol comm_protocol = COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue {
public:
    static constexpr CommProtocol protocol = comm_protocol;
    using peer_info = asccomm_peer<comm_protocol>;
    using work_queue = asccomm_work_queue_info<comm_protocol>;

    /*!
     * @brief Initialize a work queue from channel metadata into caller-owned UB bookkeeping.
     * @ingroup jetty_metadata
     * @override_id wq.simd.init
     * @archs 3510
     * @param [out] wq_buff: Caller-owned UB storage of at least sizeof(work_queue) bytes.
     * @param [in] channels: The device-side work queue table published by the host.
     * @param [in] channel_idx: The index of the channel in the table.
     * @note The channel must be initialized. Bind staging with set_wqe_buff before posting WQEs.
     */
    __aicore__ inline asccomm_work_queue(__ubuf__ work_queue* wq_buff, GM_ADDR channels, uint32_t channel_idx);

    /*!
     * @brief Get the initialized UB queue descriptor.
     * @ingroup jetty_metadata
     * @override_id wq.simd.get_wq_buff
     * @archs 3510
     * @return Descriptor shared with SIMT attach; lifetime is owned by the caller.
     */
    __aicore__ inline __ubuf__ work_queue* get_wq_buff() const;
    /*!
     * @brief Bind an initialized UB queue descriptor while producers are idle.
     * @ingroup jetty_metadata
     * @override_id wq.simd.set_wq_buff
     * @archs 3510
     * @param [in] wq_buff: Initialized queue metadata; contents are preserved.
     */
    __aicore__ inline void set_wq_buff(__ubuf__ work_queue* wq_buff);
    /*!
     * @brief Get the SIMD WQE staging buffer.
     * @ingroup jetty_metadata
     * @override_id wq.simd.get_wqe_buff
     * @archs 3510
     * @return Caller-owned UB staging buffer; it is not SIMT batch state.
     */
    __aicore__ inline __ubuf__ uint8_t* get_wqe_buff() const;
    /*!
     * @brief Bind SIMD WQE staging while producers are idle.
     * @ingroup jetty_metadata
     * @override_id wq.simd.set_wqe_buff
     * @archs 3510
     * @param [in] wqe_buff: Caller-owned UB staging buffer, at least 128 bytes.
     * @param [in] event_id: Caller-reserved event for PIPE_S/PIPE_MTE3 synchronization.
     * @note Both directions use this event. Do not share it with outstanding caller events;
     *       bind before posting WQEs and rebind only after pending copies complete.
     */
    __aicore__ inline void set_wqe_buff(__ubuf__ uint8_t* wqe_buff, event_t event_id);

    /*!
     * @brief Enqueue a write WQE on the work-queue SQ.
     * @ingroup jetty_write
     * @override_id wq.simd.write_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1
     * @max_bytes 256MiB
     * @paired_api wq.simd.ring_doorbell
     * @note Returns asynchronously by default.
     * @tparam do_commit: Ring the SQ doorbell after enqueueing. Set false to defer publication.
     * @tparam config: WQE flags and software polling control. Set auto_poll_cq=1 with do_commit=true to
     *                 poll up to the cumulative CQE count at publication. Post-publication polling traps on CQE errors.
     * @param [in] peer: The remote peer resolved by asccomm_peer.
     * @param [out] dst_addr: The externally supplied remote device address.
     * @param [in] src_addr: The local source device address.
     * @param [in] num_bytes: The length of the data to write, from 1 through 256 MiB.
     * @note Source and destination must be registered and valid through completion.
     *       Publish deferred requests before capacity reclamation needs their CQEs.
     * @return 0 when enqueued. With do_commit=true the entry has also been published.
     */
    template <bool do_commit = true, auto const& config = ASCCOMM_JETTY_DEFAULT_CFG>
    __aicore__ inline int32_t write_nbi(const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes);

    /*!
     * @brief Enqueue a URMA write WQE that carries the value inline in a single WQEBB.
     * @ingroup jetty_write
     * @override_id wq.simd.write_value_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:inline
     * @wqe_cost 1
     * @paired_api wq.simd.ring_doorbell
     * @note Returns asynchronously by default.
     * @tparam T: Type of the inline value.
     * @tparam do_commit: Ring the SQ doorbell after enqueueing. Set false to defer publication.
     * @tparam config: WQE flags and software polling control. Set auto_poll_cq=1 with do_commit=true to
     *                 poll up to the cumulative CQE count at publication. Post-publication polling traps on CQE errors.
     * @param [in] peer: The remote peer resolved by asccomm_peer.
     * @param [out] dst_addr: The externally supplied remote device address.
     * @param [in] value: The value to write; T must fit after the SQE header of one WQEBB.
     * @return 0 when enqueued. With do_commit=true the entry has also been published.
     */
    template <typename T, bool do_commit = true, auto const& config = ASCCOMM_JETTY_INLINE_CFG>
    __aicore__ inline int32_t write_value_nbi(const peer_info& peer, GM_ADDR dst_addr, T value);

    /*!
     * @brief Enqueue a URMA write WQE and notify the remote side once it completes.
     * @ingroup jetty_write
     * @override_id wq.simd.write_with_notify_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:separate
     * @wqe_cost 2
     * @max_bytes 256MiB
     * @paired_api wq.simd.ring_doorbell
     * @note Returns asynchronously by default.
     * @tparam do_commit: Ring the SQ doorbell after enqueueing. Set false to defer publication.
     * @tparam config: WQE flags and software polling control. Set auto_poll_cq=1 with do_commit=true to
     *                 poll up to the cumulative CQE count at publication. Post-publication polling traps on CQE errors.
     * @param [in] peer: The remote peer resolved by asccomm_peer.
     * @param [out] dst_addr: The externally supplied remote device address.
     * @param [in] src_addr: The local source device address.
     * @param [in] num_bytes: The length of the data to write, from 1 through 256 MiB.
     * @note Source and destination must be registered and valid through completion.
     *       Publish deferred requests before capacity reclamation needs their CQEs.
     * @param [out] notify_addr: The externally supplied remote notify address.
     * @param [in] notify_value: The 64-bit value written to notify_addr on completion.
     * @return 0 when enqueued. With do_commit=true the entry has also been published.
     */
    template <bool do_commit = true, auto const& config = ASCCOMM_JETTY_DEFAULT_CFG>
    __aicore__ inline int32_t write_with_notify_nbi(
        const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes, GM_ADDR notify_addr,
        uint64_t notify_value);

    /*!
     * @brief Enqueue a read WQE on the work-queue SQ without waiting for completion.
     * @ingroup jetty_read
     * @override_id wq.simd.read_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1
     * @max_bytes 256MiB
     * @paired_api wq.simd.ring_doorbell
     * @tparam do_commit: Set false to enqueue the WQE without ringing the SQ doorbell; a later
     *                    read<..., true> or ring_doorbell publishes the accumulated SQ entries.
     * @tparam config: WQE flags and software polling control. Set auto_poll_cq=1 with do_commit=true to
     *                 poll up to the cumulative CQE count at publication. Post-publication polling traps on CQE errors.
     * @param [in] peer: The remote peer resolved by asccomm_peer.
     * @param [out] dst_addr: The local destination device address the data is read into.
     * @param [in] src_addr: The remote source device address to read from.
     * @param [in] num_bytes: The length of the data to read in bytes.
     * @return 0 indicates success and -1 indicates failure.
     */
    template <bool do_commit = true, auto const& config = ASCCOMM_JETTY_DEFAULT_CFG>
    __aicore__ inline int32_t read_nbi(const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes);

    /*!
     * @brief Enqueue a read-reduce WQE on the work-queue SQ without waiting for completion.
     * @ingroup jetty_read
     * @override_id wq.simd.read_reduce_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1
     * @max_bytes 256MiB
     * @paired_api wq.simd.ring_doorbell
     * @tparam T: The element type of the reduction; int8_t, int16_t, int32_t, uint32_t, half,
     *            float and bfloat16_t are supported.
     * @tparam reduce_op: The reduction operation; MAX, MIN or SUM.
     * @tparam do_commit: Set false to enqueue the WQE without ringing the SQ doorbell; a later
     *                    read_reduce<..., true> or ring_doorbell publishes the accumulated SQ entries.
     * @tparam config: WQE flags and software polling control. Set auto_poll_cq=1 with do_commit=true to
     *                 poll up to the cumulative CQE count at publication. Post-publication polling traps on CQE errors.
     * @param [in] peer: The remote peer resolved by asccomm_peer.
     * @param [in,out] dst_addr: The local destination device address holding the initial values; the
     *                    reduction result is written back to it.
     * @param [in] src_addr: The remote source device address providing the data to reduce.
     * @param [in] count: The number of elements to read and reduce; count * sizeof(T) must not
     *                    exceed 256 MiB.
     * @return 0 indicates success and -1 indicates failure.
     */
    template <
        typename T, asccomm_reduce_op reduce_op, bool do_commit = true, auto const& config = ASCCOMM_JETTY_DEFAULT_CFG>
    __aicore__ inline int32_t read_reduce_nbi(
        const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t count);

    /*!
     * @brief Poll the CQ until the initialized UB descriptor's expected CQ head is reached.
     * @ingroup jetty_completion
     * @override_id wq.simd.drain
     * @archs 3510
     * @note Publish deferred work first. Only one consumer may poll this queue; join
     *       SIMT producers before using their updated shared descriptor. For positioned WRITEs,
     *       drain waits for CQEs counted at publication. A prefix without a CQE needs a later
     *       ordered completion covering it before its SQ slots can be reclaimed.
     * @tparam timeout_cycles: Cycles to wait before trapping while polling CQEs.
     * @return 0 after completion, -1 on a CQE error. Polling timeout triggers a trap.
     */
    template <uint64_t timeout_cycles>
    __aicore__ inline int32_t drain();

    /*!
     * @brief Ring the SQ doorbell to publish all SQ entries enqueued so far.
     * @ingroup jetty_doorbell
     * @override_id wq.simd.ring_doorbell
     * @archs 3510
     * @note Supports the scenario where SIMT composes WQEs while SIMD rings the doorbell: the SIMT
     *       side must complete its WQE writes before the SIMD side rings the doorbell, since the
     *       doorbell write from this core cannot order writes issued by another core.
     *       Deferred SIMT writes must first be joined and finalized with enforce_tail_ack(),
     *       followed by the VF-to-scalar handoff. This call publishes the finalized sq_head without
     *       adding padding WQEBBs. It neither finalizes SIMT batch_state nor publishes its uncommitted reservations.
     */
    __aicore__ inline void ring_doorbell();

    /*!
     * @brief Fill one caller-reserved SQ slot with a zero-SGE WRITE.
     * @ingroup jetty_write
     * @override_id wq.simd.write_nop_nbi
     * @archs 3510
     * @publish_mode manual
     * @completion async:none
     * @wqe_cost 1
     * @paired_api wq.simd.ring_doorbell_prefix
     * @tparam config: WQE ordering, fence and local completion flags. se, inline_en and auto_poll_cq must be clear. The default requests no CQE.
     * @param [in] sq_pi: Logical WQEBB index of the unpublished slot (modulo 2^32).
     * @note The caller owns the slot and accounts for its CQE, if requested, when
     *       publishing with ring_doorbell(end_sq_pi, num_cqe). This call does not advance PI.
     * @note Keep the bound channel and its registered remote buffer valid for the padding EID and token.
     * @note Uses the first 64 bytes of SIMD staging when bound. Otherwise writes directly to the SQ.
     */
    template <auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __aicore__ inline void write_nop_nbi(uint32_t sq_pi);

    /*!
     * @brief Publish a ready positioned-WRITE prefix while producers may prepare later WQEs.
     * @ingroup jetty_doorbell
     * @override_id wq.simd.ring_doorbell_prefix
     * @archs 3510
     * @param [in] end_sq_pi: Exclusive SQ end in WQEBBs, modulo 2^32.
     * @param [in] num_cqe: Number of CQE-requesting WQEs in the newly published interval.
     * @note SIMT may already be writing the next batch into disjoint SQ slots when SIMD rings for
     *       the current batch. The caller records each batch's end_sq_pi and counts the WQEs that
     *       request a CQE in that batch (including signaled padding). For example, if only the last
     *       WQE requests a CQE, pass num_cqe = 1 regardless of the number of WRITEs in the batch.
     *       A single SIMD publisher waits for the current batch's WQEs and payload stores to be
     *       ready before ringing. Repeating the same end_sq_pi leaves the expected CQ head unchanged.
     *       An undercount can let drain return early; an overcount can make it wait indefinitely.
     */
    __aicore__ inline void ring_doorbell(uint32_t end_sq_pi, uint32_t num_cqe);

    /*!
     * @brief Return the software SQ publication position in WQEBBs.
     * @ingroup jetty_cursor
     * @override_id wq.simd.get_sq_pi
     * @archs 3510
     */
    __aicore__ inline uint32_t get_sq_pi() const;

    /*!
     * @brief Return the reclaimed SQ position in WQEBBs without polling.
     * @ingroup jetty_cursor
     * @override_id wq.simd.get_sq_ci
     * @archs 3510
     */
    __aicore__ inline uint32_t get_sq_ci() const;

    /*!
     * @brief Return the SQ capacity in WQEBBs.
     * @ingroup jetty_cursor
     * @override_id wq.simd.get_sq_depth
     * @archs 3510
     */
    __aicore__ inline uint32_t get_sq_depth() const;

    /*!
     * @brief Return the software expected CQ position, not hardware readiness.
     * @ingroup jetty_cursor
     * @override_id wq.simd.get_cq_pi
     * @archs 3510
     */
    __aicore__ inline uint32_t get_cq_pi() const;

    /*!
     * @brief Return the consumed CQ position without polling.
     * @ingroup jetty_cursor
     * @override_id wq.simd.get_cq_ci
     * @archs 3510
     */
    __aicore__ inline uint32_t get_cq_ci() const;

    /*!
     * @brief Return the CQ capacity in entries.
     * @ingroup jetty_cursor
     * @override_id wq.simd.get_cq_depth
     * @archs 3510
     */
    __aicore__ inline uint32_t get_cq_depth() const;

private:
    asccomm_work_queue_impl<comm_protocol> impl;
};

/*!
 * @brief Alias for the URMA work queue.
 * @tparam comm_protocol: Communication protocol forwarded to asccomm_work_queue.
 */
template <CommProtocol comm_protocol = COMM_PROTOCOL_UB_CTP>
using urma_jetty = asccomm_work_queue<comm_protocol>;

} // namespace asc

// Must stay after class asccomm_work_queue: it defines the member functions declared above.
#include "../../../impl/comm_api/aicore/asccomm_work_queue/impl/asccomm_work_queue_impl.h"

#if defined(ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_WORK_QUEUE_H)
#undef ASCCOMM_INCLUDE_INTERNAL_HEADERS
#undef ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_WORK_QUEUE_H
#endif

#endif // INCLUDE_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_ASCCOMM_WORK_QUEUE_H
