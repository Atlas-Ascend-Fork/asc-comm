---
okftype: reference.api
description: "Return the SQ capacity in WQEBBs."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.get_sq_depth
aliases:
  - 队列深度
version: ">=9.2.0"
---
# get_sq_depth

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

返回SQ（Send Queue，发送队列）的容量，即生产者索引`sq_pi`与消费者索引`sq_ci`之间可容纳的最大在途WQEBB数，单位为WQEBB。读取该游标不触发轮询或预留。SQ可用容量为`get_sq_depth() - (get_sq_pi() - get_sq_ci())`。本接口与[指定位置写](./simt_write_nbi.md)配套使用。

## 函数原型

```cpp
__simt_callee__ __forceinline__ uint32_t get_sq_depth() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，SQ容量，单位为WQEBB。

## 约束说明

- 按32位无符号差值计算在途占用时，在途WQEBB数不得超过SQ深度。

## 调用示例

get_sq_depth接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

预留前校验本批载荷是否超过SQ容量：

```cpp
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_get_sq_depth_vf(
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

    // 单段写占1个WQEBB，SIMT发布另需2个填充WQEBB。
    const uint32_t slots = jetty.num_slots(1U);
    const uint32_t used = jetty.get_sq_pi() - jetty.get_sq_ci();
    const uint32_t pending = jetty.get_cq_pi() - jetty.get_cq_ci();
    if (jetty.get_sq_depth() - used < slots + 2U || pending >= jetty.get_cq_depth()) {
        return;
    }
    if (jetty.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES) == 0) {
        jetty.drain<TIMEOUT_CYCLES>(warp);
    }
}
```
