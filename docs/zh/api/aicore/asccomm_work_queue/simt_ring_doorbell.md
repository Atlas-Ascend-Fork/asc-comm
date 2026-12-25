# ring_doorbell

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

敲击工作队列SQ（Send Queue，发送队列）门铃，发布当前已入队的全部SQ表项。`do_commit`为`false`的写任务驻留在SQ中，通过本接口统一发布。组内线程0更新SQ游标，首个warp的lane 0～15各写入8字节，共同发布对齐的128字节DWQE。接口内部完成发布前后的组内同步。

发布依赖表项写操作的完成顺序：本接口支持SIMT路径组装WQE、SIMD路径敲门铃的跨核协作场景，此时需先完成全部WQE写操作再敲门铃。

## 函数原型

```cpp
template <typename coop_group>
__simt_callee__ __forceinline__ void ring_doorbell(const coop_group& group) const;
```

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `group` | 输入 | SIMT协同线程组。组内所有线程共同调用本接口。 |

## 返回值说明

无。

## 约束说明

- 当前仅支持UB_CTP协议。
- 调用前需通过[asccomm_work_queue](./simt_asccomm_work_queue.md)构造函数绑定工作队列。
- SIMT发布非空批次时额外占用2个填充WQEBB，均不请求CQE。空批次不发布，不推进SQ和CQ生产游标。
- 发布组至少需有16个线程，首个warp的lane 0～15须同时参与。线程数不足16时，接口触发Trap。
- 以`do_commit`为`false`入队的表项，需通过本接口发布，否则硬件不会处理已入队表项。
- 跨核场景下（如本路径组装WQE、SIMD路径的[ring_doorbell](./ring_doorbell.md)敲门铃），需先完成全部WQE写操作再敲门铃，否则已入队表项可能不被硬件处理。

## 调用示例

ring_doorbell接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Kernel侧先通过[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据并构造[asccomm_work_queue](./simt_asccomm_work_queue.md)，在warp级协同线程组内以`do_commit`为`false`连续入队多笔写任务，再调用ring_doorbell一次性发布积攒的任务，最后调用[drain](./simt_drain.md)等待全部任务完成：

```cpp
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 批量提交的任务数量
constexpr uint32_t TASK_NUM = 4;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_ring_doorbell_vf(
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

    // 以do_commit为false连续入队TASK_NUM笔写任务，任务先驻留在SQ中，尚未发布
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        queue.write_nbi<false>(warp, peer, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // 一次发布当前已入队的全部表项
    queue.ring_doorbell(warp);

    // 阻塞等待全部任务完成
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
