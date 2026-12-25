# write_nbi

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:47:59.094Z pushedAt=2026-12-23T09:31:20.181Z nl=2 -->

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

Writes data from the local end `src_addr` to the remote end `dst_addr` and returns without waiting for completion. When the `do_commit` template parameter is set to `true`, the entry is enqueued and published immediately; when set to `false`, the entry is only enqueued without being published, and the accumulated tasks are subsequently published by a write API with `do_commit` set to `true` or by [ring_doorbell](./ring_doorbell.md).

## Prototype

```cpp
template <bool do_commit = true>
__aicore__ inline int32_t write_nbi(const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `do_commit` | Whether to publish the entry with this call. `false` indicates delayed publish, in which case the accumulated tasks are subsequently published by a write API with `do_commit` set to `true` or by [ring_doorbell](./ring_doorbell.md). The default value is `true`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `peer` | Input | Remote peer metadata obtained by parsing with [asccomm_peer](./asccomm_peer.md). |
| `dst_addr` | Output | Remote destination GM (Global Memory) absolute address. |
| `src_addr` | Input | Local source GM absolute address. |
| `num_bytes` | Input | Write length in bytes, which must not exceed 256 MB (`256 * 1024 * 1024` bytes). |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The write task is submitted successfully. |

When the API constraints are not met (for example, the work queue is not ready), an error is reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- Only the UB_CTP protocol is supported.
- `num_bytes` is the transmission length in bytes, which must not exceed 256 MB (`256 * 1024 * 1024` bytes).
- Before the call, the peer metadata must be parsed via [asccomm_peer](./asccomm_peer.md), and the work queue must be bound via the [asccomm_work_queue](./asccomm_work_queue.md) constructor. When the work queue is not ready, a Trap is triggered in debug mode.
- `dst_addr` must fall within the memory range registered on the peer, and `src_addr` is the source address on the local end.
- A single `write_nbi` task occupies one WQEBB (WQE Basic Block). When the `do_commit` template parameter is set to `false`, delayed publish is used, and the accumulated tasks must be published before the SQ (Send Queue) overflows, either by a subsequent write API with `do_commit` set to `true` or by [ring_doorbell](./ring_doorbell.md) (the total number of WQEBBs occupied by the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission will fail due to SQ overflow). As needed, wait for completion via [drain](./drain.md) to reclaim the occupied resources.

## Examples

The following is a call example of the write_nbi API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README_en.md).

```cpp
// Number of CQE polling timeout cycles, after which a Trap is triggered.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data size of a single communication transmission.
constexpr uint64_t BYTES = 256;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // UB buffer allocated by the user: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE temporary buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);

    // Write the local_buffer data on the local end to remote_buffer on the remote end.
    queue.write_nbi(peer, remote_buffer, local_buffer, BYTES);

    // Block and wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>();
}
```
