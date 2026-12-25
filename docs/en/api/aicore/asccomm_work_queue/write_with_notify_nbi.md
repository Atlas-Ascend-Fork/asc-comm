# write_with_notify_nbi

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:49:36.294Z pushedAt=2026-12-23T09:31:20.183Z nl=2 -->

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

Writes data from the local `src_addr` to the remote `dst_addr`, carrying the remote notification address `notify_addr` and the notification value `notify_value`, and returns without waiting for completion. When the `do_commit` template parameter is set to `true`, the entry is enqueued and published immediately; when set to `false`, the entry is only enqueued without publishing, and the accumulated tasks are subsequently published by a write API with `do_commit` set to `true` or by [ring_doorbell](./ring_doorbell.md).

## Prototype

```cpp
template <bool do_commit = true>
__aicore__ inline int32_t write_with_notify_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes, GM_ADDR notify_addr,
    uint64_t notify_value);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `do_commit` | Whether to publish the entry with this call. `false` indicates delayed publish, and the publish is subsequently triggered by a write API with `do_commit` set to `true` or by [ring_doorbell](./ring_doorbell.md). The default value is `true`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `peer` | Input | Remote peer metadata parsed by [asccomm_peer](./asccomm_peer.md). |
| `dst_addr` | Output | Remote destination GM (Global Memory) absolute address. |
| `src_addr` | Input | Local source GM absolute address. |
| `num_bytes` | Input | Write length in bytes, which must not exceed 256 MB (`256 * 1024 * 1024` bytes). |
| `notify_addr` | Input | Absolute address of the remote notification GM. |
| `notify_value` | Input | Remote notification value. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The write task is submitted successfully. |

When the API constraints are not satisfied (for example, the work queue is not ready), an error is reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- Currently, only the UB_CTP protocol is supported.
- Before calling, you must parse the peer metadata through [asccomm_peer](./asccomm_peer.md) and bind the work queue through the [asccomm_work_queue](./asccomm_work_queue.md) constructor. When the work queue is not ready, a Trap is triggered in debug mode.
- A single `write_with_notify_nbi` task occupies 2 WQEBBs (WQE Basic Block). When the `do_commit` template parameter is set to `false`, publishing is delayed, and the accumulated tasks must be published before the SQ (Send Queue) overflows, either through a subsequent write API with `do_commit` set to `true` or through [ring_doorbell](./ring_doorbell.md). The total number of WQEBBs of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission fails due to SQ overflow. Wait for completion through [drain](./drain.md) as needed to reclaim the occupied resources.
- `dst_addr` must fall within the registered memory range of the peer, and `src_addr` is the local source address.

## Examples

The following shows a call example of the write_with_notify_nbi API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README_en.md).

```cpp
// Number of CQE polling timeout cycles, after which a Trap is triggered.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data transfer size of a single communication.
constexpr uint64_t BYTES = 256;
// Notification value written to the remote notification address after the write task completes.
constexpr uint64_t NOTIFY_VAL = 1U;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_notify_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR remote_notify_addr)
{
    // UB buffer allocated by the user: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);

    // Write the local_buffer data to the remote remote_buffer, and write the notification value to the remote notify_addr after task completion.
    queue.write_with_notify_nbi(
        peer, remote_buffer, local_buffer, BYTES, remote_notify_addr, NOTIFY_VAL);

    // Block and wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>();
}
```
