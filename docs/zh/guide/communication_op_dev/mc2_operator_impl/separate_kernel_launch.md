# 计算与通信分别下发Kernel Launch的开发方式

## 概述

计算与通信分别下发Kernel Launch是MC²通算算子支持`<<<>>>`编程的开发方式。Host侧通过[MC² builtin接口](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/HCCL_MC2_usage.md)（Host侧通信配置与资源申请接口）完成通信参数配置和通信资源申请，并将通信服务端下发到一个任务流；AI Core侧的通信客户端Kernel通过`<<<>>>`核函数调用符下发到另一个任务流。通信资源上下文`ccResCtx`是两条下发路径之间的唯一纽带：Host侧把它传给[Mc2CcKernelLaunch](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/Mc2CcKernelLaunch.md)启动通信服务端，Kernel侧把它传给`Hccl::InitV2`访问通信资源。

与[计算与通信共用一次Kernel Launch的开发方式](./single_kernel_launch.md)相比，该方式的主要差异如下：

- 支持`<<<>>>`核函数直接调用，通信与计算的重叠由用户在Kernel内按数据依赖精确编排。
- 通信参数通过Host侧接口调用给出，不依赖算子工程和Tiling框架。
- 仅支持以下产品：

    <!-- npu="960" id1 -->
    - Ascend 960DT系列产品
    <!-- end id1 -->
    <!-- npu="950" id2 -->
    - Ascend 950PR&950DT系列产品
    <!-- end id2 -->

下文以AllGatherAdd样例作为示例，Host和Kernel代码分别按AICPU_TS（AI CPU+TS，由AI CPU与任务调度器协同执行通信任务）和CCU（Collective Communication Unit，集合通信加速单元）两条服务端路径展开，样例工程参见：

- AICPU_TS路径：[AICPU_TS Builtin样例](../../../../../examples/cc/aicpu_ts_builtin/README.md)，其中[02_allgather_add](../../../../../examples/cc/aicpu_ts_builtin/02_allgather_add/README.md)演示AllGather与Add计算的组合。
- CCU路径：[CCU Builtin样例](../../../../../examples/cc/ccu_builtin/README.md)，其中[02_allgather_add](../../../../../examples/cc/ccu_builtin/02_allgather_add/README.md)演示CCU服务端下AllGather结果的后置计算。

样例默认使用`CMAKE_ASC_ARCHITECTURES=dav-3510`构建。

<!-- npu="960" id3 -->
在Ascend 960DT系列产品上构建时，将`CMAKE_ASC_ARCHITECTURES`替换为`dav-9201`。
<!-- end id3 -->

示例中的计算部分用可替换的示例函数表示，可替换为其他Vector、Matrix计算逻辑。

## 支持范围

| 项目 | 说明 |
| --- | --- |
| 通信客户端 | AI Core |
| 通信服务端 | AICPU_TS、CCU |
| 编程方式 | `<<<>>>`核函数直调 |

