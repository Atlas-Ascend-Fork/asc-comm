# ring_doorbell

<!-- md-trans-meta sourceCommit=a63cdeba082c6ad82da0e1c9a3c69157e3581332 translatedAt=2026-12-22T07:44:24.781Z pushedAt=2026-12-23T09:31:20.178Z nl=2 -->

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

Rings the doorbell of the work queue SQ (Send Queue) to publish all currently enqueued SQ entries. Write tasks with `do_commit` set to `false` reside in the SQ and are published collectively via this API. Thread 0 within the group updates the SQ cursor, and lanes 0 to 15 of the first warp each write 8 bytes to jointly publish the aligned 128-byte DWQE. The API performs intra-group synchronization before and after publishing.

Publishing depends on the completion order of entry write operations: this API supports the cross-core collaboration scenario where the SIMT path assembles WQEs and the SIMD path rings the doorbell. In this case, all WQE write operations must complete before the doorbell is rung.

## Prototype

```cpp
template <typename coop_group>
__simt_callee__ __forceinline__ void ring_doorbell(const coop_group& group) const;
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `group` | Input | SIMT cooperative thread group. All threads within the group call this API jointly. |

## Return Value

None

## Constraints

- Currently, only the UB_CTP protocol is supported.
- Before calling, bind the work queue via the [asccomm_work_queue](./simt_asccomm_work_queue.md) constructor.
- The publishing group must have at least 16 threads, and lanes 0 to 15 of the first warp must participate simultaneously. If the number of threads is fewer than 16, the API triggers a Trap.
- Entries enqueued with `do_commit` set to `false` must be published via this API; otherwise, the hardware does not process the enqueued entries.
- In cross-core scenarios (for example, this path assembles WQEs and the SIMD path rings the doorbell via [ring_doorbell](./ring_doorbell.md)), all WQE write operations must complete before the doorbell is rung; otherwise, the enqueued entries may not be processed by the hardware.

## Examples

The call example of the ring_doorbell API is as follows. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

On the Kernel side, first parse the peer metadata and construct [asccomm_work_queue](./simt_asccomm_work_queue.md) via [asccomm_peer](./simt_asccomm_peer.md), then consecutively enqueue multiple write tasks with `do_commit` set to `false` within the warp-level cooperative thread group, call ring_doorbell to publish the accumulated tasks at once, and finally call [drain](./simt_drain.md) to wait for all tasks to complete:

```cpp
// Number of cycles for CQE polling timeout.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Length of data written in a single write, in bytes.
constexpr uint64_t BYTES = 256;
// Number of tasks committed in a batch.
constexpr uint32_t TASK_NUM = 4;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_ring_doorbell_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Warp-level cooperative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Consecutively enqueue TASK_NUM write tasks with do_commit set to false. The tasks first reside in the SQ and are not yet published.
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        queue.write_nbi<false>(warp, peer, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // Publish all currently enqueued entries at once.
    queue.ring_doorbell(warp);

    // Block and wait for all tasks to complete.
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
