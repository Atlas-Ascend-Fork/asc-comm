# read_signal

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:13:41.342Z pushedAt=2026-12-23T09:31:20.148Z nl=2 -->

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

Reads the local signal value of the local rank, and returns the value masked to the low-order width specified by `bits`.

`read_signal` resolves the signal address corresponding to the current rank based on `team`, `signal_window` and `signal_offset`, and reads the `uint64_t` signal value through a device-side read operation.

## Prototype

```cpp
__aicore__ inline uint64_t read_signal(
    HcommTeamHandle team,
    HcclCommSymWindow signal_window,
    size_t signal_offset,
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
| `bits` | Input | Number of low-order bits to read, ranging from 1 to 64, defaulting to **64**. |
| `order` | Input | Signal read memory order, defaulting to `AIN_MEMORY_ORDER_RELAX`. |

## Return Value

**Table 2** Return values

| Return Value | Description |
| --- | --- |
| `uint64_t` | Value obtained by masking the low `bits` of the local signal of this rank. |

## Constraints

- The host side shall create the team and register the symmetric window containing the signal before the call.
- `team` and `signal_window` must be valid device-side handles.
- The address corresponding to `signal_offset` must fall within the registered memory range of the signal at the symmetric window of the local rank.
- The signal address shall be prepared according to `uint64_t` access requirements.
- `bits` is used to generate the low-order mask. Valid range: 1-64. When `bits` is 64, the complete 64-bit signal value is read.
- Currently, only `AIN_MEMORY_ORDER_RELAX` is supported. This memory order only guarantees signal atomic read/write and threshold checking, and does not guarantee the memory order for ordinary data accesses before and after signal operations.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following is an example of calling the read_signal API.

```cpp
// Initialize the UBuf (Unified Buffer) workspace size: it must not be less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_read_signal_kernel(
    GM_ADDR team, GM_ADDR signal_window, uint32_t rank_num, uint32_t rank_id)
{
    // Prepare the UBuf workspace; alignas(32) guarantees that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // Create the ain object.
    asc::ain ain;
    // Peer rank_id.
    uint32_t peer = (rank_id + 1) % rank_num;
    // Perform an atomic increment operation on the remote signal, adding 1 per call.
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);
    // Expected signal threshold.
    uint64_t expect_val = 1U;
    // Block and wait for the signal.
    while(true) {
        // Read the local signal value.
        uint64_t signal_val = ain.read_signal(team, signal_window, 0U);
        // Block until the signal from the remote end is received: signal_val >= expect_val.
        if (signal_val >= expect_val) {
            break;
        }
    }
}
```
