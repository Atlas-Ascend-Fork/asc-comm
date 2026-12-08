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

- `ring_doorbell()`发布队列已自动预留并计入SQ生产游标的表项。
- `ring_doorbell(end_sq_pi, num_cqe)`与 [SQ-indexed WRITE](./simt_write_nbi.md#指定sq位置写的游标与容量)重载`write_nbi(group, sq_pi, peer, dst, num_valid_sges, sge)`配套使用。调用方为每条WRITE指定SQ位置，SIMT生产者完成本批载荷和WQE写入，经V→S同步后由SIMD发布。

## 函数原型

```cpp
__aicore__ inline void ring_doorbell();
__aicore__ inline void ring_doorbell(uint32_t end_sq_pi, uint32_t num_cqe);
```

## 返回值说明

无。

## 约束说明

- 当前仅支持`COMM_PROTOCOL_UB_CTP`协议。
- 调用前需通过[asccomm_work_queue](./asccomm_work_queue.md)构造函数绑定工作队列。
- 以`do_commit`为`false`入队的表项，需由后续`do_commit`为`true`的写接口或本接口发布，否则硬件不会处理已入队表项。
- 同一AIV上，SIMT自动预留的延迟WRITE全部完成后，由一个线程调用`enforce_tail_ack()`。成功后完成V→S同步，再由SIMD调用无参数的`ring_doorbell()`。

`end_sq_pi`指向区间末尾之后的第一个WQEBB，`num_cqe`只计本次新发布区间请求的CQE。本次区间内所有WQE均未请求CQE时，传入`num_cqe = 0`。SIMD发布不追加NOP。若显式调用[write_nop_nbi](./write_nop_nbi.md)，发布者须计入该NOP占用的一个WQEBB及其请求的CQE。

## 调用示例

ring_doorbell接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，通道初始化和数据校验流程参见[01_asccomm_work_queue_urma](https://gitcode.com/cann/asc-comm/blob/54f12a9a/examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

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
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, uint32_t wqe_event_id)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符80字节、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 调用方为本队列预留有效事件号，供PIPE_S与PIPE_MTE3双向同步；不得与未完成的事件复用。
    queue.set_wqe_buff(wqe_buf, static_cast<event_t>(wqe_event_id));

    // 以do_commit为false连续入队TASK_NUM笔写任务，任务先积攒在SQ中，尚未发布
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        queue.write_nbi<false>(peer, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // 一次发布当前已入队的全部表项
    queue.ring_doorbell();

    // 阻塞等待全部任务完成
    queue.drain<TIMEOUT_CYCLES>();
}
```
