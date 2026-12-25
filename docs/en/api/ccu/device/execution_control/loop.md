# loop

<!-- md-trans-meta sourceCommit=839bfcdfccdfd3cec07d97848421a8e2054c7089 translatedAt=2026-12-22T08:30:08.732Z pushedAt=2026-12-23T09:31:20.227Z nl=2 -->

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

`ccu::loop` is a hardware loop class within the CCU kernel, used to describe a piece of copy logic that needs to be executed repeatedly.

Only one copy of the loop body instructions is recorded. During the execution phase, the hardware **LoopEngine** automatically iterates the execution, updating the address, buffer, and event according to the configured offset in each round, without the need to manually write address increments or counter updates inside the loop body. Therefore, it is suitable for scenarios with a large number of iterations of the same structure and only local move type operations inside the loop body, with low instruction overhead.

> [!NOTE] Note
> Creating a `ccu::loop` object only records the loop body as instructions; it does not iterate during the execution phase. You must add the `loop` to [`ccu::loop_group`](loop_group.md) so that the hardware iterates according to the configuration during the execution phase.

## Class Declaration

```cpp
namespace asc {
namespace ccu {

class loop {
public:
    // config-based: The iteration parameter is fixed at translation time.
    loop(const ccu_loop_config &loop_cfg, const func &func);

    // var-based: The iteration parameter is determined by the variable value during the execution phase.
    loop(variable &loop_cfg, const func &func);
};

} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| loop_cfg | Input | Loop configuration.<br>&bull;config-based: Type is [`ccu_loop_config`](#loop-cfg-config-based).<br>&bull;var-based: Type is [ccu::variable](#loop-cfg-var-based). |
| func | Input | Loop body of the loop, of type [func](func.md), consisting of a C++ lambda with no input parameters. The lambda executes once immediately upon construction, and the API calls within it are recorded as loop body instructions. |

### config-based: `ccu_loop_config`<a id="loop-cfg-config-based"></a>

Fields of the `loop_cfg` type constructed in config-based mode:

| Field | Type | Description |
| --- | --- | --- |
| `header` | `ccu_cfg_header` | ccu_cfg_header is a POD structure with version information. It is filled in and verified by the framework in a unified manner, and the user does not need to fill it in. |
| `addr_offset` | `uint64_t` | Number of bytes by which `address` is automatically offset in each iteration. |
| `iter_num` | `uint64_t` | Total number of iterations. |
| `reserved` | `uint64_t[4]` | Reserved field. The user does not need to fill it in. |

### var-based: `ccu::variable`<a id="loop-cfg-var-based"></a>

The `loop_cfg` constructed in var-based mode has 64 bits, defined by bit fields as follows:

| Bit Field | Description |
| --- | --- |
| [12:0] | Number of loop iterations. |
| [44:13] | Address offset of data transfer type instructions. Each iteration progresses according to this value: operation address = address register value + [44:13] × current round. |
| [52:45] | LoopEngine ID. The user must fill in `0`; the system automatically assigns and fills it in during the execution phase. |

## Return Value

None. If construction fails, an exception is thrown and uniformly caught by `<<<>>>`.

## Constraints

- The lambda of the loop body must have no input parameter. If it has an input parameter, `<<<>>>` throws the exception `ccu_result::CCU_E_PARA`.
- The loop count must be greater than 0; otherwise, the hardware exhibits undefined behavior. The caller must ensure this constraint.
- After construction is complete, no more content can be appended to this loop.
- The loop body **can only contain data move type instructions (`local_copy`, `read`, `write`, `read_reduce`, `write_reduce`, `local_reduce`, etc.) and wait type instructions (`event_wait`, `notify_wait`)**, and other APIs are not supported. The specific prohibited list is as follows:
  - [event_record](../synchronization/event_record.md), [local_notify_record](../synchronization/local_notify_record.md), [notify_record](../synchronization/notify_record.md), and [write_variable_with_notify](../synchronization/write_variable_with_notify.md) cannot be called. When called, they return `ccu_result::CCU_E_NOT_SUPPORT`.
  - [call_func](call_func.md) cannot be called. When called, it throws an exception (error code `ccu_result::CCU_E_INTERNAL`).
  - Software branch macros such as [CCU_IF](CCU_IF.md) cannot be used. The code does not report an error, but the hardware exhibits undefined behavior.
- `ccu::loop` must be added to a `ccu::loop_group` to issue hardware loop instructions. Do not use it alone. For details, see [Function Description](#function-description).
- A `ccu::loop` object cannot be added to a `ccu::loop_group` repeatedly.
- For var-based construction, you must ensure that the value of the `variable` in `loop_cfg` during the execution phase meets expectations: [12:0] is the expected loop count, [44:13] is the expected address offset in each round, and [52:45] is reserved as `0` (automatically assigned by the system). If the value does not meet expectations, the iteration count and address progression will be disordered, and the behavior is undefined.
- Both config-based and var-based construction generate configuration-related internal instructions at translation time. When immediate value parameters (config-based) are used, the configuration parameter is fixed into the instruction at translation time and does not consume additional `variable` resources. For var-based construction, the configuration parameter is passed through `variable` and occupies general-purpose registers at translation time.
- Before creating a Loop and a LoopGroup, you must calculate and reserve the resources to be used (`variable`, `event`, `ccu_buffer`, `address`) in advance to avoid resource overflow. After the LoopGroup copies the Loop according to the offset, the resources used by each copy must not conflict (see the offset configuration in [loop_group](loop_group.md)).

## Examples

```cpp
using namespace asc::ccu;

// Scenario: Move four consecutive 4KB data blocks from on-chip memory to the CCU Buffer in sequence.
// The hardware Loop updates the address according to addr_offset in each round, without the need to manually write address increments.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable r1, numA, numB;
    numA = 10;
    numB = 20;

    // Define the loop body: a lambda with no input parameter.
    func body([&] {
        r1 = numA + numB;   // Perform addition in each round.
    });

    // config-based: Fixed four iterations, with the address offset by 4096 bytes in each round.
    ccu_loop_config cfg;
    cfg.addr_offset = 4096;
    cfg.iter_num = 4;
    loop l(cfg, body);   // The loop body is recorded immediately at construction, but the hardware loop instruction is not delivered yet.

    // Key: The loop must be added to the LoopGroup to actually deliver the loop instruction.
    ccu_loop_group_config grp_cfg{};   // For a single-Loop scenario, set all fields to 0.
    loop_group g(grp_cfg, /*max_loop_num=*/1, {l});

    return;
}
```
