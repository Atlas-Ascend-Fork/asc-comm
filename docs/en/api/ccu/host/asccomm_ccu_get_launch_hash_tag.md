# asccomm_ccu_get_launch_hash_tag

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:49:49.364Z pushedAt=2026-12-23T09:31:20.247Z nl=2 -->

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

Hashes an arbitrary tag string into `uint64_t`, and returns 0 when `nullptr` is passed. The return value is used as the value of the `binary_cache_tag` field in the Kernel launch configuration `asccomm_ccu_schd`. For details, see the kernel function section in [CCU Programming Model](../../../guide/programming_model/ccu_programming.md).

## Prototype

```c
uint64_t asccomm_ccu_get_launch_hash_tag(const char *tag);
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| tag | Input | Pointer to a tag string with arbitrary content. To avoid handle error reuse, the tag must be unique. See Constraints. |

## Return Value

| Scenario | Return Value |
| --- | --- |
| `tag` is not null | Hash value of the tag string (`uint64_t`). The same string returns the same value. After it is filled into `binary_cache_tag`, the Kernel handle cache is enabled. |
| `tag == nullptr` | 0, indicating that the Kernel handle cache is not enabled. |

## Constraints

- The same label must correspond to the same kernel: after a cache hit, the kernel function body is no longer executed, so different kernels sharing the same label (on the same instance and the same die) will reuse an incorrect handle.
- When multiple ranks share a process or a CCU instance, the label must include a distinguishing dimension such as rank to prevent kernels of different ranks from being incorrectly reused.

## Examples

```cpp
// Generate the tag based on rankId to ensure that the tag is unique for each rank.
uint32_t rankId = 0; // rankId is the number of the current rank in the communication domain.
const std::string launchTag = "CcuAllGatherMesh1DMem2MemKernel_rank_" + std::to_string(rankId);
uint64_t tag = asccomm_ccu_get_launch_hash_tag(launchTag.c_str());
```
