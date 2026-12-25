# CommProtocol

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:24:38.320Z pushedAt=2026-12-23T09:31:20.158Z nl=2 -->

## Function Description

Header file path: `"asccomm/asccomm_common.h"` (also available directly after including `"asccomm/asccomm.h"`).

Defines the communication protocol type enumeration. It is used to specify the communication protocol of the `asc::asccomm` template. For protocol support, see [asccomm](./asccomm.md).

## Prototype

```cpp
typedef enum {
    COMM_PROTOCOL_RESERVED = -1,
    COMM_PROTOCOL_HCCS = 0,
    COMM_PROTOCOL_ROCE = 1,
    COMM_PROTOCOL_PCIE = 2,
    COMM_PROTOCOL_SIO = 3,
    COMM_PROTOCOL_UB_CTP = 4,
    COMM_PROTOCOL_UBC_CTP = COMM_PROTOCOL_UB_CTP,
    COMM_PROTOCOL_UBC_TP = 5,
    COMM_PROTOCOL_UB_MEM = 6,
    COMM_PROTOCOL_UBOE = 7,
    COMM_PROTOCOL_HCCS_ONLY = 8,
    COMM_PROTOCOL_UB_RTP = 9,
    COMM_PROTOCOL_UBG = COMM_PROTOCOL_UB_RTP,
    COMM_PROTOCOL_ROCEV2_HNS1825 = COMM_PROTOCOL_ROCE,
    COMM_PROTOCOL_ROCEV2_MLX5 = 100,
} CommProtocol;
```

## Member Description

**Table 1** CommProtocol member description

| Member | Value | Description |
| --- | --- | --- |
| `COMM_PROTOCOL_RESERVED` | -1 | Reserved protocol type. |
| `COMM_PROTOCOL_HCCS` | 0 | HCCS protocol. |
| `COMM_PROTOCOL_ROCE` | 1 | RDMA over Converged Ethernet protocol. |
| `COMM_PROTOCOL_PCIE` | 2 | PCIE protocol. |
| `COMM_PROTOCOL_SIO` | 3 | SIO protocol. |
| `COMM_PROTOCOL_UB_CTP` | 4 | Huawei Unified Bus UB_CTP protocol. |
| `COMM_PROTOCOL_UBC_CTP` | 4 | Alias of `COMM_PROTOCOL_UB_CTP`, kept for compatibility with the legacy protocol name. |
| `COMM_PROTOCOL_UBC_TP` | 5 | Legacy protocol for compatibility; not recommended for new development. |
| `COMM_PROTOCOL_UB_MEM` | 6 | UB_MEM protocol. |
| `COMM_PROTOCOL_UBOE` | 7 | UBoE protocol. |
| `COMM_PROTOCOL_HCCS_ONLY` | 8 | HCCS used for a single device with two dies. |
| `COMM_PROTOCOL_UB_RTP` | 9 | UB_RTP protocol. |
| `COMM_PROTOCOL_UBG` | 9 | Alias of `COMM_PROTOCOL_UB_RTP`, kept for compatibility with the legacy protocol name. |
| `COMM_PROTOCOL_ROCEV2_HNS1825` | 1 | Alias of `COMM_PROTOCOL_ROCE`, selecting the SP561 series NIC based on the Hi1825 chip (referred to as the 1825 NIC) by default. |
| `COMM_PROTOCOL_ROCEV2_MLX5` | 100 | RoCE backend that supports the ConnectX-7 NIC (referred to as the CX7 NIC). |
