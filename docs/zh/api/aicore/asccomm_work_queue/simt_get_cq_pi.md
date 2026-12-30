---
okftype: reference.api
description: "Return the cumulative software expected CQ position, not hardware readiness."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.get_cq_pi
aliases:
  - 游标
version: ">=9.2.0"
---
# get_cq_pi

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

头文件：`asccomm_work_queue/asccomm_work_queue_simt.h`。

返回CQ（Completion Queue，完成队列）的生产者索引pi（Producer Index），即软件累计预期的CQE位置，单位为CQE，按32位无符号数回绕。自动预留的延迟批次在收尾时计入预期CQE，指定位置写在发布时按`num_cqe`累加。硬件写入CQE的进度须通过轮询确认。读取该游标不触发轮询或预留。CQ可用容量为`get_cq_depth() - (get_cq_pi() - get_cq_ci())`。本接口与[指定位置写](./simt_write_nbi.md)配套使用。

## 函数原型

```cpp
__simt_callee__ __forceinline__ uint32_t get_cq_pi() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，软件累计预期的CQ位置，单位为CQE，按32位无符号数回绕。该值不能判断硬件完成项是否就绪。

## 约束说明

- 按无符号差值计算在途CQE数时，在途数量须不超过CQ容量，否则计算结果失效。

## 调用示例

get_cq_pi接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

读取软件累计预期的CQ位置，计算在途CQE数与CQ剩余可用容量：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_get_cq_pi_vf(
    GM_ADDR channel_list, uint32_t channel_idx)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：工作队列描述符按类型大小分配、独立的SIMT批次状态
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    alignas(asc::simt::urma_jetty<>::batch_state) __ubuf__ uint8_t batch_buf[sizeof(asc::simt::urma_jetty<>::batch_state)]{};

    // 构造工作队列
    asc::simt::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), batch_buf, channel_list, channel_idx);

    // 在途CQE数与CQ剩余可用容量；该位置为软件预期值，不能判断硬件完成项是否就绪
    const uint32_t pending_cqes = jetty.get_cq_pi() - jetty.get_cq_ci();
    const uint32_t free_cqes = jetty.get_cq_depth() - pending_cqes;

    // 空闲CQE不足时先回收，再继续提交请求CQE的任务
    if (free_cqes < 1U) {
        jetty.drain_until<TIMEOUT_CYCLES>(warp, 0U, 1U);
    }
}
```
