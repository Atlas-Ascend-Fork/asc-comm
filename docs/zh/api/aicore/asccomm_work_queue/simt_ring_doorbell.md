---
okftype: reference.api
description: "Finalize pending requests and publish the SQ."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.ring_doorbell
aliases:
  - 门铃
  - 发布
  - 延迟批次
version: ">=9.2.0"
---
# ring_doorbell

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

头文件路径：`"asccomm_work_queue/asccomm_work_queue_simt.h"`（命名空间`asc::simt`）。

- `ring_doorbell(group)`由一个协作组发布自动预留的SQ表项。调用方检查所有生产者的写入结果，全部成功后才调用门铃。若延迟批次的预留失败，调用方跳过门铃，调用[enforce_tail_ack](./simt_enforce_tail_ack.md)清除失败的预留记录，再重试整批。
- `ring_doorbell(group, end_sq_pi, num_cqe)`与 [指定SQ位置写](./simt_write_nbi.md#指定sq位置写的游标与容量)重载`write_nbi(group, sq_pi, peer, dst, num_valid_sges, sge)`配套使用。调用方为每条写请求指定SQ位置，由一个协作组在本批WQE就绪后发布。

## 函数原型

```cpp
template <typename coop_group>
__simt_callee__ __forceinline__ void ring_doorbell(const coop_group& group) const;

template <typename coop_group>
__simt_callee__ __forceinline__ void ring_doorbell(
    const coop_group& group, uint32_t end_sq_pi, uint32_t num_cqe) const;
```

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组。组内所有线程共同调用。组首线程更新游标。发布组至少有16个线程，首个warp的lane 0～15必须同时参与，每个lane写连续的一个8字节字，共同提交对齐的128字节DWQE。 |
| `end_sq_pi` | 输入 | 已就绪SQ区间的右开边界，以WQEBB计。 |
| `num_cqe` | 输入 | 本次发布区间请求的CQE数。 |

## 返回值说明

无。

## 约束说明

- 当前仅支持UB_CTP协议。
- 调用前需通过[urma_jetty](./simt_urma_jetty.md)构造函数绑定工作队列。
- 两个重载均在发布前检查协作组大小。`group.size() < 16`时触发Trap，空批次也执行此检查。
- 空批次不发布，不推进SQ PI和CQ PI。指定位置发布空区间时，`num_cqe`须为0，否则触发`__trap()`。
- 以`do_commit`为`false`入队的表项，须由SIMT或SIMD发布后硬件才会处理。
- 多个warp并发入队时，调用方须先汇合全部生产者，再由一个组发布。改由SIMD发布时，须按 [SIMD ring_doorbell](./ring_doorbell.md)的交接顺序执行。
- 指定位置发布的每个就绪区间只能发布一次。
- SIMT发布非空批次时额外占用2个填充WQEBB，均不请求CQE。指定位置发布非空区间后，下一段须从`end_sq_pi + 2`开始。

## 调用示例

ring_doorbell接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，通道初始化和数据校验流程参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Kernel侧先通过[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据并构造[urma_jetty](./simt_urma_jetty.md)，用一个32线程的warp以`do_commit`为`false`连续入队多笔写任务，再调用ring_doorbell一次性发布积攒的任务，最后调用[drain](./simt_drain.md)等待全部任务完成：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 批量提交的任务数量
constexpr uint32_t TASK_NUM = 4;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_ring_doorbell_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、独立的SIMT批次状态
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    alignas(asc::simt::urma_jetty<>::batch_state) __ubuf__ uint8_t batch_buf[sizeof(asc::simt::urma_jetty<>::batch_state)]{};

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    asc::simt::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), batch_buf, channel_list, channel_idx);
    warp.sync();

    // 以do_commit为false连续入队TASK_NUM笔写任务，任务先驻留在SQ中，尚未发布
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        if (jetty.write_nbi<false>(warp, peer, remote_buffer + i * BYTES, local_buffer, BYTES) != 0) {
            // 预留失败时由一个线程清除失败批次，跳过本次发布。
            warp.sync();
            if (warp.thread_rank() == 0U) {
                jetty.enforce_tail_ack();
            }
            return;
        }
    }

    // 一次发布当前已入队的全部表项
    jetty.ring_doorbell(warp);

    // 阻塞等待全部任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
