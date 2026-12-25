# init

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:26:24.272Z pushedAt=2026-12-23T09:31:20.162Z nl=2 -->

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

Initializes the temporary workspace used by the normal `ChannelHandle` API.

The batch_handle call chain does not depend on `init`; its workspace is provided through [make_batch_handle](./make_batch_handle.md).

## Prototype

```cpp
__aicore__ inline int32_t init(__ubuf__ uint8_t* buff, uint32_t len);

```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `buff` | Input | Start address of the UB workspace provided by the caller (`__ubuf__ uint8_t*`). |
| `len` | Input | Buffer length, in bytes. |

## Return Value

**Table 2** Return values

| Return Value | Description |
| --- | --- |
| `0` | Initialization succeeded. |

When the API constraints are not met (for example, `buff` is not 32-byte aligned or `len` is less than 512 bytes), an error is reported through a debug-time assertion (Trap) instead of returning an error code.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- Uses `buff` as the temporary workspace required for assembling communication tasks. The current minimum workspace size is 512 bytes, and the start address must be 32-byte aligned.
- This API is used only in the normal `ChannelHandle` call chain. The batch_handle batch API does not need to call this API.

## Examples

The following shows an example of calling the init API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [01_asccomm_urma_write_read_nbi](../../../../../examples/aicore/asccomm/01_asccomm_urma_write_read_nbi/README_en.md).

```cpp
// Data transfer size of a single communication.
constexpr uint64_t BYTES = 1024U;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void init_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace; alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // After initialization, call the common API to submit communication tasks.
    asccomm.write_nbi(channel, remote_buffer, local_buffer, BYTES);

    // Block and wait for the submitted tasks on the channel to complete.
    asccomm.drain(channel);
}
```
