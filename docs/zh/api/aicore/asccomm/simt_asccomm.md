# asccomm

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

`asc::simt::asccomm`是SIMD（Single Instruction Multiple Data，单指令多数据）路径`asc::asccomm`在SIMT（Single Instruction Multiple Threads，单指令多线程）执行空间的对应接口模板，适用于LocalTensor和pipe同步原语不可用的SIMT Kernel侧代码。接口提供批量点对点通信能力：通过[make_batch_handle](./simt_make_batch_handle.md)创建批量句柄，组内多个线程通过带`group`参数的通信接口协作添加任务，再通过[batch_commit](./simt_batch_commit.md)统一提交。

通道的底层通信资源包含SQ（Send Queue，发送队列）与CQ（Completion Queue，完成队列）：添加通信任务时，任务描述写入SQ；任务完成后生成完成记录（CQE，Completion Queue Entry）写入CQ，[drain](./simt_drain.md)通过轮询CQ等待任务完成。任务以WQE（Work Queue Element，工作队列元素）描述，单通信任务占1-2个任务槽位，每个任务槽位为64字节，即一个WQEBB（WQE Basic Block，WQE基本块）。任务提交容量即SQ深度（sqDepth），由Host侧创建通道资源时确定。每轮需要的SQ和CQ槽位见[容量规划](./simt_batch_commit.md#容量规划)。

典型使用流程如下：

1. 创建asccomm对象，并调用[init](./simt_init.md)完成初始化。
2. 调用[make_batch_handle](./simt_make_batch_handle.md)创建批量句柄。
3. 组内线程通过带`group`参数的接口协作添加通信任务。
4. 组内线程调用[batch_commit](./simt_batch_commit.md)统一提交任务。
5. 组内同步后，由一个线程调用[drain](./simt_drain.md)等待任务完成。

## 函数原型

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `comm_protocol` | 通信协议类型，当前支持UB_CTP与UBoE，默认值为`COMM_PROTOCOL_UB_CTP`，选定协议即确定对应通信路径。 |

## 约束说明

- 当前支持UB_CTP与UBoE协议。
- 调用通信接口前，通信通道资源需要由调用方完成初始化。
- 调用[init](./simt_init.md)后使用批量通信接口，并保证传输长度满足对应接口的约束。提交接口的状态码不用于验证这些前置条件。
- `group`必须至少包含16个线程。
- asccomm对象为lane（线程）私有：调用中，一个线程规划SQ（Send Queue）范围，组内每个线程写入各自的任务槽位，[batch_commit](./simt_batch_commit.md)在这些写入就绪后统一发布。
- 本类不可与SIMD的`asc::asccomm`混用。

## 调用示例

asccomm接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[12_simt_asccomm_urma_batch_perf](../../../../../examples/aicore/asccomm/12_simt_asccomm_urma_batch_perf/README.md)。

```cpp
#include "simt_api/cooperative_groups.h"

// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 批量工作区大小：不小于256字节，不随组内线程数增长
constexpr uint32_t BATCH_BUF_SIZE = 256U;

__simt_callee__ void simt_group_batch_write_op(
    ChannelHandle channel, __gm__ uint8_t* local_buffer, __gm__ uint8_t* remote_base)
{
    // 声明批量UB工作区，组内所有线程传入相同的工作区；起始地址按16字节对齐
    alignas(16) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    asc::simt::asccomm<> asccomm;
    asccomm.init(nullptr, 0);

    // 组内所有线程以相同实参创建批量句柄
    auto group = cooperative_groups::this_thread_block();
    auto batch_handle = asccomm.make_batch_handle(channel, asccomm_local, BATCH_BUF_SIZE, group);

    // 组内每个线程向当前批次添加一个写任务，按线程rank错开各自的远端地址
    asccomm.write_nbi(batch_handle, remote_base + group.thread_rank() * BYTES, local_buffer, BYTES, group);

    // 组内协作提交当前批次中的全部任务
    asccomm.batch_commit(batch_handle, group);

    // 组内所有线程同步后，由单个线程等待累计提交任务生成的全部完成记录
    group.sync();
    if (group.thread_rank() == 0) {
        asccomm.drain(batch_handle);
    }
}
```
