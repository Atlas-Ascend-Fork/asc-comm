---
okftype: reference.api
description: "Bind an initialized UB queue descriptor while producers are idle."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.set_wq_buff
version: ">=9.2.0"
---
# set_wq_buff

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

绑定已初始化的UB队列描述符，保留描述符内容。

## 函数原型

```cpp
__aicore__ inline void set_wq_buff(__ubuf__ work_queue* wq_buff);
```

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `wq_buff` | 输入 | 已初始化的UB工作队列描述符地址，指向按`sizeof(work_queue)`分配的簿记区；绑定后描述符内容保持不变。 |

## 返回值说明

无。

## 约束说明

- 仅可在生产者空闲时重新绑定，绑定过程不执行同步。
- `wq_buff`须为已初始化的描述符；传入空指针时队列置为未就绪状态。
- 描述符须在所有使用者结束后才可释放。

## 调用示例

set_wq_buff接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；Kernel入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

同一队列对象在生产者空闲时换绑另一通道的已初始化描述符：

```cpp
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// CQE轮询超时周期数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_set_wq_buff_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, uint32_t next_channel_idx,
    GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // 用户分配的UB缓冲：对端描述符48字节、两个工作队列描述符各按sizeof(work_queue_info)分配
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t next_wq_buf[sizeof(work_queue_info)];

    // 构造队列并初始化当前通道的描述符
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 此处省略任务提交：生产者提交任务并等待全部完成，队列进入空闲

    // 初始化下一通道的描述符
    asc::urma_jetty<> next_jetty(reinterpret_cast<__ubuf__ work_queue_info*>(next_wq_buf), channel_list, next_channel_idx);
    // 生产者空闲时换绑到下一通道的描述符，描述符内容保持不变
    jetty.set_wq_buff(reinterpret_cast<__ubuf__ work_queue_info*>(next_wq_buf));

    // 换绑后解析下一通道的对端元数据，即可在该通道上继续提交任务
    const peer_info next_peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, next_channel_idx);
    jetty.write_nbi(next_peer, remote_buffer, local_buffer, BYTES);
    jetty.drain<TIMEOUT_CYCLES>();
}
```
