# asccomm_work_queue

<!-- md-trans-meta sourceCommit=a63cdeba082c6ad82da0e1c9a3c69157e3581332 translatedAt=2026-12-22T07:42:29.969Z pushedAt=2026-12-23T09:31:20.177Z nl=2 -->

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

Header file path: `"asccomm_work_queue/asccomm_work_queue_simt.h"`.

`asc::simt::asccomm_work_queue` is the corresponding API template of the SIMD (Single Instruction Multiple Data) path `asc::asccomm_work_queue` in the SIMT (Single Instruction Multiple Threads) execution space. It provides the same underlying point-to-point communication APIs (write_nbi, write_value_nbi, and so on) and applies to SIMT Kernel-side code where LocalTensor and pipe synchronization primitives are unavailable. The API submits tasks cooperatively through the cooperative thread group (Group) parameter: by default, a call immediately publishes the task (`do_commit` is `true`); when `do_commit` is `false`, the task resides in the SQ and is published uniformly by [ring_doorbell](./simt_ring_doorbell.md).

`asc::simt::asccomm_work_queue` describes the same set of hardware SQs (Send Queue) and CQs (Completion Queue) as the SIMD path, and exchanges metadata through descriptors in the UB (Unified Buffer). The members of this class correspond one-to-one with those of the SIMD path, and it additionally provides the multi-SGE write overload [write_nbi](./simt_write_nbi.md).

The typical usage flow is as follows:

1. Construct [asccomm_peer](./simt_asccomm_peer.md) to parse peer metadata, and construct `asccomm_work_queue` to bind the work queue (using the same channel list and the same `channel_idx`).
2. Asynchronously submit write tasks through the write APIs (by default, tasks are published immediately; for batch submission, `do_commit` is `false` to enqueue tasks, and [ring_doorbell](./simt_ring_doorbell.md) publishes them).
3. Call [drain](./simt_drain.md) to block until all write tasks are complete, and broadcast the result to all threads in the group.

## Prototype

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue;
```

Constructor:

```cpp
__simt_callee__ __forceinline__ asccomm_work_queue(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `comm_protocol` | Communication protocol type. Currently, only the UB_CTP protocol is supported, and the default value is `COMM_PROTOCOL_UB_CTP`. The selected protocol determines the corresponding communication path. For the complete enum definition, see [CommProtocol](../asccomm/CommProtocol.md). |

**Table 2** API parameters (constructor)

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `wq_buff` | Output | Address of the work queue descriptor `asccomm_work_queue_info` in the UB, with a size of 80 bytes. Each member is filled by the constructor, and you do not need to initialize the field contents. |
| `wqe_buff` | Output | Address of the WQE staging buffer in the UB, with a size of not less than 128 bytes. |
| `channels` | Input | Base address of the device-side channel list (channel_list) delivered by the Host. The table entries are an array of uint64 channel handles, which must be used after channel establishment is complete. |
| `channel_idx` | Input | Index of the channel in the channel list. It must be consistent with the index used when constructing [asccomm_peer](./simt_asccomm_peer.md). |

## Return Value

The task submission APIs (`write_nbi`, `write_value_nbi`, and `write_with_notify_nbi`) return `0` in normal scenarios; they return `-1` when the parameters or queue state do not meet the requirements (for example, `num_bytes` is out of range, send queue space reservation fails, or the number of threads in the cooperative thread group is less than 16 or more than 32 when `do_commit` is `true`). A Trap is triggered in debug mode when the descriptor or channel context is invalid. [drain](./simt_drain.md) returns `-1` when a completion record error or polling timeout occurs. `ring_doorbell` has no return value. For the specific return value of each API, see the corresponding API document.

## Constraints

**Protocol constraints**

- Currently, only the UB_CTP protocol is supported.

**General constraints**

- Before the call, the channel resources must have been initialized (channel establishment is complete and the channel list has been delivered). Otherwise, a Trap is triggered in debug mode.
- `asccomm_peer` and `asccomm_work_queue` must be constructed as a pair using the same channel list `channels` and the same `channel_idx`.
- User buffer sizes: the peer descriptor is 48 bytes, the work queue descriptor is 80 bytes, and the WQE staging buffer is not less than 128 bytes. All are allocated by the user in the UB.
- When `do_commit` is `true`, the cooperative thread group must contain 16 to 32 threads. For batch submission with `do_commit` set to `false`, tasks are published uniformly by [ring_doorbell](./simt_ring_doorbell.md).

For detailed constraints such as task occupancy and cooperative requirements of each API, see the corresponding API document, for example, [simt_write_nbi](./simt_write_nbi.md) and [simt_drain](./simt_drain.md).

## Examples

The call example of the asccomm_work_queue API is as follows, divided into the Host side and the Kernel side. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

On the host side, after the channel handle is obtained for each peer during link establishment (see [`HcclChannelAcquire`](https://gitcode.com/cann/hcomm/blob/master/docs/en/api_ref/comm_opdev/control_plane_api/comms_domain_resource_mgmt/HcclChannelAcquire.md)), the handles are assembled into `channels` by peer and copied into Global Memory, and the base address is delivered through the kernel input parameter.

```cpp
// Host side: assemble the channel handles of each peer obtained from link establishment into channel_list. The table entry index is the channel_idx used on the kernel side.
// channels[i] is the channel handle obtained from link establishment for the i-th peer.
std::vector<uint64_t> channel_list_host(channels.size(), 0U);
for (size_t idx = 0U; idx < channels.size(); ++idx) {
    channel_list_host[idx] = static_cast<uint64_t>(channels[idx]);
}
// Copy channel_list into Global Memory, and deliver the base address through the kernel input parameter.
void* dev_channel_list = nullptr;
aclrtMalloc(&dev_channel_list, channels.size() * sizeof(uint64_t), ACL_MEM_MALLOC_HUGE_ONLY);
aclrtMemcpy(dev_channel_list, channels.size() * sizeof(uint64_t),
    channel_list_host.data(), channels.size() * sizeof(uint64_t), ACL_MEMCPY_HOST_TO_DEVICE);
```

On the Kernel side, obtain the channel_list base address and the peer channel_idx through the input parameter, parse the peer metadata, and submit the write task:

```cpp
// Number of CQE polling timeout cycles.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data length of a single write, in bytes.
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Warp-level cooperative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffers: peer descriptor 48 bytes, work queue descriptor 80 bytes, WQE staging buffer 128 bytes.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse peer metadata and bind the work queue. Both use the same channel list and the same channel_idx.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Write the local local_buffer data to the remote remote_buffer.
    queue.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);

    // Block until the write task is complete, and broadcast the result to all threads in the warp.
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
