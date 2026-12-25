# flush

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:10:00.250Z pushedAt=2026-12-23T09:31:20.144Z nl=2 -->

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

Waits for the communication tasks on all peer channels in the specified communication team to complete.

`flush` traverses all ranks in the team except the current rank, resolves the corresponding communication channel based on the `context_index` of the `ain` instance, and calls the underlying asccomm completion-wait API on each channel.

## Prototype

```cpp
__aicore__ inline void flush(HcommTeamHandle team);
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `team` | Input | Handle of the communication team. |

## Return Value

None.

## Constraints

- The host side shall create the team before the call.
- `team` must be a valid device-side handle.
- `flush` waits for the submitted tasks on all peer channels in the team to complete. If you only need to wait for a single peer channel, obtain the channel handle through [flush_async](./flush_async.md) and then call [wait](./wait.md).
- Currently, only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the flush API. For the complete sample, see [01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README_en.md).

```cpp
// Size of data transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UBuf (Unified Buffer) workspace size: it must be no less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_flush_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win, GM_ADDR signal_window,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace. alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // rank_id of the peer.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Submit a one-sided write task.
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    // Atomically increment the remote signal by 1.
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);
    // Block and wait for the communication tasks on all peer channels in the team to complete.
    ain.flush(team);
}
```
