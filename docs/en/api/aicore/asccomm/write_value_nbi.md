# write_value_nbi

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:35:32.649Z pushedAt=2026-12-23T09:31:20.169Z nl=2 -->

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

Adds a point-to-point immediate value write task: `value` is carried in the WQE and written to the remote `dst`. Unlike `write_nbi`, which copies data from the local `src` buffer, `write_value_nbi` obtains the source data directly from the `value` argument and inlines it in the WQE (Inline Write), without relying on a local source buffer. It is suitable for writing a single scalar or immediate value.

## Prototype

```cpp
template <
    typename T,
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_INLINE_CFG>
__aicore__ inline int32_t write_value_nbi(
    ChannelHandle channel, GM_ADDR dst, T value);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Type of the immediate `value`. Supported types: `int8_t`, `uint8_t`, `int16_t`, `uint16_t`, `half`, `bfloat16_t`, `int32_t`, `uint32_t`, `float`, `int64_t`, `uint64_t`, and `double`. `sizeof(T)` is the write width. |
| `commit` | Whether to commit immediately when the task is submitted. `true` commits the WQE immediately after it is assembled; `false` only assembles the WQE, which must be committed later by calling [commit](./commit.md). The default value is `true`. |
| `commit_pipe` | Pipe used for commit, defaulting to `PIPE_S`. |
| `req_pipe` | Pipe used for the request, defaulting to `PIPE_MTE3`. |
| `config` | WQE control configuration. The default value is `ASCCOMM_INLINE_CFG` (relax order + CQE in-order reporting + fence enabled + CQE reporting required + inline data carried). Immediate value write requires `inline_en` to be `1`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Communication channel handle. |
| `dst` | Output | Remote destination address. |
| `value` | Input | Immediate value to be written to the remote end, carried inline in the WQE as `sizeof(T)` bytes. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Submitted successfully. |

When API constraints are not satisfied, errors are reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- The UB_CTP and RoCE (CX7 NIC) protocols are supported. Other protocols do not support this API.
- The `ChannelHandle` passed in must correspond to the channel of the selected protocol.
- Before the call, the communication channel must be initialized and a temporary workspace must be provided through `init`.
- `config.inline_en` must be `1` (inline mode); otherwise a compile error is raised.
- `sizeof(T)` must be 1, 2, 4, or 8 bytes; `dst` must be naturally aligned to `sizeof(T)`.
- A single `write_value_nbi` task occupies one task slot (64 bytes). When the `commit` template parameter is set to `false`, the accumulated delayed-commit tasks must be committed through `commit` or automatic commit before the SQ (Send Queue) overflows (the total number of slots of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission fails due to SQ overflow), and completion records must be reclaimed through [drain](./drain.md) as needed.
- In the deferred commit scenario (multiple deferred commits + one final commit), only the final commit should generate a CQE (that is, `config.cqe` of the intermediate tasks is set to **0**, and that of the final task is set to **1**).

## Examples

The following example shows how to call the write_value_nbi API. To focus on the call flow, the example omits return value checks and error handling.

```cpp
// Immediate value written to remote.
constexpr uint32_t VALUE = 0x5A5A5A5AU;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void write_value_nbi_kernel(
    uint64_t channel, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace; alignas(32) ensures the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Inline-write the immediate value VALUE to the start address of the remote_buffer.
    asccomm.write_value_nbi(channel, remote_buffer, VALUE);

    // Block and wait for the write task to complete.
    asccomm.drain(channel);
}
```
