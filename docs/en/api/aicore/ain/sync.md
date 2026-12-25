# sync

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:16:20.808Z pushedAt=2026-12-23T09:31:20.150Z nl=2 -->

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

Header file path: `"ain/ain.h"`.

Performs barrier synchronization within the team bound to `ain_barrier_session`.

`sync` first sends barrier signals to other ranks in the team, and then waits for other ranks to write the barrier signal of the local rank. The overload without timeout waits until synchronization completes. The overload with timeout returns failure when the number of polling attempts exceeds `timeout_cycles`.

## Prototype

```cpp
template <typename descriptor_ubuf = ain_descriptor_ubuf>
__aicore__ inline void sync(
    ain_memory_order order,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

```cpp
template <typename descriptor_ubuf = ain_descriptor_ubuf>
__aicore__ inline int32_t sync(
    ain_memory_order order,
    uint64_t timeout_cycles,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `descriptor_ubuf` | UBuf (Unified Buffer) temporary workspace descriptor type, defaulting to `ain_descriptor_ubuf`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `order` | Input | Memory order for barrier signal wait. Currently, `AIN_MEMORY_ORDER_RELAX` is supported. |
| `timeout_cycles` | Input | Maximum number of polling attempts. It is used only by the timeout overload. |
| `ubuf` | Input | Temporary workspace description of the UBuf (Unified Buffer) used by the underlying asccomm. |

The `ubuf` type `ain_descriptor_ubuf` contains three fields: `addr` (`__ubuf__ uint8_t*`, the start address of the UBuf workspace), `bytes` (`uint32_t`, the workspace size in bytes), and `event_id` (`uint32_t`, an event ID reserved for synchronization with the underlying communication engine; currently fixed to `0`).

## Return Value

No value is returned for no-timeout overload.

The following table describes the values returned for timeout overload:

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Synchronization succeeded. |
| `-1` | Waiting exceeded `timeout_cycles`; synchronization failed. |

## Constraints

- Before calling, construct a valid [ain_barrier_session](./ain_barrier_session.md).
- The host side shall create the team and prepare the synchronization memory used by barrier before the call.
- `ubuf.addr` and `ubuf.bytes` must provide a UBuf temporary workspace for underlying asccomm initialization. `descriptor_ubuf` currently must provide a UBuf temporary workspace no smaller than 512 B with a start address aligned to 32 bytes.
- Currently, only `AIN_MEMORY_ORDER_RELAX` is supported. This memory order only guarantees signal atomic read/write and threshold checking, and does not guarantee the memory order for ordinary data accesses before and after signal operations.
- The no-timeout overload keeps polling until all other ranks arrive at the barrier. The caller must ensure that ranks in the team call it symmetrically to avoid permanent kernel waiting.
- For the overload with timeout, `timeout_cycles` indicates the polling count. Returning `-1` only indicates that the local rank timed out while waiting, and does not roll back signals that have already been sent.
- Currently only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the sync API. For the complete sample, see [01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README_en.md).

```cpp
// Size of data transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UBuf (Unified Buffer) workspace size: no smaller than 512 B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_sync_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace. alignas(32) ensures the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Barrier resource index.
    uint32_t index = 0U;
    // Create the ain object.
    asc::ain ain(index);
    asc::ain_barrier_session barrier_session(&ain, team, index);
    // Barrier synchronization with timeout.
    int32_t ret = barrier_session.sync(asc::AIN_MEMORY_ORDER_RELAX, 10000U, ubuf);
    if (ret != 0) {
        return;
    }
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // One-sided write: write data from the local src_win to the peer dst_win.
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    // Barrier synchronization without timeout.
    barrier_session.sync(asc::AIN_MEMORY_ORDER_RELAX, ubuf);
}
```
