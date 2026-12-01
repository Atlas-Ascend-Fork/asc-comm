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

头文件路径：`"asccomm_work_queue/asccomm_work_queue.h"`。

敲击工作队列SQ（Send Queue，发送队列）门铃，发布当前已入队的全部SQ表项。通常在调用写接口时将`do_commit`模板参数设为`false`连续入队多笔任务后显式调用，一次性发布积攒的任务。

发布依赖表项写操作的完成顺序：支持SIMT路径组装WQE、本路径敲门铃的跨核场景，此时需先完成全部WQE写操作再敲门铃，本核的门铃写不能对其它核发出的写排序。

## 函数原型

```cpp
__aicore__ inline void ring_doorbell();
```

## 返回值说明

无。

## 约束说明

- 当前仅支持UB_CTP协议。
- 调用前需通过[asccomm_work_queue](./asccomm_work_queue.md)构造函数绑定工作队列。
- 以`do_commit`为`false`入队的表项，需由后续`do_commit`为`true`的写接口或本接口在SQ（Send Queue，发送队列）溢出前发布（积攒任务的WQEBB数之和不得超过`sqDepth`，否则后续任务提交将因SQ溢出而失败），否则硬件不会处理已入队表项。
- 跨核场景下（如SIMT路径组装WQE、本路径敲门铃），需先完成全部WQE写操作再调用本接口，否则已入队表项可能不被硬件处理。

## 调用示例

ring_doorbell接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

Kernel侧先通过[asccomm_peer](./asccomm_peer.md)解析对端元数据并构造[asccomm_work_queue](./asccomm_work_queue.md)，以`do_commit`为`false`连续入队多笔写任务，再调用ring_doorbell一次性发布积攒的任务，最后调用[drain](./drain.md)等待全部任务完成：

```cpp
// CQE轮询超时周期数，超时后触发Trap
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 批量提交的任务数量
constexpr uint32_t TASK_NUM = 4;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_ring_doorbell_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符80字节、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), wqe_buf, channel_list, channel_idx);

    // 以do_commit为false连续入队TASK_NUM笔写任务，任务先积攒在SQ中，尚未发布
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        queue.write_nbi<TIMEOUT_CYCLES, false>(peer, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // 一次发布当前已入队的全部表项
    queue.ring_doorbell();

    // 阻塞等待全部任务完成
    queue.drain<TIMEOUT_CYCLES>();
}
```
