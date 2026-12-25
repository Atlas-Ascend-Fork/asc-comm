# get_sq_pi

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

返回SQ（Send Queue，发送队列）的生产者索引pi（Producer Index），即软件已发布的SQ位置，单位为WQEBB，按32位无符号数回绕。读取该游标不触发轮询或预留。SQ可用容量为`get_sq_depth() - (get_sq_pi() - get_sq_ci())`。本接口与[指定位置写](./simt_write_nbi.md)配套使用。

## 函数原型

```cpp
__simt_callee__ __forceinline__ uint32_t get_sq_pi() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，软件已发布的SQ位置，单位为WQEBB，按32位无符号数回绕。

## 约束说明

- 按无符号差值计算在途占用时，在途占用的WQEBB数须小于SQ深度，否则计算结果失效。

## 调用示例

get_sq_pi接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

读取当前发布位置，并据此得到一条双SGE指定位置写的起点与下一条WQE的位置：

```cpp
// 命名空间作用域，字段依次为odr、fence、se、cqe、inline_en、auto_poll_cq
inline constexpr asc::wqe_config request_completion{1U, 0U, 0U, 1U, 0U, 0U};
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_get_sq_pi_vf(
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

    // 当前发布位置作为本条WQE的起点
    const uint32_t sq_pi = jetty.get_sq_pi();
    // 下一条WQE从sq_pi + slots开始，按32位无符号数回绕
    const uint32_t slots = jetty.num_slots(1U);
    const uint32_t next_sq_pi = sq_pi + slots;

    // lane 0提供有效源段，其余lane传入值初始化的asccomm_sge{}
    asc::simt::asccomm_sge lane_sge{};
    if (warp.thread_rank() == 0U) {
        lane_sge.addr = reinterpret_cast<uint64_t>(local_buffer);
        lane_sge.len = BYTES;
    }
    // 以sq_pi为起点写入一条单SGE指定位置写，并发布[sq_pi, next_sq_pi)
    jetty.write_nbi<request_completion>(warp, sq_pi, peer, remote_buffer, 1U, lane_sge);
    jetty.ring_doorbell(warp, next_sq_pi, 1U);

    // 等待本批任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
