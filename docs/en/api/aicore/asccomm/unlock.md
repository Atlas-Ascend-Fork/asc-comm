# unlock

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:31:45.610Z pushedAt=2026-12-23T09:31:20.166Z nl=2 -->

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

Releases a communication channel lock acquired by [lock](./lock.md).

## Prototype

```cpp
__aicore__ inline int32_t unlock(ChannelHandle channel);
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
| `0` | The lock was released successfully. |
| `-1` | The lock is not held (abnormal lock state). This value is also returned when `channel` is null or the address is not aligned under the RoCE protocol. |

Under the UB_CTP protocol, when `channel` is null or the address is not aligned, a Trap is triggered in debug mode and no error code is returned.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- Call `unlock` only after [lock](./lock.md) succeeds, and release the lock on the same AI Core that acquired it.
- Do not call `unlock` repeatedly for the same lock acquisition.
- Use this API only to synchronize AI Cores sharing the same channel on the same device.

## Examples

The following shows how to call the unlock API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [04_asccomm_roce_normal_write_read](../../../../../examples/aicore/asccomm/04_asccomm_roce_normal_write_read/README_en.md).

```cpp
// Size of data transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UB temporary workspace size: must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void unlock_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace. alignas(32) ensures the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Acquire the channel lock through Lock.
    asccomm.lock(channel);

    // Submit the communication task within the lock.
    asccomm.write_nbi(channel, remote_buffer, local_buffer, BYTES);

    // After the communication task completes, release the lock on the same AI Core that acquired it.
    asccomm.unlock(channel);
}
```
