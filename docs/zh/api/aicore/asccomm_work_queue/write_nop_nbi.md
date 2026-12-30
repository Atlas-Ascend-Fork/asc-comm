---
okftype: reference.api
description: "Fill one caller-reserved SQ slot with a zero-SGE WRITE."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.write_nop_nbi
version: ">=9.2.0"
---
# write_nop_nbi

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

头文件：`asccomm_work_queue/asccomm_work_queue.h`。

在调用方预留的SQ位置写入一个填充项，占用一个WQEBB，不推进SQ PI。填充项采用零SGE WRITE，不搬运业务数据，可用于对齐下一批请求或补充一个CQE。

## 函数原型

```cpp
template <auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__aicore__ inline void write_nop_nbi(uint32_t sq_pi);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `config` | WQE的`odr`、`fence`、`se`、`cqe`、`inline_en`、`auto_poll_cq`配置，默认值为`ASCCOMM_DEFAULT_WQE_CFG`（不请求CQE）。`se`、`inline_en`与`auto_poll_cq`必须为0。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `sq_pi` | 输入 | 调用方预留的未发布槽位的逻辑起点，以WQEBB计，按32位无符号数回绕。 |

## 返回值说明

无。

## 约束说明

- 填充项使用当前队列所属通道的远端EID和Token。调用时须保持通道和已注册的远端缓冲区有效。
- 已通过[set_wqe_buff](./set_wqe_buff.md)绑定暂存区时，接口使用其前64字节组包并搬入SQ。未绑定时直接写入SQ。
- 包含该槽的连续前缀须通过[ring_doorbell](./ring_doorbell.md)的指定位置发布接口发布，该区间内不得混入自动预留的WQE；若该填充项请求CQE，须将其计入本次发布的`num_cqe`。

## 调用示例

write_nop_nbi接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；Kernel入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

调用方预留的区间内，载荷WQE只占用1个WQEBB时，写入一个请求CQE的填充项补齐到两个WQEBB边界，使下一批从对齐后的位置开始：

```cpp
// 命名空间作用域，字段依次为odr、fence、se、cqe、inline_en、auto_poll_cq
inline constexpr asc::wqe_config nop_with_cqe{1U, 0U, 0U, 1U, 0U, 0U};
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_nop_kernel(
    GM_ADDR channel_list, uint32_t channel_idx)
{
    // 用户分配的UB缓冲：工作队列描述符按sizeof(work_queue_info)分配
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];

    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 区间起点sq_pi=0处的载荷WQE（由生产者写入）占用1个WQEBB，在sq_pi=1写入填充项补齐
    jetty.write_nop_nbi<nop_with_cqe>(1U);
    // 发布区间[0, 2)，num_cqe计入该填充项请求的CQE
    jetty.ring_doorbell(2U, 1U);
    // 等待该填充项请求的完成项
    jetty.drain<TIMEOUT_CYCLES>();
}
```
