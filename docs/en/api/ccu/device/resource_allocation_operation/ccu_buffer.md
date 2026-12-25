# ccu_buffer

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:33:52.834Z pushedAt=2026-12-23T09:31:20.230Z nl=2 -->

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

`ccu::ccu_buffer` is a C++ wrapper class for the on-chip CCU Buffer within a CCU kernel. Each slice is fixed at 4096 bytes and is used to transfer data between on-chip memory and the peer, or as an operand for multi-ccu_buffer reduction in [local_reduce](../data_movement/local_reduce.md) (up to 8 ways at a time, allocated through `ccu::array<ccu_buffer>` to ensure physical contiguity).

- Allocation upon construction: the default constructor only requests a virtual handle.
- No release upon destruction: Hardware resources are not released upon destruction. Physical resources are managed uniformly over the CCU instance lifecycle, and the virtual handle becomes invalid after translation.

> [!NOTE] Note
> Resource allocation uses a two-phase "virtual first, physical later" model: `ccu_buffer()` construction only produces a virtual handle, and the actual physical CCU Buffer slices are allocated uniformly during the compilation phase.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
class ccu_buffer final {
public:
    ccu_buffer();                      // Default construction, allocating a virtual handle for one CCU Buffer slice.
    ccu_buffer_handle handle{0};       // Virtual handle.
};
} // namespace ccu
} // namespace asc
```

## Constructor Description

- Default constructor

    Use `ccu_buffer buf;` to request the virtual handle of one CCU Buffer slice.

## Constraints

- Can only be constructed within the Kernel function body; when constructed outside the Kernel function body, an exception carrying `ccu_result::CCU_E_PTR` is thrown.
- Default construction only allocates a virtual handle and always succeeds within the Kernel function body without throwing an exception; when CCU Buffer physical resources are insufficient, `<<<>>>` uniformly validates and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing at construction time.
- The copy/move constructors only copy the `handle` field and do not request a new CCU Buffer slice. After `ccu_buffer b2 = b1;`, both objects point to the same slice. To obtain an independent `ccu_buffer`, you must explicitly use the default constructor or use [`array<ccu_buffer>`](array.md).
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- Each `ccu_buffer` always represents a 4096-byte on-chip slice, and its size is not configurable.
- The `len` passed to APIs that operate on `ccu_buffer` (such as `local_copy` and `write`) must not exceed 4096 bytes. The caller must guarantee this upper limit; if it is exceeded, the hardware exhibits undefined behavior (such as data truncation or out-of-bounds access).

## Examples

```cpp
using namespace asc::ccu;

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    ccu_buffer buf;    // Allocate one 4KB CCU Buffer slice.
    local_addr src;
    variable len;
    event evt;

    // Copy on-chip memory data to the CCU Buffer.
    local_copy(buf, src, len, evt);
    event_wait(evt);

    return;
}
```
