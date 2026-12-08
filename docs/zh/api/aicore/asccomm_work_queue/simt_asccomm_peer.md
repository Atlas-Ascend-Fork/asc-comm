# asccomm_peer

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

头文件路径：`"asccomm_work_queue/asccomm_work_queue_simt.h"`（命名空间`asc::simt`）。

`asc::simt::asccomm_peer`封装与远端对端通信所需的远端元数据，是SIMD路径`asc::asccomm_peer`在SIMT执行空间的对应版本。构造时从通道列表`channels`中下标`channel_idx`的通道实体解析对端tpId、远端EID（Entity ID，功能实体标识）、远端注册内存的token元数据，并打包写入用户分配的48字节UB（Unified Buffer，统一缓冲区）对端描述符`asccomm_peer_entity`，供[asccomm_work_queue](./simt_asccomm_work_queue.md)的写接口通过`peer`参数引用。描述符还保存远端注册内存的基址与大小。

`asccomm_peer`与`asccomm_work_queue`需使用同一通道列表与同一`channel_idx`构造配对使用。

## 函数原型

```cpp
template <>
struct asccomm_peer<asc::COMM_PROTOCOL_UB_CTP> {
    __ubuf__ peer_entity* entity = nullptr;
    bool valid = false;

    __simt_callee__ __forceinline__ asccomm_peer(__ubuf__ peer_entity* entity, GM_ADDR channels, uint32_t channel_idx);
    __simt_callee__ __forceinline__ explicit asccomm_peer(__ubuf__ peer_entity* entity);
};
```

单参数构造函数绑定已经初始化且对当前lane可见的peer描述符。传入空指针时，`valid`为`false`。

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `entity` | 输入/输出 | 48字节UB描述符。三参数构造函数填充描述符，单参数构造函数绑定已填充的描述符。 |
| `channels` | 输入 | Host下发的设备侧通道列表（channel_list）基址，表项为uint64通道句柄数组，需在通道建立完成后使用。 |
| `channel_idx` | 输入 | 通道在通道列表中的下标，需与[asccomm_work_queue](./simt_asccomm_work_queue.md)构造时使用的下标一致。 |

## 返回值说明

构造函数无返回值。

## 约束说明

- 当前仅支持`COMM_PROTOCOL_UB_CTP`协议。
- 三参数构造函数需在通道初始化（通道建立完成、通道列表下发完成）后调用；`entity`或`channels`为空、通道列表项无效时，调试模式下触发Trap。

## 调用示例

asccomm_peer接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](https://gitcode.com/cann/asc-comm/blob/54f12a9a/examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Kernel侧从Host下发的通道列表channel_list中按下标channel_idx解析对端元数据，构造得到的peer供[asccomm_work_queue](./simt_asccomm_work_queue.md)写接口提交写任务时引用：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_peer_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、独立的SIMT批次状态
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    alignas(work_queue::batch_state) __ubuf__ uint8_t batch_buf[sizeof(work_queue::batch_state)]{};

    // 从通道列表channel_list中下标channel_idx的通道解析对端元数据，打包到peer_buf
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    // 构造时需与asccomm_peer使用同一通道列表与同一channel_idx
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), batch_buf, channel_list, channel_idx);
    warp.sync();

    // 通过写接口引用peer提交写任务，最后阻塞等待写任务完成
    queue.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
