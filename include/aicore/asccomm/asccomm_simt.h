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
 * \file asccomm_simt.h
 * \brief asccomm SIMT interface
 *
 * This header provides class asc::simt::asccomm with the new asccomm* point-to-point
 * communication interfaces for the SIMT
 * execution space. The legacy Hcomm SIMT interface names (Init, WriteNbi, ReadNbi and so on)
 * remain available through hcomm/hcomm_simt.h. Both sets share the same underlying
 * implementation; legacy interfaces are marked as deprecated and forward
 * to the corresponding asccomm* interface.
 */

#ifndef INCLUDE_COMM_API_AICORE_ASCCOMM_ASCCOMM_SIMT_H
#define INCLUDE_COMM_API_AICORE_ASCCOMM_ASCCOMM_SIMT_H

#include <cstdint>

#include "asccomm_common.h"

#if !defined(ASCCOMM_INCLUDE_INTERNAL_HEADERS)
#define ASCCOMM_INCLUDE_INTERNAL_HEADERS
#define ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_SIMT_H
#endif
#include "../../../../impl/comm_api/aicore/asccomm/impl/asccomm_simt_impl_def.h"

namespace asc::simt {

/*!
 * @class asccomm
 * @brief The SIMT counterpart of AscendC::Hcomm. It provides the same point-to-point
 *        communication primitives (write_nbi, read_nbi and so on) for code running in the SIMT
 *        execution space, where LocalTensor and the pipe synchronization primitives are not
 *        available.
 *        The typical usage of this class is as follows:
 *          1) Create asccomm object.
 *          2) Launch comm tasks asynchronously through the corresponding interface.
 *          3) Call the drain interface (blocking) to wait for completion of the comm tasks.
 * @tparam comm_protocol: The communication protocol to use, UB_CTP supported as default.
 * @note Unlike the SIMD path, the doorbell is rung by copying a 128-byte DWQE rather than writing
 *       a scalar register. A deferred Write/Read occupies one SQ basic block, while an immediate
 *       Write/Read and the two-BB Notify/atomic WQEs occupy two.
 * @note An asccomm object is lane-private. For each group batch posting round, one lane plans the
 *       SQ range and every lane writes its assigned slot. All group lanes call batch_commit after
 *       the requests have been added.
 * @note When the send queue has insufficient free basic blocks, a group batch posting call returns
 *       -1. The caller can submit earlier successful rounds, have one lane drain them, synchronize
 *       the group, and retry the failed round.
 * @note A channel must not be driven by both this class and the SIMD AscendC::Hcomm. The two paths
 *       keep their queue state in different places: SIMD uses the counters in ChannelEntity, SIMT
 *       packs cur_head and wqe_cnt into the u64 at SqContext::ubJfs::headAddr.
 */
template <CommProtocol comm_protocol = COMM_PROTOCOL_UB_CTP>
class asccomm {
public:
    __simt_callee__ inline asccomm();

    __simt_callee__ inline ~asccomm();

    /*!
     * @brief Initialize Hcomm.
     * @param [in] buff: Not used. Pass nullptr.
     * @param [in] len: Not used. Pass 0.
     * @return 0 indicates success and -1 indicates failure.
     * @note Every posting lane calls init on its own Hcomm object. The shared UB workspace for
     *       a group batch is passed to make_batch_handle, not init.
     */
    __simt_callee__ inline int32_t init(__ubuf__ uint8_t* buff, uint32_t len);

