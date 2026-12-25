# make_batch_handle

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:29:14.176Z pushedAt=2026-12-23T09:31:20.163Z nl=2 -->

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

Header file path: `"asccomm/asccomm.h"`.

Creates a batch handle and binds the UB workspace required for batch operations.

The caller is advised to use `auto` to receive the return value. In single-channel mode, use the returned handle directly to add and submit tasks. To submit tasks to multiple channels, create a batch handle for each channel. In multi-channel mode, use [get_handle_ref](./get_handle_ref.md) to select a logical channel before adding tasks. Multiple logical channels share the same batch handle, batch workspace, and underlying communication resources. Batch tasks are submitted through [batch_commit](./batch_commit.md) and awaited through [drain](./drain.md).

## Prototype

```cpp
template <typename T>
__aicore__ inline batch_handle<T> make_batch_handle(
    T channel,
    __ubuf__ uint8_t* buff,
    uint32_t buff_len,
    GM_ADDR remote_addr = nullptr,
    GM_ADDR local_addr = nullptr);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Channel handle type, supporting `ChannelHandle` and `multi_channel_handle`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Single-channel `ChannelHandle` (supported by both UB_CTP and RoCE protocols), or the `multi_channel_handle` created on the host side by [make_multi_channel_handle](./make_multi_channel_handle.md). |
| `buff` | Input | Start address of the UB workspace provided by the caller (`__ubuf__ uint8_t*`), used as the workspace for batch operations. |
| `buff_len` | Input | Available length of the workspace, in bytes. |
| `remote_addr` | Input | In single-channel mode, used to select the remote registered memory (MR). Under the RoCE protocol, a specific value must be passed: the address must be within the remote MR range pre-registered on the host side, and is used to select that MR. Under the UB_CTP protocol, passing `nullptr` selects the first remote registered memory. Ignored in multi-channel mode. The default value is `nullptr`. |
| `local_addr` | Input | In single-channel mode, used to select the local registered memory (MR). Under the RoCE protocol, a specific value must be passed: the address must be within the local MR range pre-registered on the host side, and is used to select that MR. Under the UB_CTP protocol, it is not used in the current version. The default value is `nullptr`. |

## Return Value

Returns the `batch_handle<T>` corresponding to `channel`. This API does not return a status code: when a parameter or channel state does not meet the constraints (for example, `channel` is invalid, `buff` is not 32-byte aligned, `buff_len` is less than 64 bytes, or `remote_addr` or `local_addr` is outside the registered memory range), an error is reported through a debug-time assertion (Trap). The caller must ensure that the parameters meet the constraints.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- `channel` must be valid, and the corresponding communication resources must have been initialized.
- In single-channel mode, when `remote_addr` is non-null, it must be located within a remote registered memory. Remote addresses accessed by subsequent batch operations must belong to that registered memory.
- Under the RoCE protocol, both `remote_addr` and `local_addr` must be passed specific values, and must be respectively within the remote and local MR (communication memory) ranges pre-registered on the host side. If they do not meet this requirement, a debug-time assertion is triggered. The local and remote addresses accessed by subsequent batch operations such as [write_nbi](./write_nbi.md), [read_nbi](./read_nbi.md), and [write_with_notify_nbi](./write_with_notify_nbi.md) must all fall within the corresponding MR ranges. Under the UB_CTP protocol, `local_addr` is a reserved parameter.
- In multi-channel mode, use `get_handle_ref` to select a logical channel and remote registered memory.
- The start address of `buff` must be 32-byte aligned.
- `buff_len` cannot be less than 64 bytes. The remaining space that is not divisible by 64 is unavailable.
- The number of task slots (WQEBB, 64 bytes) actually occupied by a batch cannot exceed the number of batch workspace slots derived from `buff_len`. If it does, a Trap is triggered in debug mode. At the same time, it cannot exceed the task submission capacity of the channel (that is, the channel SQ depth sqDepth, determined when the channel resource is created on the host side). When the remaining SQ space is insufficient (in-flight tasks have not completed), `batch_commit` first waits for the in-flight tasks to complete to free up space.
- The caller manages the lifetimes of batch_handle, channel resources, `multi_channel_handle`, and `buff`. Do not release or concurrently reuse these resources before batch_handle operations are complete.
- While using batch_handle, exclusively own its associated channel resources. Do not mix common `ChannelHandle` operations or use another batch_handle concurrently.
- Treat batch_handle as an opaque handle. Do not access or modify its members directly.
- Under the RoCE protocol, the batch handle type is `ubc_batch_handle`, and multi-channel selection is not supported. Multi-channel batch is supported only by the UB_CTP protocol. The RoCE protocol does not support multi-channel mode, and [get_handle_ref](./get_handle_ref.md) is a pass-through implementation.

## Examples

The following is an example of calling the make_batch_handle API. For complete samples, see [02_asccomm_urma_batch_write](../../../../../examples/aicore/asccomm/02_asccomm_urma_batch_write/README_en.md) and [05_asccomm_roce_batch_write_read](../../../../../examples/aicore/asccomm/05_asccomm_roce_batch_write_read/README_en.md) (RoCE protocol).

```cpp
// Prerequisites: The following symbols are provided by the calling environment.
// channel: single-channel handle (ChannelHandle); multi_channel: multi-channel handle created on the host side by make_multi_channel_handle.
// remote_addr / peer_remote_addr: address within the remote registered memory (GM_ADDR); channel_idx: logical channel index (uint32_t).
// Batch workspace size: divided by 64-byte task slots, with the start address 32-byte aligned.
constexpr uint32_t BATCH_BUF_SIZE = 128U;
alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

// Single-channel: create a batch handle and bind the batch workspace, with remote_addr used to select the remote registered memory.
auto batch_handle = asccomm.make_batch_handle(
    channel, asccomm_local, BATCH_BUF_SIZE, remote_addr);

// Multi-channel: create a multi-channel batch handle, and use get_handle_ref to select the logical channel and remote registered memory.
auto multi_batch_handle = asccomm.make_batch_handle(
    multi_channel, asccomm_local, BATCH_BUF_SIZE);
auto& peer_batch_handle = asccomm.get_handle_ref(
    multi_batch_handle, channel_idx, peer_remote_addr);

// In multi-channel mode, add batch tasks through `peer_batch_handle`, and call `batch_commit` and batch `drain` through `multi_batch_handle`.
```
