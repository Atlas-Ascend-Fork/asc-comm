# address

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:33:44.544Z pushedAt=2026-12-23T09:31:20.229Z nl=2 -->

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

`ccu::address` is a C++ wrapper class for the address register in the CCU kernel. It stores address values and supports assignment and addition operations.

- Allocation upon construction: the default constructor only requests a virtual handle.
- No release upon destruction: Hardware resources are not released upon destruction. Physical resources are managed uniformly over the CCU instance lifecycle, and the virtual handle becomes invalid after translation.
- Operators for device operations: The assignment and arithmetic operators describe operations executed on the device side. During execution time, they operate on the corresponding address register rather than being computed immediately on the host side.

> [!NOTE] Note
> Resource allocation follows a two-phase "virtual first, physical later" model: the `address()` constructor only produces a virtual handle, and the actual physical address register is allocated uniformly at translation time.

Unlike [`variable`](variable.md), which stores scalar values, `address` specifically stores address values, that is, physical addresses of on-chip memory. It carries device-side address values and cannot be dereferenced directly on the host side. A typical use is to add a base address and an offset to obtain a target address for data movement APIs.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
class address final {
public:
    // Default construction, allocating one address virtual handle.
    address();

    // Assignment operators
    void operator=(uint64_t immediate) const;                   // Assign an immediate address.
    void operator=(const variable& var) const;                  // Assign the value of variable to address.
    void operator=(const address& other) const;                 // Assignment between addresses.

    // Arithmetic operators
    void operator+=(const variable& var) const;                 // In-place addition of variable to address.
    void operator+=(const address& other) const;                // In-place addition of address to address.
    /*Internal expression object*/ operator+(const address& that) const;    // address+address
    /*Internal expression object*/ operator+(const variable& var) const;    // address+variable

    ccu_address_handle handle{0};                                 // Virtual handle
};
// variable + address (commutative law, global function)
/*Internal expression object*/ operator+(const variable& var, const address& addr);
} // namespace ccu
} // namespace asc
```

## Constructor Description

- Default constructor

    Use `address a;` to request one `address` virtual handle.

## Operator Description

### Assignment Operators

| Expression Syntax | Hardware Semantics |
| --- | --- |
| `addr = imm;` (`imm` is `uint64_t`) | `addr ← imm`. The address immediate value is fixed at translation time and cannot be changed at execution time. |
| `addr = var;` (`var` is `variable`) | `addr ← var`. Writes the value of variable at execution time to the address register, suitable for execution-time dynamic addresses. |
| `dst = src;` (`src` is `address`) | `dst ← src`. Register assignment between address objects. |

### Arithmetic Operators

| Expression Syntax | Hardware Semantics |
| --- | --- |
| `r = a + b;` (`a`/`b` are both `address`) | `r ← a + b`. |
| `r = addr + var;` / `r = var + addr;` | `r ← addr + var`. The two syntaxes have the same semantics (commutative law). |
| `addr += var;` (`var` is `variable`) | `addr ← addr + var` (in-place operation, saving one instruction compared with `addr = addr + var`). |
| `addr += other;` (`other` is `address`) | `addr ← addr + other`. |

## Constraints

- It can only be constructed inside a Kernel function body. When constructed outside a Kernel function body, an exception carrying `ccu_result::CCU_E_PTR` is thrown.
- Default construction only allocates a virtual handle, and it always succeeds without throwing an exception inside a Kernel function body. When `address` physical resources are insufficient, <<<>>> performs unified validation and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing an exception at construction.
- The copy/move constructors only copy the `handle` field and do not request a new `address`; after `address a2 = a1;`, both objects point to the same address register. `operator=(const address&)` issues a device-side register assignment instruction. To obtain an independent `address`, you must explicitly use the default constructor.
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- `address` cannot be assigned to `variable`, that is, the `variable = address` operation is not provided.
- Currently, only addition is supported. Subtraction, multiplication, and division are not supported.
- An immediate cannot directly participate in arithmetic (`addr + 0x100` is invalid). You must first assign the offset to a `variable` before using it in an operation.

## Examples

```cpp
using namespace asc::ccu;

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    address base, dst;
    variable offset, stride;

    // Assign an immediate address (translation-time fixation).
    base = 0x80000000ULL;

    // Assign the value of variable to address (execution-time dynamic address).
    // offset is injected through load_arg at dispatch.
    load_arg(offset, 0);
    dst = offset;         // dst ← offset (determined at execution time)

    // address + variable offset (two equivalent notations)
    stride = 4096;
    dst = base + stride;  // r = addr + var
    dst = stride + base;  // r = var + addr (equivalent)

    // In-place offset of address
    base += stride;        // base += 4096

    // address + address
    address result;
    result = base + dst;

    return;
}
```
