# ccu_event_handle

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:11:24.214Z pushedAt=2026-12-23T09:31:20.208Z nl=2 -->

## Function Description

The header file is: `#include <ccu/ccu_api/asc_ccu.h>`

`ccu_event_handle` is the handle type (`uint64_t`) related to CCU events. The same type has two usages in different scenarios, which cannot be mixed:

| Purpose | Source | Usage |
| --- | --- | --- |
| Reserved handle | Returned after the Host side calls `asccomm_ccu_event_reserved` to reserve a segment of physical event slots from the CCU instance resource pool | Passed to `asccomm_ccu_event_get_addr` to query the address of resources within the reservation segment, or passed into the Kernel through `kernelArg` for the reservation construction of [event](../device/resource_allocation_operation/event.md) and the reservation construction binding of [array\<event\>](../device/resource_allocation_operation/array.md) |
| Virtual handle in kernel | Produced by resource creation APIs such as the default construction of `event` in the Kernel function body | Used as the `handle` member of `event`, participating only with the `event` object in data-plane synchronization and data movement APIs within the same Kernel; the handle becomes invalid after translation completes |

## Type Definition

`ccu_event_handle` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef uint64_t ccu_event_handle;
```

## Constraints

- The reserved handle cannot be used as the `handle` member of `event`, and the virtual handle in the Kernel cannot be passed to `asccomm_ccu_event_reserved`/`asccomm_ccu_event_get_addr`. The number spaces of the two handles are independent of each other: reservation construction generates a new virtual handle in the Kernel (not the reserved handle itself). The reserved handle is used only in the Host-side resource allocation/address query APIs and in reservation construction within the Kernel, and cannot be used as the `handle` member.
- Do not save or compare the `handle` value outside the Kernel; the handle becomes invalid after translation is complete.

## Examples

```cpp
// Host side: Reserve event slots and pass the handle.
// To simplify the example, error handling is omitted; insHandle and ccuDieId are existing variables in the user context.
// (Obtained from CCU instance query and die number acquisition, respectively.)
ccu_event_handle eventHandle = 0;
asccomm_ccu_event_reserved(insHandle, ccuDieId, 2, &eventHandle);
uint64_t va = 0;
asccomm_ccu_event_get_addr(eventHandle, 0, &va);  // Query the address of slot 0 within the reservation segment.
// Put the reserved handle and the count into kernelArg and pass them into the kernel.
struct my_kernel_arg {
    ccu_event_handle event_handle;
    uint32_t event_num;
};
auto kernelArg = std::make_shared<my_kernel_arg>();
kernelArg->event_handle = eventHandle;
kernelArg->event_num = 2;
```

```cpp
// Kernel side: Use the reserved handle to bind slots within the reservation segment (to simplify the example, error handling is omitted).
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto* args = static_cast<my_kernel_arg*>(arg);

    ccu::array<ccu::event> events(args->event_handle, args->event_num);  // Reservation construction of array<event>.
    ccu::event reservedEvent(args->event_handle, 1);                     // Single-object reservation construction, binding slot 1.
    return;
}
```
