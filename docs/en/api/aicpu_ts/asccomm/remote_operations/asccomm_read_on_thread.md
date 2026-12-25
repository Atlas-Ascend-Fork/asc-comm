# asccomm_read_on_thread

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:57:37.696Z pushedAt=2026-12-23T09:31:20.192Z nl=2 -->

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

## Prototype

```cpp
int32_t asccomm_read_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t len)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| thread | Input | Communication thread handle. After the control plane creates the thread resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ThreadHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| channel | Input | Communication channel handle. After the control plane creates the channel resource, this handle is passed in as an AI CPU kernel parameter; it must not be 0 when called. The type is `ChannelHandle`, which can be used after including `"aicpu_ts/asccomm/asccomm_primitives.h"`. |
| dst | Output | Local destination address for receiving the read data. |
| src | Input | Remote source address, providing the data to be read. |
| len | Input | Data length (in bytes). |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | The read request is processed successfully and the read task is generated: in batch submission mode, it is first cached and then submitted uniformly by `asccomm_batch_mode_end`; in non-batch mode, it is submitted immediately. |
| `ASCCOMM_E_PTR` | `dst` or `src` is null, the thread or channel handle is 0, or the required resource address is null. |
| `ASCCOMM_E_PARA` | The thread or channel resource, communication context, or memory protection parameter is invalid. |
| `ASCCOMM_E_NOT_SUPPORT` | The channel protocol is not a currently supported communication protocol. |
| `ASCCOMM_E_TIMEOUT` | The communication task submission queue timed out. |
| `ASCCOMM_E_REMOTE` | The communication completion event reports a remote communication error. |
| `ASCCOMM_E_INTERNAL` | Internal exception in tasks, queues, or other components. |

## Constraints

- This API supports only the communication protocols UB_CTP, UBoE, and UB_RTP.
- `dst` and `src` should use the local and remote communication memory addresses corresponding to this channel.
- The `src` address range must fall within the communication memory range registered on the remote side.
- The same `ThreadHandle` does not support concurrent access from multiple threads.
- The same `ChannelHandle` does not support concurrent access from multiple threads.

## Examples

```cpp
// thread is a valid ThreadHandle resource handle passed in by the control plane; channel is a valid ChannelHandle resource handle passed in by the control plane.
// src is the remote communication memory address; dst is the local destination address.
uint64_t len = 1024;
int32_t ret = asccomm_read_on_thread(thread, channel, dst, src, len);
```