    /*!
     * @brief Create a batch for the explicitly supplied cooperative group.
     * @param [in] group: Cooperative group whose lanes own this batch.
     * @note Pass the same group to every posting call and batch_commit for this handle.
     *       Use fixed group membership, lane ranks and size for the handle's lifetime.
     *       Every lane must pass the same channel, buff and buff_len. Each live group handle needs
     *       an exclusive channel and a separate workspace of at least 256 bytes aligned to 16 bytes.
     *       Workspaces used by concurrent group batch handles must not overlap.
     * @note The caller must meet the workspace and group requirements before calling this
     *       function. The returned handle is opaque and does not report invalid arguments.
     * @note In each round, every lane must call the same communication function with the group argument
     *       and matching template arguments. Lanes may supply their own request data. One or more successful
     *       rounds can be submitted in one commit. All rounds in a batch must use the same WQE width.
     * @note The group must contain at least 16 consecutive hardware threads in rank order. Group rank 0
     *       must start at hardware warp lane 0 or 16.
     */
    template <typename coop_group>
    __simt_callee__ inline batch_handle<ChannelHandle> make_batch_handle(
        ChannelHandle channel, __ubuf__ uint8_t* buff, uint32_t buff_len, const coop_group& group);

    /*!
     * @brief The group batch launching interface of the Write point-to-point communication operator.
     * @tparam config: WQE control config. Default: odr = Relax Order(RO) with in-order completion + fence + CQE
     *                 enabled.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @param [out] dst: The destination address of the data.
     * @param [in] src: The source address of the data.
     * @param [in] len: The length of the data to write, using byte as the basic unit.
     * @param [in] group: Cooperative group whose lanes participate in this round.
     * @return 0 indicates success and -1 indicates failure.
     * @note len must not exceed 256 MB (256 * 1024 * 1024 bytes).
     */
    template <auto const& config = URMA_DEFAULT_CFG, typename coop_group>
    __simt_callee__ inline int32_t write_nbi(
        ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, const coop_group& group);

    /*!
     * @brief The group batch launching interface of the inline Write point-to-point communication operator.
     *        The source data is provided by value and carried inline in the WQE.
     * @tparam T: The value type to write.
     * @tparam config: WQE control config, inline must be enabled.
     *         Default: odr = Relax Order(RO) with in-order completion + fence + CQE + inline enabled.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @param [out] dst: The destination address of the data.
     * @param [in] value: The inline value to write.
     * @param [in] group: Cooperative group whose lanes participate in this round.
     * @return 0 indicates success and -1 indicates failure.
     * @note config must have inline enabled, and sizeof(T) must fit in the WQE inline payload area.
     */
    template <typename T, auto const& config = URMA_INLINE_CFG, typename coop_group>
    __simt_callee__ inline int32_t write_value_nbi(
        ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, T value, const coop_group& group);

    /*!
     * @brief The group batch launching interface of the Read point-to-point communication operator.
     * @tparam config: WQE control config. Default: odr = Relax Order(RO) with in-order completion + fence + CQE
     *                 enabled.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @param [out] dst: The local destination address of the data.
     * @param [in] src: The remote source address of the data.
     * @param [in] len: The length of the data to read, using byte as the basic unit.
     * @param [in] group: Cooperative group whose lanes participate in this round.
     * @return 0 indicates success and -1 indicates failure.
     * @note len must not exceed 256 MB (256 * 1024 * 1024 bytes).
     */
    template <auto const& config = URMA_DEFAULT_CFG, typename coop_group>
    __simt_callee__ inline int32_t read_nbi(
        ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, const coop_group& group);

    /*!
     * @brief The group batch launching interface of the Write-with-notify point-to-point communication operator.
     * @tparam config: WQE control config. Default: odr = Relax Order(RO) with in-order completion + fence + CQE
     *                 enabled.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @param [out] dst: The destination address of the data.
     * @param [in] src: The source address of the data.
     * @param [in] len: The length of the data to write, using byte as the basic unit.
     * @param [in] notify_addr: The remote notify address.
     * @param [in] notify_val: The remote notify value.
     * @param [in] group: Cooperative group whose lanes participate in this round.
     * @return 0 indicates success and -1 indicates failure.
     * @note len must not exceed 256 MB (256 * 1024 * 1024 bytes).
     */
    template <auto const& config = URMA_DEFAULT_CFG, typename coop_group>
    __simt_callee__ inline int32_t write_with_notify_nbi(
        ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, __gm__ void* notify_addr,
        uint64_t notify_val, const coop_group& group);

