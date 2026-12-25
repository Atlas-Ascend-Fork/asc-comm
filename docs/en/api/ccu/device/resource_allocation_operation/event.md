# event

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:35:25.727Z pushedAt=2026-12-23T09:31:20.232Z nl=2 -->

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

The header file is `#include <ccu/ccu_api/asc_ccu.h>`.

`ccu::event` is a C++ wrapper class for synchronization register slots in the CCU kernel, used to mark the completion status of asynchronous operations (such as data transfers).

- Allocation upon construction: the default constructor only requests a virtual handle.
- No release upon destruction: Hardware resources are not released upon destruction. Physical resources are managed uniformly over the CCU instance lifecycle, and the virtual handle becomes invalid after translation.

> [!NOTE] Note
> Resource allocation uses a two-phase "virtual first, physical later" model: the `event()` constructor only produces a virtual handle, and the actual physical event slot is allocated uniformly during the translation phase.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
class event final {
public:
    // Default construction: request one event slot virtual handle.
    event();

    // Reserved construction: bind the index-th event slot reserved on the host side without requesting a new event slot.
    explicit event(ccu_event_handle acq_handle, uint32_t index = 0);

    ccu_event_handle handle{0};  // Virtual handle.
};
} // namespace ccu
} // namespace asc
```

## Constructor Description

- Default constructor

    Use `event e;` to request a virtual handle for one completion event slot.

- Reserved constructor

    The parameters of the reserved constructor are as follows:

    | Parameter | Input/Output | Description |
    | --- | --- | --- |
    | acq_handle | Input | Reserved handle, that is, the handle returned after the host side calls `asccomm_ccu_event_reserved` to carve out a segment of physical event slots from the instance resource pool in advance, which is passed into the kernel through `kernelArg`. Reserved handles of other resource types (such as `variable`) must not be passed in. |
    | index | Input | Index of the event slot to bind within the reserved segment. The default value is `0`, and the value range is `[0, num-1]` (`num` is the number of event slots reserved by `asccomm_ccu_event_reserved` on the host side). If the value is out of this range, a `ccu_result::CCU_E_PARA` exception is thrown. |

    Constructing multiple `event` objects with the same reserved handle and the same `index` makes them share the same physical event slot.

> [!NOTE] Note
> The `handle` value is allocated uniformly by the framework during the translation phase: default construction assigns numbers in ascending order of request. `handle` is only an internal identifier of the framework. Do not use value checks such as `handle != 0` to determine object validity; validity is determined by whether the construction is successful.

## Constraints

- Construction is allowed only within the kernel function body. If construction is performed outside the kernel function body, an exception carrying `ccu_result::CCU_E_PTR` is thrown.
- Default construction only requests a virtual handle and always succeeds within the kernel function body without throwing an exception. When physical event slot resources are insufficient, <<<>>> performs unified validation and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing an exception at construction time.
- The reserved constructor validates the reserved handle and `index`. If `index` is out of the reserved segment range (`[0, num-1]`, where `num` is the number of event slots reserved on the host side), a `ccu_result::CCU_E_PARA` exception is thrown.
- The copy/move constructors only copy the `handle` field and do not request a new event slot. After `event e2 = e1;`, the two objects are handles within the same kernel, and `event_record`/`event_wait` on either object operates on the same hardware status bit. To obtain an independent `event`, use the default constructor or [`array<event>`](array.md).
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- `event` has no `mask` field. `mask` is passed as a parameter in `event_record`/`event_wait` and data movement APIs, with a C++ default value of `1`. Different bits of the same `event` are independent of each other and can carry multiple pairs.

## Examples

```cpp
using namespace asc::ccu;

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    event evt;    // Request one event slot.

    // Use with the data movement API: when the hardware movement completes, the flag bit corresponding to the mask in evt is automatically set to 1.
    local_addr src, dst;
    variable len;
    local_copy(dst, src, len, evt);    // The mask defaults to 0x1.
    event_wait(evt);                    // Wait until bit0 is set to 1.

    return;
}
```
