# local_copy

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:18:03.336Z pushedAt=2026-12-23T09:31:20.217Z nl=2 -->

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

The header file is: `#include <ccu/ccu_api/asc_ccu.h>`

Supports asynchronous data copy between local on-chip memory and local CCU Buffer. The data remains unchanged during transfer, and the hardware automatically sets the flag bit corresponding to `mask` in `evt` to 1 when the copy is complete.

The supported data paths are:

- Local on-chip memory -> local on-chip memory
- Local on-chip memory -> local CCU Buffer
- Local CCU Buffer -> local on-chip memory

> [!NOTE] Note
> The automatic flag setting upon movement completion is equivalent to an implicit [event_record](../synchronization/event_record.md), so no explicit call is required.

## Prototype

- Local on-chip memory -> local on-chip memory

    ```cpp
    ccu_result local_copy(local_addr dst, local_addr src, variable len,
                        event evt, uint16_t mask = 1);
    ```

- Local on-chip memory -> local CCU Buffer

    ```cpp
    ccu_result local_copy(ccu_buffer dst, local_addr src, variable len,
                        event evt, uint16_t mask = 1);
    ```

- Local CCU Buffer -> local on-chip memory

    ```cpp
    ccu_result local_copy(local_addr dst, ccu_buffer src, variable len,
                        event evt, uint16_t mask = 1);
    ```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| dst | Input | Destination address. Data is written to the memory it points to.<br>&bull;Local on-chip memory -> local on-chip memory, local CCU Buffer -> local on-chip memory: type is `local_addr`.<br>&bull;Local on-chip memory -> local CCU Buffer: type is `ccu_buffer`. |
| src | Input | Source address.<br>&bull;Local on-chip memory -> local on-chip memory, local on-chip memory -> local CCU Buffer: type is `local_addr`.<br>&bull;Local CCU Buffer -> local on-chip memory: type is `ccu_buffer`. |
| len | Input | Number of bytes to copy. The type is `variable`, and the actual value is taken from the corresponding general-purpose register at execution time. |
| evt | Input | Completion event object. When the hardware movement completes, the flag bit corresponding to `mask` in `evt` is automatically set to 1. The downstream calls `event_wait(evt, mask)` to wait. |
| mask | Input | 16-bit event mask, specifying which flags of `evt` are set when the hardware completes. The default value is `1`, which sets only bit0. Different bits of the same `event` object are independent of each other and can carry multiple pairs. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; otherwise, returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `dst`/`src`/`len`/`evt` handle is not created in the current kernel. |

## Constraints

- `len` must be greater than 0; otherwise, the hardware exhibits undefined behavior. The caller must ensure this constraint.
- The address ranges of `dst` and `src` must not overlap; otherwise, the hardware exhibits undefined behavior.
- When the source or destination is `ccu_buffer`, `len` must not exceed the size of a single `ccu_buffer` slice (4096 bytes). The caller must guarantee this upper limit; otherwise, the hardware exhibits undefined behavior.
- This API is asynchronous. You must wait for the movement to complete by calling `event_wait(evt, mask)` before accessing the destination memory.
- `mask` cannot be `0x0`, and the flags are limited to bit0 to bit15: `0x0` contains no flag, sets no flag, and waits for no signal, so it is invalid input; when more than 16 flags are required, they must be split across multiple `event` objects for setting and waiting separately. The caller must ensure this constraint.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// Scenario 1: local on-chip memory -> local on-chip memory copy.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    local_addr src, dst;
    variable len;
    event evt;

    local_copy(dst, src, len, evt);    // mask defaults to 0x1.
    event_wait(evt);
    return;
}

// Scenario 2: local on-chip memory -> local CCU Buffer copy.
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    ccu_buffer buf;
    local_addr src;
    variable len;
    event evt;

    local_copy(buf, src, len, evt);
    event_wait(evt);
    return;
}

// Scenario 3: local CCU Buffer -> local on-chip memory copy.
__ccu_host__ void my_kernel3(ccu_kernel_arg arg) {
    local_addr dst;
    ccu_buffer buf;
    variable len;
    event evt;

    local_copy(dst, buf, len, evt);
    event_wait(evt);
    return;
}
```
