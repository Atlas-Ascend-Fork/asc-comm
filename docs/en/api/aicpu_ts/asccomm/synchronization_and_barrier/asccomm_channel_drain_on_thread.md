# asccomm_channel_drain_on_thread

<!-- md-trans-meta sourceCommit=5ed547c8af0b4fe59c907ddcd1d49348087706f5 translatedAt=2026-11-04T10:19:35.871Z pushedAt=2026-11-09T06:47:54.997Z nl=2 -->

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

Waits for the submitted communication operations on the specified channel to complete. In the current implementation, under UB protocols this API appends a Notify wait task to the local task queue, and under the PCIE protocol this API returns success directly without waiting for completion. For how to confirm that communication tasks are complete, see [Confirming Communication Task Completion](#confirming-communication-task-completion).

This API is used to wait for the tasks submitted before the call to complete, and does not add order preservation constraints for tasks submitted after the call. If you need to guarantee the read/write operation order on the channel before and after the fence, call [asccomm_channel_fence_on_thread](asccomm_channel_fence_on_thread.md).

## Function Prototype

```cpp
int32_t asccomm_channel_drain_on_thread(ThreadHandle thread, ChannelHandle channel)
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
| `ASCCOMM_SUCCESS` (0) | The request is processed successfully and does not mean that the communication tasks have completed. Under UB protocols, a Notify wait task has been appended to the local task queue (cached first in batch submission mode and submitted early when the cache is full or after `asccomm_batch_mode_end` is called); when the internal drain resources are missing, the wait is skipped and success is returned. Under the PCIE protocol, success is returned directly without waiting for completion. |
| `ASCCOMM_E_PTR` | The thread or channel handle is 0, or the thread resource or local task cache pointer is null. |
| `ASCCOMM_E_PARA` | The thread/channel resource, communication task submission queue, or UB drain resource parameter is invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is neither `COMM_PROTOCOL_PCIE` nor a currently supported UB protocol. |
| `ASCCOMM_E_TIMEOUT` | A timeout occurs while waiting for space in the communication task submission queue when task submission is triggered. |
| `ASCCOMM_E_AGAIN` | Under UB protocols, the channel submission queue is full; retry the operation. |
| `ASCCOMM_E_UNAVAIL` | Under UB protocols, the channel context is unavailable or has become invalid. |
| `ASCCOMM_E_INTERNAL` | Internal execution fails, such as task generation, driver query or configuration, or local task cache operations. |

## Usage Constraints

- The current implementation supports `COMM_PROTOCOL_PCIE` and [UB protocols](../../../../guide/programming_model/communication_pattern_selection.md#communication-protocol-classification-and-selection) (`COMM_PROTOCOL_UB_CTP`, `COMM_PROTOCOL_UBC_TP`, `COMM_PROTOCOL_UB_MEM`, `COMM_PROTOCOL_UBOE`, `COMM_PROTOCOL_UB_RTP`); other protocols return `ASCCOMM_E_NOT_SUPPORT`. For protocol values, see [CommProtocol](../../../aicore/hcomm/CommProtocol.md).
- Under UB protocols, this API submits a read task on the internal drain resources of the channel (local Notify index 0 and remote buffer index 0, whose types are internal resource types defined by the current implementation and whose protection type is URMA (Unified Remote Memory Access)), appends a Notify wait task (timeout 1836 seconds) to the local task queue, and then returns without waiting for communication to complete. When the internal drain resources are missing, the wait is skipped and success is returned. When the submission queue has insufficient space, the call may block (default timeout 1856 seconds, configurable by [asccomm_thread_res_acquire_timeout](../other_operations/asccomm_thread_res_acquire_timeout.md)) and return `ASCCOMM_E_TIMEOUT`. In batch submission mode, the appended wait task is cached first and is submitted early when the cache is full, or submitted after [asccomm_batch_mode_end](../other_operations/asccomm_batch_mode_end.md) is called.
- Under UB protocols, when this API actually submits the internal read task, it consumes and clears the fence flag set on the channel by [asccomm_channel_fence_on_thread](asccomm_channel_fence_on_thread.md). The flag is not consumed when the API returns early because the internal drain resources are missing or a parameter is invalid.
- Under the PCIE protocol, this API does not wait for completion. Returning `ASCCOMM_SUCCESS` only means the submission path is not blocked, and callers must not treat it as data transfer completion.

### Confirming Communication Task Completion

Returning `ASCCOMM_SUCCESS` from this API or a data transfer API does not mean that the communication task has completed. On AICPU_TS, tasks submitted on the same `ThreadHandle` execute in submission order, and the queue a task runs in depends on the protocol (see the table below). When the hardware head (SQ_HEAD) of the local task queue (RTSQ, Remote Transport Sequence Queue) catches up with the published tail (SQ_TAIL), all tasks in the local task queue have finished executing.

The way tasks execute and completion is confirmed under each protocol is as follows.

| Protocol | How to confirm completion |
| --- | --- |
| `COMM_PROTOCOL_PCIE` | Copy, reduce, and write-value tasks submitted by the data APIs execute in the local task queue, and this API appends no wait task. Waiting for the head of the local task queue to catch up with the tail confirms that the data transfer has completed. Alternatively, call [asccomm_channel_notify_record_on_thread](asccomm_channel_notify_record_on_thread.md) to notify the peer, and both ends wait for their own local task queues after [asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md) returns; whether the synchronization signal has arrived can be confirmed only if the wait task ends without timing out (`timeOut` set to 0 makes the wait task end only after the signal arrives; otherwise add confirmation at the application layer). |
| UB protocols (`COMM_PROTOCOL_UB_CTP`, `COMM_PROTOCOL_UBC_TP`, `COMM_PROTOCOL_UB_MEM`, `COMM_PROTOCOL_UBOE`, `COMM_PROTOCOL_UB_RTP`) | Data transfer tasks execute in the UB work queue; the local task queue carries only doorbell tasks and Notify wait tasks. This API submits an internal read task with completion notification and appends a Notify wait task before returning. After calling this API (after calling [asccomm_batch_mode_end](../other_operations/asccomm_batch_mode_end.md) first in batch submission mode), waiting for the head of the local task queue to catch up with the tail only means that the wait task has ended. The wait task appended by this API has a timeout of 1836 seconds and does not report timeout through the return value; the wait task also ends on timeout, so the head catching up with the tail does not prove that the synchronization signal has arrived. In addition, this API uses the Notify reserved internally by the channel (index 0), so its signal cannot be waited on by [asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md); for strict confirmation, add confirmation at the application layer. When the internal drain resources are missing, this API skips the wait; in that case the Notify wait task is usually unavailable as well, so ensure that the channel has local Notify and remote buffer resources. |

There is no publicly stable API for waiting for the completion of thread tasks. In the current implementation, you can refer to the following ways; both are internal implementation details rather than stable external contracts, so confirm that they match the current version before use.

- Call the experimental API `HcommThreadJoin(thread, timeout)` of hcomm (declared in `"hcomm/hcomm_primitives_expt.h"`, exported by device-side runtime libraries). `timeout` is in seconds. It returns 0 when the head has caught up with the tail, and 9 on timeout; it may also return 2, 4, or 5 (pointer, internal execution, or protocol-unsupported errors). In the current implementation, a `timeout` of 0 may return a timeout before comparing the head with the tail, so pass a value greater than 0.
- Query the local task queue through driver interfaces: obtain the local task queue ID from the internal fields of the thread entity corresponding to `thread` (see `WaitForLocalRtsq` in [aicpu_timing.h](../../../../../../examples/aicpu_ts/aicpu_ts_direct/utils/aicpu_timing.h)), query the hardware tail first, and then query the hardware head in a loop until the two are equal.

In batch submission mode, call [asccomm_batch_mode_end](../other_operations/asccomm_batch_mode_end.md) first to submit cached tasks, and then wait for the local task queue. For cross-rank data visibility, remote synchronization is also required: after [asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md) returns on the peer side of a write, the peer must also wait for its local task queue; as above, the synchronization signal can be confirmed to have arrived only when the wait task ends without timing out (for example, `timeOut` set to 0); otherwise add confirmation at the application layer.

## Call Example

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane.
int32_t ret = asccomm_channel_drain_on_thread(thread, channel);
```
