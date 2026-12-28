# asccomm_ccu_res_desc

## 功能说明

头文件为：`#include <ccu/ccu_res_query.h>`（也可通过聚合入口 `#include <ccu/ccu_api/asc_ccu.h>` 引入）。

`asccomm_ccu_res_desc` 是 [asccomm_ccu_kernel_query_res_req](../host/asccomm_ccu_kernel_query_res_req.md) 的输出结构体，承载一个 CCU Kernel 在指定 ioDie 上的各类资源诉求数量。

## 类型定义

`asccomm_ccu_res_desc` 在 `ccu/ccu_res_query.h` 中定义：

```c
#define ASCCOMM_CCU_RES_DESC_TYPE_COUNT 7

typedef struct asccomm_ccu_res_desc {
    uint32_t dieId;                                   // Kernel 所属 die
    uint32_t resNum[ASCCOMM_CCU_RES_DESC_TYPE_COUNT]; // 各类资源诉求数量
} asccomm_ccu_res_desc;
```

## 字段说明

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| dieId | `uint32_t` | Kernel 所属 die，回填为查询接口的 `die_id` 入参。 |
| resNum | `uint32_t[7]` | 各类资源诉求数量，下标语义与 hcomm [HcommCcuResType](https://gitcode.com/cann/hcomm/tree/master/docs/zh/api_ref/comm_opdev/datatype_definition/HcommCcuResType.md) 取值对齐，见下表。 |

`resNum` 下标与资源类型对应关系：

| 下标 | 资源类型 | 硬件资源 |
| --- | --- | --- |
| 0 | LOOP | LoopEngine 并发执行引擎 |
| 1 | CCU_BUF | CCU Buffer 片上缓存分片 |
| 2 | VARIABLE | 通用寄存器 |
| 3 | ADDRESS | 地址寄存器 |
| 4 | EVENT | 同步寄存器 |
| 5 | CCU_THREAD | Mission 并发执行单元 |
| 6 | INSTRUCTION | 指令空间 |

## 约束说明

- 结构体由调用方提供内存，接口只回填内容，不负责申请/释放。
- `resNum` 数组长度固定为 7，Kernel 资源查询仅输出到 INSTRUCTION，CASC_CNT 不由该查询结果表达。
- `resNum` 下标取值语义与 hcomm [HcommCcuResType](https://gitcode.com/cann/hcomm/tree/master/docs/zh/api_ref/comm_opdev/datatype_definition/HcommCcuResType.md) 对齐，跨仓桥接时可逐类转换为 hcomm 资源描述符。

## 调用示例

```c
#include <ccu/ccu_res_query.h>

asccomm_ccu_res_desc desc = {0};
ccu_result ret = asccomm_ccu_kernel_query_res_req(ins_handle, 0, kernel_func, kernel_args, arg_num, &desc);
if (ret == ccu_result::CCU_SUCCESS) {
    uint32_t loop = desc.resNum[0];        // LoopEngine 需求数
    uint32_t ccuBuf = desc.resNum[1];      // CCU Buffer 需求数
    uint32_t variable = desc.resNum[2];    // 通用寄存器需求数
    uint32_t address = desc.resNum[3];     // 地址寄存器需求数
    uint32_t event = desc.resNum[4];       // 同步寄存器需求数
    uint32_t ccuThread = desc.resNum[5];   // Mission 需求数
    uint32_t instruction = desc.resNum[6]; // 指令空间需求数
    // ...
}
```
