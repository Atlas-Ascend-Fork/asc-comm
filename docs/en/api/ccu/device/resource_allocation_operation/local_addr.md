# local_addr

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:37:13.540Z pushedAt=2026-12-23T09:31:20.234Z nl=2 -->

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

`ccu::local_addr` is a C++ wrapper class for the local on-chip memory address within a CCU kernel. It is a composite object of "address (`address`) + token (`variable`)".

- Allocation upon construction: The default constructor requests two virtual handles, `address` and `variable`, at once, which are used for `addr` and `token` respectively.
- No release upon destruction: Hardware resources are not released upon destruction. Physical resources are managed uniformly over the CCU instance lifecycle, and the virtual handle becomes invalid after translation.

> [!NOTE] Note
> Resource allocation follows a two-phase "virtual first, physical later" model: the `local_addr()` constructor only produces virtual handles, while the actual physical resources are allocated uniformly during the translation period.

The CCU hardware does not accept process virtual addresses. Accessing on-chip memory requires the token converted by [`HcommCcuGetMemToken`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/control_plane_api/ccu_kernel_launch_execution/HcommCcuGetMemToken.md). The `addr` field of `local_addr` stores a physical address or a tokenized VA (Virtual Address), and the `token` field stores the supporting security token value.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
class local_addr final {
public:
    local_addr();                        // Default constructor, which requests two virtual handles, address and variable, at once.

    address addr;                        // Local on-chip memory address field (address register).
    variable token;                      // Security token field (general-purpose register).
    ccu_local_addr_handle handle{0};     // Compound handle.
};
} // namespace ccu
} // namespace asc
```

## Constructor Description

- Default constructor

    Use `local_addr la;` to request two virtual handles, `address` and `variable`, and write back the three handles `la.handle`, `la.addr.handle`, and `la.token.handle`.

## Parameters

The parameters of the `local_addr` class are described as follows:

| Parameter | Type | Description |
| --- | --- | --- |
| `addr` | `address` | Local on-chip memory address. Assign a value through `la.addr = imm` (immediate value) or `la.addr = var` (variable). For operator semantics, see [address](address.md). |
| `token` | `variable` | Security token value. Obtain it on the host side by calling [`HcommCcuGetMemToken`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/control_plane_api/ccu_kernel_launch_execution/HcommCcuGetMemToken.md), pass it into the kernel through `kernelArg` or `taskArgs`+`load_arg`, and then assign it to `la.token`. For operator semantics, see [variable](variable.md). |

## Constraints

> [!CAUTION] Caution
> `token` is security information. It must not be printed in host or device logs, and must not be passed across ranks in plaintext.

- It can only be constructed within the kernel function body. When constructed outside the kernel function body, an exception carrying `ccu_result::CCU_E_PTR` is thrown.
- The default constructor only requests virtual handles and always succeeds within the kernel function body without throwing an exception. When the `address`/`variable` physical resources are insufficient, <<<>>> performs unified validation and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing at construction time.
- The copy/move constructors only copy the three fields `handle`, `addr.handle`, and `token.handle`, and do not request new `address`/`variable`; after `local_addr l2 = l1;`, the two objects point to the same set of registers. In contrast, `operator=(const local_addr&)` emits two device-side register assignment instructions (moving the values of `other.addr` and `other.token` over), so the two have asymmetric semantics.
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- Do not separately call `address()`/`variable()` on the embedded `addr`/`token` fields to construct new objects — `local_addr()` has already completed the allocation of all subfields at once.
- The `addr` field must be assigned a physical address accessible to the CCU or a tokenized VA. Passing a process virtual address that has not been tokenized directly will trigger a driver error.
- `token` usually comes from the host-side [`HcommCcuGetMemToken`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/control_plane_api/ccu_kernel_launch_execution/HcommCcuGetMemToken.md) call, and must be paired with `addr`; it cannot be mixed with the peer token.

## Examples

```cpp
using namespace asc::ccu;

// User-defined kernel argument structure, filled on the host side and passed in through kernelArg.
// (src_addr is the local on-chip memory address, and src_token is obtained by the host through the HcommCcuGetMemToken conversion.)
struct my_kernel_arg {
    uint64_t src_addr;   // Local on-chip memory address.
    uint64_t src_token;  // Supporting security token.
};

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {  // arg is void*, pointing to my_kernel_arg passed in by the host.
    auto* params = static_cast<my_kernel_arg*>(arg);

    local_addr src;
    // Method 1: Assign from kernelArg (fixed as an immediate value during the translation period).
    src.addr = params->src_addr;
    src.token = params->src_token;

    // Method 2: Inject through taskArgs during the execution period (more flexible).
    variable addrVar, tokenVar;
    load_arg(addrVar, 0);    // taskArgs[0] is the address.
    load_arg(tokenVar, 1);   // taskArgs[1] is the token.
    local_addr src2;
    src2.addr = addrVar;    // Dynamic address during the execution period.
    src2.token = tokenVar;

    return;
}
```
