---
okftype: reference.api
description: "Return the reclaimed SQ position in WQEBBs without polling."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.get_sq_ci
aliases:
  - 游标
version: ">=9.2.0"
---
# get_sq_ci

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

返回SQ（Send Queue，发送队列）的消费者索引ci（Consumer Index），即已回收的SQ位置，单位为WQEBB，按32位无符号数回绕。读取该游标不触发轮询或预留。SQ可用容量为`get_sq_depth() - (get_sq_pi() - get_sq_ci())`。本接口与[指定位置写](./simt_write_nbi.md)配套使用。

## 函数原型

```cpp
__simt_callee__ __forceinline__ uint32_t get_sq_ci() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，已回收的SQ位置，单位为WQEBB，按32位无符号数回绕。

## 约束说明

- 按32位无符号差值计算在途占用时，在途WQEBB数不得超过SQ深度。

## 调用示例

get_sq_ci接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

读取已回收位置，计算在途占用的WQEBB数与SQ剩余可用容量：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_get_sq_ci_vf(
    GM_ADDR channel_list, uint32_t channel_idx)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：工作队列描述符按类型大小分配、独立的SIMT批次状态
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    alignas(asc::simt::urma_jetty<>::batch_state) __ubuf__ uint8_t batch_buf[sizeof(asc::simt::urma_jetty<>::batch_state)]{};

    // 构造工作队列
    asc::simt::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), batch_buf, channel_list, channel_idx);

    // 在途占用的WQEBB数与SQ剩余可用容量
    const uint32_t pending_sqes = jetty.get_sq_pi() - jetty.get_sq_ci();
    const uint32_t free_sqes = jetty.get_sq_depth() - pending_sqes;

    // 一条双SGE写请求一个CQE，SIMT发布另需2个填充WQEBB。
    const uint32_t slots = jetty.num_slots(2U);
    const uint32_t free_cqes = jetty.get_cq_depth() - (jetty.get_cq_pi() - jetty.get_cq_ci());
    if (free_sqes < slots + 2U || free_cqes < 1U) {
        // slots只计载荷。drain_until额外检查2个填充WQEBB的空闲容量，槽位仍由调用方预留。
        if (jetty.drain_until<TIMEOUT_CYCLES>(warp, slots, 1U) != 0) {
            return;
        }
    }
}
```
