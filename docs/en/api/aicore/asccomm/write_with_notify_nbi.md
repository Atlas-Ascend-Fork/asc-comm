# write_with_notify_nbi

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:36:19.313Z pushedAt=2026-12-23T09:31:20.172Z nl=2 -->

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

Writes data from the local `src` to the remote `dst`, carrying the remote notification address and notification value. The API provides a normal `channel` overload and a batch `batch_handle` overload: the normal overload directly adds a task to the channel; the batch overload adds the write notification task to the current batch, which is later committed uniformly by [batch_commit](./batch_commit.md).

## Prototype

Common API:

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t write_with_notify_nbi(
    ChannelHandle channel,
    GM_ADDR dst,
    GM_ADDR src,
    uint64_t len,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

Batch API:

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t write_with_notify_nbi(
    T& batch_handle,
    GM_ADDR dst,
    GM_ADDR src,
    uint32_t len,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `commit` | Whether the common API commits immediately when submitting a task. The batch API does not provide this parameter. |
| `commit_pipe` | Pipe used by the common API for commit, defaulting to `PIPE_S`. |
| `req_pipe` | Pipe used by the common API for requests, defaulting to `PIPE_MTE3`. |
| `config` | WQE control configuration, defaulting to `ASCCOMM_DEFAULT_CFG` (relax order + CQE order-preserving reporting + fence enabled + CQE reporting required). |
| `T` | Batch handle type, deduced from the `batch_handle` argument. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Communication channel handle used by the common API. |
| `batch_handle` | Input/Output | Single-channel batch handle created by [make_batch_handle](./make_batch_handle.md), or the batch_handle reference returned by [get_handle_ref](./get_handle_ref.md). |
| `dst` | Output | Remote destination GM (Global Memory) absolute address. |
| `src` | Input | Local source GM absolute address. |
| `len` | Input | Write length, in bytes. |
| `notify_addr` | Input | Absolute address of the remote notification GM. |
| `notify_val` | Input | Remote notification value. |
| `src_descs` | Input | Local scatter memory segment descriptor array (multi-SGE API). Each element contains `addr` (segment start GM address) and `len` (segment length, in bytes). |
| `src_num` | Input | Number of memory segments (multi-SGE API). |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | The common task is submitted successfully, or the write-notify task is successfully added to the current batch. |

When the API constraints are not satisfied (for example, insufficient remaining batch workspace space), an error is reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

The protocol support status of each overloaded API of write_with_notify_nbi is shown in the following table.

**Table 4** Protocol support status of write_with_notify_nbi

| Overloaded API | UB_CTP | RoCE (1825 NIC) | RoCE (CX7 NIC) |
| --- | --- | --- | --- |
| Common API | Supported | Not supported | Not supported |
| Batch API | Supported | Not supported | Not supported |

**General constraints**

- `len` is the transfer length, in bytes. It must not exceed 256 MB (`256 * 1024 * 1024` bytes).

**Common API**

- Before the call, the communication channel must be initialized and a temporary workspace must be provided through `init`.
- A single `write_with_notify_nbi` task occupies 2 task slots (128 bytes). When the `commit` template parameter is set to `false`, the accumulated delayed submission tasks must be committed through `commit` or automatic commit before the SQ (Send Queue) overflows (the total number of slots of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission will fail due to SQ overflow), and completion records must be reclaimed through [drain](./drain.md) as needed.
- In the deferred-commit scenario (multiple deferred commits + one final commit), only the final commit should generate a completion record (that is, `config.cqe` is set to **0** for intermediate tasks and set to **1** for the final task).

**Batch API**

- The `dst` access range and `notify_addr` must belong to the same remote registered memory specified when creating or selecting the batch_handle.
- After the addition is complete, call [batch_commit](./batch_commit.md). In multi-channel mode, add tasks through the handle reference returned by [get_handle_ref](./get_handle_ref.md), and commit them through the multi-channel batch handle returned by [make_batch_handle](./make_batch_handle.md). The associated channel resources must be exclusively occupied during use.

**Batch multi-SGE API**

- The batch multi-SGE API aggregates the scattered memory segments given by `src_descs` in array order and writes them continuously to the range starting at the remote `dst`, and after completion, writes the notification value to `notify_addr`.
- The value range of `src_num` is [1, 11]. In debug mode, exceeding the range triggers a Trap; in release mode, this check is not performed, and invalid arguments produce undefined behavior. The validity of the address and length of each data segment is guaranteed by the caller.

## Examples

The following shows an example of calling the write_with_notify_nbi API. To focus on the call flow, the example omits return value checks and error handling.

Common API:

```cpp
// Data transfer size per communication.
constexpr uint64_t BYTES = 1024U;
// Notification value written to the remote notification address after the write task completes.
constexpr uint64_t NOTIFY_VAL = 1U;
// Initialize the UB temporary workspace size: must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void write_with_notify_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR notify_addr)
{
    // Prepare the UB temporary workspace; alignas(32) ensures the start address is aligned by 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Write the local local_buffer data to the remote remote_buffer, and write the notification value to the remote notify_addr after task completion.
    // A single normal write notification task occupies 2 task submission slots.
    asccomm.write_with_notify_nbi(
        channel, remote_buffer, local_buffer, BYTES, notify_addr, NOTIFY_VAL);

    // Block and wait for the write notification task to complete.
    asccomm.drain(channel);
}
```

Batch API:

```cpp
// Data transfer size per communication.
constexpr uint64_t BYTES = 1024U;
// Notification value written to the remote notification address after the write task completes.
constexpr uint64_t NOTIFY_VAL = 1U;
// Number of write notification tasks added per batch.
constexpr uint32_t TASK_NUM = 4U;
// Batch workspace size: a single batch write notification task occupies 2 task slots (128 bytes), and the workspace must accommodate the entire batch of tasks (the total number of slots must be less than the channel's task submission capacity).
constexpr uint32_t BATCH_BUF_SIZE = TASK_NUM * 128U;

extern "C" __vector__ __global__ __aicore__ void asccomm_batch_write_with_notify_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR notify_addr)
{
    // Declare the batch UB workspace; the batch API does not depend on Init. alignas(32) ensures the start address is aligned by 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    // Create the asccomm object.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

    // Create a single-channel batch handle and bind the batch workspace; remote_buffer is used to select the remote registered memory.
    auto batch_handle = asccomm.make_batch_handle(
        channel, asccomm_local, BATCH_BUF_SIZE, remote_buffer);

    // Add TASK_NUM write notification tasks to the current batch in sequence, writing to different remote offsets, and write the notification value to notify_addr after each completes.
    for (uint32_t i = 0U; i < TASK_NUM; ++i) {
        asccomm.write_with_notify_nbi(
            batch_handle, remote_buffer + i * BYTES, local_buffer, BYTES, notify_addr, NOTIFY_VAL);
    }

    // Commit all tasks accumulated in the current batch at once.
    asccomm.batch_commit(batch_handle);

    // Block and wait for all completion records generated by the entire batch of tasks.
    asccomm.drain(batch_handle);
}
```

## Additional Notes

This API also provides the following two multi-SGE overloaded APIs, which are provided only by the UB_CTP protocol. They are currently reserved APIs and may change in the future, and are not yet supported for developer calls.

Normal multi-SGE (Scatter-Gather Element) API:

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t write_with_notify_nbi(
    ChannelHandle channel,
    GM_ADDR dst,
    const buf_desc* src_descs,
    uint32_t src_num,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

Batch multi-SGE API:

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t write_with_notify_nbi(
    T& batch_handle,
    GM_ADDR dst,
    const buf_desc* src_descs,
    uint32_t src_num,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```
