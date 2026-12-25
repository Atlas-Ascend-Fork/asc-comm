# variable

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:40:32.917Z pushedAt=2026-12-23T09:31:20.236Z nl=2 -->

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

`ccu::variable` is a C++ wrapper class for general-purpose registers in a CCU kernel. It stores scalar values and supports assignment, addition, and comparison operations used by control-flow macros such as `CCU_IF`/`CCU_WHILE`/`CCU_DO`.

- Allocation upon construction: the default constructor only requests a virtual handle.
- No release upon destruction: Hardware resources are not released upon destruction. Physical resources are managed uniformly over the CCU instance lifecycle, and the virtual handle becomes invalid after translation.
- Operators for device operations: assignment and arithmetic operators describe operations executed on the device side. They operate on the corresponding registers at execution time, rather than being computed immediately on the host side.

> [!NOTE] Note
> Resource allocation uses a two-phase "virtual first, physical later" model: the `variable()` constructor only produces a virtual handle, and the actual physical scalar registers are allocated uniformly at translation time.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
class variable final {
public:
    // Default construction: allocate one scalar register virtual handle.
    variable();
    // Reservation construction: bind the index-th scalar register reserved on the host side, without allocating new scalar registers.
    explicit variable(ccu_variable_handle var_handle, uint32_t index = 0);

    // Assignment operators
    void operator=(uint64_t immediate) const;                    // Assign an immediate value.
    void operator=(const variable& other) const;                 // Assignment between variables.

    // Arithmetic operators
    void operator+=(const variable& other) const;                // In-place addition.
    /*Internal expression object*/ operator+(const variable& that) const;     // Addition (expression template).

    // Conditional operators
    cond_expr operator==(uint64_t immediate);                     // Produce a cond_expr.
    cond_expr operator!=(uint64_t immediate);                     // Produce a cond_expr.

    ccu_variable_handle handle{0};                                // Virtual handle.
};
} // namespace ccu
} // namespace asc
```

## Constructor Description

- Default constructor

    Use `variable v;` to request one scalar register virtual handle.

- Reserved constructor

    The parameters of the reserved constructor `variable v(var_handle, index);` are as follows:

    | Parameter | Input/Output | Description |
    | --- | --- | --- |
    | var_handle | Input | Reserved handle, which is returned after the host side calls `asccomm_ccu_variable_reserved` to pre-allocate a segment of physical scalar registers from the instance resource pool, and is passed into the kernel through `kernelArg`. |
    | index | Input | Sequence number of the scalar register to be bound within the reserved segment. The default value is `0`, and the value range is `[0, num-1]` (`num` is the number of scalar registers reserved by `asccomm_ccu_variable_reserved` on the host side). If the value is out of range, a `ccu_result::CCU_E_PARA` exception is thrown. |

    Constructing multiple `variable` objects with the same reserved handle and the same `index` makes them share the same physical scalar register.

## Operator Description

### Assignment Operators

| Expression Syntax | Hardware Semantics |
| --- | --- |
| `v = imm;` (`imm` is `uint64_t`) | `v ← imm`. The immediate value is fixed at translation time and cannot be changed at execution time. |
| `d = s;` (`s` is a `variable`) | `d ← s`. A device-side register assignment, not a host-side handle copy. |

### Arithmetic Operator

| Expression Syntax | Hardware Semantics |
| --- | --- |
| `r = a + b;` | `r ← a + b` (a single dual-source addition instruction). `operator+` returns an expression template object, which is consumed by `operator=` to generate one device-side addition without creating a temporary `variable`. |
| `r += b;` | `r ← r + b`. Semantically identical to `r = r + b`, with no temporary object. |

> [!CAUTION] Caution
> `r = a + b` uses an expression template (internal type) to avoid creating a temporary `variable` that would consume additional scalar registers. Do not store the result of `a + b` in an ordinary C++ variable; otherwise, the corresponding device-side operation will not be generated.

### Conditional Operator

| Expression Syntax | Return Type | Description |
| --- | --- | --- |
| `n == imm` | `cond_expr` | Produces a condition expression object without generating any device-side operation, for use by control-flow macros such as `CCU_IF`/`CCU_WHILE`/`CCU_DO`. |
| `n != imm` | `cond_expr` | Same as above. |

> [!CAUTION] Caution
> `cond_expr` can only be consumed by control-flow macros and cannot be used as a common C++ Boolean expression (for example, `if (n == 0)`). Placing it in a common `if` statement does not generate any CCU control flow, and the expression is discarded directly.

## Constraints

- Construction is allowed only inside the kernel function body; when constructed outside the kernel function body, an exception carrying `ccu_result::CCU_E_PTR` is thrown.
- Default construction only allocates virtual handles and always succeeds without throwing an exception inside the kernel function body; when physical scalar register resources are insufficient, <<<>>> performs unified validation and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing at construction.
- The reservation construction validates the reserved handle and `index`; when `index` is outside the reserved segment range (`[0, num-1]`, where `num` is the number of scalar registers reserved on the host side), a `ccu_result::CCU_E_PARA` exception is thrown.
- The copy/move constructors only copy the `handle` field and do not allocate a new scalar register. After `variable v2 = v1;`, the two objects are the same in-kernel handle; if an independent `variable` is required, use the default constructor or [`array<variable>`](array.md).
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- Currently only addition is supported; subtraction, multiplication, division, bitwise logic, and shift operations are not supported.
- Immediate values cannot directly participate in arithmetic; they must first be assigned to a `variable` before participating in operations: `one = 1; v = v + one`.

## Examples

```cpp
using namespace asc::ccu;

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable n, i, one, step;

    // Assign an immediate value (fixed at translation time).
    n = 100;
    i = 0;
    one = 1;
    step = 8;

    // Assignment between variables.
    variable cursor;
    cursor = i;           // cursor ← i

    // Arithmetic: expression template syntax (r = a + b), generating only one device-side addition.
    variable sum;
    sum = i + step;       // sum ← i + step

    // In-place addition.
    i += one;             // i ← i + one

    // Conditional operation (for use with control flow macros such as CCU_IF/CCU_WHILE).
    CCU_IF(n == 0) {
        // ...
    }

    return;
}
```
