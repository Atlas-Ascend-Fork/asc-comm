---
okftype: reference.api
description: "Reclaim published work until both free-capacity targets are satisfied."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.drain_until
aliases:
  - 超时
  - 回收
version: ">=9.2.0"
---
# drain_until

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

回收已发布请求，直至SQ与CQ同时达到调用方要求的空闲容量。

## 函数原型

```cpp
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t
drain_until(const coop_group& group, uint32_t free_sqes, uint32_t free_cqes) const;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `timeout_cycles` | 每个CQE的轮询次数上限，超过该次数仍未等到CQE时返回`-1`。 |
| `coop_group` | SIMT协同线程组类型，支持单线程组或warp级线程组；每条队列由一个组消费。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | 均匀参与的协同线程组，由组内leader消费CQE；使用`asccomm_coop_thread`时调用方须为warp的物理lane 0。 |
| `free_sqes` | 输入 | 要求的SQ空闲容量，单位为WQEBB；为非零时额外检查两个发布槽，为0时跳过SQ容量检查。 |
| `free_cqes` | 输入 | 要求的CQ空闲容量，单位为CQE。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | SQ与CQ空闲容量均已达到要求。 |
| `-1` | 容量目标越界、组大小不支持、轮询超时、CQE状态错误，或可消费CQE耗尽而容量仍不足。 |

## 约束说明

- 每条队列由一个warp或物理lane 0的单线程组消费CQE。
- 本接口只回收已发布请求，不预留容量；返回0后调用方仍须自行预留，并防止并发预留。
- `free_sqes`加上SIMT发布预留的两个WQEBB后不能超过SQ深度，`free_cqes`不能超过CQ深度，否则本接口返回`-1`。
- SIMT发布追加的两个填充WQEBB不请求CQE；若最后一个可用CQE仅覆盖其前的载荷，这两个WQEBB在后续完成覆盖前保持占用。
- SQ深度为32768时，空队列的最大载荷目标为32766，仅剩两个填充WQEBB时为32764。

## 调用示例

drain_until接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

回收入队所需的SQ空间与CQE空间后，在同一VF内完成一条指定位置写的写入与发布：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 命名空间作用域，字段依次为odr、fence、se、cqe、inline_en、auto_poll_cq
inline constexpr asc::wqe_config request_completion{1U, 0U, 0U, 1U, 0U, 0U};

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_drain_until_vf(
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

    // lane 0提供有效源段，其余lane传入值初始化的asccomm_sge{}
    asc::simt::asccomm_sge lane_sge{};
    if (warp.thread_rank() == 0U) {
        lane_sge.addr = reinterpret_cast<uint64_t>(local_buffer);
        lane_sge.len = BYTES;
    }

    // 一条单SGE写请求占用的WQEBB数
    const uint32_t slots = jetty.num_slots(1U);
    // 回收已发布请求，直至满足载荷所需的SQ空间与1个CQE空闲
    jetty.drain_until<TIMEOUT_CYCLES>(warp, slots, 1U);
    // 在回收出的空间内写入一条指定位置写并发布
    const uint32_t sq_pi = jetty.get_sq_pi();
    jetty.write_nbi<request_completion>(warp, sq_pi, peer, remote_buffer, 1U, lane_sge);
    jetty.ring_doorbell(warp, sq_pi + slots, 1U);

    // 等待本批任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
