# atomic_cas_nbi

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:20:35.271Z pushedAt=2026-12-23T09:31:20.156Z nl=2 -->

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

Adds a compare-and-swap atomic operation task that compares the value at the remote address `dst` with `compare_val`. If they are equal, the remote value is replaced with `swap_val`, and the old value before the replacement is written to the local `fetch_addr`.

## Prototype

```cpp
template <
    typename T,
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t atomic_cas_nbi(
    ChannelHandle channel,
    GM_ADDR dst,
    GM_ADDR fetch_addr,
    T compare_val,
    T swap_val);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Data type of the atomic operation. Under the UB_CTP protocol, only `int32_t`, `uint32_t`, `int64_t`, and `uint64_t` are supported. Under the RoCE (CX7 network interface card) protocol, only `int64_t` and `uint64_t` are supported. |
| `commit` | Whether to commit immediately when submitting the task. |
| `commit_pipe` | Pipe used for commit, defaulting to `PIPE_S`. |
| `req_pipe` | Pipe used for the request, defaulting to `PIPE_MTE3`. |
| `config` | WQE control configuration, defaulting to `ASCCOMM_DEFAULT_CFG` (relax order + CQE order-preserving reporting + fence enabled + CQE reporting required). |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Communication channel handle. |
| `dst` | Output | Remote GM (Global Memory) address of the atomic operation target. |
| `fetch_addr` | Output | Local GM address used to save the old value before the CAS is executed on the remote address. |
| `compare_val` | Input | Value to compare. |
| `swap_val` | Input | New value written to the remote target address when the comparison succeeds. |

## Return Value

**Table 3** Return values

| Return Value | Description |
| --- | --- |
| `0` | Submitted successfully. |

When the API constraints are not satisfied, errors are reported through a debug-time assertion (Trap), and no error code is returned.

## Constraints

- The UB_CTP and RoCE (CX7 network interface card) protocols are supported. This API is not supported under other protocols.
- The `ChannelHandle` passed in must correspond to the channel of the selected protocol.
- Before the call, the communication channel must be initialized and a temporary workspace must be provided through `init`.
- `dst` must fall within the remote registered memory range registered for the channel. `fetch_addr` stores the old value and has a length of `sizeof(T)`.
- Under the RoCE (CX7 network interface card) protocol: `dst` and `fetch_addr` must be 8-byte aligned; `config.inline_en` must be `0` and `config.cqe` must be `1`; otherwise, a compilation error is reported.
- A single `atomic_cas_nbi` task occupies 2 task slots (128 bytes). When the `commit` template parameter is set to `false`, the accumulated delayed submission tasks must be submitted through `commit` or automatic commit before the SQ (Send Queue) overflows (the total number of slots of the accumulated tasks must not exceed `sqDepth`; otherwise, subsequent task submission will fail due to SQ overflow), and completion records must be reclaimed through [drain](./drain.md) as needed.
- In the deferred commit scenario (multiple deferred commits + one final commit), only the final commit should generate a CQE (that is, `config.cqe` of the intermediate tasks is set to **0**, and that of the final task is set to **1**).

## Examples

The following shows an example of calling the atomic_cas_nbi API. To focus on the call flow, the example omits return value checks and error handling.

```cpp
// Comparison value.
constexpr uint64_t COMPARE_VAL = 0U;
// New value written to the remote destination address on successful comparison.
constexpr uint64_t SWAP_VAL = 1U;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void asccomm_atomic_cas_kernel(
    uint64_t channel, GM_ADDR remote_value, GM_ADDR fetch_buffer)
{
    // Prepare the UB temporary workspace; alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // When the data in the remote_buffer equals COMPARE_VAL, replace it with SWAP_VAL, and write the old value before the replacement to the local fetch_buffer.
    asccomm.atomic_cas_nbi<uint64_t>(
        channel, remote_buffer, fetch_buffer, COMPARE_VAL, SWAP_VAL);

    // Block and wait for the atomic operation task to complete.
    asccomm.drain(channel);
}
```
