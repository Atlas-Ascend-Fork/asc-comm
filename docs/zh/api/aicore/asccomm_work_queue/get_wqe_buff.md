---
okftype: reference.api
description: "Get the SIMD WQE staging buffer."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_wqe_buff
version: ">=9.2.0"
---
# get_wqe_buff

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

头文件：`asccomm_work_queue/asccomm_work_queue.h`。

返回当前绑定的SIMD WQE暂存区地址。暂存区由调用方分配并持有，不属于SIMT批次状态。

## 函数原型

```cpp
__aicore__ inline __ubuf__ uint8_t* get_wqe_buff() const;
```

## 参数说明

无。

## 返回值说明

`__ubuf__ uint8_t*`，当前绑定的SIMD WQE暂存区地址；未调用[set_wqe_buff](./set_wqe_buff.md)绑定时返回空指针。

## 约束说明

- 暂存区大小不小于128字节，且须与SIMT批次状态分别分配。
- 返回地址仅在绑定有效期内可用，重新绑定后须以新地址为准。

## 调用示例

get_wqe_buff接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；Kernel入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

```cpp
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_get_wqe_buff_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, uint32_t wqe_event_id)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按sizeof(work_queue_info)分配、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 绑定暂存区与同步事件，事件号由调用方预留
    jetty.set_wqe_buff(wqe_buf, static_cast<event_t>(wqe_event_id));
    // 读取当前绑定的暂存区地址；未绑定时为空指针，可在提交WQE前据此确认绑定已生效
    __ubuf__ uint8_t* wqe_buff = jetty.get_wqe_buff();

    // 绑定生效后提交写任务，写接口在暂存区内组包WQE；等待任务完成
    jetty.write_nbi(peer, remote_buffer, local_buffer, BYTES);
    jetty.drain<TIMEOUT_CYCLES>();
}
```
