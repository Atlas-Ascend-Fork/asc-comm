# asccomm_channel_fence_on_thread

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T08:03:38.489Z pushedAt=2026-12-23T09:31:20.198Z nl=2 -->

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

Header file path: `"aicpu_ts/asccomm/asccomm_primitives.h"`.

Sets a fence flag on the specified channel to ensure that channel read/write operations before the fence complete before channel read/write operations after the fence.

## Prototype

```cpp
int32_t asccomm_channel_fence_on_thread(ThreadHandle thread, ChannelHandle channel)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The fence flag is set successfully. |
| `ASCCOMM_E_PTR` | The thread or channel handle is 0, or the thread resource pointer is null. |
| `ASCCOMM_E_PARA` | The thread/channel resource or communication context parameter is invalid. |

## Constraints

- This API only sets the fence flag of the channel. The flag is consumed by the next related transfer task and is automatically cleared after consumption.
- The channel resource must already have an available communication context. If the context is missing, `ASCCOMM_E_PARA` is returned.
- When the API is called on the AI CPU side, the communication engine is AICPU_TS, and the communication protocols UB_CTP, UBoE, and UB_RTP are supported.
- The same `ThreadHandle` does not support concurrent access from multiple threads.
- The same `ChannelHandle` does not support concurrent access from multiple threads.

## Examples

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane.
int32_t ret = asccomm_channel_fence_on_thread(thread, channel);
```
