# drain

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

阻塞等待当前工作队列中所有已提交WQE（Work Queue Element，工作队列元素）完成：轮询CQ（Completion Queue，完成队列）直到完成记录数量达到期望值。轮询由协同线程组`group`中的单个线程执行，结果广播给组内全部线程。写接口`write_nbi`、`write_value_nbi`、`write_with_notify_nbi`均为异步接口，数据落地需以本接口返回为准。

## 函数原型

```cpp
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t drain(const coop_group& group) const;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `timeout_cycles` | 轮询CQE等待完成的超时周期数，超过该周期数仍未等到CQE时返回`-1`。 |
| `coop_group` | SIMT协同线程组类型，由`group`实参推导。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组。接口内部完成组内同步，轮询由单个线程执行，结果广播给组内全部线程。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 所有已提交任务完成。 |
| `-1` | 操作失败。完成记录错误（CQE状态或子状态非0）、轮询重试超过`timeout_cycles`时返回。 |

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 当前仅支持UB_CTP协议。
- 调用前需通过[asccomm_work_queue](./simt_asccomm_work_queue.md)构造函数绑定工作队列。
- 已提交任务占用WQEBB（WQE Basic Block，WQE基本块），需在SQ（Send Queue，发送队列）溢出前调用drain等待任务完成，以释放已完成任务占用的WQEBB及对应完成记录；SQ耗尽后继续提交任务将因SQ溢出而失败。
- 与SIMD路径的[drain](./drain.md)不同，本接口轮询超时不触发Trap，而是返回`-1`。

## 调用示例

drain接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Kernel侧先通过[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据并构造[asccomm_work_queue](./simt_asccomm_work_queue.md)，调用write_nbi提交写任务后调用drain阻塞等待全部任务完成，完成结果广播给warp内全部线程：

```cpp
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_drain_vf(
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

    // 提交写任务后阻塞等待其完成，结果广播给warp内全部线程
    queue.write_nbi<TIMEOUT_CYCLES>(warp, peer, remote_buffer, local_buffer, BYTES);
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
