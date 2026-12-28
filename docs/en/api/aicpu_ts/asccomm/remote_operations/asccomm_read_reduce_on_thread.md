# asccomm_read_reduce_on_thread

<!-- md-trans-meta sourceCommit=5ed547c8af0b4fe59c907ddcd1d49348087706f5 translatedAt=2026-11-04T10:14:00.138Z pushedAt=2026-11-09T06:47:54.993Z nl=2 -->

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

Initiates a reduction read on the specified channel: reads `count` elements of the `dataType` type from the remote `src`, computes them with the corresponding elements in the local `dst` according to `reduceOp`, and writes the result back to `dst`. The API caller is the node where `dst` resides.

## Function Prototype

```cpp
int32_t asccomm_read_reduce_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t count, asccomm_data_type dataType, asccomm_reduce_op reduceOp)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be **0** when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| dst | Output | Local destination address, used to store the reduction result. |
| src | Input | Remote source address, providing the data to be read. |
| count | Input | Number of elements. |
| dataType | Input | Data type. The type is `asccomm_data_type`, defined in `"aicpu_ts/asccomm/asccomm_res_defs.h"`.<br>Currently only the Ascend 950PR&950DT products support this API. For the behavior of each value, see [dataType Description](#datatype-description). |
| reduceOp | Input | Reduction operation type. The type is `asccomm_reduce_op`, defined in `"aicpu_ts/asccomm/asccomm_res_defs.h"`.<br>For the support matrix, see [reduceOp Description](#reduceop-description). |

### dataType Description

Only the Ascend 950PR&950DT products support this API. In the current implementation, the behavior of each `asccomm_data_type` value is as follows.

| dataType | [UB Protocol](../../../../guide/programming_model/communication_pattern_selection.md#communication-protocol-classification-and-selection) | PCIE Protocol |
| --- | --- | --- |
| `ASCCOMM_DATA_TYPE_INT8`, `ASCCOMM_DATA_TYPE_INT16`, `ASCCOMM_DATA_TYPE_INT32`, `ASCCOMM_DATA_TYPE_FP16`, `ASCCOMM_DATA_TYPE_FP32`, `ASCCOMM_DATA_TYPE_BFP16` | Supports reduction read. | Supports reduction read. |
| `ASCCOMM_DATA_TYPE_UINT8`, `ASCCOMM_DATA_TYPE_UINT16`, `ASCCOMM_DATA_TYPE_UINT32` | Supports reduction read. | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. |
| `ASCCOMM_DATA_TYPE_INT64`, `ASCCOMM_DATA_TYPE_UINT64`, `ASCCOMM_DATA_TYPE_FP64`, `ASCCOMM_DATA_TYPE_INT128` | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. |
| `ASCCOMM_DATA_TYPE_HIF8`, `ASCCOMM_DATA_TYPE_FP8E4M3`, `ASCCOMM_DATA_TYPE_FP8E5M2`, `ASCCOMM_DATA_TYPE_FP8E8M0`, `ASCCOMM_DATA_TYPE_RESERVED` | Not accepted by the current implementation. Returns `ASCCOMM_E_PARA`. | Not accepted by the current implementation. Returns `ASCCOMM_E_PARA`. |

### reduceOp Description

`asccomm_reduce_op` includes `ASCCOMM_REDUCE_SUM`, `ASCCOMM_REDUCE_PROD`, `ASCCOMM_REDUCE_MAX`, `ASCCOMM_REDUCE_MIN`, and `ASCCOMM_REDUCE_RESERVED`. The current support status of each channel protocol is as follows.

| reduceOp | UB Protocol | PCIE Protocol |
| --- | --- | --- |
| `ASCCOMM_REDUCE_SUM` | Supports reduction read. | Supports reduction read. |
| `ASCCOMM_REDUCE_PROD` | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. | Not supported. Returns `ASCCOMM_E_NOT_SUPPORT`. |
| `ASCCOMM_REDUCE_MAX` | Supports reduction read. | Supports reduction read. |
| `ASCCOMM_REDUCE_MIN` | Supports reduction read. | Supports reduction read. |
| `ASCCOMM_REDUCE_RESERVED` | Invalid reserved value. Returns `ASCCOMM_E_PARA`. | Invalid reserved value. Returns `ASCCOMM_E_PARA`. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The request is processed successfully. For UB protocols and the PCIE protocol, the reduction read task has been generated (cached first in batch submission mode and submitted together by `asccomm_batch_mode_end`, or submitted immediately in non-batch mode), which does not mean that the task has completed; see [Confirming Communication Task Completion](../synchronization_and_barrier/asccomm_channel_drain_on_thread.md#confirming-communication-task-completion) for how to confirm completion. |
| `ASCCOMM_E_PTR` | `dst` or `src` is null, the thread or channel handle is 0, or the resource address required by UB protocols is null. |
| `ASCCOMM_E_PARA` | `dataType` or `reduceOp` is invalid, `count * sizeof(dataType)` overflows, or the thread/channel resources or memory protection parameters are invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is neither a currently supported UB protocol nor `COMM_PROTOCOL_PCIE`, or the specified data type or reduction operation is not supported. |
| `ASCCOMM_E_TIMEOUT` | The communication task submission queue has insufficient space and the wait times out when submitting the UB task. |
| `ASCCOMM_E_AGAIN` | Under UB protocols, the channel submission queue is full; retry the operation. |
| `ASCCOMM_E_UNAVAIL` | Under UB protocols, the channel context is unavailable or has become invalid. |
| `ASCCOMM_E_INTERNAL` | An exception occurs during UB reduction task encoding, task submission, or other internal operations. |

## Usage Constraints

- This API supports UB protocols (`COMM_PROTOCOL_UB_CTP`, `COMM_PROTOCOL_UBC_TP`, `COMM_PROTOCOL_UB_MEM`, `COMM_PROTOCOL_UBOE`, `COMM_PROTOCOL_UB_RTP`) and `COMM_PROTOCOL_PCIE`. For protocol values, see [CommProtocol](../../../aicore/hcomm/CommProtocol.md). Under each protocol, the supported data types and reduction operations are described in [dataType Description](#datatype-description) and [reduceOp Description](#reduceop-description).
- Under the PCIE protocol, the `src` address range must fall within the IPC communication memory registered on the remote side; otherwise `ASCCOMM_E_PARA` is returned.
- `dst` and `src` should use the local and remote communication memory addresses corresponding to the channel. The `src` address range must fall within the communication memory range registered on the remote end.
- `ASCCOMM_E_PARA` is returned when `count * sizeof(dataType)` overflows.

## Call Example

```cpp
// thread is the valid ThreadHandle resource handle passed in from the control plane; channel is the valid ChannelHandle resource handle passed in from the control plane.
// src is the remote communication memory address; dst is the local destination address.
uint64_t count = 256;
int32_t ret = asccomm_read_reduce_on_thread(
    thread, channel, dst, src, count, ASCCOMM_DATA_TYPE_FP32, ASCCOMM_REDUCE_SUM);
```
