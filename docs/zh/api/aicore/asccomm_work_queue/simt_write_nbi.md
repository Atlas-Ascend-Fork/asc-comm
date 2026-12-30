---
okftype: reference.api
description: "Enqueue one contiguous source segment."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.write_nbi
version: ">=9.2.0"
---
# write_nbi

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

将本端数据写入远端`dst_addr`，默认不等待完成即返回。支持连续写和多SGE（Scatter-Gather Element，离散内存段描述）离散写两种模式：连续写模式将本端`src_addr`起始的单段连续数据写入远端`dst_addr`；多SGE离散写模式将`sges`给出的多个离散源段写入远端`dst_addr`，写入数据为各源段依次拼接的结果。

连续写的WQE占1个WQEBB（WQE Basic Block，64字节）。多SGE写按有效源段数`n`占用`1 + ⌈(n − 1) ÷ 4⌉`个WQEBB。数组重载按输入顺序保留`addr`和`len`均非零的源段。例如，`sge_num=6`且仅2段有效时占2个WQEBB。指定位置写由调用方传入`num_valid_sges`作为`n`，前`n`个lane须各提供一个有效源段。

## 函数原型

普通接口：

```cpp
template <bool do_commit = true, typename coop_group = asccomm_coop_thread,
          auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__simt_callee__ __forceinline__ int32_t write_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;
```

多SGE接口：

```cpp
template <uint32_t sge_num, bool do_commit = true, typename coop_group = asccomm_coop_thread,
          auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__simt_callee__ __forceinline__ int32_t
write_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, const asccomm_sge* sges) const;
```

指定位置写接口：

```cpp
template <auto const& config = ASCCOMM_DEFAULT_WQE_CFG, typename coop_group = asccomm_coop_warp>
__simt_callee__ __forceinline__ int32_t write_nbi(
    const coop_group& group, uint32_t sq_pi, const peer_info& peer, GM_ADDR dst_addr, uint32_t num_valid_sges,
    const asccomm_sge& sge) const;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `sge_num` | 多SGE接口的源段数组长度，取值范围[1, 13]。 |
| `config` | 自动预留时默认使用`ASCCOMM_DEFAULT_WQE_CFG`，要求`inline_en=0`。立即请求和批尾强制请求一个CQE。详见[WQE配置与完成语义](./simt_urma_jetty.md#wqe配置与完成语义)。 |
| `do_commit` | 是否随本次调用发布表项。`false`表示延迟发布，后续由[ring_doorbell](./simt_ring_doorbell.md)统一触发发布。默认`true`。 |
| `coop_group` | SIMT协同线程组类型，默认值为`asccomm_coop_thread`；多SGE接口要求warp级线程组（如`asccomm_coop_warp`）。 |

指定位置写使用`config`设置WQE标志，默认值为`ASCCOMM_DEFAULT_WQE_CFG`。该重载要求`inline_en = 0`和`auto_poll_cq = 0`，默认协作组为`asccomm_coop_warp`。

指定位置写按`config.cqe`决定是否请求CQE。调用方通过`ring_doorbell(group, end_sq_pi, num_cqe)`传入本次发布区间内请求的CQE总数。

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组，用于组内同步与协同提交。 |
| `peer` | 输入 | [asccomm_peer](./simt_asccomm_peer.md)解析得到的远端对端元数据。 |
| `dst_addr` | 输出 | 远端目的GM（Global Memory，全局内存）地址。 |
| `src_addr` | 输入 | 本端源GM地址。 |
| `num_bytes` | 输入 | 写入长度，单位为字节。 |
| `sges` | 输入 | 本端离散内存段描述[asccomm_sge](./asccomm_sge.md)数组（多SGE接口），每个元素包含`addr`（段起始GM地址）与`len`（段长度，单位为字节），元素个数为`sge_num`，写入远端的数据为各源段依次拼接的结果。warp内无有效源段时返回`-1`，不预留SQ空间。 |
| `sq_pi` | 输入 | 调用方预留的SQ起点，以64字节WQEBB计。每条写请求需要`num_slots(num_valid_sges)`个连续逻辑槽。 |
| `num_valid_sges` | 输入 | 有效SGE数，范围为1至13。同一warp的所有lane传入相同值。 |
| `sge` | 输入 | 当前lane的源段。编号从0到`num_valid_sges - 1`的lane按传输顺序各提供一个有效SGE。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 写任务提交成功。 |
| `-1` | 操作失败。连续写模式下`num_bytes`为0或大于256MB、SQ空间预留失败、`do_commit`为`true`且协同线程组规模不在16至32线程范围内，或发布后自动轮询失败时返回。延迟提交时`wqe_buff`为空，或立即提交时仍有未收尾的延迟预留，也返回`-1`。 |

指定位置写在有效数量越界时返回`-1`，此时SQ尚未写入。成功时返回`0`。调用方在生产者完成后发布该区间，并将其中请求的CQE数传给 [ring_doorbell](./simt_ring_doorbell.md)。

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 当前仅支持UB_CTP协议。
- 写入长度`num_bytes`（多SGE离散写模式为有效源段的`len`之和）需大于0，且不超过256MB（`256 * 1024 * 1024`字节）。
- 远端写入区间（起始地址`dst_addr`、长度为写入长度）必须落在通道注册的远端注册内存范围内。
- SQ与CQ须能容纳本批请求占用的WQEBB和CQE；空间不足时须先发布已就绪的请求并回收。
- 调用前需通过[asccomm_peer](./simt_asccomm_peer.md)完成对端元数据解析，并通过[urma_jetty](./simt_urma_jetty.md)构造函数绑定工作队列。
- 延迟发布（`do_commit`模板参数为`false`）时，本接口不支持自动轮询CQE，积攒的任务占用的WQEBB数与本次SIMT发布额外预留的2个WQEBB之和不得超过`sqDepth`，须在SQ（Send Queue，发送队列）溢出前通过[ring_doorbell](./simt_ring_doorbell.md)发布，并按需通过[drain](./simt_drain.md)等待完成以回收占用。
- `do_commit`为`true`时协同线程组规模须为16至32线程，超出范围时接口返回`-1`。

## 调用示例

write_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

普通接口：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_vf(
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

    // 本端local_buffer数据写入远端remote_buffer
    jetty.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);

    // 阻塞等待写任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```

