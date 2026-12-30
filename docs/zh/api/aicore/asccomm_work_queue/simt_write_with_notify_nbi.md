---
okftype: reference.api
description: "Enqueue a WRITE with a remote notification value."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.write_with_notify_nbi
aliases:
  - 通知
version: ">=9.2.0"
---
# write_with_notify_nbi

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

将数据从本端`src_addr`写入远端`dst_addr`，并携带远端通知地址和通知值，默认不等待完成即返回。`do_commit`模板参数设为`true`时入队并立即发布；设为`false`时任务驻留在SQ中，后续由[ring_doorbell](./simt_ring_doorbell.md)统一发布。

单个`write_with_notify_nbi`任务在发送队列中占用2个WQEBB（WQE Basic Block，WQE基本块，128字节）。

## 函数原型

```cpp
template <bool do_commit = true, typename coop_group = asccomm_coop_thread,
          auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__simt_callee__ __forceinline__ int32_t write_with_notify_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes,
    GM_ADDR notify_addr, uint64_t notify_value) const;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `config` | 自动预留时默认使用`ASCCOMM_DEFAULT_WQE_CFG`，要求`inline_en=0`。立即请求和批尾强制请求一个CQE。详见[WQE配置与完成语义](./simt_urma_jetty.md#wqe配置与完成语义)。 |
| `do_commit` | 是否随本次调用发布表项。`false`表示延迟发布，后续由[ring_doorbell](./simt_ring_doorbell.md)统一触发发布。默认`true`。 |
| `coop_group` | SIMT协同线程组类型，默认值为`asccomm_coop_thread`。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组，用于组内同步与协同提交。 |
| `peer` | 输入 | [asccomm_peer](./simt_asccomm_peer.md)解析得到的远端对端元数据。 |
| `dst_addr` | 输出 | 远端目的GM（Global Memory，全局内存）地址。 |
| `src_addr` | 输入 | 本端源GM地址。 |
| `num_bytes` | 输入 | 写入长度，单位为字节。 |
| `notify_addr` | 输出 | 远端通知GM地址。 |
| `notify_value` | 输入 | 远端通知值。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 写任务提交成功。 |
| `-1` | 操作失败。`num_bytes`为0或大于256MB、SQ空间预留失败、`do_commit`为`true`且协同线程组规模不在16至32线程范围内，或发布后自动轮询失败时返回。延迟提交时`wqe_buff`为空，或立即提交时仍有未收尾的延迟预留，也返回`-1`。 |

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 当前仅支持UB_CTP协议。
- 写入长度`num_bytes`需大于0，且不超过256MB（`256 * 1024 * 1024`字节）。
- 远端写入区间（起始地址`dst_addr`、长度为`num_bytes`字节）和远端通知地址（起始地址`notify_addr`、长度为8字节）必须落在通道注册的远端注册内存范围内。
- 调用前需通过[asccomm_peer](./simt_asccomm_peer.md)完成对端元数据解析，并通过[urma_jetty](./simt_urma_jetty.md)构造函数绑定工作队列。
- 延迟发布（`do_commit`模板参数为`false`）时，本接口不支持自动轮询CQE，积攒的任务占用的WQEBB数与本次SIMT发布额外预留的2个WQEBB之和不得超过`sqDepth`，须在SQ（Send Queue，发送队列）溢出前通过[ring_doorbell](./simt_ring_doorbell.md)发布，并按需通过[drain](./simt_drain.md)等待完成以回收占用。
- `do_commit`为`true`时协同线程组规模须为16至32线程，超出范围时接口返回`-1`。

## 调用示例

write_with_notify_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，通道初始化和数据校验流程参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;
// 写任务完成后写入远端通知地址的通知值
constexpr uint64_t NOTIFY_VAL = 1U;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_notify_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, GM_ADDR remote_notify_addr)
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

    // 本端local_buffer数据写入远端remote_buffer，任务完成后向远端notify_addr写入通知值
    jetty.write_with_notify_nbi(
        warp, peer, remote_buffer, local_buffer, BYTES, remote_notify_addr, NOTIFY_VAL);

    // 阻塞等待写任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
