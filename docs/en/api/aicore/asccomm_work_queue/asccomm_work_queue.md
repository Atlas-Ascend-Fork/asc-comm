# asccomm_work_queue

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:40:17.426Z pushedAt=2026-12-23T09:31:20.176Z nl=2 -->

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

`asc::asccomm_work_queue` is the underlying point-to-point communication API template on the AIV side based on a work queue. Before use, first parse the remote peer metadata on the specified channel into a user-allocated UB (Unified Buffer) peer descriptor through [asccomm_peer](./asccomm_peer.md), and then bind the work queue to the user-allocated UB bookkeeping area (work queue descriptor) and the WQE staging buffer through the constructor. Both must use the same channel list and the same `channel_idx` for pairing. The write APIs [write_nbi](./write_nbi.md), [write_value_nbi](./write_value_nbi.md), and [write_with_notify_nbi](./write_with_notify_nbi.md) asynchronously add write tasks to the SQ (Send Queue), and [drain](./drain.md) waits for all tasks to complete by polling the CQ (Completion Queue).

The underlying communication resources of a channel include the SQ and the CQ. When a write task is added, the task description (WQE, Work Queue Element) records information such as the destination address, data source, and length of one write task. It is first assembled in the WQE staging buffer and then written to the SQ. After a task completes, a completion record (CQE) is generated and written to the CQ. The task submission capacity is the SQ depth (sqDepth), and the completion record capacity is the CQ depth (cqDepth), both of which are determined when the channel resource is created on the Host side. The WQEBB (WQE Basic Block, that is, the 64-byte basic storage unit in the SQ) occupancy of a single task is as follows: `write_nbi` and `write_value_nbi` each occupy 1 WQEBB, and `write_with_notify_nbi` occupies 2 WQEBBs. The two types of resources are occupied in different ways: the SQ is occupied by WQEBB, and the occupancy count depends on the task type; the CQ is occupied by completion records, and currently 1 completion record is generated after each task completes (disabling this through configuration is not supported).

By default, the write APIs publish immediately upon enqueueing (the `do_commit` template parameter is `true`). During batch submission, set `do_commit` to `false` to enqueue multiple tasks consecutively, and finally call [ring_doorbell](./ring_doorbell.md) to publish them all at once.

The typical usage flow is as follows:

1. Construct [asccomm_peer](./asccomm_peer.md) to parse the peer metadata, and construct `asccomm_work_queue` to bind the work queue (using the same channel list and the same `channel_idx`).
2. Asynchronously submit write tasks through the write APIs (published immediately by default; during batch submission, set `do_commit` to `false` to enqueue and call [ring_doorbell](./ring_doorbell.md) to publish).
3. Call [drain](./drain.md) to block and wait for all write tasks to complete.

## Prototype

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue;
```

Constructor:

```cpp
__aicore__ inline asccomm_work_queue(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `comm_protocol` | Communication protocol type. Currently only the UB_CTP protocol is supported, and the default value is `COMM_PROTOCOL_UB_CTP`. The selected protocol determines the corresponding communication path. For the complete enumeration definition, see [CommProtocol](../asccomm/CommProtocol.md). |

**Table 2** API parameters (constructor)

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `wq_buff` | Output | Address of the work queue descriptor `asccomm_work_queue_info` in the UB, with a size of 80 bytes. Each member is filled by the constructor, and the user does not need to initialize the field contents. |
| `wqe_buff` | Output | Address of the WQE staging buffer in the UB, with a size of not less than 128 bytes. |
| `channels` | Input | Base address of the device-side channel list delivered by the Host. The entries are a uint64 channel handle array, which must be used after channel establishment is complete. |
| `channel_idx` | Input | Index of the channel in the channel list, which must be consistent with the index used when constructing [asccomm_peer](./asccomm_peer.md). |

## Return Value

The task submission APIs (`write_nbi`, `write_value_nbi`, and `write_with_notify_nbi`) return only `0` in normal scenarios. When a constraint is not satisfied, an error is reported through a debug-time assertion (Trap) instead of returning an error code. [drain](./drain.md) returns `-1` when a completion record error occurs, and a polling timeout triggers a debug-time assertion (Trap). `ring_doorbell` has no return value. For the specific return value of each API, see the corresponding API document.

## Constraints

**Protocol constraints**

- Currently only the UB_CTP protocol is supported.

**General constraints**

- Before the call, the channel resource must have completed initialization (channel establishment complete and channel list delivery complete). Otherwise, a Trap is triggered in debug mode.
- `asccomm_peer` and `asccomm_work_queue` must be constructed and paired using the same channel list `channels` and the same `channel_idx`.
- User buffer sizes: the peer descriptor is 48 bytes, the work queue descriptor is 80 bytes, and the WQE staging buffer is not less than 128 bytes. All are allocated by the user in the UB.
- The `write`, `write_value`, and `drain` of the work queue each occupy one notify. The notify count configured during link establishment must be not less than the actual usage; otherwise, notify allocation fails after link establishment.

For detailed constraints such as the workspace requirements, task occupancy, and publishing mode of each API, see the corresponding API document, for example, [write_nbi](./write_nbi.md) and [drain](./drain.md).

## Examples

The usage example of the **asccomm_work_queue** API is as follows, divided into the Host side and the Kernel side. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README_en.md).

On the host side, after link establishment obtains the channel handle for each peer (see [`HcclChannelAcquire`](https://gitcode.com/cann/hcomm/blob/master/docs/en/api_ref/comm_opdev/control_plane_api/comms_domain_resource_mgmt/HcclChannelAcquire.md)), the handles are assembled into `channels` by peer and copied into Global Memory, and the base address is delivered through the kernel input parameter.

On the kernel side, the `channels` base address and the peer `channel_idx` are obtained through the input parameters, and the peer metadata is parsed and write tasks are submitted:

```cpp
// Number of CQE polling timeout cycles, after which a Trap is triggered.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data length of a single write, in bytes.
constexpr uint64_t BYTES = 256;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_kernel(
    GM_ADDR channels, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // User-allocated UB buffers: peer descriptor 48 bytes, work queue descriptor 80 bytes, WQE staging buffer 128 bytes.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse the peer metadata and bind the work queue. Both use the same channel list and the same channel_idx.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channels, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channels, channel_idx);

    // Write the local_buffer data on this side to remote_buffer on the remote side.
    queue.write_nbi(peer, remote_buffer, local_buffer, BYTES);

    // Block and wait for the write task to complete.
    queue.drain<TIMEOUT_CYCLES>();
}
```
