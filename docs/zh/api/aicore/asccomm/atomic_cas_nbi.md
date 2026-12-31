# atomic_cas_nbi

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

添加Compare-and-swap原子操作任务，比较远端地址`dst`中的值和`compare_val`，相等时将远端值替换为`swap_val`，并将替换前的旧值写入本端`fetch_addr`。

单个`atomic_cas_nbi`任务在发送队列中占用：UB_CTP与UBoE协议下2个任务槽位（128字节）；RoCE协议下1个任务槽位（64字节）。

## 函数原型

```cpp
template <
    typename T,
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t atomic_cas_nbi(
    ChannelHandle channel,
    GM_ADDR dst,
    GM_ADDR fetch_addr,
    T compare_val,
    T swap_val);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `T` | 原子操作数据类型。UB_CTP与UBoE协议下仅支持`int32_t`、`uint32_t`、`int64_t`、`uint64_t`；RoCE协议下仅支持`int64_t`、`uint64_t`。 |
| `commit` | 是否在提交任务时立即commit。 |
| `commit_pipe` | commit使用的pipe，默认`PIPE_S`。 |
| `req_pipe` | 请求使用的pipe，默认`PIPE_MTE3`。 |
| `config` | WQE控制配置，默认为`ASCCOMM_DEFAULT_CFG`（执行序为relax order + CQE保序上报 + 启用fence + 需要上报CQE）。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `channel` | 输入 | 通信通道句柄。 |
| `dst` | 输出 | 远端原子操作目标GM（Global Memory，全局内存）地址。 |
| `fetch_addr` | 输出 | 本端GM地址，用于保存远端地址执行CAS前的旧值。 |
| `compare_val` | 输入 | 比较值。 |
| `swap_val` | 输入 | 比较成功时写入远端目标地址的新值。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 提交成功。 |

接口约束不满足时通过调试期断言（Trap）报告错误，不返回错误码。

## 约束说明

- 支持UB_CTP、UBoE与RoCE协议。
- RoCE协议下：`dst`与`fetch_addr`必须8字节对齐；`config.inline_en`必须为`0`，`config.cqe`必须为`1`，否则编译报错。
- 远端原子操作区间（起始地址`dst`、长度为`sizeof(T)`字节）必须落在通道注册的远端注册内存范围内。
- 调用前通信通道需已完成初始化，并通过[init](./init.md)提供临时工作区。
- `commit`模板参数设为`false`时，积攒的延迟提交任务槽位数之和不得超过`sqDepth`，需在SQ（Send Queue，发送队列）溢出前通过[commit](./commit.md)或自动commit全部提交，并按需通过[drain](./drain.md)回收完成记录。
- 延迟提交场景（多次延迟commit + 最后一次commit）下，仅最后一次commit应产生CQE（即中间任务的`config.cqe`设为0，最后一次设为1）。该约束仅适用于UB_CTP与UBoE协议，RoCE协议下无此限制。

## 调用示例

atomic_cas_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理。

```cpp
// 比较值
constexpr uint64_t COMPARE_VAL = 0U;
// 比较成功时写入远端目标地址的新值
constexpr uint64_t SWAP_VAL = 1U;
// 初始化UB临时工作区大小：不得小于512字节
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void asccomm_atomic_cas_kernel(
    uint64_t channel, GM_ADDR remote_value, GM_ADDR fetch_buffer)
{
    // 准备UB临时工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // 创建asccomm对象并初始化UB临时工作区
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // 远端remote_buffer的数据与COMPARE_VAL值相等时替换为SWAP_VAL，替换前的旧值写入本端fetch_buffer
    asccomm.atomic_cas_nbi<uint64_t>(
        channel, remote_buffer, fetch_buffer, COMPARE_VAL, SWAP_VAL);

    // 阻塞等待原子操作任务完成
    asccomm.drain(channel);
}
```
