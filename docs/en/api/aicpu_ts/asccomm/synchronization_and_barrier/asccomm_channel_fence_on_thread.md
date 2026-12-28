# asccomm_channel_fence_on_thread

<!-- md-trans-meta sourceCommit=e0aec142dc7ea9a47f1450a1f4a83ddab29157bc translatedAt=2026-11-04T10:19:44.599Z pushedAt=2026-11-09T06:47:54.997Z nl=2 -->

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

Sets a fence flag on the specified channel to ensure that channel read/write operations before the fence complete before channel read/write operations after the fence. For behavior under each protocol, see [Usage Constraints](#usage-constraints).

## Function Prototype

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
| `ASCCOMM_SUCCESS` (0) | The fence flag is set successfully. Under the PCIE protocol, no fence flag is set and success is returned directly. |
| `ASCCOMM_E_PTR` | The thread or channel handle is 0, or the thread resource pointer is null. |
| `ASCCOMM_E_PARA` | The thread/channel resource is invalid, or the communication context parameter is invalid for protocols other than PCIE. |

## Usage Constraints

- This API only sets the fence flag of the channel. The flag is consumed and cleared by the next related transfer task or by [asccomm_channel_drain_on_thread](asccomm_channel_drain_on_thread.md) when it actually submits the internal read task under UB protocols. Under UB protocols, a task carrying this flag is submitted with strong ordering (Strong Order) and ordered completion (Ordered) semantics (see [Transaction Order of URMA](../../../../guide/programming_model/execution_model.md#transaction-order-of-urma)); under UB protocols, the flag is not cleared when `asccomm_channel_drain_on_thread` returns early because the internal drain resources are missing or a parameter is invalid.
- For protocols other than PCIE, the channel resource must already have an available communication context. If the context is missing, `ASCCOMM_E_PARA` is returned.
- When called on the AI CPU side with the AICPU_TS communication engine, the supported protocols are [UB protocols](../../../../guide/programming_model/communication_pattern_selection.md#communication-protocol-classification-and-selection) (`COMM_PROTOCOL_UB_CTP`, `COMM_PROTOCOL_UBC_TP`, `COMM_PROTOCOL_UB_MEM`, `COMM_PROTOCOL_UBOE`, `COMM_PROTOCOL_UB_RTP`) and `COMM_PROTOCOL_PCIE`. For protocol values, see [CommProtocol](../../../aicore/hcomm/CommProtocol.md).
- Under the PCIE protocol, this API does not set the fence flag and returns `ASCCOMM_SUCCESS` directly without providing barrier semantics.

## Call Example

```cpp
// thread is a valid ThreadHandle resource handle passed in from the control plane; channel is a valid ChannelHandle resource handle passed in from the control plane.
int32_t ret = asccomm_channel_fence_on_thread(thread, channel);
```
