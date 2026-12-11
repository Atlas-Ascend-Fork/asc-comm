# flush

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

头文件路径：`"ain/ain.h"`。

等待指定通信组team内所有peer通道上的通信任务完成。

`flush`会遍历team内除本rank外的所有rank，根据`ain`实例的`context_index`解析对应通信通道，并对每个通道调用底层asccomm完成等待接口。

## 函数原型

```cpp
__aicore__ inline void flush(HcommTeamHandle team);
```

## 参数说明

**表1** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `team` | 输入 | 通信组team句柄。 |

## 返回值说明

无返回值。

## 约束说明

- 调用前Host侧需完成team创建。
- `team`需要是有效的device侧句柄。
- `flush`会等待team内所有peer通道上的已提交任务完成；如只需要等待单个peer通道，可通过[flush_async](./flush_async.md)获取通道句柄后调用[wait](./wait.md)。
- 当前只支持UB_CTP协议。

## 调用示例

flush接口的调用示例如下，完整样例参见[01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README.md)。

```cpp
// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 初始化UBuf（Unified Buffer，统一缓冲区）工作区大小：不得小于512B
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_flush_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win, GM_ADDR signal_window,
    uint32_t rank_num, uint32_t rank_id)
{
    // 准备UBuf工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // 创建ain对象
    asc::ain ain;
    // 对端rank_id
    uint32_t peer = (rank_id + 1) % rank_num;
    // 提交单边写任务
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    // 对远端signal执行原子加1
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);
    // 阻塞等待team内所有peer通道上的通信任务完成
    ain.flush(team);
}
```
