# read_nbi

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:30:34.670Z pushedAt=2026-12-23T09:31:20.166Z nl=2 -->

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

Reads data from the remote `src` to the local `dst`. The API provides a normal `channel` overload and a batch `batch_handle` overload: the normal overload directly adds a read task to the channel; the batch overload adds the read task to the current batch, which is later committed by [batch_commit](./batch_commit.md).

## Prototype

Common API:

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t read_nbi(
    ChannelHandle channel, GM_ADDR dst, GM_ADDR src, uint64_t len);
```

Batch API:

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t read_nbi(
    T& batch_handle, GM_ADDR dst, GM_ADDR src, uint32_t len);
```

Common multiple SGE (Scatter-Gather Element) API:

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t read_nbi(
    ChannelHandle channel, const buf_desc* dst_descs, uint32_t dst_num, GM_ADDR src);
```

Batch multiple SGE API:

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t read_nbi(T& batch_handle, const buf_desc* dst_descs, uint32_t dst_num, GM_ADDR src);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `commit` | Whether the common API commits immediately when submitting a task. The batch API does not provide this parameter. |
| `commit_pipe` | Pipe used by the common API for commit, defaulting to `PIPE_S`. |
| `req_pipe` | Pipe used by the common API for requests, defaulting to `PIPE_MTE3`. |
| `config` | WQE control configuration, defaulting to `ASCCOMM_DEFAULT_CFG` (relax order execution + CQE in-order reporting + fence enabled + CQE reporting required). Under the RoCE protocol, only the `cqe` and `fence` fields take effect. |
| `T` | Batch handle type, deduced from the `batch_handle` argument. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Communication channel handle used by the common API. |
| `batch_handle` | Input/Output | Single-channel batch handle created by [make_batch_handle](./make_batch_handle.md), or the batch_handle reference returned by [get_handle_ref](./get_handle_ref.md). |
| `dst` | Output | Absolute address of the local destination GM (Global Memory). |
| `src` | Input | Absolute address of the remote source GM. |
| `len` | Input | Read length, in bytes. |
| `dst_descs` | Input | Local scatter memory segment descriptor array (multi-SGE API). Each element contains `addr` (segment start GM address) and `len` (segment length, in bytes). |
| `dst_num` | Input | Number of memory segments (multiple SGE API). |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The common task is submitted successfully, or the read task is successfully added to the current batch. |

When the API constraints are not met (for example, insufficient remaining space in the batch workspace), an error is reported through a debug-time assertion (Trap), and the API does not return an error code.

## Constraints

The protocol support status of each read_nbi overloaded API is shown in the following table.

**Table 4** read_nbi protocol support status

| Overloaded API | UB_CTP | RoCE (1825 NIC) | RoCE (CX7 NIC) |
| --- | --- | --- | --- |
| Common API | Supported | Supported | Supported |
| Batch API | Supported | Supported | Supported |
| Common multiple SGE API | Not supported | Supported | Supported |
| Batch multiple SGE API | Not supported | Supported | Supported |

**General constraints**

- `len` is the transfer length, in bytes, and its value must be greater than 0: under the UB_CTP protocol, it must not exceed 256 MB (`256 * 1024 * 1024` bytes); under the RoCE (CX7 NIC) protocol, it must not exceed 1 GB (`1024 * 1024 * 1024` bytes); under the RoCE (1825 NIC) protocol, it must be less than 2 GB (`2 * 1024 * 1024 * 1024` bytes).

**Common API**

- Before the call, the communication channel must be initialized and a temporary workspace must be provided through `init`.
- `src` must fall within the remote registered memory range registered for the channel, and `dst` is the local destination address.
- A single `read_nbi` task occupies 1 task slot (64 bytes). When the `commit` template parameter is set to `false`, the accumulated delayed-submission tasks must be committed through `commit` or automatic commit before the SQ (Send Queue) overflows (the sum of the number of slots of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission will fail due to SQ overflow), and the completion records must be reclaimed through [drain](./drain.md) as needed.
- In the deferred-commit scenario (multiple deferred commits + one final commit), only the final commit should generate a completion record (that is, `config.cqe` is set to **0** for intermediate tasks and set to **1** for the final task).

**Batch API**

- Each batch read task occupies one task slot (64 bytes) of batch workspace.
- For a batch handle, `[src, src + len)` must belong to its selected remote registered memory.
- When the remaining space in the batch workspace is insufficient, a Trap is triggered in debug mode, and the API does not return an error code.
- After the addition is complete, call [batch_commit](./batch_commit.md). In multi-channel mode, add tasks through the handle reference returned by [get_handle_ref](./get_handle_ref.md), and commit them through the multi-channel batch handle returned by [make_batch_handle](./make_batch_handle.md). The associated channel resources must be exclusively occupied during use.
- Multi-channel batch is supported only under the UB_CTP protocol. RoCE does not support multi-channel mode.

**Common multiple SGE API**

- The data read from the remote `src` is written to each scattered local memory segment given by `dst_descs`, and the total length is the sum of the `len` of each segment.
- The value range of `dst_num` is 1 to 24. In debug mode, exceeding the range triggers a Trap. The `len` of each segment and the accumulated total length must both be less than 2 GB (`2 * 1024 * 1024 * 1024` bytes).
- In multiple SGE scattered read mode, the occupation of a single `read_nbi` task increases with the number of memory segments: under the RoCE (1825 NIC) protocol, the number of occupied task slots = 1 + ⌈(`dst_num` − 1) ÷ 4⌉ (rounded up); under the RoCE (CX7 NIC) protocol, the number of occupied task slots = 1 + ⌈(`dst_num` − 2) ÷ 4⌉. The delayed submission constraints are consistent with those of the common API.

**Batch multiple SGE API**

- The number of slots occupied by each batch multiple SGE read task increases with the number of memory segments, and is calculated in the same way as for the common multiple SGE API. The batch workspace must reserve space based on this number of slots (64 bytes per slot).
- For a batch handle, `[src, src + len)` must belong to its selected remote registered memory.
- When the remaining space in the batch workspace is insufficient, a Trap is triggered in debug mode, and the API does not return an error code.
- After the addition is complete, call [batch_commit](./batch_commit.md). The associated channel resources must be exclusively occupied during use.
- The multiple SGE related constraints (the value range of `dst_num`, and the limits on each segment length and the total length) are consistent with those of the common multiple SGE API.

## Examples

The following shows an example of calling the read_nbi API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [01_asccomm_urma_write_read_nbi](../../../../../examples/aicore/asccomm/01_asccomm_urma_write_read_nbi/README_en.md).

Common API:

```cpp
// Data transfer size per communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void read_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace. alignas(32) ensures that the start address is aligned by 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Read the remote remote_buffer data to the local local_buffer.
    asccomm.read_nbi(channel, local_buffer, remote_buffer, BYTES);

    // Block and wait for the read task to complete.
    asccomm.drain(channel);
}
```

Batch API:

```cpp
// Data transfer size per communication.
constexpr uint64_t BYTES = 1024U;
// Number of read tasks added in a single batch.
constexpr uint32_t TASK_NUM = 4U;
// Batch workspace size: divided by 64-byte task slots, it must accommodate the slots of the entire batch of tasks (the total number of slots must be less than the task submission capacity of the channel).
constexpr uint32_t BATCH_BUF_SIZE = TASK_NUM * 64U;

