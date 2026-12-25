# ring_doorbell

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:40:43.720Z pushedAt=2026-12-23T09:31:20.175Z nl=2 -->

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

Header file path: `"asccomm_work_queue/asccomm_work_queue.h"`.

Rings the doorbell of the work queue SQ (Send Queue) to publish all currently enqueued SQ entries. It is typically called explicitly after enqueueing multiple tasks consecutively with the `do_commit` template parameter set to `false` when calling the write API, to publish the accumulated tasks at once.

Publishing depends on the completion order of the entry write operations: it supports the cross-core scenario where the SIMT path assembles the WQE and this path rings the doorbell. In this case, all WQE write operations must complete before the doorbell is rung, and the doorbell write of this core must not order writes issued by other cores.

## Prototype

```cpp
__aicore__ inline void ring_doorbell();
```

## Parameters

None

## Return Value

None

## Constraints

- Currently, only the UB_CTP protocol is supported.
- Before calling, bind the work queue through the [asccomm_work_queue](./asccomm_work_queue.md) constructor.
- Entries enqueued with `do_commit` set to `false` must be published by a subsequent write API with `do_commit` set to `true` or by this API before the SQ (Send Queue) overflows (the total number of WQEBBs of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission fails due to SQ overflow). Otherwise, the hardware does not process the enqueued entries.
- In cross-core scenarios (for example, the SIMT path assembles the WQE and this path rings the doorbell), all WQE write operations must complete before this API is called; otherwise, the enqueued entries may not be processed by the hardware.

## Examples

The following shows a call example of the ring_doorbell API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README_en.md).

On the kernel side, first parse the peer metadata and construct the [asccomm_work_queue](./asccomm_work_queue.md) through [asccomm_peer](./asccomm_peer.md), enqueue multiple write tasks consecutively with `do_commit` set to `false`, then call ring_doorbell to publish the accumulated tasks at once, and finally call [drain](./drain.md) to wait for all tasks to complete:

```cpp
// Number of CQE polling timeout cycles, after which a Trap is triggered.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data length of a single write, in bytes.
constexpr uint64_t BYTES = 256;
// Number of tasks submitted in a batch.
constexpr uint32_t TASK_NUM = 4;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_ring_doorbell_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // UB buffer allocated by the user: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);

    // Enqueue TASK_NUM write tasks consecutively with do_commit set to false. The tasks are first accumulated in the SQ and not yet published.
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        queue.write_nbi<false>(peer, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // Publish all currently enqueued entries at once.
    queue.ring_doorbell();

    // Block until all tasks complete.
    queue.drain<TIMEOUT_CYCLES>();
}
```
