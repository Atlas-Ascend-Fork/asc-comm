# get

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:11:50.632Z pushedAt=2026-12-23T09:31:20.145Z nl=2 -->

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

Submits a one-sided read task by specifying the communication team and the peer rank ID, reading data in the peer symmetric window to the local symmetric window.

`get` resolves the communication channel based on `team`, `peer`, and the `context_index` of the `ain` instance, resolves the local/remote GM (Global Memory) addresses based on `dst_win`, `src_win`, and the offsets, and submits the communication task through the underlying asccomm read API.

## Prototype

```cpp
template <
    typename descriptor_ubuf = ain_descriptor_ubuf,
    ain_commit_flags commit_flags = AIN_COMMIT_IMMED,
    auto const& config = URMA_DEFAULT_CFG>
__aicore__ inline void get(
    HcommTeamHandle team,
    uint32_t peer,
    HcclCommSymWindow dst_win,
    uint64_t dst_offset,
    HcclCommSymWindow src_win,
    uint64_t src_offset,
    uint64_t bytes,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `descriptor_ubuf` | UBuf (Unified Buffer) temporary workspace descriptor type, defaulting to `ain_descriptor_ubuf`. |
| `commit_flags` | Task commit mode. `AIN_COMMIT_IMMED` means the commit is triggered immediately after the WQE (Work Queue Element) is assembled; `AIN_COMMIT_DELAYED` means only the WQE is assembled, and a subsequent `AIN_COMMIT_IMMED` task is required to trigger the commit in a unified manner. |
| `config` | UB_CTP WQE control configuration, defaulting to `URMA_DEFAULT_CFG` (relax order execution + CQE in-order reporting + fence enabled + CQE reporting required). A custom `config` can adjust fields such as `cqe`. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `team` | Input | Handle of the communication team. |
| `peer` | Input | Remote rank ID within the team. |
| `dst_win` | Input | Local destination symmetric window handle. |
| `dst_offset` | Input | Byte offset within the destination symmetric window. |
| `src_win` | Input | Remote source symmetric window handle. |
| `src_offset` | Input | Byte offset within the source symmetric window. |
| `bytes` | Input | Read length, in bytes. |
| `ubuf` | Input | Temporary workspace description of the UBuf (Unified Buffer) used by the underlying asccomm. |

The `ubuf` type `ain_descriptor_ubuf` contains three fields: `addr` (`__ubuf__ uint8_t*`, the start address of the UBuf workspace), `bytes` (`uint32_t`, the workspace size in bytes), and `event_id` (`uint32_t`, an event ID reserved for synchronization with the underlying communication engine; currently fixed to `0`).

## Return Value

None.

## Constraints

- The host side shall create the team and register symmetric windows before the call.
- `team`, `dst_win` and `src_win` must be valid device-side handles. `peer` must be a valid rank ID in the team.
- `dst_offset + bytes` must fall within the registered memory range of `dst_win` corresponding to the local rank. `src_offset + bytes` must fall within the registered memory range of `src_win` corresponding to `peer`.
- `ubuf.addr` and `ubuf.bytes` must provide a UBuf temporary workspace for underlying asccomm initialization. `descriptor_ubuf` currently must provide a UBuf temporary workspace no smaller than 512 B with a start address aligned to 32 bytes.
- When `AIN_COMMIT_DELAYED` is used, this task does not trigger submission immediately. At least one subsequent `AIN_COMMIT_IMMED` task must be submitted to ensure that previous tasks are submitted.
- When `AIN_COMMIT_DELAYED` is used, the accumulated tasks must be submitted through `AIN_COMMIT_IMMED` before the underlying SQ (Send Queue) overflows (the total number of slots occupied by the accumulated tasks must not exceed the task submission capacity of the channel, that is, the SQ depth sqDepth; otherwise, subsequent tasks will fail due to SQ overflow), and `flush` must be called to wait for completion and reclaim the completion records. `put`/`put_value`/`get` each occupy one task slot; `signal` occupies two task slots.
- In the batch submission scenario (multiple `AIN_COMMIT_DELAYED` calls followed by a final `AIN_COMMIT_IMMED` call), only the final submission should generate a CQE (Completion Queue Entry). Set the `cqe` field in the `config` of intermediate tasks to 0 and that of the final task to 1.
- `get` submits a non-blocking communication task. Call [flush](./flush.md) to wait for all peer channel tasks in the team to complete, or call [flush_async](./flush_async.md) to obtain the specified peer channel and then call [wait](./wait.md) to wait for completion.
- Currently, only the UB_CTP protocol is supported. For a single `get` call, the `bytes` parameter must satisfy `0 < bytes ≤ 256 * 1024 * 1024`.

## Examples

The following is an example of calling the **get** API. For the complete sample, see [01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README_en.md).

```cpp
// Data size transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UBuf (Unified Buffer) workspace size: must not be less than 512 B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_get_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace; alignas(32) ensures the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // One-sided read: read data from the peer src_win to the local dst_win.
    ain.get(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES, ubuf);
    // Wait for all peer channel communication tasks in the team to complete.
    ain.flush(team);
}
```