    /*!
     * @brief The group batch launching interface of the Fetch-and-add point-to-point communication operator.
     * @tparam T: The data type of the atomic operation.
     * @tparam config: WQE control config. Default: odr = Relax Order(RO) with in-order completion + fence + CQE
     *                 enabled.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @param [out] dst: The destination address of the data.
     * @param [out] fetch_addr: The address to store the old value before atomic add.
     * @param [in] add_val: The remote add value.
     * @param [in] group: Cooperative group whose lanes participate in this round.
     * @return 0 indicates success and -1 indicates failure.
     */
    template <typename T, auto const& config = URMA_DEFAULT_CFG, typename coop_group>
    __simt_callee__ inline int32_t atomic_faa_nbi(
        ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* fetch_addr, T add_val,
        const coop_group& group);

    /*!
     * @brief The group batch launching interface of the Compare-and-swap point-to-point communication operator.
     * @tparam T: The data type of the atomic operation.
     * @tparam config: WQE control config. Default: odr = Relax Order(RO) with in-order completion + fence + CQE
     *                 enabled.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @param [out] dst: The destination address of the data.
     * @param [out] fetch_addr: The address to store the old value before atomic compare-and-swap.
     * @param [in] compare_val: The value to compare against the value at the destination address.
     * @param [in] swap_val: The value to swap into the destination address if comparison succeeds.
     * @param [in] group: Cooperative group whose lanes participate in this round.
     * @return 0 indicates success and -1 indicates failure.
     */
    template <typename T, auto const& config = URMA_DEFAULT_CFG, typename coop_group>
    __simt_callee__ inline int32_t atomic_cas_nbi(
        ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* fetch_addr, T compare_val, T swap_val,
        const coop_group& group);

    /*!
     * @brief Publish the SQ range prepared by the preceding group batch posting calls.
     * @note Every group lane must call this interface and prepare exactly one WQE per round.
     * @note Each request must generate a CQE. A failed posting round preserves earlier successful
     *       rounds; if the queue is full, submit any successfully added rounds and have one lane
     *       drain the submitted requests. Synchronize the group and retry the failed round only if
     *       drain succeeds.
     * @note Returns -1 if no round has succeeded since handle creation or the last commit.
     */
    template <typename coop_group>
    __simt_callee__ inline int32_t batch_commit(ubc_ctp_batch_handle& batch_handle, const coop_group& group);

    /*!
     * @brief Block and drain comm tasks submitted on the batch handle until finish processing.
     * @tparam pipe: Unused on SIMT.
     * @param [in] batch_handle: Batch handle created by group make_batch_handle.
     * @return 0 indicates success and -1 indicates failure.
     * @note Must be called by a single lane, after every posting lane has returned.
     */
    template <auto pipe = 0>
    __simt_callee__ inline int32_t drain(ubc_ctp_batch_handle& batch_handle);

    // ===================== deprecated PascalCase compatibility aliases =====================
    // Legacy SIMT Hcomm interface spellings kept for source compatibility (remove after
    // 2027/12/31); each forwards to the corresponding asccomm* interface above.

    ASC_DEPRECATED(9.3.0, "2027/12/31", init)
    __simt_callee__ inline int32_t Init(__ubuf__ uint8_t* buff, uint32_t len) { return init(buff, len); }

    template <typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", make_batch_handle)
    __simt_callee__ inline batch_handle<ChannelHandle> MakeBatchHandle(
        ChannelHandle channel, __ubuf__ uint8_t* buff, uint32_t buffLen, const Group& group)
    {
        return make_batch_handle(channel, buff, buffLen, group);
    }

    template <auto const& config = URMA_DEFAULT_CFG, typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", write_nbi)
    __simt_callee__ inline int32_t WriteNbi(
        ubc_ctp_batch_handle& batchHandle, __gm__ void* dst, __gm__ void* src, uint64_t len, const Group& group)
    {
        return write_nbi<config>(batchHandle, dst, src, len, group);
    }

