# asccomm_write_with_notify_on_thread

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T08:02:06.659Z pushedAt=2026-12-23T09:31:20.196Z nl=2 -->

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

Initiates a one-sided write with notification on a specified channel: writes `len` bytes of data pointed to by the local `src` to the communication memory pointed to by the remote `dst`, and sends a notification to the remote end. The caller is the node where `src` resides.

## Prototype

```cpp
int32_t asccomm_write_with_notify_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t len, uint32_t remoteNotifyIdx)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| dst | Output | Remote communication memory address for receiving the written data. |
| src | Input | Local communication memory address that provides the data to be written. |
| len | Input | Data length (in bytes). |
| remoteNotifyIdx | Input | Remote Notify index. The value range is `[0, notifyNum)`, where `notifyNum` is the number of remote Notify entries in the Channel resource. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The write request with notification is processed successfully and the task is generated: in batch submission mode, it is cached first and submitted uniformly by `asccomm_batch_mode_end`; in non-batch mode, it is submitted immediately. |
| `ASCCOMM_E_PTR` | `dst` or `src` is null, the thread or channel handle is 0, or the required resource address is null. |
| `ASCCOMM_E_PARA` | The Thread or Channel resource, communication context, memory protection parameter, or remote Notify parameter is invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is not a currently supported communication protocol. |
| `ASCCOMM_E_TIMEOUT` | The communication task submission queue times out. |
| `ASCCOMM_E_REMOTE` | The communication completion event reports a remote communication error. |
| `ASCCOMM_E_INTERNAL` | Internal exception in tasks, queues, or other components. |

## Constraints

- `src` and `dst` should use addresses in the registered communication memory on the local and remote ends of the channel, respectively.
- `remoteNotifyIdx` must be less than the number of remote Notify entries on the channel, and the corresponding remote Notify resource type must be correct.
- This API must be used together with [asccomm_channel_notify_wait_on_thread](../synchronization_and_barrier/asccomm_channel_notify_wait_on_thread.md).
- The same `ThreadHandle` does not support concurrent access from multiple threads.
- The same `ChannelHandle` does not support concurrent access from multiple threads.

## Examples

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane.
// src is the local communication memory address; dst is the remote communication memory address; remoteNotifyIdx is the remote notify index.
uint64_t len = 1024;
uint32_t remoteNotifyIdx = 0;
int32_t ret = asccomm_write_with_notify_on_thread(
    thread, channel, dst, src, len, remoteNotifyIdx);
```
