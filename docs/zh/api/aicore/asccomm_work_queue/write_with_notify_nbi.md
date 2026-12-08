# write_with_notify_nbi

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

将数据从本端`src_addr`写入远端`dst_addr`，并携带远端通知地址`notify_addr`和通知值`notify_value`，不等待完成即返回。`do_commit`模板参数设为`true`时入队并立即发布；设为`false`时仅入队不发布，后续由`do_commit`为`true`的写接口或[ring_doorbell](./ring_doorbell.md)发布积攒的任务。

## 函数原型

```cpp
template <bool do_commit = true>
__aicore__ inline int32_t write_with_notify_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes, GM_ADDR notify_addr,
    uint64_t notify_value);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `do_commit` | 是否随本次调用发布表项。`false`表示延迟发布，后续由`do_commit`为`true`的写接口或[ring_doorbell](./ring_doorbell.md)统一触发发布。默认`true`。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `peer` | 输入 | [asccomm_peer](./asccomm_peer.md)解析得到的远端对端元数据。 |
| `dst_addr` | 输出 | 远端目的GM（Global Memory，全局内存）绝对地址。 |
| `src_addr` | 输入 | 本端源GM绝对地址。 |
| `num_bytes` | 输入 | 写入长度，单位为字节。必须不超过256MB（256 * 1024 * 1024字节）。 |
| `notify_addr` | 输入 | 远端通知GM绝对地址。 |
| `notify_value` | 输入 | 远端通知值。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 写任务提交成功。 |

接口约束不满足时（如工作队列未就绪）通过调试期断言（Trap）报告错误，不返回错误码。

## 约束说明

- 当前仅支持`COMM_PROTOCOL_UB_CTP`协议。
- 调用前需通过[asccomm_peer](./asccomm_peer.md)完成对端元数据解析，并通过[asccomm_work_queue](./asccomm_work_queue.md)构造函数绑定工作队列；工作队列未就绪时调试模式下触发Trap。
- 单个`write_with_notify_nbi`任务占用2个WQEBB（WQE Basic Block，WQE基本块）；`do_commit`模板参数设为`false`时延迟发布，积攒的任务需在SQ耗尽前通过后续`do_commit`为`true`的写接口或[ring_doorbell](./ring_doorbell.md)发布。调用方须按 WQEBB 数控制未回收的 SQ 占用。
- `dst_addr`需落在对端注册内存范围内，`src_addr`为本端源地址。

## 调用示例

write_with_notify_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，通道初始化和数据校验流程参见[01_asccomm_work_queue_urma](https://gitcode.com/cann/asc-comm/blob/54f12a9a/examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

```cpp
// CQE轮询超时周期数，超时后触发Trap
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;
// 写任务完成后写入远端通知地址的通知值
constexpr uint64_t NOTIFY_VAL = 1U;

using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_notify_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR remote_notify_addr, uint32_t wqe_event_id)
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

    // 本端local_buffer数据写入远端remote_buffer，任务完成后向远端notify_addr写入通知值
    queue.write_with_notify_nbi(
        peer, remote_buffer, local_buffer, BYTES, remote_notify_addr, NOTIFY_VAL);

    // 阻塞等待写任务完成
    queue.drain<TIMEOUT_CYCLES>();
}
```
