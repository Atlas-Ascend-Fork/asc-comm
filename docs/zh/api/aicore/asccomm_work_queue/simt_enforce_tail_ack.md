# enforce_tail_ack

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

头文件：`asccomm_work_queue/asccomm_work_queue_simt.h`。

为普通延迟写批次的最后一条请求设置odr的第2位（保留低两位）、fence=1和cqe=1，不追加填充WQEBB，也不发布队列。

## 函数原型

```cpp
__simt_callee__ __forceinline__ int32_t enforce_tail_ack() const;
```

## 参数说明

无。

## 返回值说明

**表1** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 成功，或当前批次为空。 |
| `-1` | 批次预留失败，失败批次记录已被清除。 |

## 约束说明

- 所有生产者汇合后由一个线程调用。
- 成功后须先发布该批次，再执行drain。
- 返回`-1`时调用方须跳过发布并重试整批。

## 调用示例

enforce_tail_ack接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

以`do_commit`为`false`批量入队后，由一个线程为本批最后一条请求补上完成项，随后经V→S同步交给SIMD侧发布：

```cpp
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 批量提交的任务数量
constexpr uint32_t TASK_NUM = 4;
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_tail_ack_vf(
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

    // 以do_commit为false连续入队TASK_NUM笔写任务，任务先驻留在SQ中，尚未发布
    for (uint32_t i = 0; i < TASK_NUM; ++i) {
        jetty.write_nbi<false>(warp, peer, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // 所有生产者完成后，由一个线程为本批最后一条请求设置odr的第2位、fence=1、cqe=1
    jetty.enforce_tail_ack();
}

// SIMD侧：VF返回即完成V→S同步，发布该批次并等待完成
extern "C" __vector__ __global__ __aicore__ void work_queue_tail_ack_kernel(
    GM_ADDR channel_list, uint32_t channel_idx)
{
    // 用户分配的UB缓冲：工作队列描述符按sizeof(work_queue_info)分配（与VF共用同一UB布局，布局传递此处省略）
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];

    // 此处省略VF调用：生产者在VF内完成延迟写批量入队与enforce_tail_ack
    asc::simt::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 普通接口发布SIMT自动预留的表项
    jetty.ring_doorbell();
    // 等待本批任务完成
    jetty.drain<TIMEOUT_CYCLES>();
}
```
