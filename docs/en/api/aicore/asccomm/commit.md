# commit

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:23:32.831Z pushedAt=2026-12-23T09:31:20.159Z nl=2 -->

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

Notifies that the prepared communication tasks on a specified normal channel can start execution. It is usually called explicitly after setting `commit` to `false` when calling the normal `read_nbi`, `write_nbi`, `write_value_nbi`, `write_with_notify_nbi`, `write_reduce_nbi`, `atomic_faa_nbi`, or `atomic_cas_nbi`.

This API accepts only a `ChannelHandle`. Tasks in a batch_handle need to be submitted through [batch_commit](./batch_commit.md).

## Prototype

```cpp
template <pipe_t pipe = PIPE_S>
__aicore__ inline int32_t commit(ChannelHandle channel);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `pipe` | Pipe used for commit, defaulting to `PIPE_S`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Ordinary communication channel handle. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Submitted successfully. |

When the API constraints are not met, errors are reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- Call `init` to provide temporary workspace for common APIs before this API.
- If the `commit` template parameter is set to `false`, the accumulated delayed-submission tasks need to be submitted through `commit` or automatic commit before the SQ (Send Queue) overflows (the total number of slots of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission will fail due to SQ overflow), and completion records need to be reclaimed through [drain](./drain.md) as needed.
- In a delayed-submission scenario (multiple delayed commits + one final commit), only the final commit should generate a completion record. For UB_CTP tasks, `config` is the task configuration passed to each communication API, and its `cqe` field controls whether the task generates a completion record. Set `config.cqe` of intermediate tasks to 0 and that of the last task to 1.
- Tasks in a batch_handle can only be submitted through [batch_commit](./batch_commit.md). Do not mix ordinary `commit` and `batch_commit` on the same channel.

## Examples

The following shows an example of calling the commit API. To focus on the call flow, the example omits return value checks and error handling. For a complete sample, see [04_asccomm_roce_normal_write_read](../../../../../examples/aicore/asccomm/04_asccomm_roce_normal_write_read/README_en.md).

```cpp
// Data transfer size of a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UB temporary workspace size: must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void commit_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace; alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Set commit = false when submitting tasks to only assemble tasks without submitting them immediately.
    asccomm.write_nbi<false>(channel, remote_buffer, local_buffer, BYTES);

    // Explicitly submit the tasks already accumulated on the channel.
    asccomm.commit(channel);

    // Block and wait for the submitted tasks to complete.
    asccomm.drain(channel);
}
```
