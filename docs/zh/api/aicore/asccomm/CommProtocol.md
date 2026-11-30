# CommProtocol

## 功能说明

头文件路径：`"asccomm/asccomm_common.h"`（包含`"asccomm/asccomm.h"`后亦可直接使用）。

定义通信协议类型枚举。用于指定`asc::asccomm`模板的通信协议，RoCE 路径通过`COMM_PROTOCOL_ROCE`默认选择 1825 网卡（`COMM_PROTOCOL_ROCEV2_HNS1825`为其别名），通过`COMM_PROTOCOL_ROCEV2_MLX5`选择支持 CX7 网卡的 RoCE 后端；URMA 路径支持`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBOE`与`COMM_PROTOCOL_UB_RTP`（参见[asccomm](./asccomm.md)），传入其余取值时，init、write_nbi、read_nbi等普通接口在运行期返回`-1`，批量、原子与锁类接口将导致编译报错。

## 定义原型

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

## 成员说明

**表1** CommProtocol成员说明

| 成员 | 取值 | 描述 |
| --- | --- | --- |
| `COMM_PROTOCOL_RESERVED` | -1 | 保留协议类型。 |
| `COMM_PROTOCOL_HCCS` | 0 | HCCS协议。 |
| `COMM_PROTOCOL_ROCE` | 1 | RDMA over Converged Ethernet协议。 |
| `COMM_PROTOCOL_PCIE` | 2 | PCIE协议。 |
| `COMM_PROTOCOL_SIO` | 3 | SIO协议。 |
| `COMM_PROTOCOL_UB_CTP` | 4 | 华为统一总线UB_CTP协议。 |
| `COMM_PROTOCOL_UBC_CTP` | 4 | `COMM_PROTOCOL_UB_CTP`的别名，兼容旧协议名。 |
| `COMM_PROTOCOL_UBC_TP` | 5 | 历史兼容协议，不建议新开发使用。 |
| `COMM_PROTOCOL_UB_MEM` | 6 | UB_MEM协议。 |
| `COMM_PROTOCOL_UBOE` | 7 | UBoE协议。 |
| `COMM_PROTOCOL_HCCS_ONLY` | 8 | 一卡双DIE使用HCCS。 |
| `COMM_PROTOCOL_UB_RTP` | 9 | UB_RTP协议。 |
| `COMM_PROTOCOL_UBG` | 9 | `COMM_PROTOCOL_UB_RTP`的别名，兼容旧协议名。 |
| `COMM_PROTOCOL_ROCEV2_HNS1825` | 1 | `COMM_PROTOCOL_ROCE`的别名，默认选择1825网卡。 |
| `COMM_PROTOCOL_ROCEV2_MLX5` | 100 | 支持 CX7 网卡的 RoCE 后端。 |
