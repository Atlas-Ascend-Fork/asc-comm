# get_wq_buff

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

返回已初始化的UB队列描述符。描述符由调用方分配并持有，本接口不复制描述符内容。

## 函数原型

```cpp
__aicore__ inline __ubuf__ work_queue* get_wq_buff() const;
```

## 参数说明

无。

## 返回值说明

`__ubuf__ work_queue*`，已初始化的UB工作队列描述符地址。工作队列描述符由调用方按`sizeof(work_queue)`分配。

## 约束说明

- 返回的描述符须已由[urma_jetty](./urma_jetty.md)构造函数初始化，未初始化的描述符不可用。
- 描述符须在所有使用者（含SIMT侧队列）结束后才可释放。
- 与SIMT队列交接前，须完成描述符初始化并同步所有生产者。

## 调用示例

get_wq_buff接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；Kernel入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

SIMD侧初始化队列后，将描述符指针写入调用方约定的GM交接位置；SIMT侧从该位置读出指针，再用绑定已有描述符的构造函数绑定该描述符：

```cpp
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using work_queue_info = asc::urma_jetty<>::work_queue;
using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;

// SIMD侧：构造队列初始化描述符，并将描述符指针写入GM交接位置
extern "C" __vector__ __global__ __aicore__ void work_queue_get_wq_buff_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR wq_handoff)
{
    // 用户分配的UB缓冲：工作队列描述符按sizeof(work_queue_info)分配
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];

    // 构造工作队列，由构造函数填充描述符
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channel_list, channel_idx);
    // 取出已初始化的描述符，指针写入GM交接位置，供SIMT侧读取
    *reinterpret_cast<__gm__ uint64_t*>(wq_handoff) = reinterpret_cast<uint64_t>(jetty.get_wq_buff());
}

// SIMT侧：读出描述符指针并绑定，随后在该队列上提交任务
__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_attach_vf(
    GM_ADDR wq_handoff, GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：对端描述符48字节、独立的SIMT批次状态（首次绑定前清零）
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    alignas(asc::urma_jetty<>::batch_state) __ubuf__ uint8_t batch_buf[sizeof(asc::urma_jetty<>::batch_state)]{};

    // 读取SIMD写入的描述符指针；访问前须确保SIMD已完成描述符初始化
    auto* wq_buff = reinterpret_cast<__ubuf__ work_queue_info*>(*reinterpret_cast<__gm__ uint64_t*>(wq_handoff));
    // 绑定该描述符，与SIMD共享队列元数据
    asc::urma_jetty<> simt_jetty(wq_buff, batch_buf);
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    warp.sync();

    // 绑定后即可在该队列上提交写任务并等待完成
    simt_jetty.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);
    simt_jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
