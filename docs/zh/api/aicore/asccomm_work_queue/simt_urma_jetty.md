---
okftype: concept
description: "asc::simt::urma_jetty是SIMD（Single Instruction Multiple Data，单指令多数据）路径asc::urma_jetty在SIMT（Single Instruction Multiple Threads，单指令多线程）执行空间的对应接口模板，提供写入、读取和原子加等点对点通信接口，适用于LocalTensor和pipe同步原语不可用的SIMT Kernel侧代码"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: constrained_by
version: ">=9.2.0"
---
# urma_jetty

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

头文件路径：`"asccomm_work_queue/asccomm_work_queue_simt.h"`。

`asc::simt::urma_jetty`是SIMD（Single Instruction Multiple Data，单指令多数据）路径`asc::urma_jetty`在SIMT（Single Instruction Multiple Threads，单指令多线程）执行空间的对应接口模板，提供写入、读取和原子加等点对点通信接口，适用于LocalTensor和pipe同步原语不可用的SIMT Kernel侧代码。接口通过协同线程组（Group）参数协作提交：默认情况下调用即发布（`do_commit`为`true`），`do_commit`为`false`时任务驻留在SQ中，由[ring_doorbell](./simt_ring_doorbell.md)统一发布。

`asc::simt::urma_jetty`与SIMD路径描述同一组硬件SQ（Send Queue，发送队列）与CQ（Completion Queue，完成队列），通过UB（Unified Buffer，统一缓冲区）中的描述符交换元数据。本类支持连续写和多SGE写[write_nbi](./simt_write_nbi.md)、[read_nbi](./simt_read_nbi.md)和[atomic_faa_nbi](./simt_atomic_faa_nbi.md)。

SQ与CQ各用一对软件游标跟踪占用情况，其中pi为生产者索引（Producer Index），ci为消费者索引（Consumer Index），均以32位无符号数回绕：

- SQ游标以WQEBB为单位。`sq_pi`为生产者索引，表示已计入UB队列描述符的SQ位置；`sq_ci`为消费者索引，表示已回收的SQ位置。二者之差为在途占用的WQEBB数，SQ可用容量为`get_sq_depth() - (get_sq_pi() - get_sq_ci())`。
- CQ游标以CQE为单位。`cq_pi`为生产者索引，表示软件累计预期收到的CQE位置，按已计入描述符的请求所需CQE数累加，不代表硬件已完成；`cq_ci`为消费者索引，表示已消费的CQE位置，随[drain](./simt_drain.md)或[drain_until](./simt_drain_until.md)推进。二者之差为在途CQE数，CQ可用容量为`get_cq_depth() - (get_cq_pi() - get_cq_ci())`。

自动预留的延迟批次在收尾时更新PI，指定位置写在发布时更新PI。计算剩余容量时，另行扣除尚未计入PI的请求。游标差值仅在在途量不超过队列深度时有效。四个游标的读取接口见[simt_get_sq_pi](./simt_get_sq_pi.md)、[simt_get_sq_ci](./simt_get_sq_ci.md)、[simt_get_cq_pi](./simt_get_cq_pi.md)、[simt_get_cq_ci](./simt_get_cq_ci.md)。

典型使用流程如下：