extern "C" __vector__ __global__ __aicore__ void asccomm_batch_read_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Declare the batch UB workspace. The batch API does not depend on Init. alignas(32) ensures that the start address is aligned by 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    // Create the asccomm object.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

    // Create a single-channel batch handle and bind the batch workspace. remote_buffer is used to select the remote registered memory.
    auto batch_handle = asccomm.make_batch_handle(
        channel, asccomm_local, BATCH_BUF_SIZE, remote_buffer);

    // Add TASK_NUM read tasks to the current batch in sequence, reading from different remote offsets to different local offsets. The tasks are first accumulated in the batch workspace and have not been committed yet.
    for (uint32_t i = 0U; i < TASK_NUM; ++i) {
        asccomm.read_nbi(batch_handle, local_buffer + i * BYTES, remote_buffer + i * BYTES, BYTES);
    }

    // Commit all tasks accumulated in the current batch at once.
    asccomm.batch_commit(batch_handle);

    // Block and wait for all completion records generated by the entire batch of tasks.
    asccomm.drain(batch_handle);
}
```

## Additional Notes

The multiple SGE overloaded API currently supports only the RoCE protocol. The multiple SGE API under the UB_CTP protocol is a reserved API that may change in the future and is not yet available for developers to call.

Common multiple SGE API:

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t read_nbi(
    ChannelHandle channel, const buf_desc* dst_descs, uint32_t dst_num, GM_ADDR src);
```

Batch multiple SGE API:

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t read_nbi(T& batch_handle, const buf_desc* dst_descs, uint32_t dst_num, GM_ADDR src);
```
