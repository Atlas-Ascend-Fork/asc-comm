# buf_desc

<!-- md-trans-meta sourceCommit=f34b37ec2d73b1c87479a0ab69a405eeed76bd83 translatedAt=2026-12-22T07:23:02.171Z pushedAt=2026-12-23T09:31:20.158Z nl=2 -->

## Function Description

Header file path: `"asccomm/asccomm_common.h"` (also available directly after including `"asccomm/asccomm.h"`).

Describes a local GM (Global Memory) segment, used as the discrete memory segment description for batch multi-SGE APIs ([write_nbi](./write_nbi.md), [read_nbi](./read_nbi.md), [write_with_notify_nbi](./write_with_notify_nbi.md)): a single call describes multiple local discrete data segments through a `buf_desc` array to aggregate read/write of a contiguous memory segment on the remote end.

## Prototype

```cpp
struct buf_desc {
    GM_ADDR addr;
    uint32_t len;
};
```

## Member Description

**Table 1** buf_desc member description

| Member | Type | Description |
| --- | --- | --- |
| `addr` | `GM_ADDR` | Starting GM address of the local memory segment. |
| `len` | `uint32_t` | Length of the memory segment, in bytes. |