多SGE接口：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_sge_vf(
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

    // 2个离散源段，写入远端的数据为两段依次拼接的结果
    asc::simt::asccomm_sge sges[2] = {
        {reinterpret_cast<uint64_t>(local_buffer), BYTES / 2},
        {reinterpret_cast<uint64_t>(local_buffer) + BYTES / 2, BYTES / 2},
    };
    jetty.write_nbi<2>(warp, peer, remote_buffer, sges);

    // 阻塞等待写任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```

### 指定SQ位置写的游标与容量

使用指定位置写时，调用方为每条WQE分配连续的SQ槽位，并按本批请求的CQE数预留CQ空间。同一批次不得混用指定位置写和普通写。

本批WQE就绪后，按发布侧选择门铃：

- SIMD发布：`ring_doorbell(end_sq_pi, num_cqe)`。
- SIMT发布：`ring_doorbell(group, end_sq_pi, num_cqe)`。

与SIMD或其他核交接游标时，见[SQ/CQ游标交接](./urma_jetty.md#sqcq游标交接)。

相关接口：[num_slots](./simt_num_slots.md)、[get_sq_pi](./simt_get_sq_pi.md)、[get_sq_ci](./simt_get_sq_ci.md)、[get_sq_depth](./simt_get_sq_depth.md)、[get_cq_pi](./simt_get_cq_pi.md)、[get_cq_ci](./simt_get_cq_ci.md)、[get_cq_depth](./simt_get_cq_depth.md)。

1. **预留**。在没有其他批次待发布时，以32位无符号差值计算占用量。SQ可用量为`get_sq_depth() - (get_sq_pi() - get_sq_ci())`，CQ可用量为`get_cq_depth() - (get_cq_pi() - get_cq_ci())`。SIMT发布需要额外预留两个WQEBB。也可调用`drain_until(group, payload_wqebbs, num_cqe)`获取所需空间；载荷非零时该接口在内部计入这两个WQEBB。
2. **填入**。每条WQE由一个完整的32-lane warp共同构造。所有lane参与同一次调用，使用相同的队列、配置、`sq_pi`、`peer`、`dst_addr`和`num_valid_sges`。lane `i < num_valid_sges`传入第`i`个有效SGE，其源地址和字节数描述已注册缓冲区中的有效范围；前缀中不得有空洞。其余lane同样调用接口，可传入值初始化的`asccomm_sge{}`。各SGE按lane顺序连续写入从`dst_addr`开始的目标区间，源和目标缓冲区在传输完成前保持有效。

   不同warp可以按任意执行顺序填入各自的WQE。调用方按逻辑SQ顺序为相邻WQE分配起点：`next_sq_pi = sq_pi + num_slots(num_valid_sges)`，以WQEBB为单位按32位无符号数回绕。各WQE区间互不重叠，发布前缀内不得留空槽；写入失败的区间须重新填好后才能发布。指定位置写只填WQE，四个游标均不随这次调用推进。调用方累计本批占用的WQEBB数以及成功写入且设置了`cqe=1`的WQE数。
3. **发布**。所有生产者完成后，由一个协作组调用`ring_doorbell(group, end_sq_pi, num_cqe)`。其中`end_sq_pi`是连续就绪区间的右开边界，`num_cqe`只统计这个区间。SIMT发布追加两个不请求CQE的填充WQEBB；下一批从发布后的`get_sq_pi()`开始。仍有未发布区间时，调用方须自行记录该区间的占用。

指定位置写示例。一个warp在空闲的发布区间写入一条双SGE请求。lane 0、1的`lane_sge`分别描述第一、第二段数据。

```cpp
// 命名空间作用域，字段依次为odr、fence、se、cqe、inline_en、auto_poll_cq。
inline constexpr asc::wqe_config request_completion{1U, 0U, 0U, 1U, 0U, 0U};

// VF 内，全部 lane 参与，由同一 warp 独占本次预留、写入和发布。
const uint32_t slots = jetty.num_slots(2U);
if (jetty.drain_until<TIMEOUT_CYCLES>(warp, slots, 1U) != 0) {
    return;
}
const uint32_t sq_pi = jetty.get_sq_pi();
if (jetty.write_nbi<request_completion>(warp, sq_pi, peer, dst, 2U, lane_sge) == 0) {
    jetty.ring_doorbell(warp, sq_pi + slots, 1U);
}
```
