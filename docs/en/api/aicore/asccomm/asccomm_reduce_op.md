# asccomm_reduce_op

<!-- md-trans-meta sourceCommit=f34b37ec2d73b1c87479a0ab69a405eeed76bd83 translatedAt=2026-12-22T07:19:48.183Z pushedAt=2026-12-23T09:31:20.154Z nl=2 -->

## Function Description

Header file path: `"asccomm/asccomm_common.h"` (also available directly after including `"asccomm/asccomm.h"`).

Defines the reduction operator types for write reduction operations, used as the template parameter of [write_reduce_nbi](./write_reduce_nbi.md): reduces the local element and the corresponding element in the remote `dst` using the specified operator, then writes the result to the remote `dst`.

## Prototype

```cpp
enum class asccomm_reduce_op : uint32_t {
    MAX = 0x8U,
    MIN = 0x9U,
    SUM = 0xAU
};
```

## Member Description

**Table 1** asccomm_reduce_op member description

| Member | Value | Description |
| --- | --- | --- |
| `MAX` | 0x8 | Takes the maximum of the local element and the remote element. |
| `MIN` | 0x9 | Takes the minimum of the local element and the remote element. |
| `SUM` | 0xA | Sums the local element and the remote element. |
