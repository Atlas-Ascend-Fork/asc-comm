# write_reduce_nbi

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

头文件路径：`"asccomm/asccomm.h"`。

添加带归约操作的写任务：将本端`src`的`count`个`T`类型元素与远端`dst`中的对应元素按`reduce_op`执行归约，结果写入远端`dst`。

单个`write_reduce_nbi`任务在发送队列中占用1个任务槽位（64字节）。

## 函数原型

```cpp
template <
    typename T, asccomm_reduce_op reduce_op, bool commit = true, pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3, auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t write_reduce_nbi(ChannelHandle channel, GM_ADDR dst, GM_ADDR src, uint64_t count);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `T` | 归约操作的数据类型，仅支持`int8_t`、`int16_t`、`int32_t`、`uint32_t`、`half`、`float`、`bfloat16_t`。 |
| `reduce_op` | 归约操作类型（`asccomm_reduce_op`），支持`MAX`、`MIN`、`SUM`。 |
| `commit` | 是否在提交任务时立即commit。`false`表示延迟提交，后续由`commit`为`true`的调用统一触发。 |
| `commit_pipe` | commit使用的pipe，默认`PIPE_S`。 |
| `req_pipe` | 请求使用的pipe，默认`PIPE_MTE3`。 |
| `config` | WQE控制配置，默认`ASCCOMM_DEFAULT_CFG`（执行序为relax order + CQE保序上报 + 启用fence + 需要上报CQE）。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `channel` | 输入 | 通信通道句柄。 |
| `dst` | 输出 | 远端归约目标GM（Global Memory，全局内存）地址。 |
| `src` | 输入 | 本端源GM地址。 |
| `count` | 输入 | 归约的元素数量，总字节数为`count * sizeof(T)`。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 提交成功。 |

接口约束不满足时通过调试期断言（Trap）报告错误，不返回错误码。

## 约束说明

- 仅支持UB_CTP与UBoE协议。
- `config.inline_en`必须为0，否则编译报错。
- 远端写入区间（起始地址`dst`、长度为`count * sizeof(T)`字节）必须落在通道注册的远端注册内存范围内。
- 调用前通信通道需已完成初始化，并通过[init](./init.md)提供临时工作区。
- `commit`模板参数设为`false`时，积攒的延迟提交任务槽位数之和不得超过`sqDepth`，需在SQ（Send Queue，发送队列）溢出前通过[commit](./commit.md)或自动commit全部提交，并按需通过[drain](./drain.md)回收完成记录。
- 延迟提交场景（多次延迟commit + 最后一次commit）下，仅最后一次commit应生成完成记录（即中间任务的`config.cqe`设为0，最后一次设为1）。

## 调用示例

write_reduce_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理。

```cpp
// 归约的元素数量
constexpr uint64_t COUNT = 256U;
// 初始化UB临时工作区大小：不得小于512字节
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void write_reduce_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // 准备UB临时工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // 创建asccomm对象并初始化UB临时工作区
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // 以SUM归约将本端local_buffer的COUNT个float元素聚合写入远端remote_buffer
    asccomm.write_reduce_nbi<float, asc::asccomm_reduce_op::SUM>(
        channel, remote_buffer, local_buffer, COUNT);

    // 阻塞等待归约写任务完成
    asccomm.drain(channel);
}
```
