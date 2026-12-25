# signal

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:15:33.840Z pushedAt=2026-12-23T09:31:20.149Z nl=2 -->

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

Header file path: `"ain/ain.h"`.

Performs an atomic add operation on the remote signal by specifying the communication team and the peer rank ID.

`signal` resolves the communication channel based on `team`, `peer` and the `context_index` of the `ain` instance, resolves the remote signal address from `action.signal_window` and `action.signal_offset`, and submits an atomic add task through the underlying asccomm.

## Prototype

```cpp
template <
    typename remote_action,
    typename descriptor_ubuf = ain_descriptor_ubuf,
    ain_commit_flags commit_flags = AIN_COMMIT_IMMED,
    auto const& config = URMA_DEFAULT_CFG>
__aicore__ inline void signal(
    HcommTeamHandle team,
    uint32_t peer,
    remote_action action,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `remote_action` | Signal action type, supporting `ain_signal_inc` and `ain_signal_add`. See Table 3. |
| `descriptor_ubuf` | UBuf (Unified Buffer) temporary workspace descriptor type, defaulting to `ain_descriptor_ubuf`. |
| `commit_flags` | Task commit mode. `AIN_COMMIT_IMMED` means the commit is triggered immediately after the WQE (Work Queue Element) is assembled; `AIN_COMMIT_DELAYED` means only the WQE is assembled, and a subsequent `AIN_COMMIT_IMMED` task is required to trigger the commit in a unified manner. |
| `config` | UB_CTP WQE control configuration, defaulting to `URMA_DEFAULT_CFG` (relax order execution + CQE in-order reporting + fence enabled + CQE reporting required). A custom `config` can adjust fields such as `cqe`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `team` | Input | Handle of the communication team. |
| `peer` | Input | Remote rank ID within the team. |
| `action` | Input | Signal action, supporting `ain_signal_inc` and `ain_signal_add`. |
| `ubuf` | Input | Temporary workspace description of the UBuf (Unified Buffer) used by the underlying asccomm. |

The `ubuf` type `ain_descriptor_ubuf` contains three fields: `addr` (`__ubuf__ uint8_t*`, the start address of the UBuf workspace), `bytes` (`uint32_t`, the workspace size in bytes), and `event_id` (`uint32_t`, an event ID reserved for synchronization with the underlying communication engine; currently fixed to `0`).

**Table 3** Signal action description

| Signal Action | Description |
| --- | --- |
| `ain_signal_inc{signal_window, signal_offset}` | Performs an atomic add by 1 on the remote signal. |
| `ain_signal_add{signal_window, signal_offset, value}` | Performs an atomic add of `value` on the remote signal. |

Here, `signal_window` is the symmetric window handle where the destination signal resides, `signal_offset` is the byte offset of the signal within `signal_window`, and `value` is the value for the atomic add.

## Return Value

None.

## Constraints

- The host side shall create the team and register the symmetric window containing the signal before the call.
- `team` and `action.signal_window` must be valid device-side handles. `peer` must be a valid rank ID in the team.
- The address corresponding to `action.signal_offset` must fall within the registered memory range of the symmetric window where the `peer` signal resides.
- The signal address shall be prepared according to `uint64_t` access requirements.
- `ubuf.addr` and `ubuf.bytes` must provide a UBuf temporary workspace for underlying asccomm initialization. `descriptor_ubuf` currently must provide a UBuf temporary workspace no smaller than 512 B with a start address aligned to 32 bytes.
- When `AIN_COMMIT_DELAYED` is used, this task does not trigger submission immediately. At least one subsequent `AIN_COMMIT_IMMED` task must be submitted to ensure that previous tasks are submitted.
- When `AIN_COMMIT_DELAYED` is used, the accumulated tasks must be submitted through `AIN_COMMIT_IMMED` before the underlying SQ (Send Queue) overflows (the total number of slots occupied by the accumulated tasks must not exceed the task submission capacity of the channel, that is, the SQ depth sqDepth; otherwise, subsequent tasks will fail due to SQ overflow), and completion must be waited for through `flush` to reclaim completion records. This API occupies 2 task slots.
- In the batch submission scenario (multiple `AIN_COMMIT_DELAYED` submissions followed by a final `AIN_COMMIT_IMMED`), only the final submission should generate a CQE (Completion Queue Entry). Set the `cqe` field in the `config` of intermediate tasks to 0 and that of the final task to 1. By default, the `cqe` of `URMA_DEFAULT_CFG`/`URMA_INLINE_CFG` is 1, so each task generates a CQE if the configuration is not adjusted.
- `signal` submits a non-blocking communication task. Call [flush](./flush.md) to wait for all peer channel tasks in the team to complete, or call [flush_async](./flush_async.md) to obtain the specified peer channel and then call [wait](./wait.md) to wait for completion.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the signal API.

```cpp
// Initialize the UBuf (Unified Buffer) workspace size: must not be less than 512 B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_signal_kernel(
    GM_ADDR team, GM_ADDR signal_window,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace. alignas(32) guarantees that the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Value for the signal atomic add.
    uint64_t value = 1U;

    // Perform an atomic increment operation on the remote signal, adding 1 per call.
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);

    // Perform an atomic add of value on the remote signal.
    ain.signal<asc::ain_signal_add>(team, peer,
        asc::ain_signal_add{signal_window, 0U, value}, ubuf);

    // Wait for all peer channel communication tasks in the team to complete.
    ain.flush(team);
}
```
