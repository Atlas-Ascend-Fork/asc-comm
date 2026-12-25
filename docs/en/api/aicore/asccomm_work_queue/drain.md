# drain

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:40:12.903Z pushedAt=2026-12-23T09:31:20.174Z nl=2 -->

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

Performs a blocking wait for all submitted WQEs (Work Queue Elements) in the current work queue to complete: polls the CQ (Completion Queue) until the quantity of completion records reaches the expected value. The write APIs `write_nbi`, `write_value_nbi`, and `write_with_notify_nbi` are all asynchronous APIs, and data persistence must be based on the return value of this API.

## Prototype

```cpp
template <uint64_t timeout_cycles>
__aicore__ inline int32_t drain();
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `timeout_cycles` | Timeout period count for polling CQEs and waiting for completion. If no CQE is received after this period count is exceeded, a debug assertion (Trap) is triggered and a KERNEL_ERROR log is output. |

## Return Value

**Table 2** Return values

| Return Value | Description |
| --- | --- |
| `0` | All submitted tasks are complete. |
| `-1` | Completion record error (the CQE status or substatus is not 0). |

## Constraints

- Currently, only the UB_CTP protocol is supported.
- Before calling this API, bind the work queue via the [asccomm_work_queue](./asccomm_work_queue.md) constructor. If the work queue is not ready, a Trap is triggered in debug mode.
- Submitted tasks occupy WQEBBs (WQE Basic Blocks). Call drain to wait for task completion before the SQ (Send Queue) overflows, so as to release the WQEBBs occupied by completed tasks and the corresponding completion records. After the SQ is exhausted, continuing to submit tasks will fail due to SQ overflow.
- The `drain` of the work queue occupies one notify. The number of notifies configured during link establishment must be no less than the actual usage.

## Examples

The call example of the drain API is as follows. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README_en.md).

On the Kernel side, first parse peer metadata and construct [asccomm_work_queue](./asccomm_work_queue.md) via [asccomm_peer](./asccomm_peer.md), call write_nbi to submit a write task, and then call drain to perform a blocking wait for all tasks to complete. Data persistence is based on the return value of drain:

```cpp
// Timeout period count for CQE polling. A Trap is triggered after timeout.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data length of a single write, in bytes.
constexpr uint64_t BYTES = 256;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_drain_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // UB buffer allocated by the user: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE temporary buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse peer metadata and bind the work queue. Both use the same channel list and the same channel_idx.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);

    // Submit the write task and then perform a blocking wait for its completion.
    queue.write_nbi(peer, remote_buffer, local_buffer, BYTES);
    queue.drain<TIMEOUT_CYCLES>();
}
```
