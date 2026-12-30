---
okftype: reference.api
description: "Enqueue a URMA write WQE and notify the remote side once it completes."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.write_with_notify_nbi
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

头文件路径：`"asccomm_work_queue/asccomm_work_queue.h"`。

将数据从本端`src_addr`写入远端`dst_addr`，并携带远端通知地址`notify_addr`和通知值`notify_value`，默认异步返回。`do_commit`模板参数设为`true`时入队并立即发布；设为`false`时仅入队不发布，后续由`do_commit`为`true`的写接口或[ring_doorbell](./ring_doorbell.md)发布积攒的任务。

单个`write_with_notify_nbi`任务在发送队列中占用2个WQEBB（WQE Basic Block，WQE基本块，128字节）。

## 函数原型

```cpp
template <bool do_commit = true, auto const& config = ASCCOMM_JETTY_DEFAULT_CFG>
__aicore__ inline int32_t write_with_notify_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes, GM_ADDR notify_addr,
    uint64_t notify_value);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `do_commit` | 是否随本次调用发布表项。`false`表示延迟发布，后续由`do_commit`为`true`的写接口或[ring_doorbell](./ring_doorbell.md)统一触发发布。默认`true`。 |
| `config` | 默认使用`ASCCOMM_JETTY_DEFAULT_CFG`（`{5,1,0,1,0,0}`），类型为 `asc::wqe_config`，字段依次为 `odr`、`fence`、`se`、`cqe`、`inline_en`、`auto_poll_cq`。本接口要求`cqe=1`、`inline_en=0`。`se`设置WQE的远端事件标志；带通知写的通知地址和值由独立的通知上下文传递。 |

写入新任务前，如果尚待回收的完成记录（CQE）数量达到完成队列容量，接口会先等待并回收一批CQE，再将新任务入队。

如需在写接口内等待完成，使用 `asc::wqe_config` 并将第六个字段 `auto_poll_cq` 置 1。必须同时设置`do_commit=true`。写接口敲发送队列门铃后，会等待截至本次发布的全部预期CQE，包括此前已发布的写请求和随本次一起发布的延迟写请求所请求的CQE。

提交后自动轮询读到错误 CQE 时会记录错误并触发 Trap。入队前回收遇到错误 CQE 时返回 -1，本次任务未入队。两处轮询超时均触发 Trap。等待单条CQE的超时均为`ASCCOMM_POLLCQ_CYCLES`（1000000000个周期）。显式调用[drain](./drain.md)时，超时由调用方指定。

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `peer` | 输入 | [asccomm_peer](./asccomm_peer.md)解析得到的远端对端元数据。 |
| `dst_addr` | 输出 | 远端目的GM（Global Memory，全局内存）绝对地址。 |
| `src_addr` | 输入 | 本端源GM绝对地址。 |
| `num_bytes` | 输入 | 写入长度，单位为字节。 |
| `notify_addr` | 输出 | 远端通知GM绝对地址。 |
| `notify_value` | 输入 | 远端通知值。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | WQE已入队。`do_commit=true`时已敲门铃发布任务。若同时设置`config.auto_poll_cq=1`，接口已成功回收截至本次发布的全部预期CQE。 |
| `-1` | 入队前回收CQE失败，本次任务未发布。 |

接口约束不满足时（如工作队列未就绪）通过调试期断言（Trap）报告错误，不返回错误码。设置`config.auto_poll_cq=1`时，发布后自动轮询遇到错误CQE同样通过调试期断言（Trap）报告错误。

## 约束说明

- 当前仅支持UB_CTP协议。
- 写入长度`num_bytes`需大于0，且不超过256MB（`256 * 1024 * 1024`字节）。
- 远端写入区间（起始地址`dst_addr`、长度为`num_bytes`字节）和远端通知地址（起始地址`notify_addr`、长度为8字节）必须落在通道注册的远端注册内存范围内。
- 调用前需通过[asccomm_peer](./asccomm_peer.md)完成对端元数据解析，并通过[urma_jetty](./urma_jetty.md)构造函数绑定工作队列，再调用[set_wqe_buff](./set_wqe_buff.md)绑定WQE暂存缓冲。工作队列未就绪时调试模式下触发Trap。
- `do_commit`模板参数设为`false`时延迟发布，本接口不支持自动轮询CQE，积攒的任务占用的WQEBB数之和不得超过`sqDepth`，需在SQ（Send Queue，发送队列）溢出前通过后续`do_commit`为`true`的写接口或[ring_doorbell](./ring_doorbell.md)发布，并按需通过[drain](./drain.md)等待完成以回收占用。

## 调用示例

write_with_notify_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，通道初始化和数据校验流程参见[01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

```cpp
// CQE轮询超时周期数，超时后触发Trap
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次通信数据传输大小
constexpr uint64_t BYTES = 256;
// 写任务完成后写入远端通知地址的通知值
constexpr uint64_t NOTIFY_VAL = 1U;

using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_notify_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR remote_notify_addr, uint32_t wqe_event_id)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 调用方为本队列预留有效事件号，供PIPE_S与PIPE_MTE3双向同步；不得与未完成的事件复用。
    jetty.set_wqe_buff(wqe_buf, static_cast<event_t>(wqe_event_id));

    // 本端local_buffer数据写入远端remote_buffer，任务完成后向远端notify_addr写入通知值
    jetty.write_with_notify_nbi(
        peer, remote_buffer, local_buffer, BYTES, remote_notify_addr, NOTIFY_VAL);

    // 阻塞等待写任务完成
    jetty.drain<TIMEOUT_CYCLES>();
}
```
