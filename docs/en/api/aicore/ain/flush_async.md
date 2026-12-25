# flush_async

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:09:50.134Z pushedAt=2026-12-23T09:31:20.143Z nl=2 -->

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

Obtains the communication channel handle corresponding to a specified peer rank ID for subsequent `wait` calls to wait for communication tasks on that channel to complete.

`flush_async` itself does not block waiting for communication task completion. It only resolves the channel handle based on `team`, `peer` and the `context_index` of the `ain` instance, and writes it to `out_channel_handle`.

## Prototype

```cpp
__aicore__ inline void flush_async(
    HcommTeamHandle team,
    uint32_t peer,
    ChannelHandle* out_channel_handle);
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `team` | Input | Handle of the communication team. |
| `peer` | Input | Remote rank ID within the team. |
| `out_channel_handle` | Output | Returns the resolved communication channel handle. |

## Return Value

None.

## Constraints

- The host side shall create the team before the call.
- `team` must be a valid device-side handle. `peer` must be a valid rank ID in the team.
- `out_channel_handle` must point to a valid writable address.
- `flush_async` does not wait for task completion. The caller needs to call [wait](./wait.md) to wait for tasks on the channel corresponding to `out_channel_handle` to complete.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the flush_async API.

```cpp
// Size of data transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UBuf (Unified Buffer) workspace size: must be no less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_flush_async_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace; alignas(32) ensures the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Submit the one-sided write task.
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    ChannelHandle channel_handle{0U};
    // Obtain the communication channel handle corresponding to the specified peer rank ID.
    ain.flush_async(team, peer, &channel_handle);
    // Wait for communication tasks on that channel to complete.
    ain.wait(channel_handle);
}
```
