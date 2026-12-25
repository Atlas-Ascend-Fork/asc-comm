# write_value_nbi

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:49:24.975Z pushedAt=2026-12-23T09:31:20.182Z nl=2 -->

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

Adds a point-to-point immediate write task: `value` is carried in the WQE and written to the remote `dst_addr`. Unlike [write_nbi](./write_nbi.md), which copies data from the local `src_addr` buffer, `write_value_nbi` obtains the source data directly from the `value` argument and inlines it in the WQE (Inline Write), without relying on a local source buffer. It is suitable for writing a single scalar or immediate.

Currently, this API only supports the UB_CTP protocol.

## Prototype

```cpp
template <typename T, bool do_commit = true>
__aicore__ inline int32_t write_value_nbi(const peer_info& peer, GM_ADDR dst_addr, T value);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Type of the immediate `value`. `sizeof(T)` is the write width, which must not exceed 16 bytes (compile-time check); otherwise compilation fails. |
| `do_commit` | Whether to publish the table entry with this call. `false` indicates delayed publication, which is subsequently triggered by a write API with `do_commit` set to `true` or by [ring_doorbell](./ring_doorbell.md). Defaults to `true`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `peer` | Input | Remote peer metadata obtained by parsing [asccomm_peer](./asccomm_peer.md). |
| `dst_addr` | Output | Remote destination address. |
| `value` | Input | Immediate value to be written to the remote end, carried inline in the WQE as `sizeof(T)` bytes. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Submitted successfully. |

When the API constraints are not met, errors are reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- Currently, only the UB_CTP protocol is supported.
- Before the call, peer metadata must be parsed via [asccomm_peer](./asccomm_peer.md), and the work queue must be bound through the [asccomm_work_queue](./asccomm_work_queue.md) constructor. If the work queue is not ready, a Trap is triggered in debug mode.
- `sizeof(T)` must not exceed 16 bytes (compile-time check); otherwise compilation fails.
- A single `write_value_nbi` task occupies one WQEBB (WQE Basic Block). When the `do_commit` template parameter is set to `false`, publication is delayed, and the accumulated tasks must be published before the SQ (Send Queue) overflows, via a subsequent write API with `do_commit` set to `true` or via [ring_doorbell](./ring_doorbell.md). The total number of WQEBBs of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission fails due to SQ overflow. Call [drain](./drain.md) as needed to wait for completion and reclaim the occupied resources.
- `dst_addr` must fall within the registered memory range of the peer.

## Examples

The following shows a call example of the write_value_nbi API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README_en.md).

```cpp
// Number of CQE polling timeout cycles, after which a Trap is triggered.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Immediate value to be written to the peer.
constexpr uint64_t VALUE = 0x5A5A5A5A5A5A5A5AULL;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_value_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR remote_buffer)
{
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);

    // Inline-write the immediate VALUE to the start address of the remote remote_buffer.
    queue.write_value_nbi(peer, remote_buffer, VALUE);

    // Block and wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>();
}
```
