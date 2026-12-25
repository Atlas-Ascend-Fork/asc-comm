# asccomm_peer

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:41:37.090Z pushedAt=2026-12-23T09:31:20.176Z nl=2 -->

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

`asc::simt::asccomm_peer` encapsulates the remote metadata required for communication with a remote peer. It is the SIMT execution space counterpart of the SIMD path `asc::asccomm_peer`. At construction, it parses the peer tpId, the remote EID (Entity ID), and the token metadata of the remote registered memory from the channel entity at index `channel_idx` in the channel list `channels`, packs them, and writes them into the user-allocated 48-byte UB (Unified Buffer) peer descriptor `asccomm_peer_entity`, which is referenced by the write API of [asccomm_work_queue](./simt_asccomm_work_queue.md) through the `peer` parameter. Compared with the SIMD path, this path additionally fills the remote registered memory base address and size members in the descriptor at construction.

`asccomm_peer` and `asccomm_work_queue` must be constructed based on the same channel list and the same `channel_idx`, and must be used in pairs.

## Prototype

```cpp
template <>
struct asccomm_peer<asc::COMM_PROTOCOL_UB_CTP> {
    __ubuf__ peer_entity* entity = nullptr;
    bool valid = false;

    __simt_callee__ __forceinline__ asccomm_peer(__ubuf__ peer_entity* entity, GM_ADDR channels, uint32_t channel_idx);
};
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `entity` | Output | Address of the peer descriptor `asccomm_peer_entity` in UB, with a size of 48 bytes. Each member is filled by the constructor, and the user does not need to initialize the field contents. |
| `channels` | Input | Base address of the device-side channel list (channel_list) delivered by the host. The table entries are an array of uint64 channel handles, which must be used after channel establishment is complete. |
| `channel_idx` | Input | Index of the channel in the channel list, which must be consistent with the index used when constructing [asccomm_work_queue](./simt_asccomm_work_queue.md). |

## Return Value

The constructor has no return value.

## Constraints

- Currently, only the UB_CTP protocol is supported.
- The API must be called after channel initialization (channel establishment complete and channel list delivery complete). If `entity` or `channels` is null, or if a channel list entry is invalid, a Trap is triggered in debug mode.
- The user must allocate 48 bytes of UB memory as the peer descriptor, and each member is filled by the constructor.

## Examples

The call example of the **asccomm_peer** API is as follows. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README_en.md).

On the kernel side, peer metadata is parsed from the channel list channel_list delivered by the host at index channel_idx. The constructed peer is referenced by the write API of [asccomm_work_queue](./simt_asccomm_work_queue.md) when submitting a write task:

```cpp
// Number of CQE polling timeout cycles.
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// Data length of a single write, in bytes.
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_peer_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Warp-level cooperative thread group.
    const asc::simt::asccomm_coop_warp warp{};
    // User-allocated UB buffer: 48-byte peer descriptor, 80-byte work queue descriptor, and 128-byte WQE temporary buffer.
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // Parse peer metadata from the channel at index channel_idx in the channel list channel_list, and pack it into peer_buf.
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    // At construction, the same channel list and the same channel_idx as asccomm_peer must be used.
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // Reference peer through the write API to submit a write task, and finally block until the write task completes.
    queue.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
