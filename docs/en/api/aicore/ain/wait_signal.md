# wait_signal

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:16:45.360Z pushedAt=2026-12-23T09:31:20.150Z nl=2 -->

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

Blocks and waits until the local signal value of the local rank reaches the specified threshold.

`wait_signal` resolves the signal address corresponding to the local rank based on `team`, `signal_window`, and `signal_offset`, and repeatedly reads the signal value masked to the low `bits` until the value is greater than or equal to `least`.

## Prototype

```cpp
__aicore__ inline void wait_signal(
    HcommTeamHandle team,
    HcclCommSymWindow signal_window,
    size_t signal_offset,
    uint64_t least,
    uint32_t bits = 64,
    ain_memory_order order = AIN_MEMORY_ORDER_RELAX) const;
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `team` | Input | Handle of the communication team. |
| `signal_window` | Input | Handle of the symmetric window where the signal resides. |
| `signal_offset` | Input | Byte offset of the signal within the symmetric window. |
| `least` | Input | Threshold to wait for. |
| `bits` | Input | Number of low-order bits to compare, ranging from 1 to 64, defaulting to **64**. |
| `order` | Input | Memory order for signal waiting, defaulting to `AIN_MEMORY_ORDER_RELAX`. |

## Return Value

None.

## Constraints

- The host side shall create the team and register the symmetric window containing the signal before the call.
- `team` and `signal_window` must be valid device-side handles.
- The address corresponding to `signal_offset` must fall within the registered memory range of the signal at the symmetric window of the local rank.
- The signal address shall be prepared according to `uint64_t` access requirements.
- `bits` is used to generate the low-order mask. Valid range: 1-64. When `bits` is 64, the complete 64-bit signal value is compared.
- `least` must be representable by the low `bits`: when `bits < 64`, `least` must not be greater than `2^bits - 1`.
- Currently, only `AIN_MEMORY_ORDER_RELAX` is supported. This memory order only guarantees signal atomic read/write and threshold checking, and does not guarantee the memory order for ordinary data accesses before and after signal operations.
- `wait_signal` keeps polling until the condition is satisfied. The caller must ensure that the remote side will update this signal to avoid permanent kernel waiting.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the wait_signal API.

```cpp
// Initialize the UBuf (Unified Buffer) workspace size: must not be less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_wait_signal_kernel(
    GM_ADDR team, GM_ADDR signal_window, uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace. alignas(32) guarantees that the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Expected signal threshold.
    uint64_t expect_value = 1U;
    // Send a signal to the peer. The peer signal value is atomically incremented by 1.
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);
    // Wait for the communication tasks of all peer channels in the team to complete.
    ain.flush(team);
    // Block until the local signal value reaches the threshold: signal value >= expect_value.
    ain.wait_signal(team, signal_window, 0U, expect_value);
}
```
