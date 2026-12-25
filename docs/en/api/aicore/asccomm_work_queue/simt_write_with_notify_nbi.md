# write_with_notify_nbi

<!-- md-trans-meta sourceCommit=a63cdeba082c6ad82da0e1c9a3c69157e3581332 translatedAt=2026-12-22T07:47:31.559Z pushedAt=2026-12-23T09:31:20.181Z nl=2 -->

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

Writes data from the local `src_addr` to the remote `dst_addr`, carries the remote notification address and notification value, and returns without waiting for completion. When the `do_commit` template parameter is set to `true`, the task is enqueued and published immediately; when set to `false`, the task resides in the SQ and is subsequently published in a unified manner by [ring_doorbell](./simt_ring_doorbell.md).

## Prototype

```cpp
template <bool do_commit = true, typename coop_group = asccomm_coop_thread>
__simt_callee__ __forceinline__ int32_t write_with_notify_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes,
    GM_ADDR notify_addr, uint64_t notify_value) const;
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `do_commit` | Whether to publish the table entry with this call. `false` indicates delayed publish, in which case the entry is subsequently published in a unified manner by a write API with `do_commit` set to `true` or by [ring_doorbell](./simt_ring_doorbell.md). The default value is `true`. |
| `coop_group` | SIMT collaborative thread group type. The default value is `asccomm_coop_thread`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `group` | Input | SIMT collaborative thread group, used for intra-group synchronization and collaborative submission. |
| `peer` | Input | Remote peer metadata obtained by parsing with [asccomm_peer](./simt_asccomm_peer.md). |
| `dst_addr` | Output | Remote destination GM (Global Memory) address. |
| `src_addr` | Input | Local source GM address. |
| `num_bytes` | Input | Write length in bytes, which must not exceed 256 MB (`256 * 1024 * 1024` bytes). |
| `notify_addr` | Input | Remote notification GM address. |
| `notify_value` | Input | Remote notification value. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The write task is submitted successfully. |
| `-1` | The operation fails. This value is returned when `num_bytes` is 0 or greater than 256 MB, when SQ space reservation fails, or when `do_commit` is `true` and the number of threads in the collaborative thread group is fewer than 16 or exceeds 32. |

When the descriptor or channel context is invalid, a Trap is triggered in debug mode.

## Constraints

- Only the UB_CTP protocol is supported.
- `dst_addr` and `notify_addr` must fall within the memory range registered on the peer, and `src_addr` is the local source address.
- `num_bytes` is the transmission length in bytes, which must be greater than 0 and must not exceed 256 MB (`256 * 1024 * 1024` bytes).
- Before the call, peer metadata must be parsed with [asccomm_peer](./simt_asccomm_peer.md), and the work queue must be bound through the [asccomm_work_queue](./simt_asccomm_work_queue.md) constructor.
- When the `do_commit` template parameter is set to `false`, the task is published in a delayed manner and must subsequently be published in a unified manner by a write API with `do_commit` set to `true` or by [ring_doorbell](./simt_ring_doorbell.md).
- A single write notification task occupies 2 WQEBBs (WQE Basic Block) regardless of the submission method. With delayed publish, accumulated tasks must be published through a write API with `do_commit` set to `true` or through [ring_doorbell](./simt_ring_doorbell.md) before the SQ (Send Queue) overflows. The total number of WQEBBs of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission fails due to SQ overflow. Call [drain](./simt_drain.md) as needed to wait for completion and reclaim the occupied resources.
- When `do_commit` is `true`, the collaborative thread group must contain 16 to 32 threads, and lanes 0 to 15 of the first warp must participate in the publish simultaneously.

## Examples

The following is a call example of the write_with_notify_nbi API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

```cpp
// Number of cycles for CQE polling timeout.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data size transferred in a single communication.
constexpr uint64_t BYTES = 256;
// Notification value written to the remote notification address after write task completion.
constexpr uint64_t NOTIFY_VAL = 1U;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_notify_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, GM_ADDR remote_notify_addr)
{
    // Warp-level collaborative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE temporary buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Write the local_buffer data to the remote_buffer, and write the notification value to the remote notify_addr after task completion.
    queue.write_with_notify_nbi(
        warp, peer, remote_buffer, local_buffer, BYTES, remote_notify_addr, NOTIFY_VAL);

    // Block and wait for write task completion.
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