该方式仅支持以下产品，其他产品的支持情况参见[MC²通算算子开发方式概述](./overview.md#支持范围)：

<!-- npu="960" id4 -->
- Ascend 960DT系列产品
<!-- end id4 -->
<!-- npu="950" id5 -->
- Ascend 950PR&950DT系列产品
<!-- end id5 -->

> [!NOTE]说明
> 单卡环境仅支持编译验证，实际多rank通信运行至少需要2张NPU。具体产品、CANN版本和接口支持范围以当前版本API参考为准。

## 总体流程

该开发方式分为Host侧资源准备和Kernel侧通信与计算执行两部分。

Host侧流程：

1. 初始化ACL运行环境，绑定Device，创建任务流。
2. 创建通信域。
3. 分配通信和计算缓冲区。
4. 配置MC²通信参数并申请通信资源上下文。
5. 启动通信服务端。
6. 通过`<<<>>>`下发携带通信上下文的AI Core客户端Kernel。
7. 同步任务流，回收结果并释放资源。

Kernel侧流程：

1. 初始化通信客户端。
2. Prepare通信任务；使用异步Commit时，在通信源数据就绪后调用`Commit`。
3. 按数据依赖执行计算：生成通信源数据的计算在`Commit`前执行；与通信输出无关的计算可以和通信并行执行；依赖通信输出的计算，在对应通信结果就绪后执行。
4. 通信与计算完成后，执行核间同步，并调用`Finalize`结束与服务端的通信协作。

客户端和服务端是两个独立的Device侧执行实体。Host负责任务下发和同步，本身不直接执行Device侧通信任务。

## Host侧资源准备

### 初始化ACL运行环境

进程初始化ACL运行时，每个rank绑定对应的Device，并创建用于下发AI Core客户端Kernel的`streamAiv`。

```cpp
uint32_t deviceId;   // 当前Device编号

ACLCHECK(aclInit(nullptr));
ACLCHECK(aclrtSetDevice(deviceId));

// 用户创建AI Core客户端任务流。
aclrtStream streamAiv = nullptr;
ACLCHECK(aclrtCreateStream(&streamAiv));
```

### 创建通信域

`rankId`表示当前rank在通信域中的逻辑编号，`rankSize`表示通信域中的rank总数。同一通信域中的每个rank使用唯一的`rankId`，所有rank使用相同的`rankSize`。

约定`rankId == 0`的rank为Root rank。Root rank调用`HcclGetRootInfo`生成`HcclRootInfo`结构体，该结构体包含各rank初始化同一个通信域所需的信息。

通信域中的所有rank获得Root rank生成的同一份`rootInfo`后，分别调用`HcclCommInitRootInfo`。该接口根据`rankSize`、`rankId`和`rootInfo`初始化当前rank的`HcclComm`句柄，后续MC²通信资源申请使用这个句柄。

```cpp
uint32_t rankId;        // 当前rank在通信域中的编号
uint32_t rankSize;      // 通信域中的rank总数
HcclRootInfo rootInfo;  // Root rank生成并分发给当前rank的同一份信息

HcclComm comm = nullptr;
HCCLCHECK(HcclCommInitRootInfo(
    rankSize,
    &rootInfo,
    rankId,
    &comm));
```

### 分配通信和计算内存

MC²算子需要分配Device GM缓冲区：通信源缓冲区保存当前rank发送的数据；通信目的缓冲区保存通信结果；计算输入缓冲区和通信源临时缓冲区由AI Core访问。

缓冲区大小根据元素数量和数据类型计算，并满足通信接口的地址对齐和可访问范围要求。通信源缓冲区在通信完成前不能覆盖；通信目的缓冲区在对应结果写入完成前不能读取或覆盖。

以下示例使用float32数据，通信源`tmpBuf`由`x1Buf + x2Buf`的计算结果生成。

```cpp
const uint64_t sendCount = 256;
const uint64_t recvCount = sendCount * rankSize;
const size_t sendSize = sendCount * sizeof(float);
const size_t recvSize = recvCount * sizeof(float);

void* x1Buf = nullptr;
void* x2Buf = nullptr;
void* tmpBuf = nullptr;
void* recvBuf = nullptr;

ACLCHECK(aclrtMalloc(&x1Buf, sendSize, ACL_MEM_MALLOC_HUGE_ONLY));
ACLCHECK(aclrtMalloc(&x2Buf, sendSize, ACL_MEM_MALLOC_HUGE_ONLY));
ACLCHECK(aclrtMalloc(&tmpBuf, sendSize, ACL_MEM_MALLOC_HUGE_ONLY));
ACLCHECK(aclrtMalloc(&recvBuf, recvSize, ACL_MEM_MALLOC_HUGE_ONLY));

// 申请Host输入缓冲区，并按算子输入初始化。
void* hostBuf = nullptr;
ACLCHECK(aclrtMallocHost(&hostBuf, sendSize));
float* hostInput = static_cast<float*>(hostBuf);
for (uint64_t i = 0; i < sendCount; ++i) {
    hostInput[i] = static_cast<float>(rankId) + 1;
}

// 示例中x1与x2使用同一份输入数据。
ACLCHECK(aclrtMemcpy(x1Buf, sendSize, hostBuf, sendSize, ACL_MEMCPY_HOST_TO_DEVICE));
ACLCHECK(aclrtMemcpy(x2Buf, sendSize, hostBuf, sendSize, ACL_MEMCPY_HOST_TO_DEVICE));
ACLCHECK(aclrtFreeHost(hostBuf));
```

### 配置MC²通信资源

Host侧需要先创建MC²通信参数对象，在参数对象中完成通信配置，再申请通信资源上下文。

`ccArgs`指向申请通信资源上下文`ccResCtx`时使用的Host侧临时参数对象，由`Mc2GetCcArgs`创建。

创建参数对象后，通过`Mc2SetCcCommEngine`设置通信执行引擎，通过`Mc2SetCcSrcDataType`和`Mc2SetCcDstDataType`分别设置通信源和目标数据类型，通过`Mc2SetCcAlgConfig`设置通信算法配置。这些接口将配置写入`ccArgs`指向的参数对象，供后续申请通信资源上下文时使用。

[Mc2AcquireCcResCtx](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/Mc2AcquireCcResCtx.md)用于申请本次通信的通信资源上下文，以通信句柄、通信任务类型和`ccArgs`为输入，输出通信资源上下文`ccResCtx`及其大小`ccResCtxSize`。`ccResCtx`后续需要传给服务端启动接口和AI Core Kernel，用于访问本次通信所对应的通信资源。

完成通信资源上下文申请后，调用`Mc2FreeCcArgs`释放临时参数对象。

AICPU_TS路径示例如下：

```cpp
void* ccArgs = nullptr;
void* ccResCtx = nullptr;
uint32_t ccResCtxSize = 0;

constexpr uint8_t kAicpuTsEngine = 2U;  // OpExecuteConfig::AICPU_TS
const uint8_t ccType = static_cast<uint8_t>(
    AscendC::HcclCMDType::HCCL_CMD_ALLGATHER);

// 创建Host侧MC²通信参数对象。
HCCLCHECK(Mc2GetCcArgs(&ccArgs));

// 设置通信执行引擎为AICPU_TS。
HCCLCHECK(Mc2SetCcCommEngine(ccArgs, kAicpuTsEngine));

// 设置通信源数据类型。
HCCLCHECK(Mc2SetCcSrcDataType(ccArgs, HCCL_DATA_TYPE_FP32));

// 设置通信目标数据类型。
HCCLCHECK(Mc2SetCcDstDataType(ccArgs, HCCL_DATA_TYPE_FP32));

// 根据通信句柄、通信任务类型和通信配置，申请通信资源上下文。
HCCLCHECK(Mc2AcquireCcResCtx(
    comm, ccType, ccArgs, &ccResCtx, &ccResCtxSize));

// 释放Host侧通信参数对象。
HCCLCHECK(Mc2FreeCcArgs(ccArgs));
```

未调用`Mc2SetCcAlgConfig`或传入空字符串时，由算法选择器根据组网拓扑自动选择算法。CCU路径需要的是CCU服务端支持的算法，建议在调用`Mc2AcquireCcResCtx`前通过`Mc2SetCcAlgConfig`显式指定，避免自动选择的结果不适用于CCU服务端。

CCU路径的通信引擎和算法配置示例如下，其中`ccArgs`、`ccType`和`comm`沿用AICPU_TS路径示例中的定义：

```cpp
constexpr uint8_t kCcuSchedEngine = 6U;  // OpExecuteConfig::CCU_SCHED
const uint8_t ccType = static_cast<uint8_t>(
    AscendC::HcclCMDType::HCCL_CMD_ALLGATHER);
char allGatherAlg[] = "sole[mesh]";

// 设置通信执行引擎为CCU调度引擎。
HCCLCHECK(Mc2SetCcCommEngine(ccArgs, kCcuSchedEngine));

// 设置CCU AllGather算法配置。
HCCLCHECK(Mc2SetCcAlgConfig(ccArgs, allGatherAlg));
```

算法配置的取值与通信任务类型、通信服务端类型和组网拓扑相关，具体可取值参见[SetAlgConfig](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetAlgConfig.md)。

CCU路径申请通信资源上下文前，可以调用`CheckOpResSufficient`预检查资源是否充足。返回`HCCL_SUCCESS`时，可以继续调用`Mc2AcquireCcResCtx`；返回其他非0错误码时，表示资源暂时不足、参数错误或HCCL内部异常，需要先处理错误再继续。

```cpp
const HcclResult checkRet = CheckOpResSufficient(comm, ccType, ccArgs);
if (checkRet != HCCL_SUCCESS) {
    // 按错误码进行降级或异常处理。
}
```

### 启动通信服务端

同一通信域内，不同AICPU通信任务会共用AICPU展开流；当该通信域中同时存在HCCL通信任务时，AICPU通信任务与HCCL通信任务会共用同一个展开流。Host可以获取通信域unfold线程绑定的AICPU展开流`unfoldStream`，用于下发AICPU服务端任务。如果使用notify进行AI Core与AICPU之间的同步，需要注意并发执行的通信任务不要共用同一个notify。

Host侧先调用`Mc2CcKernelLaunch`启动服务端，再通过`<<<>>>`将AI Core客户端Kernel下发到`streamAiv`。服务端启动接口和客户端Kernel均使用`Mc2AcquireCcResCtx`返回的通信资源上下文`ccResCtx`。

`Mc2CcKernelLaunch`的stream参数根据通信路径设置：

- AICPU_TS路径：必须传入`unfoldStream`，该stream与客户端使用的`streamAiv`不同。
- CCU路径：可以传入`nullptr`，使用通信资源上下文中预分配的通信线程；也可以传入一个任务流，由该任务流建立通信线程。客户端Kernel均下发到`streamAiv`。

以下以AICPU_TS路径为例。客户端Kernel同时接收计算和通信缓冲区地址、通信资源上下文以及通信规模等参数。

```cpp
// GetUnfoldThread和AcquireUnfoldStream为AICPU_TS样例中的Host侧辅助函数，
// 用于获取通信域unfold线程及其绑定的展开流，不是MC²公开接口。
ThreadHandle unfoldThread = 0;
aclrtStream unfoldStream = nullptr;
HCCLCHECK(GetUnfoldThread(comm, &unfoldThread));
HCCLCHECK(AcquireUnfoldStream(comm, unfoldThread, &unfoldStream));

// 在通信域管理的展开流上启动AICPU_TS服务端。
HCCLCHECK(Mc2CcKernelLaunch(unfoldStream, ccResCtx, ccResCtxSize));

// 下发AI Core客户端Kernel。
all_gather_add_kernel<<<1, nullptr, streamAiv>>>(
    x1Buf, x2Buf, tmpBuf, recvBuf, ccResCtx, sendCount);
```

### 同步和销毁通信资源

AI Core客户端Kernel消费通信结果并执行计算，通信结果由服务端写入GM，计算结果由客户端写出。Host侧先同步客户端stream，客户端Kernel同步完成表示通信结果消费和`Finalize`已经执行完成。

AICPU_TS路径下，服务端收到`Finalize`后退出，因此同步客户端stream后还需要同步服务端stream，确认服务端任务已经退出。

```cpp
ACLCHECK(aclrtSynchronizeStream(streamAiv));
ACLCHECK(aclrtSynchronizeStream(unfoldStream));

void* hostResult = nullptr;
ACLCHECK(aclrtMallocHost(&hostResult, recvSize));
ACLCHECK(aclrtMemcpy(
    hostResult, recvSize, recvBuf, recvSize,
    ACL_MEMCPY_DEVICE_TO_HOST));
```

资源按依赖顺序释放：释放缓冲区，销毁通信域，销毁stream，重置Device，最后执行ACL去初始化。

`ccResCtx`由`Mc2AcquireCcResCtx`返回，由通信域生命周期管理，MC²接口没有单独提供对应的用户释放接口，用户不直接释放`ccResCtx`。销毁通信域前，必须先完成客户端Kernel同步，并按对应服务端路径完成服务端同步，确保通信域内的通信任务已经全部结束。

AICPU_TS路径中，`unfoldStream`为通信域unfold线程绑定的展开流，由通信域管理，随通信域释放，用户不调用`aclrtDestroyStream`销毁该stream。

```cpp
ACLCHECK(aclrtFree(x1Buf));
ACLCHECK(aclrtFree(x2Buf));
ACLCHECK(aclrtFree(tmpBuf));
ACLCHECK(aclrtFree(recvBuf));
ACLCHECK(aclrtFreeHost(hostResult));

HCCLCHECK(HcclCommDestroy(comm));
ACLCHECK(aclrtDestroyStream(streamAiv));
ACLCHECK(aclrtResetDevice(deviceId));
ACLCHECK(aclFinalize());
```

## Kernel侧实现

### 客户端Kernel入口

MC²客户端运行在AI Core上。下面以Vector计算场景为例，Kernel使用`__vector__`入口，通信客户端和计算逻辑写在同一个Kernel中。

Kernel入口参数由Host启动Kernel时传入，通常包括通信源GM地址、通信目的GM地址、计算输入/输出GM地址、MC²通信资源上下文和通信规模等。`contextGM`使用Host侧`Mc2AcquireCcResCtx`返回的通信资源上下文地址，客户端通过`InitV2`使用该上下文访问通信资源。

AICPU_TS路径下，客户端使用`AscendC::HcclServerType::HCCL_SERVER_TYPE_AICPU`服务端类型，且`InitV2`的第二个参数传入`nullptr`（该开发方式不通过Tiling传递通信初始化参数）：

```cpp
__global__ __vector__ void all_gather_add_kernel(
    __gm__ void* x1GM,
    __gm__ void* x2GM,
    __gm__ void* tmpGM,
    __gm__ void* recvGM,
    __gm__ void* contextGM,
    uint64_t sendCount)
{
    if (g_coreType != AscendC::AIV) {
        return;
    }

    AscendC::InitSocState();

    AscendC::Hccl<AscendC::HcclServerType::HCCL_SERVER_TYPE_AICPU> hccl;
    hccl.InitV2((GM_ADDR)contextGM, nullptr);

    // Prepare通信任务，执行生成通信源数据的计算，再Commit。
}
```

CCU路径下，客户端使用`AscendC::HcclServerType::HCCL_SERVER_TYPE_CCU`服务端类型，`InitV2`只接收通信上下文：

```cpp
AscendC::Hccl<AscendC::HcclServerType::HCCL_SERVER_TYPE_CCU> hccl;
hccl.InitV2((GM_ADDR)contextGM);
```

### Prepare和Commit通信任务

客户端完成`InitV2`初始化后，调用通信高阶API创建通信任务。通信接口由具体通信操作决定，以AllGather为例进行说明。

通信接口返回`HcclHandle`，表示通信请求已被接受。`AllGather<true>`在Prepare后立即Commit，`AllGather<false>`仅完成Prepare。无论使用哪种Commit方式，返回句柄都不表示目的GM中的数据已经可用，通信结果必须经过`Wait`确认。

通信高阶API支持两种Commit方式：

- 同步Commit：使用`AllGather<true>`，Prepare完成后立即Commit，适用于通信源数据在调用通信接口前已经就绪的场景。
- 异步Commit：使用`AllGather<false>`，Prepare阶段不Commit，返回`HcclHandle`后可以继续执行生成通信源数据的计算，源数据就绪后显式调用`Commit`。

以下示例使用异步Commit，通信源`tmpGM`由后续`AddCompute`生成：

```cpp
AscendC::HcclHandle handleId =
    hccl.AllGather<false>(
        (GM_ADDR)tmpGM,
        (GM_ADDR)recvGM,
        sendCount,
        AscendC::HcclDataType::HCCL_DATA_TYPE_FP32,
        0);

if (handleId < 0) {
    hccl.Finalize();
    return;
}

// 生成通信源数据：tmp = x1 + x2。
AddCompute((GM_ADDR)x1GM, (GM_ADDR)x2GM, (GM_ADDR)tmpGM, sendCount);

// 通信源数据就绪后，向服务端发布该通信任务的执行条件。
hccl.Commit(handleId);
```

使用`<false>`时，必须在通信源数据就绪后调用`Commit`，未调用`Commit`的通信任务不会开始执行数据传输。

CCU示例中使用同步Commit：

```cpp
// sendBuf为通信源GM，yGM为AllGather目的GM。
AscendC::HcclHandle handleId =
    hccl.AllGather<true>(
        (GM_ADDR)sendBuf,
        (GM_ADDR)yGM,
        sendCount,
        AscendC::HcclDataType::HCCL_DATA_TYPE_FP32,
        0);
```

执行其他通信操作时，应替换为对应的通信接口，并按该接口定义设置元素个数、数据类型、归约类型、偏移或重复次数等参数。

### 按数据依赖执行计算

MC²算子中的计算需要按数据依赖划分：

- 生成通信源数据的计算：可以在Prepare之后、Commit之前执行。
- 与通信输出无关的计算：可以在Commit之后、Wait之前执行。
- 依赖通信输出的计算：必须在对应通信任务或通信分片完成后执行。

`Wait`用于确认对应`HcclHandle`的通信任务已经完成，`Wait`返回成功后，目的GM中该通信任务写入的结果可以读取。

```cpp
// 1. Prepare通信任务。
AscendC::HcclHandle handleId =
    hccl.AllGather<false>(
        (GM_ADDR)tmpGM,
        (GM_ADDR)recvGM,
        sendCount,
        AscendC::HcclDataType::HCCL_DATA_TYPE_FP32,
        0);

// 2. 执行生成通信源数据的计算。
AddCompute((GM_ADDR)x1GM, (GM_ADDR)x2GM, (GM_ADDR)tmpGM, sendCount);

// 3. 通信源数据就绪后Commit。
hccl.Commit(handleId);

// 4. 执行与通信输出无关的计算。
ComputeIndependent(...);

// 5. 等待通信完成。返回值非0时不能读取目的GM，此处直接退出；
// 实际工程中还需通知同一通信域的其他参与核，避免其在后续同步处等待。
if (hccl.Wait(handleId) != HCCL_SUCCESS) {
    return;
}

// 6. 消费通信结果，执行依赖通信输出的计算。
ConsumeCommunicationOutput((GM_ADDR)recvGM, ...);
```

`AddCompute`、`ComputeIndependent`和`ConsumeCommunicationOutput`是示例中的计算函数，可以按算子功能替换为其他Ascend C计算逻辑。

多轮或分块通信时，应为每个分片建立“源数据就绪、通信提交、通信完成、结果消费、缓冲区复用”的数据依赖。某个分片完成后即可消费该分片；未完成分片对应的目的GM不能提前读取或交给计算阶段，否则可能读取到不完整的数据。通信仍在使用的源缓冲区和目的缓冲区也不能提前覆盖或复用，否则会产生通信与计算之间的读写冲突。

### 结束通信协作

通信结果消费和计算完成后，调用`AscendC::SyncAll<true>`同步参与核。该同步用于协调参与核的执行进度，不替代通信接口的`Wait`。同步完成后，调用`hccl.Finalize()`结束客户端与服务端之间的通信协作。

```cpp
// 当前AIV已完成自身通信任务的Wait和结果消费。
/* ... 通信结果消费和依赖计算 ... */

// 等待所有参与AIV完成本轮通信结果消费和计算。
AscendC::SyncAll<true>();

// 结束客户端与服务端之间的通信协作。
hccl.Finalize();
```

如果客户端在通信结果尚未消费完成时提前调用`Finalize`或退出，可能导致通信协作提前结束，后续访问通信上下文的操作无法完成。因此，客户端应在通信结果消费和计算完成后，再进入结束流程。

## 注意事项

- AICPU_TS路径下，服务端任务需要使用独立于AI Core客户端执行流的展开下发流。
- 使用`AllGather<false>`等异步Commit接口时，必须在通信源数据就绪后调用`Commit`；未Commit的通信任务不会执行数据传输。
- `HcclHandle`有效只代表通信请求已被接受，是否已经Commit由接口模板参数决定，通信结果必须经过对应`Wait`确认后才能读取。
- `Wait`返回前不能消费目的GM；通信完成前不能覆盖源GM或复用目的GM。
- 多AIV共同参与通信时，各参与核的通信调用顺序、`Wait`次数、核间同步和`Finalize`时机必须一致。
- AICPU_TS与CCU路径的通信引擎、算法配置、服务端启动方式和客户端模板类型不同，切换路径时必须同时修改Host配置与Kernel侧客户端类型。
- 一个通信域内所有Prepare接口的总调用次数不能超过63次；通信服务端为CCU时，单次通信任务中任意两卡之间的最大通信数据量不能超过256MB。
