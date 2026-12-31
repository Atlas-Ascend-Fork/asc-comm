# write_with_notify_nbi

## 产品支持情况

<!-- npu="960" id1 -->
- Ascend 960DT系列产品：支持
<!-- end id1 -->
<!-- npu="950" id2 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2 -->
<!-- npu="A3" id3 -->
- Atlas A3系列产品：不支持
<!-- end id3 -->
<!-- npu="910b" id4 -->
- Atlas A2系列产品：不支持
<!-- end id4 -->
<!-- npu="310b" id5 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id5 -->
<!-- npu="310p" id6 -->
- Atlas推理系列产品：不支持
<!-- end id6 -->
<!-- npu="910" id7 -->
- Atlas训练系列产品：不支持
<!-- end id7 -->

## 功能说明

头文件路径：`"asccomm/asccomm_simt.h"`。

将本端`src`起始的单段连续数据写入远端`dst`，并携带远端通知地址和通知值。本接口由组内多个SIMT线程协作将写通知任务添加到当前批次，后续由[batch_commit](./simt_batch_commit.md)统一提交。

单个`write_with_notify_nbi`任务占用2个任务槽位（128字节）。

## 函数原型

```cpp
template <auto const& config = ASCCOMM_DEFAULT_CFG, typename coop_group>
__simt_callee__ inline int32_t write_with_notify_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, __gm__ void* notify_addr,
    uint64_t notify_val, const coop_group& group);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `config` | WQE控制配置，默认为`ASCCOMM_DEFAULT_CFG`（执行序为relax order + CQE保序上报 + 启用fence + 需要上报CQE）。 |
| `Group` | SIMT协作组类型。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `batch_handle` | 输入/输出 | [make_batch_handle](./simt_make_batch_handle.md)创建的批量句柄。 |
| `dst` | 输出 | 远端目的GM（Global Memory，全局内存）地址。 |
| `src` | 输入 | 本端源GM地址。 |
| `len` | 输入 | 写入长度，单位为字节。 |
| `notify_addr` | 输入 | 远端通知GM地址。 |
| `notify_val` | 输入 | 远端通知值。 |
| `group` | 输入 | SIMT协作组。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 写通知任务成功添加到当前批次。 |
| `-1` | 操作失败。 |

## 约束说明

- 仅支持UB_CTP与UBoE协议。
- `group`必须至少包含16个线程。
- `len`为传输长度，单位为字节，必须不超过256MB（`256 * 1024 * 1024`字节）。
- 远端写入区间（起始地址`dst`、长度为`len`）和远端通知地址（起始地址`notify_addr`、长度为8字节）必须落在通道注册的远端注册内存范围内。
- 任务添加完成后，需调用[batch_commit](./simt_batch_commit.md)提交当前批次。
- 同一批次内追加的请求必须使用相同的WQE宽度。每轮需要的SQ和CQ槽位见[容量规划](./simt_batch_commit.md#容量规划)。

## 调用示例

write_with_notify_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[12_simt_asccomm_urma_batch_perf](../../../../../examples/aicore/asccomm/12_simt_asccomm_urma_batch_perf/README.md)。

```cpp
#include "simt_api/cooperative_groups.h"

// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 写任务完成后写入远端通知地址的通知值
constexpr uint64_t NOTIFY_VAL = 1U;
// 批量工作区大小：不小于256字节，不随组内线程数增长
constexpr uint32_t BATCH_BUF_SIZE = 256U;

__simt_callee__ void simt_group_batch_write_notify_op(
    ChannelHandle channel, __gm__ uint8_t* local_buffer, __gm__ uint8_t* remote_base,
    __gm__ uint8_t* notify_addr)
{
    // 声明批量UB工作区，组内所有线程传入相同的工作区；起始地址按16字节对齐
    alignas(16) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    asc::simt::asccomm<> asccomm;
    asccomm.init(nullptr, 0);

    // 组内所有线程以相同实参创建批量句柄
    auto group = cooperative_groups::this_thread_block();
    auto batch_handle = asccomm.make_batch_handle(channel, asccomm_local, BATCH_BUF_SIZE, group);

    // 组内每个线程向当前批次添加一个写通知任务，按线程rank错开各自的远端地址
    asccomm.write_with_notify_nbi(
        batch_handle, remote_base + group.thread_rank() * BYTES, local_buffer, BYTES, notify_addr, NOTIFY_VAL, group);

    // 组内协作提交当前批次中的全部任务
    asccomm.batch_commit(batch_handle, group);

    // 组内所有线程同步后，由单个线程等待累计提交任务生成的全部完成记录
    group.sync();
    if (group.thread_rank() == 0) {
        asccomm.drain(batch_handle);
    }
}
```
