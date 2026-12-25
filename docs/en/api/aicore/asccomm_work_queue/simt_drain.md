# drain

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:44:20.796Z pushedAt=2026-12-23T09:31:20.178Z nl=2 -->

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

Performs a blocking wait until all submitted WQEs (Work Queue Elements) in the current work queue complete: polls the CQ (Completion Queue) until the number of completion records reaches the expected value. Polling is performed by a single thread in the cooperative thread group `group`, and the results are broadcast to all threads in the group. The write APIs `write_nbi`, `write_value_nbi`, and `write_with_notify_nbi` are all asynchronous APIs. Data persistence is confirmed only when this API returns.

## Prototype

```cpp
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t drain(const coop_group& group) const;
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `timeout_cycles` | Timeout period count for polling CQEs and waiting for completion. If no CQE is received after this period count is exceeded, `-1` is returned. |
| `coop_group` | SIMT cooperative thread group type, deduced from the `group` argument. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `group` | Input | SIMT cooperative thread group. The API performs intra-group synchronization internally. Polling is performed by a single thread, and the results are broadcast to all threads in the group. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | All submitted tasks complete. |
| `-1` | The operation fails. Returned when a completion record error occurs (CQE status or substatus is not 0) or when polling retries exceed `timeout_cycles`. |

When the descriptor or channel context is invalid, a Trap is triggered in debug mode.

## Constraints

- Currently, only the UB_CTP protocol is supported.
- Before calling, bind the work queue through the [asccomm_work_queue](./simt_asccomm_work_queue.md) constructor.
- Submitted tasks occupy WQEBBs (WQE Basic Blocks). Call drain to wait for task completion before the SQ (Send Queue) overflows, so as to release the WQEBBs occupied by completed tasks and the corresponding completion records. After the SQ is exhausted, continuing to submit tasks fails due to SQ overflow.
- Unlike [drain](./drain.md) on the SIMD path, this API does not trigger a Trap on poll timeout. Instead, it returns `-1`.

## Examples

The following shows a call example of the drain API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

On the kernel side, first parse peer metadata and construct [asccomm_work_queue](./simt_asccomm_work_queue.md) through [asccomm_peer](./simt_asccomm_peer.md). After submitting a write task by calling write_nbi, call drain to perform a blocking wait until all tasks complete. The completion results are broadcast to all threads in the warp:

```cpp
// Timeout period count for CQE polling.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data length of a single write, in bytes.
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_drain_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Warp-level cooperative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE temporary buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse peer metadata and bind the work queue. Both use the same channel list and the same channel_idx.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // After submitting a write task, perform a blocking wait until it completes. The results are broadcast to all threads in the warp.
    queue.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
