---
okftype: reference.api
description: "Enqueue a read-reduce WQE on the work-queue SQ without waiting for completion."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.read_reduce_nbi
version: ">=9.2.0"
---
# read_reduce_nbi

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

从远端`src_addr`读取数据，与本端`dst_addr`处的现有值按元素执行归约计算，结果写回本端`dst_addr`（即`dst = reduce(dst, src)`），不等待完成即返回。`do_commit`模板参数设为`true`时入队并立即发布；设为`false`时仅入队不发布，后续由`do_commit`为`true`的读接口或[ring_doorbell](./ring_doorbell.md)发布积攒的任务。

单个`read_reduce_nbi`任务在发送队列中占用1个WQEBB（WQE Basic Block，WQE基本块，64字节）。

## 函数原型

```cpp
template <typename T, asccomm_reduce_op reduce_op, bool do_commit = true, auto const& config = ASCCOMM_JETTY_DEFAULT_CFG>
__aicore__ inline int32_t read_reduce_nbi(const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t count);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `T` | 归约的元素类型。仅支持`int8_t`、`int16_t`、`int32_t`、`uint32_t`、`half`、`float`和`bfloat16_t`，其他类型编译期报错。 |
| `reduce_op` | 归约操作。取值为`asc::asccomm_reduce_op`枚举的`MAX`、`MIN`或`SUM`，其他取值编译期报错。 |
| `do_commit` | 是否随本次调用发布表项。`false`表示延迟发布，后续由`do_commit`为`true`的读接口或[ring_doorbell](./ring_doorbell.md)统一触发发布。默认`true`。 |
| `config` | 默认使用`ASCCOMM_JETTY_DEFAULT_CFG`（`{5,1,0,1,0,0}`），类型为 `asc::wqe_config`，字段依次为 `odr`、`fence`、`se`、`cqe`、`inline_en`、`auto_poll_cq`。本接口要求`cqe=1`、`inline_en=0`。`se`设置WQE的远端事件标志。 |

如需在读接口内等待完成，使用 `asc::wqe_config` 并将第六个字段 `auto_poll_cq` 置 1。必须同时设置`do_commit=true`。读接口敲发送队列门铃后，会等待截至本次发布的全部预期CQE，包括此前已发布的请求和随本次一起发布的延迟请求所请求的CQE。

提交后自动轮询读到错误 CQE 时会记录错误并触发 Trap，轮询超时同样触发 Trap。等待单条CQE的超时为`ASCCOMM_POLLCQ_CYCLES`（1000000000个周期）。显式调用[drain](./drain.md)时，超时由调用方指定。

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `peer` | 输入 | [asccomm_peer](./asccomm_peer.md)解析得到的远端对端元数据。 |
| `dst_addr` | 输入/输出 | 本端目的GM（Global Memory，全局内存）绝对地址。调用前需预置参与归约的初值，归约结果写回该地址。 |
| `src_addr` | 输入 | 远端源GM绝对地址，即对端注册内存中提供归约数据的地址。 |
| `count` | 输入 | 参与归约的元素个数。归约总长度为`count * sizeof(T)`字节，必须大于0且不超过256MB（`256 * 1024 * 1024`字节）。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 读归约任务提交成功。`do_commit=true`时已敲门铃发布任务。若同时设置`config.auto_poll_cq=1`，接口已成功回收截至本次发布的全部预期CQE。 |
| `-1` | 入队前回收CQE失败，本次任务未发布。 |

接口约束不满足时（如工作队列未就绪）通过调试期断言（Trap）报告错误，不返回错误码。设置`config.auto_poll_cq=1`时，发布后自动轮询遇到错误CQE同样通过调试期断言（Trap）报告错误。

## 约束说明

- 当前仅支持UB_CTP协议。
- `count * sizeof(T)`为归约总长度，单位为字节，必须大于0且不超过256MB（`256 * 1024 * 1024`字节）。
- `T`与`reduce_op`在编译期校验，不支持的类型或归约操作编译失败。
- `dst_addr`为就地归约：调用前`dst_addr`处需预置参与归约的初值，归约结果覆盖写回该地址。
- 调用前需通过[asccomm_peer](./asccomm_peer.md)完成对端元数据解析，并通过[urma_jetty](./urma_jetty.md)构造函数绑定工作队列，再调用[set_wqe_buff](./set_wqe_buff.md)绑定WQE暂存缓冲。工作队列未就绪时调试模式下触发Trap。
- `dst_addr`需落在本端注册内存范围内，`src_addr`为对端注册内存中的源地址。
- `do_commit`模板参数设为`false`时延迟发布，本接口不支持自动轮询CQE，积攒的任务占用的WQEBB数之和不得超过`sqDepth`，需在SQ（Send Queue，发送队列）溢出前通过后续`do_commit`为`true`的读接口或[ring_doorbell](./ring_doorbell.md)发布，并按需通过[drain](./drain.md)等待完成以回收占用。
- 归约结果何时写回本端不确定，需通过[drain](./drain.md)等待任务完成后再访问`dst_addr`处的结果。

## 调用示例

read_reduce_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

```cpp
// CQE轮询超时周期数，超时后触发Trap
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次归约的元素个数（uint32_t类型）
constexpr uint64_t COUNT = 64;

using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_read_reduce_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    jetty.set_wqe_buff(wqe_buf, EVENT_ID0);

    // 对local_buffer按元素SUM就地归约：初值须在调用前预置，远端数据与初值逐元素相加，结果写回local_buffer
    jetty.read_reduce_nbi<uint32_t, asc::asccomm_reduce_op::SUM>(peer, local_buffer, remote_buffer, COUNT);

    // 阻塞等待读归约任务完成
    jetty.drain<TIMEOUT_CYCLES>();
}
```
