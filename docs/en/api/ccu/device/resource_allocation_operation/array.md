# array

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:34:00.923Z pushedAt=2026-12-23T09:31:20.231Z nl=2 -->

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

`ccu::array<T>` is a C++ template class for batch holding of physically contiguous resources within a CCU kernel.

- Batch allocation on construction: `array(count)` requests `count` physically contiguous virtual handles at once.
- `array(acq_handle, count)` binds the first `count` resources reserved on the host side and does not request new physical resources.
- No release on destruction: The destructor does not release hardware resources; the virtual handle becomes invalid after translation completes, and the physical resource is managed and reclaimed uniformly over the lifecycle of the CCU instance.
- Move-only: copying is prohibited, while moving is allowed.

Physical contiguity is a precondition for certain APIs: the variable array batch form of [load](../arg_load_store/load.md)/[store](../arg_load_store/store.md) and the multi-ccu_buffer reduction of [local_reduce](../data_movement/local_reduce.md) (`2 ≤ count ≤ 8`) both require physically contiguous parameters, which must be requested through `ccu::array<T>`. Separately declared multiple objects are not guaranteed to be physically contiguous.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
template <typename T>  // T only supports variable, event, and ccu_buffer
class array final {
public:
    explicit array(uint32_t count);       // Construction is batch virtual allocation; count can be 0.
    // Binds the first count resources previously reserved on the Host side; available only for the variable/event specializations.
    array(typename ccu_array_traits<T>::handle_t acq_handle, uint32_t count);
    T& operator[](uint32_t i);            // Subscript access (no bounds checking).
    const T& operator[](uint32_t i) const;
    T* data();                             // Obtains the pointer to the first element (for passing to batch APIs that require a pointer parameter).
    const T* data() const;
    uint32_t size() const;                 // Returns the number of elements.
    // Copy prohibited; move allowed.
    array(const array&) = delete;
    array& operator=(const array&) = delete;
    array(array&& other) noexcept;
    array& operator=(array&& other) noexcept;
};
} // namespace ccu
} // namespace asc
```

## Parameters

Currently, only the following three specialized types are supported:

| Specialized Type | Resource Description |
| --- | --- |
| `array<variable>` | N physically contiguous scalar registers |
| `array<event>` | N physically contiguous event units |
| `array<ccu_buffer>` | N physically contiguous CCU Buffers |

## Constructor Description

- Batch construction

    | Construction Form | Description |
    | --- | --- |
    | `array<variable> vars(count);` | Requests `count` physically contiguous scalar register handles. |
    | `array<event> evts(count);` | Requests `count` physically contiguous event unit handles. |
    | `array<ccu_buffer> bufs(count);` | Requests `count` physically contiguous CCU Buffer handles. |

- Reserved constructor

    | Construction Form | Description |
    | --- | --- |
    | `array<variable> vars(acq_handle, count);` | Binds the first `count` scalar registers reserved on the host side and does not request new scalar registers. |
    | `array<event> evts(acq_handle, count);` | Binds the first `count` event units reserved on the host side and does not request new event units. |

    The type of the `acq_handle` parameter in the constructor must correspond to `T`:
    - `array<variable>` uses the reserved handle returned by `asccomm_ccu_variable_reserved`;
    - `array<event>` uses the reserved handle returned by `asccomm_ccu_event_reserved`.

    During construction, the resources with sequence numbers `0` to `count - 1` in the reserved segment are bound in order. Element `arr[i]` corresponds to the `i`-th resource in the reserved segment, in one-to-one correspondence with the `index` in `asccomm_ccu_variable_get_addr` and `asccomm_ccu_event_get_addr`.

## Member Function Description

| Function | Description |
| --- | --- |
| `arr[i]` | Returns the reference to the `i`-th element (starting from 0, without bounds checking). |
| `arr.data()` | Returns a pointer to the first element, used for passing to batch APIs that require a `T*` parameter. |
| `arr.size()` | Returns the `count` value at the time of allocation. |

## Constraints

- `array(count)` and `array(acq_handle, count)` can only be constructed inside the Kernel function body.
- `array(count)` always succeeds; when the resource pool cannot provide `count` physically contiguous resources, `<<<>>>` performs unified validation and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing at construction time.
- `array<T>` is specialized only for the three types `variable`, `event`, and `ccu_buffer`. Reserved construction is available only for `variable` and `event`. Instantiating other types or using reserved construction for them fails at compile time.
- `array(acq_handle, count)` validates the reserved handle and `count` when `count > 0`. If the parameters are invalid (for example, an invalid handle, or `count` exceeding the number of resources under the reserved handle), it throws an exception carrying `ccu_result::CCU_E_PARA`, which is caught by `<<<>>>` and returned as that error code, aborting the current compilation.
- `count` must not exceed the number of resources under the reserved handle. When `count` is 0, an empty `array` is constructed directly (`size() == 0`), with no resources bound and no validation of `acq_handle`.
- Multiple separately declared `variable`/`event`/`ccu_buffer` objects are not guaranteed to be physically contiguous and cannot be used with APIs that require physically contiguous resources (such as the variable array batch form of `load`/`store` and the multi-ccu_buffer `local_reduce`).
- Do not save the `handle` value of an element outside the kernel. The handle becomes invalid after translation is complete.

> [!NOTE] Note
> `load`/`store` performs a contiguity check on the variable array (returning `ccu_result::CCU_E_PARA` if it is not contiguous), whereas the multi-ccu_buffer path of `local_reduce` does not check whether the ccu_buffers are physically contiguous, so the caller must guarantee this. When multiple ccu_buffers are requested without using `ccu::array`, no error is reported immediately, but the runtime behavior is undefined.

## Examples

```cpp
using namespace asc::ccu;

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    // Batch-request 4 physically contiguous variables.
    array<variable> v_arr(4);

    // Batch-request 4 physically contiguous ccu_buffers.
    array<ccu_buffer> bufs(4);

    // Access a single element by subscript.
    v_arr[0] = 1024;    // Assign an immediate value to the 0-th variable.

    return;
}
```

Usage of binding resources reserved on the host side:

```cpp
using namespace asc::ccu;

// After the Host side reserves resources through asccomm_ccu_variable_reserved/asccomm_ccu_event_reserved,
// put the reserved handle and the number into kernelArg and pass them into the kernel.
struct my_kernel_arg {
    ccu_variable_handle acq_handle;
    uint32_t var_num;
    ccu_event_handle acq_event_handle;
    uint32_t event_num;
};

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto* args = static_cast<my_kernel_arg*>(arg);

    // Bind the var_num scalar registers previously reserved on the Host side, without requesting new scalar registers; the bound variables are used in the same way as
    // ordinary variables. Here, subscript access is demonstrated by assigning values one by one.
    array<variable> vars(args->acq_handle, args->var_num);
    for (uint32_t i = 0; i < vars.size(); i++) {
        vars[i] = i;
    }

    // Bind the event_num event units previously reserved on the Host side; this example performs event_record on the CCU side.
    array<event> events(args->acq_event_handle, args->event_num);
    for (uint32_t i = 0; i < events.size(); i++) {
        event_record(events[i]);
    }

    return;
}
```
