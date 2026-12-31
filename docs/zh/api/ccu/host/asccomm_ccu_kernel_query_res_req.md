# asccomm_ccu_kernel_query_res_req

## 产品支持情况

<!-- npu="960" id7 -->
- Ascend 960DT系列产品：支持
<!-- end id7 -->
<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：不支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2系列产品：不支持
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas推理系列产品：不支持
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas训练系列产品：不支持
<!-- end id6 -->

## 功能说明

头文件为：`#include <ccu/ccu_res_query.h>`（也可通过聚合入口 `#include <ccu/ccu_api/asc_ccu.h>` 引入）。

在 Kernel 注册/翻译之前，对目标 `kernel_func` 执行一次资源诉求统计（回放 Kernel 函数体并记录资源使用），将按 `die_id` 汇总的 Loop、CCU Buffer、Variable、Address、Event、Mission、Instruction 七类资源数量写入 `res_desc`。

查询为规划视图，仅返回资源诉求数量，用于资源规划、容量评估与调试排障；不会注册 Kernel、申请实例资源、生成 Kernel 句柄、翻译指令或下发任务。

## 函数原型

```c
ccu_result asccomm_ccu_kernel_query_res_req(
    CcuInsHandle ins_handle, uint32_t die_id, const void* kernel_func, const void** kernel_args, uint32_t arg_num,
    asccomm_ccu_res_desc* res_desc);
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| ins_handle | 输入 | CCU 实例不透明句柄，标识资源快照所属实例，不能为 0。 |
| die_id | 输入 | 待查询资源的 ioDie 编号，取值范围 `[0, CCU_MAX_IODIE_NUM)`。 |
| kernel_func | 输入 | CCU Kernel 函数指针，不能为空指针。`arg_num` 为 `0` 时须与无入参 Kernel 签名一致；`arg_num` 为 `1` 时须与单入参 Kernel 签名一致。 |
| kernel_args | 输入 | Kernel 函数入参指针数组。`arg_num` 为 `0` 时被忽略，可传空指针；`arg_num` 为 `1` 时不能为空指针，且 `kernel_args[0]` 不能为空指针。 |
| arg_num | 输入 | Kernel 函数入参个数，当前仅支持 `0` 或 `1`。 |
| res_desc | 输出 | 资源诉求查询结果，不能为空指针，须由调用方提供有效内存。 |

## 返回值说明

函数返回 `ccu_result` 状态码，接口成功返回 `CCU_SUCCESS`，其他值表示失败：

| 返回值 | 说明 |
| --- | --- |
| `CCU_SUCCESS` | 查询成功，各类资源诉求数量已写入 `res_desc`。 |
| `CCU_E_PTR` | `ins_handle` 为 0，或 `kernel_func`、`res_desc` 为空指针；或 `arg_num` 为 `1` 时 `kernel_args`/`kernel_args[0]` 为空指针。 |
| `CCU_E_PARA` | `die_id` 越界，或 `arg_num` 大于 `1`。 |
| `CCU_E_NOT_FOUND` | `ins_handle` 对应的实例不存在。 |
| `CCU_E_INTERNAL` | Kernel dry-run 或资源统计过程中发生内部错误。 |
| 其他错误码 | Kernel 执行、Channel 检查或选 die 过程中产生的其他错误。 |

## 约束说明

- 仅允许 Host 端调用，不能在 Kernel 函数体内调用。
- 调用前须已设置当前线程的设备上下文（`aclrtSetDevice`）；`ins_handle` 必须为当前设备上的有效实例句柄。
- 句柄生命周期由实例创建/销毁接口管理，查询期间实例须保持有效。
- `res_desc->resNum[]` 的 7 个下标与资源类型对应关系见 [asccomm_ccu_res_desc](../datatype_definition/asccomm_ccu_res_desc.md)，语义与 hcomm [HcommCcuResType](https://gitcode.com/cann/hcomm/tree/master/docs/zh/api_ref/comm_opdev/datatype_definition/HcommCcuResType.md) 取值对齐。

## 调用示例

```c
#include <ccu/ccu_res_query.h>

/* 查询某个 Kernel 在 die 0 上的资源诉求 */
asccomm_ccu_res_desc desc = {0};
ccu_result ret = asccomm_ccu_kernel_query_res_req(
    ins_handle,     /* 实例句柄 */
    0,              /* die 0 */
    kernel_func,    /* Kernel 函数指针 */
    kernel_args,    /* Kernel 参数数组 */
    arg_num,        /* 参数个数 */
    &desc);         /* 输出结果 */

if (ret == ccu_result::CCU_SUCCESS) {
    /* resNum 下标：0 Loop, 1 CCU_BUF, 2 VARIABLE, 3 ADDRESS, 4 EVENT, 5 CCU_THREAD, 6 INSTRUCTION */
    printf("loop=%u ccu_buf=%u variable=%u address=%u event=%u ccu_thread=%u instruction=%u\n",
           desc.resNum[0], desc.resNum[1], desc.resNum[2], desc.resNum[3], desc.resNum[4], desc.resNum[5],
           desc.resNum[6]);
}
```