    template <typename T, auto const& config = URMA_INLINE_CFG, typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", write_value_nbi)
    __simt_callee__ inline int32_t
        WriteValueNbi(ubc_ctp_batch_handle& batchHandle, __gm__ void* dst, T value, const Group& group)
    {
        return write_value_nbi<T, config>(batchHandle, dst, value, group);
    }

    template <auto const& config = URMA_DEFAULT_CFG, typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", read_nbi)
    __simt_callee__ inline int32_t
        ReadNbi(ubc_ctp_batch_handle& batchHandle, __gm__ void* dst, __gm__ void* src, uint64_t len, const Group& group)
    {
        return read_nbi<config>(batchHandle, dst, src, len, group);
    }

    template <auto const& config = URMA_DEFAULT_CFG, typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", write_with_notify_nbi)
    __simt_callee__ inline int32_t WriteWithNotifyNbi(
        ubc_ctp_batch_handle& batchHandle, __gm__ void* dst, __gm__ void* src, uint64_t len, __gm__ void* notifyAddr,
        uint64_t notifyVal, const Group& group)
    {
        return write_with_notify_nbi<config>(batchHandle, dst, src, len, notifyAddr, notifyVal, group);
    }

    template <typename T, auto const& config = URMA_DEFAULT_CFG, typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", atomic_faa_nbi)
    __simt_callee__ inline int32_t AtomicFAA(
        ubc_ctp_batch_handle& batchHandle, __gm__ void* dst, __gm__ void* fetchAddr, T addVal, const Group& group)
    {
        return atomic_faa_nbi<T, config>(batchHandle, dst, fetchAddr, addVal, group);
    }

    template <typename T, auto const& config = URMA_DEFAULT_CFG, typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", atomic_cas_nbi)
    __simt_callee__ inline int32_t AtomicCAS(
        ubc_ctp_batch_handle& batchHandle, __gm__ void* dst, __gm__ void* fetchAddr, T compareVal, T swapVal,
        const Group& group)
    {
        return atomic_cas_nbi<T, config>(batchHandle, dst, fetchAddr, compareVal, swapVal, group);
    }

    template <typename Group>
    ASC_DEPRECATED(9.3.0, "2027/12/31", batch_commit)
    __simt_callee__ inline int32_t BatchCommit(ubc_ctp_batch_handle& batchHandle, const Group& group)
    {
        return batch_commit(batchHandle, group);
    }

    template <auto pipe = 0>
    ASC_DEPRECATED(9.3.0, "2027/12/31", drain)
    __simt_callee__ inline int32_t Drain(ubc_ctp_batch_handle& batchHandle)
    {
        return drain<pipe>(batchHandle);
    }

private:
    asccomm_impl<protocol_traits<comm_protocol>::backend> impl;
};

/*!
 * @brief Resolve the base address of a locally registered buffer on the channel.
 * @param [in] channel: The handle of the communication channel.
 * @param [in] buffer_idx: Index into the channel's local registered buffer table.
 * @return Base address of the requested local buffer.
 */
__simt_callee__ inline __gm__ uint8_t* get_local_buffer_addr(ChannelHandle channel, uint32_t buffer_idx);

/*!
 * @brief Resolve the base address of a remotely registered buffer on the channel.
 * @param [in] channel: The handle of the communication channel.
 * @param [in] buffer_idx: Index into the channel's remote registered buffer table.
 * @return Base address of the requested remote buffer.
 */
__simt_callee__ inline __gm__ uint8_t* get_remote_buffer_addr(ChannelHandle channel, uint32_t buffer_idx);

} // namespace asc::simt

#include "../../../../impl/comm_api/aicore/asccomm/impl/asccomm_simt_impl.h"

#if defined(ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_SIMT_H)
#undef ASCCOMM_INCLUDE_INTERNAL_HEADERS
#undef ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_SIMT_H
#endif

#endif // INCLUDE_COMM_API_AICORE_ASCCOMM_ASCCOMM_SIMT_H
