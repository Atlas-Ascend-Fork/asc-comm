---
okftype: reference.api
description: "Consume CQEs until the expected completion position is reached."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.drain
aliases:
  - 超时
  - 等待
  - 阻塞
version: ">=9.2.0"
---
# drain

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

轮询已发布请求的CQE，直到已消费位置达到软件记录的预期CQ位置。要确认一批写入全部完成，发布者须在覆盖批尾的有序WQE上请求CQE。按指定空闲容量回收见[drain_until](./simt_drain_until.md)。

## 函数原型

```cpp
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t drain(const coop_group& group) const;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `timeout_cycles` | 每个CQE的最大轮询重试次数。取0时仍检查一次已就绪的CQE。 |
| `coop_group` | SIMT协同线程组类型，由`group`实参推导。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组。接口内部完成组内同步，轮询由单个线程执行，结果由物理lane 0广播。使用单线程组时由物理lane 0调用。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 已消费截至预期CQ位置的全部CQE。 |
| `-1` | 操作失败。完成记录错误（CQE状态或子状态非0）、轮询重试超过`timeout_cycles`时返回。与SIMD路径的[drain](./drain.md)不同，本接口轮询超时不触发Trap，而是返回`-1`。 |

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 当前仅支持UB_CTP协议。
- 调用前需通过[urma_jetty](./simt_urma_jetty.md)构造函数绑定工作队列。
- 已提交任务占用WQEBB（WQE Basic Block，WQE基本块），需在SQ（Send Queue，发送队列）溢出前调用drain等待任务完成，以释放已完成任务占用的WQEBB及对应完成记录；SQ耗尽后继续提交任务将因SQ溢出而失败。

## 调用示例

drain接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Kernel侧先通过[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据并构造[urma_jetty](./simt_urma_jetty.md)，调用write_nbi提交写任务后调用drain阻塞等待全部任务完成，完成结果广播给warp内全部线程：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_drain_vf(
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

    // 提交写任务后阻塞等待其完成，结果广播给warp内全部线程
    jetty.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