1. 构造[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据，构造`urma_jetty`绑定工作队列（同一通道列表与同一`channel_idx`）。
2. 通过对应接口提交请求（默认立即发布；批量提交时`do_commit`为`false`入队、[ring_doorbell](./simt_ring_doorbell.md)发布）。
3. 调用[drain](./simt_drain.md)等待已发布的预期完成项，结果广播给组内全部线程。

SIMD与SIMT混用时，SIMD先初始化队列，SIMT再用绑定已有描述符的构造函数`asccomm_work_queue(wq_buff, wqe_buff)`绑定该描述符：`wq_buff`取自SIMD的`get_wq_buff()`，`wqe_buff`是与SIMD的WQE暂存区分别分配的独立批次状态，首次绑定前清零。

## 函数原型

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue;

template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
using urma_jetty = asccomm_work_queue<comm_protocol>;
```

构造函数：

**解析通道的构造函数**

```cpp
__simt_callee__ __forceinline__ asccomm_work_queue(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);
```

**绑定已有描述符的构造函数**

```cpp
__simt_callee__ __forceinline__ asccomm_work_queue(__ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `comm_protocol` | 通信协议类型，当前仅支持UB_CTP协议，默认值为`COMM_PROTOCOL_UB_CTP`，选定协议即确定对应通信路径。完整枚举定义见[CommProtocol](../asccomm/CommProtocol.md)。 |

**表2** 接口参数说明（解析通道的构造函数）

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `wq_buff` | 输出 | 工作队列描述符`asccomm_work_queue_info`在UB中的地址，大小为sizeof(work_queue_info)，各成员由构造函数填充，用户无需初始化字段内容。 |
| `wqe_buff` | 输入/输出 | SIMT批次状态在UB中的地址，按`batch_state`的大小和对齐要求独立分配，首次使用前清零。仅使用立即提交时可传`nullptr`。 |
| `channels` | 输入 | Host下发的设备侧通道列表（channel_list）基址，表项为uint64通道句柄数组，需在通道建立完成后使用。 |
| `channel_idx` | 输入 | 通道在通道列表中的下标，需与[asccomm_peer](./simt_asccomm_peer.md)构造时使用的下标一致。 |

绑定已有描述符的构造函数仅接受`wq_buff`与`wqe_buff`：`wq_buff`须为已初始化的描述符（如SIMD侧[get_wq_buff](./get_wq_buff.md)的返回值），`wqe_buff`为独立的SIMT批次状态缓冲，首次绑定前清零。附着构造函数不执行同步，调用前须已完成描述符初始化并同步所有生产者。[空批次不发布](./simt_ring_doorbell.md)。

## 返回值说明

任务提交类接口（`write_nbi`、`write_value_nbi`、`write_with_notify_nbi`、`read_nbi`、`atomic_faa_nbi`）正常场景下返回`0`；参数或队列状态不满足要求时返回`-1`（如`num_bytes`超范围、发送队列空间预留失败、`do_commit`为`true`时协同线程组规模不在16至32线程范围内），描述符或通道上下文无效时调试模式下触发Trap；[drain](./simt_drain.md)在完成记录错误或轮询超时时返回`-1`。`ring_doorbell`无返回值。各接口的具体返回值见对应API文档。

以下两种情况也会返回`-1`，本次请求不会入队。

- 延迟提交（`do_commit=false`）时，`wqe_buff`为`nullptr`。
- 立即提交（`do_commit=true`）时，当前批次仍有未收尾的延迟预留。

## 约束说明

- 当前仅支持UB_CTP协议。
- Host创建通道时，SQ与CQ深度均须为2的次幂。
- 调用前通道资源需已完成初始化（通道建立完成、通道列表下发完成），违反时调试模式下触发Trap。
- `asccomm_peer`与`urma_jetty`需使用同一通道列表`channels`与同一`channel_idx`构造配对。
- 用户缓冲区大小：对端描述符48字节、工作队列描述符按类型大小分配、批次状态按sizeof(batch_state)分配并按alignof(batch_state)对齐，均在UB中由用户分配。
- `do_commit`为`true`时协同线程组规模须为16至32线程，超出范围时接口返回`-1`；`do_commit`为`false`的批量提交由[ring_doorbell](./simt_ring_doorbell.md)统一发布。
- 单线程和warp延迟提交共用UB中的批次状态。同一批次的生产者和发布者须绑定相同的`wq_buff`和`wqe_buff`，批次进行中不得重新初始化或清零。可使用绑定已有描述符的构造函数创建多个实例。
- 切换到立即提交前，先汇合所有生产者并检查入队结果。全部成功时由至少16个线程协作调用[ring_doorbell](./simt_ring_doorbell.md)发布。若批次预留失败，跳过门铃，调用[enforce_tail_ack](./simt_enforce_tail_ack.md)清除失败批次后重试整批。对成功批次调用该接口只会收尾并推进队列，不会敲门铃。
- 使用绑定已有描述符的构造函数时，所有使用者须在描述符初始化完成后再访问描述符。

各接口的任务占用、协同要求等细节约束见对应API文档，如[simt_write_nbi](./simt_write_nbi.md)、[simt_drain](./simt_drain.md)。

## 调用示例

以下Host侧建链和SIMT立即写入示例省略返回值检查，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Host侧建链为每个peer获取通道句柄后（参见[`HcclChannelAcquire`](https://gitcode.com/cann/hcomm/blob/master/docs/zh/api_ref/comm_opdev/control_plane_api/comms_domain_resource_mgmt/HcclChannelAcquire.md)），将句柄按peer组装为`channels`并拷入Global Memory，基址经kernel入参下发。

```cpp
// Host侧：建链获取的各peer通道句柄组装为channel_list，表项下标即kernel侧使用的channel_idx
// channels[i]为第i个peer建链获取的通道句柄
std::vector<uint64_t> channel_list_host(channels.size(), 0U);
for (size_t idx = 0U; idx < channels.size(); ++idx) {
    channel_list_host[idx] = static_cast<uint64_t>(channels[idx]);
}
// channel_list拷入Global Memory，基址经kernel入参下发
void* dev_channel_list = nullptr;
aclrtMalloc(&dev_channel_list, channels.size() * sizeof(uint64_t), ACL_MEM_MALLOC_HUGE_ONLY);
aclrtMemcpy(dev_channel_list, channels.size() * sizeof(uint64_t),
    channel_list_host.data(), channels.size() * sizeof(uint64_t), ACL_MEMCPY_HOST_TO_DEVICE);
```

Kernel侧通过入参拿到channel_list基址与对端channel_idx，解析对端元数据并提交写任务：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using peer_info = asc::simt::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::simt::urma_jetty<>::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_vf(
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

    // 本端local_buffer数据写入远端remote_buffer
    jetty.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);

    // 阻塞等待写任务完成，结果广播给warp内全部线程
    jetty.drain<TIMEOUT_CYCLES>(warp);
}
```

### SIMT入队与SIMD发布

同一AIV上，SIMD初始化队列和对端描述符，SIMT用一个32线程的warp将本端的256字节数据依次写入远端4个连续区间。所有lane汇合后，lane 0调用[enforce_tail_ack](./simt_enforce_tail_ack.md)。SIMD仅在入队和收尾均成功时发布并等待完成，将执行结果写入GM中的`result`。

示例为SIMD的WQE暂存区预留`EVENT_ID0`，为S→V和V→S同步预留`EVENT_ID1`。

```cpp
using simt_jetty = asc::simt::urma_jetty<>;
using peer_entity = simt_jetty::peer_info::peer_entity;

__simt_vf__ __launch_bounds__(32) inline void simt_mixed_produce_vf(
    __ubuf__ simt_jetty::work_queue* wq, __ubuf__ uint8_t* batch, __ubuf__ peer_entity* entity,
    __ubuf__ int32_t* status, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    const asc::simt::asccomm_coop_warp warp{};
    const simt_jetty jetty(wq, batch);
    const simt_jetty::peer_info peer(entity);
    constexpr uint64_t bytes = 256;
    int32_t rc = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        rc = jetty.write_nbi<false>(warp, peer, remote_buffer + i * bytes, local_buffer, bytes);
        if (rc != 0) {
            break;
        }
    }

    // 单个warp的所有生产者汇合后，lane 0收尾或清除失败的预留。
    warp.sync();
    if (warp.thread_rank() == 0) {
        const int32_t ack = jetty.enforce_tail_ack();
        *status = rc != 0 ? rc : ack;
    }
}

extern "C" __global__ __vector__ void work_queue_mixed_kernel(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, __gm__ int32_t* result)
{
    alignas(simt_jetty::work_queue) __ubuf__ uint8_t wq_buf[sizeof(simt_jetty::work_queue)];
    alignas(peer_entity) __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    alignas(32) __ubuf__ uint8_t wqe[128];
    alignas(simt_jetty::batch_state) __ubuf__ uint8_t batch[sizeof(simt_jetty::batch_state)]{};
    __ubuf__ int32_t status[1];

    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ simt_jetty::work_queue*>(wq_buf), channel_list, channel_idx);
    jetty.set_wqe_buff(wqe, EVENT_ID0);
    const asc::urma_jetty<>::peer_info peer(
        reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);

    // S→V：VF绑定已初始化的队列、对端描述符和独立的批次状态。
    asc_sync_notify(PIPE_S, PIPE_V, EVENT_ID1);
    asc_sync_wait(PIPE_S, PIPE_V, EVENT_ID1);
    asc_vf_call<simt_mixed_produce_vf>(
        dim3(32), jetty.get_wq_buff(), batch, peer.entity, status, local_buffer, remote_buffer);

    // V→S：等VF完成后再读取状态和队列游标。
    asc_sync_notify(PIPE_V, PIPE_S, EVENT_ID1);
    asc_sync_wait(PIPE_V, PIPE_S, EVENT_ID1);

    if (status[0] != 0) {
        *result = status[0];
        return;
    }
    jetty.ring_doorbell();
    *result = jetty.drain<1000000U>();
}
```

## WQE配置与完成语义

自动预留接口通过最后一个模板参数`config`指定[wqe_config](./wqe_config.md)。连续写、多SGE写、带通知写、READ和FAA默认使用`ASCCOMM_DEFAULT_WQE_CFG`（`inline_en=0`）。立即数写默认使用`ASCCOMM_SIMT_INLINE_CFG`（`inline_en=1`）。两种默认配置均关闭显式CQE和自动轮询。旧配置的`inlineEn`与`inline_en`等价，缺少`auto_poll_cq`字段时按0处理。

| 提交方式 | 完成项（CQE） |
| --- | --- |
| 延迟提交的非尾请求 | `cqe=1`请求一个CQE，`cqe=0`不请求。 |
| 延迟批次的最后一条请求 | 发布时强制请求一个CQE。若已设置`cqe=1`，只计一次。 |
| 立即提交 | 当前请求作为尾项，即使`cqe=0`也请求一个CQE。 |

收尾时设置`fence=1`、`cqe=1`和`odr`的第2位，保留`odr`的低两位。SIMT发布非空批次时额外占用2个填充WQEBB，均不请求CQE。指定SQ位置写由调用方管理完成计数，详见[write_nbi](./simt_write_nbi.md)。

`auto_poll_cq=1`仅允许与`do_commit=true`组合，接口在发布后等待队列上所有预期CQE，包括更早的请求。轮询失败时返回`-1`，请求已发布，不能据此直接重发。特别是重发FAA可能导致重复累加。
