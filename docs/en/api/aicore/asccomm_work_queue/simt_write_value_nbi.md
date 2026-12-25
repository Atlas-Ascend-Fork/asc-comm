# write_value_nbi

<!-- md-trans-meta sourceCommit=a63cdeba082c6ad82da0e1c9a3c69157e3581332 translatedAt=2026-12-22T07:46:41.395Z pushedAt=2026-12-23T09:31:20.179Z nl=2 -->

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

Adds an immediate value write task: carries `value` by value in the WQE and writes it to the remote `dst_addr`, without depending on the local source buffer, and returns without waiting for completion. When the `do_commit` template parameter is set to `true`, the task is enqueued and immediately published; when set to `false`, the task remains in the SQ and is subsequently published in a unified manner by [ring_doorbell](./simt_ring_doorbell.md).

## Prototype

```cpp
template <typename T, bool do_commit = true, typename coop_group = asccomm_coop_thread>
__simt_callee__ __forceinline__ int32_t
write_value_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, T value) const;
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Type of the immediate value `value`. `sizeof(T)` is the write width, which must not exceed 16 bytes (compile-time check); otherwise compilation fails. |
| `do_commit` | Whether to publish the entry with this call. `false` indicates delayed publish, where the entry is subsequently published in a unified manner by a write API with `do_commit` set to `true` or by [ring_doorbell](./simt_ring_doorbell.md). Defaults to `true`. |
| `coop_group` | SIMT collaborative thread group type, defaulting to `asccomm_coop_thread`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `group` | Input | SIMT collaborative thread group, used for intra-group synchronization and collaborative submission. |
| `peer` | Input | Remote peer metadata parsed by [asccomm_peer](./simt_asccomm_peer.md). |
| `dst_addr` | Output | Remote destination GM (Global Memory) address. |
| `value` | Input | Immediate value to be written to the remote end, carried inline in the WQE as `sizeof(T)` bytes. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The write task is submitted successfully. |
| `-1` | The operation fails. Returned when SQ space reservation fails, or when `do_commit` is `true` and the collaborative thread group has fewer than 16 or more than 32 threads. |

When the descriptor or channel context is invalid, a Trap is triggered in debug mode.

## Constraints

- Only the UB_CTP protocol is supported.
- `dst_addr` must fall within the registered memory range of the peer.
- Before the call, peer metadata must be parsed through [asccomm_peer](./simt_asccomm_peer.md), and the work queue must be bound through the [asccomm_work_queue](./simt_asccomm_work_queue.md) constructor.
- `sizeof(T)` must not exceed 16 bytes (compile-time check); otherwise compilation fails.
- When the `do_commit` template parameter is set to `false`, the task is published with delay and must subsequently be published in a unified manner by a write API with `do_commit` set to `true` or by [ring_doorbell](./simt_ring_doorbell.md).
- A single ordinary immediate value write task occupies 1 WQEBB (WQE Basic Block). With delayed publish, the accumulated tasks must be published through a write API with `do_commit` set to `true` or through [ring_doorbell](./simt_ring_doorbell.md) before the SQ (Send Queue) overflows. The total number of WQEBBs of the accumulated tasks must not exceed `sqDepth`; otherwise subsequent task submission fails due to SQ overflow. Reclaim the occupied resources by waiting for completion through [drain](./simt_drain.md) as needed.
- When `do_commit` is `true`, the collaborative thread group must contain 16 to 32 threads, and lanes 0 to 15 of the first warp must participate in the publish simultaneously.

## Examples

The following shows a call example of the write_value_nbi API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

```cpp
// Number of CQE polling timeout cycles.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Immediate value to be written to the remote.
constexpr uint64_t VALUE = 0x5A5A5A5A5A5A5A5AULL;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_value_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR remote_buffer)
{
    // Warp-level collaborative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48 bytes for the peer descriptor, 80 bytes for the work queue descriptor, and 128 bytes for the WQE staging buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue, using the same channel list and the same channel_idx for both.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Write the immediate value VALUE inline to the start address of the remote remote_buffer.
    queue.write_value_nbi(warp, peer, remote_buffer, VALUE);

    // Block and wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
