# batch_commit

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:21:04.964Z pushedAt=2026-12-23T09:31:20.157Z nl=2 -->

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

Submits all tasks in the current batch of batch_handle.

## Prototype

```cpp
template <
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t batch_commit(T& batch_handle);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Batch handle type, deduced from the `batch_handle` argument. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `batch_handle` | Input/Output | Single-channel or multi-channel batch handle created by [make_batch_handle](./make_batch_handle.md). On success, the current batch can accept new tasks. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Submitted successfully. |

When the API constraints are not met, errors are reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- Before calling this API, at least one task must be added through batch [write_nbi](./write_nbi.md), [read_nbi](./read_nbi.md), or [write_with_notify_nbi](./write_with_notify_nbi.md) (UB_CTP protocol only).
- Under the UB_CTP protocol, read, write, and write-with-notify tasks can be mixed within a single batch. The RoCE protocol supports only batch read and write tasks.
- The workspace used by the current batch must not exceed the `buff_len` specified when batch_handle is created, and the number of tasks must satisfy the channel capacity limit (the task submission capacity, that is, the SQ depth sqDepth).
- In multi-channel mode, add tasks through the handle reference returned by [get_handle_ref](./get_handle_ref.md), and call this API through the multi-channel batch handle returned by [make_batch_handle](./make_batch_handle.md).
- Multi-channel batch is supported only by the UB_CTP protocol. RoCE does not support multi-channel mode.
- After a successful submission, batch_handle and the workspace can be reused to add and submit the next batch.
- Multiple batches can be submitted consecutively, and then batch [drain](./drain.md) can be called once. The caller must ensure that the cumulative number of outstanding tasks does not exceed the task submission capacity configured for the channel.
- While using batch_handle, its associated channel resources must be used exclusively, and the normal `ChannelHandle` submission flow must not be mixed in.

## Examples

The following shows an example of calling the batch_commit API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [02_asccomm_urma_batch_write](../../../../../examples/aicore/asccomm/02_asccomm_urma_batch_write/README_en.md).

```cpp
// Data size transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Number of write tasks added in a single batch.
constexpr uint32_t TASK_NUM = 4U;
// Batch workspace size: divided into 64-byte task slots, it must accommodate the slots of the entire batch of tasks (the total number of slots must be less than the task submission capacity of the channel).
constexpr uint32_t BATCH_BUF_SIZE = TASK_NUM * 64U;

extern "C" __vector__ __global__ __aicore__ void asccomm_batch_write_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Declare the batch UB workspace. The batch API does not depend on Init. alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    // Create the asccomm object.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

    // Create a single-channel batch handle and bind the batch workspace. remote_buffer is used to select the remote registered memory.
    auto batch_handle = asccomm.make_batch_handle(
        channel, asccomm_local, BATCH_BUF_SIZE, remote_buffer);

    // Add TASK_NUM write tasks to the current batch in sequence, writing to different remote offsets. The tasks are first accumulated in the batch workspace and are not yet submitted.
    for (uint32_t i = 0U; i < TASK_NUM; ++i) {
        asccomm.write_nbi(batch_handle, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // Submit all tasks accumulated in the current batch at once.
    asccomm.batch_commit(batch_handle);

    // Block and wait for all completion records generated by the entire batch of tasks.
    asccomm.drain(batch_handle);
}
```
