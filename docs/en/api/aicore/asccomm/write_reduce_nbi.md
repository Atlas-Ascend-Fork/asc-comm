# write_reduce_nbi

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:34:14.327Z pushedAt=2026-12-23T09:31:20.169Z nl=2 -->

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

Adds a write task with a reduction operation: performs the reduction specified by `reduce_op` on the `count` elements of type `T` in the local `src` and the corresponding elements in the remote `dst`, and writes the result to the remote `dst`.

## Prototype

```cpp
template <
    typename T, asccomm_reduce_op reduce_op, bool commit = true, pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3, auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t write_reduce_nbi(ChannelHandle channel, GM_ADDR dst, GM_ADDR src, uint64_t count);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Data type of the reduction operation. Only `int8_t`, `int16_t`, `int32_t`, `uint32_t`, `half`, `float`, and `bfloat16_t` are supported. |
| `reduce_op` | Reduction operation type (`asccomm_reduce_op`). `MAX`, `MIN`, and `SUM` are supported. |
| `commit` | Whether to commit immediately when submitting the task. `false` indicates deferred submission, which is later triggered uniformly by a call with `commit` set to `true`. |
| `commit_pipe` | Pipe used for commit, defaulting to `PIPE_S`. |
| `req_pipe` | Pipe used for the request, defaulting to `PIPE_MTE3`. |
| `config` | WQE control configuration, defaulting to `ASCCOMM_DEFAULT_CFG` (relax order + CQE order-preserving reporting + fence enabled + CQE reporting required). |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Communication channel handle. |
| `dst` | Output | Remote GM (Global Memory) address of the reduction target. |
| `src` | Input | Local source GM address. |
| `count` | Input | Number of elements to reduce. The total number of bytes is `count * sizeof(T)`. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Submitted successfully. |

When the API constraints are not satisfied, an error is reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- Only the UB_CTP protocol is supported.
- `config.inline_en` must be 0; otherwise, a compilation error is reported.
- Before the call, the communication channel must be initialized and a temporary workspace must be provided through [init](./init.md).
- `dst` must fall within the remote registered memory range registered for the channel.
- A single `write_reduce_nbi` task occupies one task slot (64 bytes). When the `commit` template parameter is set to `false`, the accumulated deferred-submission tasks must be submitted through [commit](./commit.md) or automatic commit before the SQ (Send Queue) overflows (the total number of slots of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission fails due to SQ overflow), and completed records must be reclaimed through [drain](./drain.md) as needed.

## Examples

The following shows an example of calling the write_reduce_nbi API. To focus on the call flow, the example omits return value checks and error handling.

```cpp
// Number of elements to reduce.
constexpr uint64_t COUNT = 256U;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void write_reduce_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace. alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Use SUM reduction to aggregate the COUNT float elements in the local_buffer and write them to the remote_buffer.
    asccomm.write_reduce_nbi<float, asc::asccomm_reduce_op::SUM>(
        channel, remote_buffer, local_buffer, COUNT);

    // Block and wait for the reduction write task to complete.
    asccomm.drain(channel);
}
```
