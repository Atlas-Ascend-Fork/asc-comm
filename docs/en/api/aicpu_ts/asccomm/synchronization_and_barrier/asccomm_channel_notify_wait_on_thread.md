# asccomm_channel_notify_wait_on_thread

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T08:05:53.654Z pushedAt=2026-12-23T09:31:20.200Z nl=2 -->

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

Generates a local Notify waiting task to wait for the synchronization signal on the specified channel.

## Prototype

```cpp
int32_t asccomm_channel_notify_wait_on_thread(ThreadHandle thread, ChannelHandle channel, uint32_t localNotifyIdx, uint32_t timeOut)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| localNotifyIdx | Input | Local Notify index. The value range is `[0, notifyNum)`, where `notifyNum` is the number of local Notify entries in the Channel resource. |
| timeOut | Input | Waiting timeout, in seconds. **0** means waiting indefinitely, and a value greater than 0 means the specified timeout. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The Notify waiting task has been created; this does not mean the synchronization signal has arrived. |
| `ASCCOMM_E_PTR` | The thread or channel handle is 0, or the thread resource or local task cache pointer is null. |
| `ASCCOMM_E_PARA` | The thread/channel resource, local Notify index, or Notify resource parameter is invalid. |
| `ASCCOMM_E_TIMEOUT` | When triggering task submission, waiting for space in the communication task submission queue timed out; this does not mean the Notify waiting task timed out. |
| `ASCCOMM_E_INTERNAL` | Internal execution failed, such as task creation, driver query or configuration, or local task cache operations. |

## Constraints

- `localNotifyIdx` must be less than `notifyNum`, where `notifyNum` is the number of local Notify entries in the Channel resource.
- This API must be used together with [asccomm_channel_notify_record_on_thread](asccomm_channel_notify_record_on_thread.md).
- The submission timing of the Notify waiting task is consistent with the submission policy of the thread resource. In normal mode, it can be submitted immediately; in batch mode or when the cache is full, it is submitted according to the current implementation.
- `timeOut` applies only to the Notify waiting task itself. This API returns immediately after submitting the waiting task, and a Notify waiting timeout is not reported through the return value.
- The same `ThreadHandle` does not support concurrent access from multiple threads.
- The same `ChannelHandle` does not support concurrent access from multiple threads.

## Examples

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane; localNotifyIdx is the local Notify index.
uint32_t localNotifyIdx = 0;
uint32_t timeout = 1800;  // Unit: seconds
int32_t ret = asccomm_channel_notify_wait_on_thread(thread, channel, localNotifyIdx, timeout);
```
