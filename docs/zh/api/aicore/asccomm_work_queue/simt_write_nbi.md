# write_nbi

## 产品支持情况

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

将本端数据写入远端`dst_addr`，不等待完成即返回。支持连续写和多SGE（Scatter-Gather Element，离散内存段描述）离散写两种模式：连续写模式将本端`src_addr`起始的单段连续数据写入远端`dst_addr`；多SGE离散写模式将`sges`给出的多个离散源段写入远端`dst_addr`，写入数据为各源段依次拼接的结果。

## 函数原型

普通接口：

```cpp
template <int64_t timeout_cycles, bool do_commit = true, typename coop_group = asccomm_coop_thread>
__simt_callee__ __forceinline__ int32_t write_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;
```

多SGE接口：

```cpp
template <int64_t timeout_cycles, uint32_t sge_num, bool do_commit = true, typename coop_group = asccomm_coop_thread>
__simt_callee__ __forceinline__ int32_t
write_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, const asccomm_sge* sges) const;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `timeout_cycles` | 轮询CQE等待完成的超时周期数，超过该周期数仍未等到CQE时返回`-1`。 |
| `sge_num` | 多SGE接口的源段（SGE，Scatter-Gather Element，离散内存段描述）个数，取值范围[1, 12]。 |
| `do_commit` | 是否随本次调用发布表项。`false`表示延迟发布，后续由`do_commit`为`true`的写接口或[ring_doorbell](./simt_ring_doorbell.md)统一触发发布。默认`true`。 |
| `coop_group` | SIMT协同线程组类型，默认值为`asccomm_coop_thread`；多SGE接口要求warp级线程组（如`asccomm_coop_warp`）。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组，用于组内同步与协同提交。 |
| `peer` | 输入 | [asccomm_peer](./simt_asccomm_peer.md)解析得到的远端对端元数据。 |
| `dst_addr` | 输出 | 远端目的GM（Global Memory，全局内存）地址。 |
| `src_addr` | 输入 | 本端源GM地址。 |
| `num_bytes` | 输入 | 写入长度，单位为字节。必须不超过256MB（256 * 1024 * 1024字节）。 |
| `sges` | 输入 | 本端离散内存段描述[asccomm_sge](./asccomm_sge.md)数组（多SGE接口），每个元素包含`addr`（段起始GM地址）与`len`（段长度，单位为字节），元素个数为`sge_num`，写入远端的数据为各源段依次拼接的结果。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 写任务提交成功。 |
| `-1` | 操作失败。`num_bytes`为0或大于256MB、SQ空间预留失败、`do_commit`为`true`且协同线程组规模超过32线程时返回。 |

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 仅支持UB_CTP协议。
- `dst_addr`需落在对端注册内存范围内，`src_addr`为本端源地址。
- `num_bytes`为传输长度，单位为字节，必须大于0且不超过256MB（256 * 1024 * 1024字节）。

**普通接口**

- 调用前需通过[asccomm_peer](./simt_asccomm_peer.md)完成对端元数据解析，并通过[asccomm_work_queue](./simt_asccomm_work_queue.md)构造函数绑定工作队列。
- `do_commit`模板参数设为`false`时任务延迟发布，后续需要由`do_commit`为`true`的写接口或[ring_doorbell](./simt_ring_doorbell.md)统一触发发布。
- 单个普通写任务占用1个WQEBB（WQE Basic Block，WQE基本块）；延迟发布时，积攒的任务需在SQ（Send Queue，发送队列）溢出前通过`do_commit`为`true`的写接口或[ring_doorbell](./simt_ring_doorbell.md)发布（积攒任务的WQEBB数之和不得超过`sqDepth`，否则后续任务提交将因SQ溢出而失败），并按需通过[drain](./simt_drain.md)等待完成以回收占用。
- `do_commit`为`true`时协同线程组规模不超过32线程，超过时接口返回`-1`。

**多SGE接口**

- 多SGE接口要求warp级协同线程组，`sge_num`取值范围为[1, 12]；各源段需有效（`addr`非0且`len`大于0）；单次写载荷不超过4个WQEBB。

## 调用示例

write_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

普通接口：

```cpp
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符80字节、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // 本端local_buffer数据写入远端remote_buffer
    queue.write_nbi<TIMEOUT_CYCLES>(warp, peer, remote_buffer, local_buffer, BYTES);

    // 阻塞等待写任务完成
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```

多SGE接口：

```cpp
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_sge_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符80字节、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);
    warp.sync();

    // 2个离散源段，写入远端的数据为两段依次拼接的结果
    asc::simt::asccomm_sge sges[2] = {
        {reinterpret_cast<uint64_t>(local_buffer), BYTES / 2},
        {reinterpret_cast<uint64_t>(local_buffer) + BYTES / 2, BYTES / 2},
    };
    queue.write_nbi<TIMEOUT_CYCLES, 2>(warp, peer, remote_buffer, sges);

    // 阻塞等待写任务完成
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
