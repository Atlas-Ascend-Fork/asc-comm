# lock

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:27:06.466Z pushedAt=2026-12-23T09:31:20.163Z nl=2 -->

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

Acquires the lock of a communication channel when multiple AI Cores share the same channel. With a valid `channel`, if the lock is already held, the call waits until the lock is acquired and does not fail due to lock contention.

## Prototype

```cpp
__aicore__ inline int32_t lock(ChannelHandle channel);
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `channel` | Input | Communication channel handle. |

## Return Value

**Table 2** Return values

| Return Value | Description |
| --- | --- |
| `0` | The lock is acquired successfully. On lock contention, the API spins and waits until the lock is acquired successfully. |
| `-1` | Under the RoCE protocol, `channel` is null or the address is not aligned. |

Under the UB_CTP protocol, when `channel` is null or the address is not aligned, a Trap is triggered in debug mode and no error code is returned. Lock contention will not return `-1`.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- The lock cannot be reentered. Do not call `lock` again for the same channel before releasing the lock.
- Every successful call to `lock` must be paired with [unlock](./unlock.md) on the same AI Core, including releasing the lock on error paths.
- Use this API only to synchronize AI Cores sharing the same channel on the same device.

## Examples

The following shows how to call the lock API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [04_asccomm_roce_normal_write_read](../../../../../examples/aicore/asccomm/04_asccomm_roce_normal_write_read/README_en.md).

```cpp
// Size of data transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void lock_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace. alignas(32) ensures that the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // When multiple AI Cores share the same channel, acquire the channel lock first.
    asccomm.lock(channel);

    // Submit the communication task after the lock is acquired successfully.
    asccomm.write_nbi(channel, remote_buffer, local_buffer, BYTES);

    // Even if the communication API returns failure, the successfully acquired lock must be released.
    asccomm.unlock(channel);
}
```
