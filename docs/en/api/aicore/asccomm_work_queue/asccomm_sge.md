# asccomm_sge

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:39:29.092Z pushedAt=2026-12-23T09:31:20.173Z nl=2 -->

## Function Description

Header file path: `"asccomm_work_queue/asccomm_work_queue_simt.h"`.

Source segment description structure for the SIMT-path multi-SGE write API. It describes a contiguous block of local source data. For multi-SGE writes, the user constructs an asccomm_sge array and passes it to the `sges` parameter of [write_nbi](./simt_write_nbi.md). The data written to the remote end is the result of concatenating the source segments in order. The regular write API does not use this structure.

## Prototype

```cpp
struct asccomm_sge {
    uint64_t addr = 0U;
    uint32_t len = 0U;
};
```

## Member Description

**Table 1** asccomm_sge member description

| Member | Description |
| --- | --- |
| `addr` | Start address of the source segment. Set by the user. |
| `len` | Length of the source segment, in bytes. Set by the user. |
