# write_nbi

<!-- md-trans-meta sourceCommit=a63cdeba082c6ad82da0e1c9a3c69157e3581332 translatedAt=2026-12-22T07:46:13.432Z pushedAt=2026-12-23T09:31:20.180Z nl=2 -->

## Supported Products

<!-- npu="950" id1 -->
- Ascend 950PR&950DT products: Supported
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3 products: Not supported
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2 products: Not supported
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas inference products: Not supported
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas training products: Not supported
<!-- end id6 -->

## Function Description

Header file path: `"asccomm_work_queue/asccomm_work_queue_simt.h"` (namespace `asc::simt`).

Writes local data to the remote `dst_addr` and returns without waiting for completion. Both continuous write and multi-SGE (Scatter-Gather Element, discrete memory segment description) discrete write modes are supported: in continuous write mode, a single continuous segment of local data starting from `src_addr` is written to the remote `dst_addr`; in multi-SGE discrete write mode, the multiple discrete source segments provided by `sges` are written to the remote `dst_addr`, and the written data is the result of concatenating each source segment in sequence.

A single normal write task occupies 1 WQEBB (WQE Basic Block); the number of WQEBBs occupied by a multi-SGE write task = 1 + ⌈(`sge_num` − 1) ÷ 4⌉ (rounded up), and the payload of a single write does not exceed 4 WQEBs (excluding the NOP used for publishing).

## Prototype

Common API:

```cpp
template <bool do_commit = true, typename coop_group = asccomm_coop_thread>
__simt_callee__ __forceinline__ int32_t write_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;
```

Multi-SGE API:

```cpp
template <uint32_t sge_num, bool do_commit = true, typename coop_group = asccomm_coop_thread>
__simt_callee__ __forceinline__ int32_t
write_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, const asccomm_sge* sges) const;
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `sge_num` | Number of source segments (SGE, Scatter-Gather Element, discrete memory segment description) of the multi-SGE API, with a value range of [1, 12]. |
| `do_commit` | Whether to publish the table entry with this call. `false` indicates delayed publish, and the entry is subsequently published uniformly by a write API with `do_commit` set to `true` or by [ring_doorbell](./simt_ring_doorbell.md). Defaults to `true`. |
| `coop_group` | SIMT collaborative thread group type, defaulting to `asccomm_coop_thread`; the multi-SGE API requires a warp-level thread group (such as `asccomm_coop_warp`). |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `group` | Input | SIMT collaborative thread group, used for intra-group synchronization and collaborative submission. |
| `peer` | Input | Remote peer metadata obtained by parsing [asccomm_peer](./simt_asccomm_peer.md). |
| `dst_addr` | Output | Remote destination GM (Global Memory) address. |
| `src_addr` | Input | Local source GM address. |
| `num_bytes` | Input | Write length in bytes, which must not exceed 256 MB (`256 * 1024 * 1024` bytes). |
| `sges` | Input | Array of local discrete memory segment descriptions [asccomm_sge](./asccomm_sge.md) (multi-SGE API). Each element contains `addr` (segment start GM address) and `len` (segment length in bytes). The number of elements is `sge_num`, and the data written to the remote is the result of concatenating each source segment in sequence. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The write task is submitted successfully. |
| `-1` | Operation failure. Returned when `num_bytes` is 0 or greater than 256 MB, SQ space reservation fails, or `do_commit` is `true` and the number of threads in the collaborative thread group is less than 16 or exceeds 32. |

When the descriptor or channel context is invalid, a Trap is triggered in debug mode.

## Constraints

- Only the UB_CTP protocol is supported.
- `dst_addr` must fall within the registered memory range of the peer, and `src_addr` is the local source address.
- `num_bytes` is the transfer length in bytes, which must be greater than 0 and not exceed 256 MB (`256 * 1024 * 1024` bytes).

**Common API**

- Before the call, peer metadata must be parsed through [asccomm_peer](./simt_asccomm_peer.md), and the work queue must be bound through the [asccomm_work_queue](./simt_asccomm_work_queue.md) constructor.
- When the `do_commit` template parameter is set to `false`, the task is published with delay, and it must subsequently be published uniformly by a write API with `do_commit` set to `true` or by [ring_doorbell](./simt_ring_doorbell.md).
- During delayed publish, accumulated tasks must be published through a write API with `do_commit` set to `true` or through [ring_doorbell](./simt_ring_doorbell.md) before the SQ (Send Queue) overflows (the sum of WQEBs of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission will fail due to SQ overflow), and [drain](./simt_drain.md) must be called as needed to wait for completion and reclaim the occupied resources.
- When `do_commit` is `true`, the collaborative thread group must contain 16 to 32 threads, and lanes 0 to 15 of the first warp must participate in publishing simultaneously.

**Multi-SGE API**

- The multi-SGE API requires a warp-level collaborative thread group, and `sge_num` has a value range of [1, 12]; each source segment must be valid (`addr` is non-zero and `len` is greater than 0).

## Examples

The following is an example of calling the write_nbi API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

Common API:

```cpp
// CQE polling timeout period count.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data transfer size per communication.
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Warp-level collaborative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Write local_buffer data to the remote remote_buffer.
    queue.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);

    // Blocking wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```

Multi-SGE API:

```cpp
// CQE polling timeout period count.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data transfer size per communication.
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_sge_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Warp-level collaborative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Two discrete source segments; the data written to the remote is the result of concatenating the two segments in sequence.
    asc::simt::asccomm_sge sges[2] = {
        {reinterpret_cast<uint64_t>(local_buffer), BYTES / 2},
        {reinterpret_cast<uint64_t>(local_buffer) + BYTES / 2, BYTES / 2},
    };
    queue.write_nbi<2>(warp, peer, remote_buffer, sges);

    // Blocking wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
