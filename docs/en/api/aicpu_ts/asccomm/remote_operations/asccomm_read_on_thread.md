# asccomm_read_on_thread

<!-- md-trans-meta sourceCommit=5ed547c8af0b4fe59c907ddcd1d49348087706f5 translatedAt=2026-11-04T10:13:36.343Z pushedAt=2026-11-09T06:47:54.991Z nl=2 -->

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

Initiates a one-sided read on the specified channel to read `len` bytes of data pointed to by the remote `src` into the local memory pointed to by `dst`. The API caller is the node where `dst` resides.

## Function Prototype

```cpp
int32_t asccomm_read_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t len)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be **0** when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be **0** when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| dst | Output | Local destination address for receiving the read data. |
| src | Input | Remote source address that provides the data to be read. |
| len | Input | Data length (in bytes). |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The read request is processed successfully. For UB protocols and the PCIE protocol, the read task has been generated (cached first in batch submission mode and submitted together by `asccomm_batch_mode_end`, or submitted immediately in non-batch mode), which does not mean that the task has completed; see [Confirming Communication Task Completion](../synchronization_and_barrier/asccomm_channel_drain_on_thread.md#confirming-communication-task-completion) for how to confirm completion. |
| `ASCCOMM_E_PTR` | `dst` or `src` is null, the thread or channel handle is 0, or the required resource address is null. |
| `ASCCOMM_E_PARA` | The thread or channel resource, communication context, or memory protection parameter is invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is neither a currently supported UB protocol nor `COMM_PROTOCOL_PCIE`. |
| `ASCCOMM_E_TIMEOUT` | The communication task submission queue wait times out. |
| `ASCCOMM_E_AGAIN` | Under UB protocols, the channel submission queue is full; retry the operation. |
| `ASCCOMM_E_UNAVAIL` | Under UB protocols, the channel context is unavailable or has become invalid. |
| `ASCCOMM_E_INTERNAL` | Internal exception in tasks, queues, or other components. |

## Usage Constraints

- This API supports UB protocols (`COMM_PROTOCOL_UB_CTP`, `COMM_PROTOCOL_UBC_TP`, `COMM_PROTOCOL_UB_MEM`, `COMM_PROTOCOL_UBOE`, `COMM_PROTOCOL_UB_RTP`) and `COMM_PROTOCOL_PCIE`. For protocol values, see [CommProtocol](../../../aicore/hcomm/CommProtocol.md).
- Under the PCIE protocol, the `src` address range must fall within the IPC communication memory registered on the remote side; otherwise `ASCCOMM_E_PARA` is returned.
- `dst` and `src` should use the local and remote communication memory addresses corresponding to this channel.
- The `src` address range must fall within the communication memory range registered on the remote side.

## Call Example

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane.
// src is the remote communication memory address; dst is the local destination address.
uint64_t len = 1024;
int32_t ret = asccomm_read_on_thread(thread, channel, dst, src, len);
```
