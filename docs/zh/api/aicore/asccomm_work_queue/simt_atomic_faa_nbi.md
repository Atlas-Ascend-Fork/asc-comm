---
okftype: reference.api
description: "Add add_val to remote dst_addr and fetch its old value to local fetch_addr."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.atomic_faa_nbi
aliases:
  - 原子加
  - 原子
version: ">=9.2.0"
---
# atomic_faa_nbi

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

将`add_val`原子加到远端`dst_addr`，并把加法前的值写回本端`fetch_addr`。单个`atomic_faa_nbi`任务在发送队列中占用2个WQEBB（WQE Basic Block，WQE基本块，128字节）。

## 函数原型

```cpp
template <typename T, bool do_commit = true, typename coop_group = asccomm_coop_thread,
          auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__simt_callee__ __forceinline__ int32_t atomic_faa_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR fetch_addr, T add_val) const;
```

## 参数说明

| 参数 | 说明 |
| --- | --- |
| `T` | 支持`int32_t`、`uint32_t`、`int64_t`和`uint64_t`。 |
| `do_commit` | 默认`true`，入队后立即发布。设为`false`时只入队，需在所有生产者汇合后调用[ring_doorbell](./simt_ring_doorbell.md)。 |
| `coop_group`、`group` | 协同线程组类型和实例。组内成员一致参与，立即发布需要16至32个线程。 |
| `config` | 默认`ASCCOMM_DEFAULT_WQE_CFG`，要求`inline_en=0`。延迟请求可用`cqe=1`请求完成项。立即请求和批尾强制请求一个CQE，详见[WQE配置与完成语义](./simt_urma_jetty.md#wqe配置与完成语义)。 |
| `peer` | 已初始化的[对端实体](./simt_asccomm_peer.md)。 |
| `dst_addr` | 远端被原子更新的地址，按`sizeof(T)`对齐。 |
| `fetch_addr` | 本端接收原值的地址，按`sizeof(T)`对齐。 |
| `add_val` | 类型为`T`的加数。 |

## 返回值说明

返回`0`表示调用成功。默认不等待完成。参数检查或队列预留失败、延迟提交时`wqe_buff`为空、立即提交时仍有未收尾的延迟预留，均返回`-1`。`auto_poll_cq=1`只允许立即提交，发布后轮询失败也返回`-1`，此时请求已发布。直接重试可能导致远端重复累加。

描述符或通道上下文无效时，调试模式下触发Trap。

## 约束说明

- 当前仅支持UB_CTP协议。
- 两端地址须位于有效的注册范围内，在请求完成前保持缓冲区有效。
- 读取本端结果前须先确认请求已完成。
- 每次调用最多一个warp。多warp延迟入队时各warp分别调用，并使用独立的回写位置。
- 延迟提交（`do_commit`模板参数为`false`）时，本接口不支持自动轮询CQE，积攒的任务占用的WQEBB数与本次SIMT发布额外预留的2个WQEBB之和不得超过`sqDepth`，须在SQ（Send Queue，发送队列）溢出前通过[ring_doorbell](./simt_ring_doorbell.md)发布，并按需通过[drain](./simt_drain.md)等待完成以回收占用。
- `asccomm_coop_thread`用于单线程延迟提交。生产者和发布者须共享同一组`wq_buff`和非空的`wqe_buff`，可使用不同的队列实例。所有生产者汇合且入队均成功后，由至少16个线程协作发布。

## 调用示例

以下代码在一个完整warp中执行，`queue`与`peer`已初始化。完整的立即提交和延迟提交示例见[SIMT WorkQueue样例](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

```cpp
const asc::simt::asccomm_coop_warp warp{};
int32_t rc = jetty.atomic_faa_nbi<uint64_t>(warp, peer, remote_addr, local_result, 1ULL);
if (rc == 0) {
    rc = jetty.drain<1000000U>(warp);
}
// rc为0时可读取本端结果。
```
