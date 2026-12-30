---
okftype: reference.api
description: "Resolve the remote peer metadata of a channel into user-allocated UB memory."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.peer_init
aliases:
  - 对端
  - 元数据
version: ">=9.2.0"
---
# asccomm_peer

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

`asc::asccomm_peer`封装与远端对端通信所需的远端元数据。构造时从通道列表`channels`中下标`channel_idx`的通道实体解析对端tpId、远端EID（Entity ID，功能实体标识）、远端注册内存的token元数据，并打包写入用户分配的48字节UB（Unified Buffer，统一缓冲区）对端描述符`asccomm_peer_entity`，供[urma_jetty](./urma_jetty.md)的读/写接口通过`peer`参数引用。

## 函数原型

```cpp
template <>
struct asccomm_peer<asc::COMM_PROTOCOL_UB_CTP> {
    __ubuf__ peer_entity* entity = nullptr;
    bool valid = false;

    __aicore__ inline asccomm_peer(__ubuf__ peer_entity* entity, GM_ADDR channels, uint32_t channel_idx);
};
```

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `entity` | 输出 | 对端描述符`asccomm_peer_entity`在UB中的地址，大小48字节，各成员由构造函数填充，用户无需初始化字段内容。 |
| `channels` | 输入 | Host下发的设备侧通道列表（channel_list）基址，表项为uint64通道句柄数组，需在通道建立完成后使用。 |
| `channel_idx` | 输入 | 通道在通道列表中的下标，需与[urma_jetty](./urma_jetty.md)构造时使用的下标一致。 |

## 返回值说明

构造函数无返回值。

## 约束说明

- 当前仅支持UB_CTP协议。
- 需在通道初始化（通道建立完成、通道列表下发完成）后调用；`entity`或`channels`为空、通道列表项无效时，调试模式下触发Trap。
- `asccomm_peer`与`urma_jetty`需基于同一通道列表`channels`和同一`channel_idx`构造，并配对使用。
- 用户需分配48字节UB内存作为对端描述符，各成员由构造函数填充。

## 调用示例

asccomm_peer接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

Kernel侧从Host下发的通道列表channel_list中按下标channel_idx解析对端元数据，构造得到的peer供[urma_jetty](./urma_jetty.md)写接口提交写任务时引用：

```cpp
// CQE轮询超时周期数，超时后触发Trap
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_peer_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, uint32_t wqe_event_id)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 从通道列表channel_list中下标channel_idx的通道解析对端元数据，打包到peer_buf
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    // 构造时需与asccomm_peer使用同一通道列表与同一channel_idx
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 调用方为本队列预留有效事件号，供PIPE_S与PIPE_MTE3双向同步；不得与未完成的事件复用。
    jetty.set_wqe_buff(wqe_buf, static_cast<event_t>(wqe_event_id));

    // 通过写接口引用peer提交写任务，最后阻塞等待写任务完成
    jetty.write_nbi(peer, remote_buffer, local_buffer, BYTES);
    jetty.drain<TIMEOUT_CYCLES>();
}
```
