# event_record

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:41:49.346Z pushedAt=2026-12-23T09:31:20.237Z nl=2 -->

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

Explicitly sets the event flag bit corresponding to `mask` in the local synchronization register to **1**, indicating that the current operation or phase is complete, so that [event_wait](event_wait.md) within the same kernel can read the completion signal.

> [!NOTE] Note
> In most scenarios, you do not need to explicitly call this API. You need to call it explicitly only when no copy API is called at a certain position, for example, when the copy is skipped because the data volume is 0, or when a branch code segment contains only computation. In these cases, the corresponding bit in the local `event` is not automatically set, so you must call this API to set it; otherwise, the downstream `event_wait` blocks forever.

## Prototype

```cpp
namespace asc {
namespace ccu {
ccu_result event_record(event e, uint16_t mask = 1);
} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| e | Input | Local event object, corresponding to an event slot in the synchronization register. A virtual handle is automatically requested during default construction, and physical resources are uniformly allocated during the translation phase. |
| mask | Input | 16-bit event mask that specifies the `event` flag bit to set. The default value is `1`, that is, bit0. Different flag bits of the same `event` object are independent of each other and can be used separately for pairing multiple groups of `event_record` and `event_wait`. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; other values indicate failure.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the Kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `e` handle is not created in the current kernel. |
| `ccu_result::CCU_E_NOT_SUPPORT` | Calling this API inside the loop body of a hardware loop is not supported. |

> [!NOTE] Note
> This API does not validate parameter values at the call site and will not return `ccu_result::CCU_E_PARA`.

## Constraints

- This API cannot be called inside the loop body of a hardware loop; otherwise, `ccu_result::CCU_E_NOT_SUPPORT` is returned. The loop body is replicated into multiple copies for parallel execution, and each copy executes `event_record` once, making the set semantics ambiguous.
- After the bit is set, an [event_wait](event_wait.md) must consume the signal; otherwise, this set operation is not used.
- The `mask` of `event_record` and `event_wait` must be consistent; otherwise, `event_wait` never receives the signal.
- `mask` cannot be `0x0`, and the flag bits are limited to bit0 to bit15: `0x0` contains no flag bits, sets no flag, and waits for no signal, so it is invalid input; when more than 16 flag bits need to be occupied, they must be split across multiple `event` objects for setting and waiting respectively. This constraint must be guaranteed by the caller.

## Examples

```cpp
// For simplicity, return value reception and error handling are omitted.
using namespace asc::ccu;

// In the CCU kernel function body.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    event evt;

    // After performing some operations, manually mark bit0 as complete.
    event_record(evt, 0x1);

    // Downstream waits for bit0 to be set.
    event_wait(evt, 0x1);
    return;
}
```
