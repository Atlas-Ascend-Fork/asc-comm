# event_wait

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:43:31.697Z pushedAt=2026-12-23T09:31:20.237Z nl=2 -->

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

Blocks and waits for the `event` flag bits corresponding to `mask` in the local synchronization register until all of them are set to **1**, then continues execution and automatically clears these flag bits. These flag bits are set by [event_record](event_record.md) or the [data movement API](../data_movement/README.md) in the same kernel.

> [!NOTE] Note
> After each successful wait by `event_wait`, the corresponding flag bits are automatically cleared. To wait for the same flag bits again, they must be set again by the producer side first. Different flag bits of the same `event` are independent of each other; setting and waiting for each does not affect the others.

## Prototype

```cpp
namespace asc {
namespace ccu {
ccu_result event_wait(event e, uint16_t mask = 1);
} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| e | Input | Local event object, corresponding to an event slot in the synchronization register. A virtual handle is automatically requested during default construction, and physical resources are uniformly allocated during the translation phase. |
| mask | Input | 16-bit event mask that specifies the `event` flag bits to wait for. The default value is `1`, that is, bit0. Waiting for multiple bits is supported, for example, `mask = 0x3` means waiting for both bit0 and bit1 to be set. |

## Return Value

`ccu_result`: Returns `ccu_result::CCU_SUCCESS` on success; otherwise, returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the Kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `e` handle is not created in the current kernel. |

> [!NOTE] Note
> This API does not validate parameter values at the call site and does not return `ccu_result::CCU_E_PARA`.

## Constraints

- `event_wait` can be called inside the loop body of a hardware loop.
- Before calling this API, the corresponding flag bits must have been set. They can be set automatically by the [data movement API](../data_movement/README.md) when the data movement is complete, or explicitly by calling [event_record](event_record.md); otherwise, this API blocks permanently, causing a hardware-level deadlock.
- The `mask` of this API must be consistent with the `mask` passed by the producer side; otherwise, the signal will never be received.
- `mask` must not be `0x0`, and flags are limited to bit0 to bit15: `0x0` contains no flags, sets no flag, and waits for no signal, so it is invalid input. When more than 16 flags are required, they must be split across multiple `event` objects for setting and waiting separately. The caller must ensure this constraint.

## Examples

```cpp
// For simplicity, return value reception and error handling are omitted.
using namespace asc::ccu;

// Scenario: wait for the local on-chip memory to on-chip memory copy to complete before continuing.
// In the CCU kernel function body.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    local_addr src, dst;
    variable len;
    event evt;

    // Initiate an asynchronous copy. The hardware automatically sets the flag corresponding to mask in evt to 1 when the copy completes.
    local_copy(dst, src, len, evt, 0x1);

    // Blocking wait for the copy to complete.
    event_wait(evt, 0x1);

    // The data pointed to by dst can then be safely used.
    return;
}
```
