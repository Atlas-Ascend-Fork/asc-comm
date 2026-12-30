---
okftype: reference.api
description: "Enqueue a READ from remote src_addr to local dst_addr (1 through 256 MiB)."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.read_nbi
version: ">=9.2.0"
---
# read_nbi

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

从远端`src_addr`读取`num_bytes`字节到本端`dst_addr`。单个`read_nbi`任务在发送队列中占用1个WQEBB（WQE Basic Block，WQE基本块，64字节）。

## 函数原型

```cpp
template <bool do_commit = true, typename coop_group = asccomm_coop_thread,
          auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__simt_callee__ __forceinline__ int32_t read_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;
```

## 参数说明

**表1** 接口参数说明

| 参数 | 说明 |
| --- | --- |
| `do_commit` | 默认`true`，入队后立即发布。设为`false`时只入队，需在所有生产者汇合后调用[ring_doorbell](./simt_ring_doorbell.md)。 |
| `coop_group`、`group` | 协同线程组类型和实例。组内成员一致参与，立即发布需要16至32个线程。 |
| `config` | 默认`ASCCOMM_DEFAULT_WQE_CFG`，要求`inline_en=0`。延迟请求可用`cqe=1`请求完成项。立即请求和批尾强制请求一个CQE，详见[WQE配置与完成语义](./simt_urma_jetty.md#wqe配置与完成语义)。 |
| `peer` | 已初始化的[对端实体](./simt_asccomm_peer.md)。 |
| `dst_addr` | 本端接收数据的地址。 |
| `src_addr` | 远端待读取数据的地址。 |
| `num_bytes` | 读取长度，范围为1至`256 * 1024 * 1024`字节。 |

## 返回值说明

**表2** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 读任务提交成功。默认不等待完成。 |
| `-1` | 操作失败。`num_bytes`为0或大于256MB、SQ空间预留失败、`do_commit`为`true`且协同线程组规模不在16至32线程范围内，或发布后自动轮询失败时返回。自动轮询失败时请求已发布。延迟提交时`wqe_buff`为空，或立即提交时仍有未收尾的延迟预留，也返回`-1`。 |

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 当前仅支持UB_CTP协议。
- 两端地址须位于有效的注册范围内，在请求完成前保持缓冲区有效。
- 读取本端结果前须先确认请求已完成。
- 延迟提交时每个参与的warp各入队一条READ。提交单条请求时建议使用一个完整warp。
- 延迟提交（`do_commit`模板参数为`false`）时，本接口不支持自动轮询CQE，积攒的任务占用的WQEBB数与本次SIMT发布额外预留的2个WQEBB之和不得超过`sqDepth`，须在SQ（Send Queue，发送队列）溢出前通过[ring_doorbell](./simt_ring_doorbell.md)发布，并按需通过[drain](./simt_drain.md)等待完成以回收占用。
- `asccomm_coop_thread`用于单线程延迟提交。生产者和发布者须共享同一组`wq_buff`和非空的`wqe_buff`，可使用不同的队列实例。所有生产者汇合且入队均成功后，由至少16个线程协作发布。

## 调用示例

read_nbi接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

Kernel侧先通过[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据并构造[urma_jetty](./simt_urma_jetty.md)，将远端数据读入本端后调用[drain](./simt_drain.md)等待读任务完成，完成结果广播给warp内全部线程：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次读取的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_read_vf(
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

    // 对端remote_buffer数据读取到本端local_buffer，默认入队后立即发布
    jetty.read_nbi(warp, peer, local_buffer, remote_buffer, BYTES);

    // 阻塞等待读任务完成，完成结果广播给warp内全部线程
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```

由SIMD发布延迟读请求时，按[SIMT入队与SIMD发布](./simt_urma_jetty.md#simt入队与simd发布)中的流程共享队列，将VF循环内的写操作替换为以下读操作。本端和远端均需提供至少1024字节的已注册缓冲区，每次读取其中的256字节。

```cpp
rc = jetty.read_nbi<false>(warp, peer, local_buffer + i * bytes, remote_buffer + i * bytes, bytes);
```

所有lane汇合后，由lane 0调用[enforce_tail_ack](./simt_enforce_tail_ack.md)。SIMD完成V→S同步并确认入队和收尾均成功后发布，等待[drain](./drain.md)成功返回后再读取本端数据。
