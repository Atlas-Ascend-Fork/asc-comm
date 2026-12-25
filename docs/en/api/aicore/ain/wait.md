# wait

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:16:47.582Z pushedAt=2026-12-23T09:31:20.151Z nl=2 -->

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

Waits for the completion of communication tasks on a specified communication channel.

Typically, call [flush_async](./flush_async.md) first to obtain the communication channel handle of the specified peer, and then call `wait` to wait for the completion of the submitted tasks on this channel.

## Prototype

```cpp
__aicore__ inline void wait(ChannelHandle& channel_handle);
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel_handle` | Input | Communication channel handle, typically returned by `flush_async`. |

## Return Value

None.

## Constraints

- `channel_handle` must be a valid communication channel handle.
- `wait` performs a blocking wait on this channel for the completion of the submitted tasks through the underlying asccomm wait API.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following shows an example of calling the wait API.

```cpp
// Size of data transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UBuf (Unified Buffer) workspace size: must be no less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_wait_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace; alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Rank ID of the peer.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Submit the one-sided write task.
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    ChannelHandle channel_handle{0U};
    // Obtain the communication channel handle of the specified peer through flush_async.
    ain.flush_async(team, peer, &channel_handle);
    // Block and wait for the completion of the communication tasks on this channel.
    ain.wait(channel_handle);
}
```
