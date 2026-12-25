# asccomm_channel_notify_record_on_thread

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T08:04:14.757Z pushedAt=2026-12-23T09:31:20.198Z nl=2 -->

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

Sends a synchronization signal to the remote Notify of a specified channel. It is mainly used in scenarios where both ends of a channel wait for synchronization.

## Prototype

```cpp
int32_t asccomm_channel_notify_record_on_thread(ThreadHandle thread, ChannelHandle channel, uint32_t remoteNotifyIdx)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| remoteNotifyIdx | Input | Remote Notify index. The value range is `[0, remoteNotifyNum)`, where `remoteNotifyNum` is the number of remote Notify entries in the channel resource. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The notification task has been generated: in batch mode, it is first cached and then submitted uniformly by `asccomm_batch_mode_end`; in non-batch mode, it is submitted immediately. |
| `ASCCOMM_E_PTR` | The thread or channel handle is 0, or the communication resource or memory protection pointer is null. |
| `ASCCOMM_E_PARA` | The thread/channel resource, communication context, Notify, or memory protection parameter is invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is not a currently supported communication protocol. |
| `ASCCOMM_E_TIMEOUT` | The communication task submission queue wait timed out, or the communication completion event polling timed out. |
| `ASCCOMM_E_REMOTE` | The communication completion event reports a remote communication error. |
| `ASCCOMM_E_INTERNAL` | An internal exception occurs in task generation, queues, or the local task cache. |

## Constraints

- `remoteNotifyIdx` must be less than the number of remote Notify entries in the channel, and the corresponding Notify resource type and memory protection parameters must be correct.
- The timing of notification task submission is consistent with the submission policy of the thread resource; in normal mode it can be submitted immediately, while in batch mode or when the cache is full it is submitted according to the current implementation.
- This API must be used together with [asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md).
- The same `ThreadHandle` does not support concurrent access from multiple threads.
- The same `ChannelHandle` does not support concurrent access from multiple threads.

## Examples

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane; remoteNotifyIdx is the remote Notify index.
uint32_t remoteNotifyIdx = 0;
int32_t ret = asccomm_channel_notify_record_on_thread(thread, channel, remoteNotifyIdx);
```
