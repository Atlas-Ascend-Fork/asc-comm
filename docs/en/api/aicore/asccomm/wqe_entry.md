# wqe_entry

<!-- md-trans-meta sourceCommit=fa4a3a8086dae0493282d452137335d88a390535 translatedAt=2026-12-22T07:33:09.851Z pushedAt=2026-12-23T09:31:20.167Z nl=2 -->

## Function Description

Header file path: `"asccomm/asccomm_common.h"` (also available directly after including `"asccomm/asccomm.h"`).

WQE (Work Queue Element) control configuration structure, used as the `config` template parameter of the CommRW data-plane API to control task submission order, fence, completion record generation, and data inline behavior. Under the RoCE protocol, only the `cqe` and `fence` fields take effect; the remaining fields are ignored.

## Prototype

```cpp
#pragma pack(push, 1)
struct wqe_entry {
    uint32_t odr : 3;
    uint32_t fence : 1;
    uint32_t se : 1;
    uint32_t cqe : 1;
    uint32_t inline_en : 1;
} __attribute__((packed));
#pragma pack(pop)
```

## Member Description

**Table 1** wqe_entry member description

| Member | Bit Width | Description |
| --- | --- | --- |
| `odr` | 3 | Ordering attribute: bit[1:0] controls the execution order: `00` for **No Order**, `01` for **Relax Order**, and `10` for **Strong Order**; bit[2] controls the completion order: `0` for no order and `1` for ordered. |
| `fence` | 1 | Set to `1` to indicate that the current WQE is executed only after all previous WQEs complete. |
| `se` | 1 | Set to `1` to indicate that a remote event notification (solicited event) is triggered after the WQE completes. |
| `cqe` | 1 | Set to `1` to indicate that a completion record (CQE) is generated after the WQE completes. |
| `inline_en` | 1 | Set to `1` to indicate that the data is inlined in the WQE instead of being referenced through an SGE. |
