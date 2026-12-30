---
okftype: reference.api
description: "Return WQEBBs for an SGE-based operation; excludes the two WQEBBs used for publication."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.num_slots_sge
aliases:
  - SGE
version: ">=9.2.0"
---
# num_slots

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

计算一条WQE的64字节槽位数，用于[指定位置写](./simt_write_nbi.md)的布局规划。本接口为编译期常量表达式，仅描述布局大小，不增加对应操作码的提交能力；返回值不含SIMT发布额外占用的2个WQEBB。

## 函数原型

**SGE重载**

```cpp
template <
    asccomm_urma_op_code op = asccomm_urma_op_code::WRITE,
    std::enable_if_t<asc::detail::is_work_queue_sge_op<op>, int> = 0>
__simt_callee__ static constexpr uint32_t num_slots(uint32_t num_sges);
```

**固定操作重载**

```cpp
template <asccomm_urma_op_code op, std::enable_if_t<asc::detail::is_work_queue_fixed_op<op>, int> = 0>
__simt_callee__ static constexpr uint32_t num_slots();
```

**内联写重载**

```cpp
template <
    asccomm_urma_op_code op, typename T,
    std::enable_if_t<
        op == asccomm_urma_op_code::WRITE && std::is_trivially_copyable_v<T> && (sizeof(T) <= 16U), int> = 0>
__simt_callee__ static constexpr uint32_t num_slots();
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `op` | 操作类型，取值为`asccomm_urma_op_code`的枚举值。SGE重载支持`WRITE`（默认）、`READ`、`WRITE_WITH_NOTIFY`与`WRITE_WITH_REDUCE`；固定操作重载中`FAA`与`CAS`各占2槽，`NOP`占1槽；内联写重载仅支持`WRITE`。 |
| `T` | 内联写的值类型，与[write_value_nbi](./simt_write_value_nbi.md)的`T`含义一致。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `num_sges` | 输入 | 压紧后的有效SGE数。 |

## 返回值说明

`uint32_t`，一条WQE占用的64字节WQEBB数，不含SIMT发布额外占用的2个WQEBB。无效计数或编码超过256字节时返回`0`。

## 约束说明

- `num_sges`的取值范围为[1, 13]，带通知写（`op`为`WRITE_WITH_NOTIFY`）时上限为11，超出时本接口返回`0`。
- 内联写重载的值类型`T`须为不超过16字节的可平凡复制类型，否则编译失败。

## 调用示例

num_slots接口的调用示例如下。为聚焦接口用法，示例省略返回值检查与错误处理；VF入口的`channel_list`为Host侧建链后按peer组装并拷入Global Memory的通道句柄列表基址，`channel_idx`为通道在列表中的下标。

计算一条双SGE写请求占用的WQEBB数，并据此得到下一条WQE的起始位置：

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

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_num_slots_vf(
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

    // SGE重载：一条双SGE写请求占用的WQEBB数
    const uint32_t slots = jetty.num_slots(2U);
    // 本条WQE从sq_pi起占用slots个WQEBB，下一条WQE从next_sq_pi开始，按32位无符号数回绕
    const uint32_t sq_pi = jetty.get_sq_pi();
    const uint32_t next_sq_pi = sq_pi + slots;
    // 内联写重载：按值类型计算槽位
    const uint32_t inline_slots = jetty.num_slots<asc::asccomm_urma_op_code::WRITE, uint64_t>();

    // lane 0、1各提供一个有效源段，其余lane传入值初始化的asccomm_sge{}
    asc::simt::asccomm_sge lane_sge{};
    if (warp.thread_rank() < 2U) {
        lane_sge.addr = reinterpret_cast<uint64_t>(local_buffer) + warp.thread_rank() * BYTES;
        lane_sge.len = BYTES;
    }
    // 按num_slots计算出的区间写入一条双SGE指定位置写，并发布[sq_pi, next_sq_pi)
    jetty.write_nbi<request_completion>(warp, sq_pi, peer, remote_buffer, 2U, lane_sge);
    jetty.ring_doorbell(warp, next_sq_pi, 1U);

    // 等待本批任务完成
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```
