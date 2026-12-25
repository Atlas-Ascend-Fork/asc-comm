# asccomm_write_reduce_with_notify_on_thread

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T08:04:16.925Z pushedAt=2026-12-23T09:31:20.199Z nl=2 -->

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

Initiates a reduction write with notification on the specified channel: writes `count` elements of type `dataType` from the local `src` to the remote `dst`, computes the result with the corresponding elements in `dst` according to `reduceOp`, writes the result back to `dst`, and sends a notification to the remote end. The caller of the API is the node where `src` resides.

## Prototype

```cpp
int32_t asccomm_write_reduce_with_notify_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t count, asccomm_data_type dataType, asccomm_reduce_op reduceOp, uint32_t remoteNotifyIdx)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| dst | Output | Remote communication memory address, used to store the reduction result. |
| src | Input | Local communication memory address that provides the data to be written. |
| count | Input | Number of elements. |
| dataType | Input | Data type. The type is `asccomm_data_type`, defined in `"aicpu_ts/asccomm/asccomm_res_defs.h"`.<br>Currently only the Ascend 950PR&950DT products support this API. For the behavior of each value, see [dataType Description](#datatype-description). |
| reduceOp | Input | Reduce operation type. The type is `asccomm_reduce_op`, defined in `"aicpu_ts/asccomm/asccomm_res_defs.h"`.<br>For the support matrix, see [reduceOp Description](#reduceop-description). |
| remoteNotifyIdx | Input | Remote Notify index. The value range is `[0, notifyNum)`, where `notifyNum` is the number of remote Notify entries in the Channel resource. |

### dataType Description

Only the Ascend 950PR&950DT products support this API. In the current implementation, the behavior of each `asccomm_data_type` value is as follows.

| dataType | Support Status |
| --- | --- |
| `ASCCOMM_DATA_TYPE_INT8`, `ASCCOMM_DATA_TYPE_INT16`, `ASCCOMM_DATA_TYPE_INT32`, `ASCCOMM_DATA_TYPE_UINT8`, `ASCCOMM_DATA_TYPE_UINT16`, `ASCCOMM_DATA_TYPE_UINT32`, `ASCCOMM_DATA_TYPE_FP16`, `ASCCOMM_DATA_TYPE_FP32`, and `ASCCOMM_DATA_TYPE_BFP16` | Reduction write with notification is supported. |
| `ASCCOMM_DATA_TYPE_INT64`, `ASCCOMM_DATA_TYPE_UINT64`, `ASCCOMM_DATA_TYPE_FP64`, and `ASCCOMM_DATA_TYPE_INT128` | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. |
| `ASCCOMM_DATA_TYPE_HIF8`, `ASCCOMM_DATA_TYPE_FP8E4M3`, `ASCCOMM_DATA_TYPE_FP8E5M2`, `ASCCOMM_DATA_TYPE_FP8E8M0`, and `ASCCOMM_DATA_TYPE_RESERVED` | Not accepted by the current implementation. Returns `ASCCOMM_E_PARA`. |

### reduceOp Description

`asccomm_reduce_op` contains `ASCCOMM_REDUCE_SUM`, `ASCCOMM_REDUCE_PROD`, `ASCCOMM_REDUCE_MAX`, `ASCCOMM_REDUCE_MIN`, and `ASCCOMM_REDUCE_RESERVED`. The current implementation supports each as follows.

| reduceOp | Support Status |
| --- | --- |
| `ASCCOMM_REDUCE_SUM` | Reduction write with notification is supported. |
| `ASCCOMM_REDUCE_PROD` | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. |
| `ASCCOMM_REDUCE_MAX` | Reduction write with notification is supported. |
| `ASCCOMM_REDUCE_MIN` | Reduction write with notification is supported. |
| `ASCCOMM_REDUCE_RESERVED` | Invalid reserved value. Returns `ASCCOMM_E_PARA`. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The reduction write with notify request is processed successfully and the task is generated. In batch commit mode, it is cached first and committed uniformly by `asccomm_batch_mode_end`; in non-batch mode, it is committed immediately. |
| `ASCCOMM_E_PTR` | `dst` or `src` is null, the thread or channel handle is 0, or the required resource address is null. |
| `ASCCOMM_E_PARA` | `dataType` or `reduceOp` is invalid, `count * sizeof(dataType)` overflows, or the thread/channel resources, memory protection parameters, or remote Notify parameters are invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is not a currently supported communication protocol, or the specified data type or reduce operation is not supported. |
| `ASCCOMM_E_TIMEOUT` | The communication task submission queue wait times out. |
| `ASCCOMM_E_REMOTE` | The communication completion event reports a remote communication error. |
| `ASCCOMM_E_INTERNAL` | An exception occurs in reduce task encoding, task submission, or other internal operations. |

## Constraints

- `src` and `dst` should use addresses in the registered communication memory on the local and remote ends of the channel, respectively.
- `remoteNotifyIdx` must be less than the number of remote Notify entries on the channel, and the corresponding remote Notify resource type must be correct.
- `ASCCOMM_E_PARA` is returned when `count * sizeof(dataType)` overflows.
- This API must be used together with [asccomm_channel_notify_wait_on_thread](../synchronization_and_barrier/asccomm_channel_notify_wait_on_thread.md).
- The same `ThreadHandle` does not support concurrent access from multiple threads.
- The same `ChannelHandle` does not support concurrent access from multiple threads.

## Examples

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane.
// src is the local communication memory address; dst is the remote communication memory address; remoteNotifyIdx is the remote notify index.
uint64_t count = 256;
uint32_t remoteNotifyIdx = 0;
int32_t ret = asccomm_write_reduce_with_notify_on_thread(
    thread, channel, dst, src, count, ASCCOMM_DATA_TYPE_FP32, ASCCOMM_REDUCE_SUM, remoteNotifyIdx);
```
