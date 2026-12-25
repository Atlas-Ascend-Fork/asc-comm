# ain

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:09:11.857Z pushedAt=2026-12-23T09:31:20.143Z nl=2 -->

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

`asc::ain` is an AI Core-side one-way communication API template that provides one-way communication and synchronization capabilities such as `put`/`get`/`signal`/`flush`. `ain` resolves the communication channel and communication memory address based on the communication group team, the peer rank, and the symmetric window handle, so the kernel side does not need to directly maintain remote addresses. Here, team is the communication group created on the Host side, rank is the node number within the communication domain, and the symmetric window is a symmetric memory window registered by all ranks in the communication with the same address and size. One-way tasks access the peer memory based on the window handle and offset.

## Prototype

```cpp
template <unsigned comm_engine_mask = AIN_MASK_DEFAULT>
class ain;
```

Constructor:

```cpp
__aicore__ inline ain(uint32_t context_index = 0);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `comm_engine_mask` | Communication engine selection mask. Default value: `AIN_MASK_DEFAULT`, which corresponds to the AIV (AI Vector) communication engine. Currently only AIV is supported; other communication engines are not supported. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `context_index` | Input | Communication context index, defaulting to **0**. |

## Constraints

- The host side shall create the team and register symmetric windows before the call.
- The passed `HcommTeamHandle` and `HcclCommSymWindow` must be valid device-side handles.
- Currently, only the UB_CTP protocol is supported.
- [put](./put.md), [put_value](./put_value.md), [get](./get.md), and [signal](./signal.md) internally initialize the underlying asccomm component (point-to-point communication engine; see [asccomm](../asccomm/asccomm.md)). A valid `ain_descriptor_ubuf` must be provided when calling them.
- When `AIN_COMMIT_DELAYED` is used, the accumulated tasks must be submitted through `AIN_COMMIT_IMMED` before the underlying SQ (Send Queue) overflows. The total number of task slots occupied by the accumulated tasks must not exceed the task submission capacity of the channel, that is, the SQ depth sqDepth; otherwise, subsequent tasks will fail due to SQ overflow. Then, wait for completion through `flush` to reclaim the completion records. `put`/`put_value`/`get` each occupy one task slot. When `put`/`put_value` are configured with the `ain_signal_inc`/`ain_signal_add` remote action, two additional task slots are appended (three in total). `signal` occupies two task slots.
- In the batch submission scenario (multiple `AIN_COMMIT_DELAYED` calls followed by a final `AIN_COMMIT_IMMED`), only the final submission should generate a CQE (Completion Queue Entry). Set the `cqe` field in the `config` of intermediate tasks to 0 and that of the final task to 1. By default, the `cqe` of `URMA_DEFAULT_CFG`/`URMA_INLINE_CFG` (URMA, Unified Remote Memory Access) is 1, so each task generates a CQE if the configuration is not adjusted.

## Examples

The following shows an example of calling the **ain** API. For the complete sample, see [01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README_en.md).

```cpp
// Data size transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UBuf (Unified Buffer) workspace size: it must not be less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_put_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win,
    uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace. alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // One-way write: write the local src_win data to the peer dst_win.
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    // Wait for the communication tasks of all peer channels in the team to complete.
    ain.flush(team);
}
```
