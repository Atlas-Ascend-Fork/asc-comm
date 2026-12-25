# ccu_variable_handle

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:13:11.339Z pushedAt=2026-12-23T09:31:20.212Z nl=2 -->

## Function Description

The header file is: `#include <ccu/ccu_api/asc_ccu.h>`

`ccu_variable_handle` is the handle type (`uint64_t`) related to CCU variables. The same type has two kinds of usage in different scenarios, which cannot be mixed:

| Purpose | Source | Usage |
| --- | --- | --- |
| Reserved handle | Returned after the Host side calls `asccomm_ccu_variable_reserved` to reserve a segment of physical scalar registers from the CCU instance resource pool | Passed to `asccomm_ccu_variable_get_addr` to query the address of resources within the reservation segment, or passed into the Kernel through `kernelArg` for binding by the reservation constructor of [variable](../device/resource_allocation_operation/variable.md) and the reservation constructor of [array\<variable\>](../device/resource_allocation_operation/array.md) |
| Virtual handle in kernel | Produced by resource creation APIs such as the default constructor of `variable` in the Kernel function body | Serves as the `handle` member of `variable`, participating only in the data-plane API of the same Kernel together with the `variable` object; the handle becomes invalid after translation completes |

## Type Definition

`ccu_variable_handle` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef uint64_t ccu_variable_handle;
```

## Constraints

- The reserved handle cannot be used as the `handle` member of `variable`, and the virtual handle within the kernel cannot be passed to `asccomm_ccu_variable_reserved`/`asccomm_ccu_variable_get_addr` — the number spaces of the two kinds of handles are independent of each other: the reservation constructor generates a new virtual handle within the kernel (not the reserved handle itself). The reserved handle is used only in the Host-side resource allocation/address query APIs and in the reservation constructor within the kernel, and cannot be used as the `handle` member.
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation completes.

## Examples

```cpp
// Host side: reserve scalar registers and pass the handle.
// To simplify the example, error handling is omitted; insHandle and ccuDieId are existing variables in the user context.
// (obtained from CCU instance query and die number retrieval, respectively)
ccu_variable_handle varHandle = 0;
asccomm_ccu_variable_reserved(insHandle, ccuDieId, 10, &varHandle);
uint64_t va = 0;
asccomm_ccu_variable_get_addr(varHandle, 0, &va);  // Query the address of the 0th resource within the reservation segment.
// Put the reserved handle and the count into kernelArg and pass them into the kernel.
struct my_kernel_arg {
    ccu_variable_handle var_handle;
    uint32_t var_num;
};
auto kernelArg = std::make_shared<my_kernel_arg>();
kernelArg->var_handle = varHandle;
kernelArg->var_num = 10;
```

```cpp
// Kernel side: bind resources within the reservation segment using the reserved handle (to simplify the example, error handling is omitted).
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto* args = static_cast<my_kernel_arg*>(arg);

    ccu::array<ccu::variable> vars(args->var_handle, args->var_num);  // Reservation constructor of array<variable>.
    ccu::variable reservedVar(args->var_handle, 5);                   // Single-object reservation constructor, binding the 5th resource.
    return;
}
```
