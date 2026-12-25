# ain_barrier_session

<!-- md-trans-meta sourceCommit=cd8fa846bdd401cbc4c79b103b32da828a21ced1 translatedAt=2026-12-22T07:09:07.001Z pushedAt=2026-12-23T09:31:20.142Z nl=2 -->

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

Header file path: `"ain/ain.h"`.

`asc::ain_barrier_session` is a barrier synchronization session within a communication team on the AI Core side. It binds the [ain](./ain.md) instance, the communication team, and the barrier resource index during construction, and performs barrier synchronization within the communication team when [sync](./sync.md) is called.

## Prototype

```cpp
template <unsigned comm_engine_mask = AIN_MASK_DEFAULT>
class ain_barrier_session;
```

Constructor:

```cpp
__aicore__ inline ain_barrier_session(
    asc::ain<comm_engine_mask>* ain,
    HcommTeamHandle team,
    uint32_t index);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `comm_engine_mask` | Communication engine selection mask, defaulting to `AIN_MASK_DEFAULT`, which corresponds to the AIV (AI Vector, vector core) communication engine. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `ain` | Input | `ain` instance pointer. |
| `team` | Input | Handle of the communication team. |
| `index` | Input | Barrier resource index. Different indexes are used to isolate different barrier sessions. |

## Constraints

- The host side shall create the team and prepare the synchronization memory used by barrier before the call.
- `ain` must not be **nullptr**. `team` must be a valid device-side handle.
- `index` must correspond to an available barrier resource. Different concurrent barriers should use different `index` values for isolation.
- The `index` used when constructing `ain_barrier_session` must be consistent with the `context_index` of the input `ain` to ensure that the barrier session uses the corresponding communication context resources.
- Currently, only the UB_CTP protocol is supported.

## Examples

The following shows how to call the ain_barrier_session API. For the complete sample, see [01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README_en.md).

```cpp
// Initialize the UBuf (Unified Buffer) workspace size: it must be no less than 512B.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_barrier_sync_kernel(GM_ADDR team)
{
    // Prepare the UBuf workspace. alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};

    // Resource indexes of ain and ain_barrier_session.
    uint32_t index = 0U;
    // Create the ain object.
    asc::ain ain(index);
    // Create the ain_barrier_session object.
    asc::ain_barrier_session barrier_session(&ain, team, index);
    // Perform barrier synchronization within the team.
    barrier_session.sync(asc::AIN_MEMORY_ORDER_RELAX, ubuf);
}
```
