# put_value

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:12:35.293Z pushedAt=2026-12-23T09:31:20.146Z nl=2 -->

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

Submits a point-to-point immediate value write task by specifying the communication team and the peer rank ID, writing `value` into the peer symmetric window.

`put_value` resolves the communication channel based on `team`, `peer`, and the `context_index` of the `ain` instance, resolves the remote GM (Global Memory) address from `dst_win` and `dst_offset`, and submits the communication task through the underlying asccomm immediate value write API. `ain_signal_inc` or `ain_signal_add` can optionally be configured as a remote action, which appends a remote signal atomic add operation after the write task.

## Prototype

```cpp
template <
    typename T,
    typename remote_action = ain_remote_none,
    typename descriptor_ubuf = ain_descriptor_ubuf,
    ain_commit_flags commit_flags = AIN_COMMIT_IMMED,
    auto const& config = URMA_INLINE_CFG>
__aicore__ inline void put_value(
    HcommTeamHandle team,
    uint32_t peer,
    HcclCommSymWindow dst_win,
    uint64_t dst_offset,
    T value,
    remote_action action = remote_action{},
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Immediate value type. |
| `remote_action` | Remote action type, supporting `ain_remote_none`, `ain_signal_inc`, and `ain_signal_add`. See Table 3. |
| `descriptor_ubuf` | UBuf (Unified Buffer) temporary workspace descriptor type, defaulting to `ain_descriptor_ubuf`. |
| `commit_flags` | Task commit mode. `AIN_COMMIT_IMMED` means the commit is triggered immediately after the WQE (Work Queue Element) is assembled; `AIN_COMMIT_DELAYED` means only the WQE is assembled, and a subsequent `AIN_COMMIT_IMMED` task is required to trigger the commit in a unified manner. |
| `config` | UB_CTP WQE control configuration, defaulting to `URMA_INLINE_CFG` (relax order execution + CQE in-order reporting + fence enabled + CQE reporting required + inline data carried). A custom `config` can adjust fields such as `cqe`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `team` | Input | Handle of the communication team. |
| `peer` | Input | Remote rank ID within the team. |
| `dst_win` | Input | Remote destination symmetric window handle. |
| `dst_offset` | Input | Byte offset within the destination symmetric window. |
| `value` | Input | Immediate value to be written to the peer end. |
| `action` | Input | Remote action after the write task, of the template parameter type `remote_action`, defaulting to `ain_remote_none`, which does not append a remote action. |
| `ubuf` | Input | Temporary workspace description of the UBuf (Unified Buffer) used by the underlying asccomm. |

The `ubuf` type `ain_descriptor_ubuf` contains three fields: `addr` (`__ubuf__ uint8_t*`, the start address of the UBuf workspace), `bytes` (`uint32_t`, the workspace size in bytes), and `event_id` (`uint32_t`, an event ID reserved for synchronization with the underlying communication engine; currently fixed to `0`).

**Table 3** Remote actions

| Remote Action | Description |
| --- | --- |
| `ain_remote_none{}` | Appends no remote action. |
| `ain_signal_inc{signal_window, signal_offset}` | Performs an atomic add of 1 to the remote signal after the write task. |
| `ain_signal_add{signal_window, signal_offset, value}` | Performs an atomic add of `value` to the remote signal after the write task. |

Here, `signal_window` is the symmetric window handle where the destination signal resides, `signal_offset` is the byte offset of the signal within `signal_window`, and `value` is the value for the atomic add.

## Return Value

None.

## Constraints

- The host side shall create the team and register symmetric windows before the call.
- `team` and `dst_win` must be valid device-side handles. `peer` must be a valid rank ID in the team.
- `dst_offset + sizeof(T)` must fall within the registered memory range of `dst_win` corresponding to `peer`.
- `ubuf.addr` and `ubuf.bytes` must provide a UBuf temporary workspace for underlying asccomm initialization. `descriptor_ubuf` currently must provide a UBuf temporary workspace no smaller than 512 B with a start address aligned to 32 bytes.
- When `AIN_COMMIT_DELAYED` is used, this task does not trigger submission immediately. At least one subsequent `AIN_COMMIT_IMMED` task must be submitted to ensure that previous tasks are submitted.
- When `AIN_COMMIT_DELAYED` is used, the accumulated tasks must be submitted through `AIN_COMMIT_IMMED` before the underlying SQ (Send Queue) overflows (the total number of slots occupied by the accumulated tasks must not exceed the task submission capacity of the channel, that is, the SQ depth sqDepth; otherwise, subsequent tasks will fail due to SQ overflow), and completion must be waited for through `flush` to reclaim completion records. Without a remote action, this API occupies one task slot. When the `ain_signal_inc` or `ain_signal_add` remote action is configured, an additional signal atomic add task is appended internally (occupying two task slots), so a single call occupies three task slots in total, which must be accounted for in capacity planning.
- In the batch submission scenario (multiple `AIN_COMMIT_DELAYED` calls followed by a final `AIN_COMMIT_IMMED` call), only the final submission should generate a CQE (Completion Queue Entry). Set the `cqe` field in the `config` of intermediate tasks to 0 and that of the final task to 1.
- `put_value` submits a non-blocking communication task. Call [flush](./flush.md) to wait for the completion of tasks on all peer channels in the team, or call [flush_async](./flush_async.md) to obtain the specified peer channel and then call [wait](./wait.md) to wait for completion.
- `ain_signal_inc` and `ain_signal_add` are implemented through underlying asccomm atomic add. The signal address shall be prepared according to `uint64_t` access requirements.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the put_value API.

```cpp
// Data size transferred in a single communication.
constexpr uint64_t BYTES = sizeof(uint32_t);
// Initialize the UBuf (Unified Buffer) workspace size: must not be less than 512 B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_put_value_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR signal_window,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace. alignas(32) guarantees that the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Immediate value to be written to the peer.
    uint32_t value = 42U;
    // Immediate value write: write value to the peer dst_win, and atomically add 1 to the remote signal after the write completes.
    ain.put_value(team, peer, dst_win, rank_id * BYTES, value,
                 asc::ain_signal_inc{signal_window, 0U}, ubuf);
    // Wait for the completion of communication tasks on all peer channels in the team.
    ain.flush(team);
}
```
