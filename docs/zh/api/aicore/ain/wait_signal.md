# wait_signal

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

头文件路径：`"ain/ain.h"`。

阻塞等待本rank本地signal值达到指定阈值。

`wait_signal`会根据`team`、`signal_window`和`signal_offset`解析本rank对应的signal地址，循环读取低`bits`位掩码后的signal值，直到该值大于等于`least`。

## 函数原型

```cpp
__aicore__ inline void wait_signal(
    HcommTeamHandle team,
    HcclCommSymWindow signal_window,
    size_t signal_offset,
    uint64_t least,
    uint32_t bits = 64,
    ain_memory_order order = AIN_MEMORY_ORDER_RELAX) const;
```

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `team` | 输入 | 通信组team句柄。 |
| `signal_window` | 输入 | signal所在对称window句柄。 |
| `signal_offset` | 输入 | signal在对称window内的字节偏移。 |
| `least` | 输入 | 等待阈值。 |
| `bits` | 输入 | 比较低位bit数，取值范围为1-64，默认64。 |
| `order` | 输入 | signal等待内存序，默认`AIN_MEMORY_ORDER_RELAX`。 |

## 返回值说明

无返回值。

## 约束说明

- 当前只支持UB_CTP协议。
- 调用前Host侧需完成team创建及signal所在对称window注册。
- `team`和`signal_window`需要是有效的device侧句柄。
- signal地址区间（起始地址偏移`signal_offset`、长度为8字节）必须落在本rank的signal所在对称window注册内存范围内。
- signal地址应按`uint64_t`访问要求准备。
- `bits`用于生成低位掩码；取值范围为1-64，当`bits`为64时比较完整64位signal值。
- `least`必须能由低`bits`位表示：`bits < 64`时，`least`不得大于`2^bits - 1`。
- 当前仅支持`AIN_MEMORY_ORDER_RELAX`。该内存序只保证signal原子读写及阈值检查，不保证signal操作前后普通数据访问的内存序。
- `wait_signal`会持续轮询直到条件满足，调用方需要确保远端会更新该signal，避免Kernel永久等待。

## 调用示例

wait_signal接口的调用示例如下。

```cpp
// 初始化UBuf（Unified Buffer，统一缓冲区）工作区大小：不得小于512B
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_wait_signal_kernel(
    GM_ADDR team, GM_ADDR signal_window, uint32_t rank_num, uint32_t rank_id)
{
    // 准备UBuf工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // 创建ain对象
    asc::ain ain;
    // 对端rank_id
    uint32_t peer = (rank_id + 1) % rank_num;
    // 期望的signal阈值
    uint64_t expect_value = 1U;
    // 向对端发送signal信号，对端signal值执行原子加1
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);
    // 等待team内所有peer通道通信任务完成
    ain.flush(team);
    // 阻塞直至本端signal值达到阈值：signal值 >= expect_value
    ain.wait_signal(team, signal_window, 0U, expect_value);
}
```
