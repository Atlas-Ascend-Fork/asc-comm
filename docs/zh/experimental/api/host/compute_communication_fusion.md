# 通算融合Host接口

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

通算融合中，CCU kernel负责通信搬运，AICore kernel负责计算。Host通过external var/event接口预约两侧共享的变量槽位和同步事件，并查询AICore使用的设备VA。CCU kernel接收external值，AICore kernel使用对应VA；两侧通过event完成顺序同步。CCU kernel的跨rank通信使用HComm channel。

## 头文件

```cpp
#include <ccu_runtime.h>
```

`ccu_runtime.h`声明本文介绍的external资源预约、VA查询和同步接口。使用`ccuc`编译时通常会自动提供这些声明。

## 接口列表

| 接口 | 功能 |
| --- | --- |
| `ccu_reserve_external_var` | 按instance和die申请一组变量资源，并返回external var值。 |
| `ccu_get_external_var_va` | 查询一个external var对应的AICore设备VA。 |
| `ccu_reserve_external_event` | 按instance和die申请一组事件资源，并返回external event值。 |
| `ccu_get_external_event_va` | 查询一个external event对应的AICore设备VA。 |

## 函数说明

### ccu_reserve_external_var

按指定CCU instance和die申请`count`个变量资源。成功后，`values`中按下标写入对应的external var值。

#### 函数原型

```cpp
ccu_status_t ccu_reserve_external_var(
    CcuInsHandle instance, uint32_t dieId, uint32_t count,
    uint64_t* values);
```

#### 参数说明

| 参数 | 输入/输出 | 类型 | 说明 |
| --- | --- | --- | --- |
| `instance` | 输入 | `CcuInsHandle` | `HcclCommQueryCcuIns`返回的HComm instance句柄，调用时原样传入，不做转换。 |
| `dieId` | 输入 | `uint32_t` | 资源所属die；必须与本次kernel使用的channel所在die一致。 |
| `count` | 输入 | `uint32_t` | 申请的变量资源数量，必须大于零。 |
| `values` | 输出 | `uint64_t*` | 指向Host侧可写的连续数组，容量至少为`count`；成功时每个元素写入一个external var值。 |

#### 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `CCU_STATUS_SUCCESS` | 申请成功。 |
| `CCU_STATUS_INVALID_ARGUMENT` | instance、die、count或输出指针不合法。 |
| `CCU_STATUS_RESOURCE_EXHAUSTED` | 变量资源或运行时内存不足。 |
| `CCU_STATUS_CONTEXT_POISONED` | 该instance对应的runtime context已终止。 |
| `CCU_STATUS_RUNTIME_ERROR` | HComm申请或地址映射失败。 |

### ccu_get_external_var_va

查询`ccu_reserve_external_var`返回的external var对应的AICore设备VA。预约时runtime已完成地址映射；本接口查询该次预约记录，不会再申请资源。

#### 函数原型

```cpp
ccu_status_t ccu_get_external_var_va(uint64_t value, uint64_t* va);
```

#### 参数说明

| 参数 | 输入/输出 | 类型 | 说明 |
| --- | --- | --- | --- |
| `value` | 输入 | `uint64_t` | `ccu_reserve_external_var`返回的一个external var值。 |
| `va` | 输出 | `uint64_t*` | 输出AICore访问该变量资源时使用的设备VA。 |

#### 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `CCU_STATUS_SUCCESS` | 查询成功，`va`中写入设备VA。 |
| `CCU_STATUS_INVALID_ARGUMENT` | `value`无效、类型不是var或`va`为空。 |

### ccu_reserve_external_event

按指定CCU instance和die申请`count`个事件资源。成功后，`values`中按下标写入对应的external event值。

#### 函数原型

```cpp
ccu_status_t ccu_reserve_external_event(
    CcuInsHandle instance, uint32_t dieId, uint32_t count,
    uint64_t* values);
```

#### 参数说明

| 参数 | 输入/输出 | 类型 | 说明 |
| --- | --- | --- | --- |
| `instance` | 输入 | `CcuInsHandle` | `HcclCommQueryCcuIns`返回的HComm instance句柄，调用时原样传入，不做转换。 |
| `dieId` | 输入 | `uint32_t` | 资源所属die；必须与本次kernel使用的channel所在die一致。 |
| `count` | 输入 | `uint32_t` | 申请的事件资源数量，必须大于零。 |
| `values` | 输出 | `uint64_t*` | 指向Host侧可写的连续数组，容量至少为`count`；成功时每个元素写入一个external event值。 |

#### 返回值说明

返回值和错误条件同[`ccu_reserve_external_var`](#ccu_reserve_external_var)。资源申请失败时不应继续启动依赖该external event的kernel。

### ccu_get_external_event_va

查询`ccu_reserve_external_event`返回的external event对应的AICore设备VA。预约时runtime已完成地址映射；本接口查询该次预约记录，不会再申请资源。

#### 函数原型

```cpp
ccu_status_t ccu_get_external_event_va(uint64_t value, uint64_t* va);
```

#### 参数说明

| 参数 | 输入/输出 | 类型 | 说明 |
| --- | --- | --- | --- |
| `value` | 输入 | `uint64_t` | `ccu_reserve_external_event`返回的一个external event值。 |
| `va` | 输出 | `uint64_t*` | 输出AICore访问该事件资源时使用的设备VA。 |

#### 返回值说明

返回值和错误条件同[`ccu_get_external_var_va`](#ccu_get_external_var_va)。

## 约束说明

- `count`必须大于零，`values`数组容量至少为`count`。
- channel、external var/event和CCU instance必须属于同一通信上下文；申请的die必须与launch实际使用的channel die一致。

## 调用示例

下面代码块放在每个rank的Host函数中。`rootInfo`由rank0调用`HcclGetRootInfo`获取并共享给各rank；`rank`、`deviceInput`、`deviceOutput`、`inputBytes`、`outputBytes`和`transferBytes`由当前通信任务提供。代码展示正常调用路径；实际代码应检查每个接口的返回值，并在失败时统一清理资源。

```cpp
__ccu_rank_sizes__(2) __global__ __ccu__ void fused_ccu(
    __ccu_external_var_t vars[2], __ccu_external_event_t events[2],
    __ccu_token_t inputToken, __ccu_var_t outputAddress,
    __ccu_token_t outputToken, __ccu_var_t transferBytes);

extern "C" void launch_fused_aicore(
    void *stream, const uint64_t varVas[2], const uint64_t eventVas[2],
    uint64_t inputAddress, uint64_t outputAddress, uint64_t transferBytes);
```

Host路径：

```cpp
constexpr uint32_t kWorldSize = 2;
constexpr uint32_t kExternalCount = 2;
constexpr uint64_t kTimeoutMs = 30000;

const uint32_t peerRank = kWorldSize - rank - 1;
HcclComm communicator = nullptr;
aclrtStream ccuStream = nullptr;
aclrtStream aicoreStream = nullptr;
ThreadHandle ccuThread = 0;
ChannelHandle channel = 0;
CommLink *links = nullptr;
uint32_t linkCount = 0;
HcclChannelDesc channelDesc{};
EndpointAttrDieId endpointDieId = 0;
CcuInsHandle instance = 0;
uint32_t instanceCount = 0;

// 初始化本rank的communicator和stream。
HcclCommInitRootInfo(kWorldSize, &rootInfo, rank, &communicator);
aclrtCreateStream(&ccuStream);
aclrtCreateStream(&aicoreStream);
const uint64_t inputAddress = reinterpret_cast<uint64_t>(deviceInput);
const uint64_t outputAddress = reinterpret_cast<uint64_t>(deviceOutput);

// 查找peerRank对应的CCU链路，并根据该链路两端endpoint填写channelDesc。
HcclThreadAcquireWithStream(communicator, COMM_ENGINE_CCU, ccuStream, 0,
                            &ccuThread);
HcclRankGraphGetLinks(communicator, 0, rank, peerRank, &links, &linkCount);
HcclChannelDescInit(&channelDesc, kWorldSize - 1);
// 选择peerRank对应的link，并用该link的本地/对端endpoint填充channelDesc。
HcclChannelAcquire(communicator, COMM_ENGINE_CCU, &channelDesc,
                   kWorldSize - 1, &channel);

// die取自channel本地endpoint；instance是HComm返回的CcuInsHandle，直接传入接口。
HcclRankGraphGetEndpointInfo(communicator, rank, &channelDesc.localEndpoint,
                             ENDPOINT_ATTR_DIE_ID, sizeof(endpointDieId),
                             &endpointDieId);
HcclCommQueryCcuIns(communicator, &instance, &instanceCount);
// 本示例要求该communicator只查询到一个CCU instance。
const uint32_t dieId = static_cast<uint32_t>(endpointDieId);

// 设备buffer已分配；分别取得输入和输出buffer对应的token。
uint64_t inputToken = 0;
uint64_t outputToken = 0;
HcommCcuGetMemToken(reinterpret_cast<uint64_t>(deviceInput), inputBytes,
                    &inputToken);
HcommCcuGetMemToken(reinterpret_cast<uint64_t>(deviceOutput), outputBytes,
                    &outputToken);

// 各用一次reserve预约两个资源；返回值写入Host的连续数组。
__ccu_external_var_t externalVars[kExternalCount] = {};
__ccu_external_event_t externalEvents[kExternalCount] = {};
// AICore使用VA数组；它们不是传给CCU kernel的external值数组。
uint64_t varVas[kExternalCount] = {};
uint64_t eventVas[kExternalCount] = {};
ccu_status_t status = ccu_reserve_external_var(
    instance, dieId, kExternalCount, externalVars);
if (status == CCU_STATUS_SUCCESS)
  status = ccu_reserve_external_event(
      instance, dieId, kExternalCount, externalEvents);

for (uint32_t index = 0;
     status == CCU_STATUS_SUCCESS && index < kExternalCount; ++index) {
  status = ccu_get_external_var_va(externalVars[index], &varVas[index]);
  if (status == CCU_STATUS_SUCCESS)
    status = ccu_get_external_event_va(externalEvents[index], &eventVas[index]);
}

HcomCcuSchd schd{};
schd.missionNum = 1;
schd.rankId = rank;
schd.rankSize = kWorldSize;
schd.channelSize = kWorldSize - 1;
schd.channelList = &channel;

// external值数组按kernel形参顺序传入；数组名传递首元素地址。
if (status == CCU_STATUS_SUCCESS) {
  status = fused_ccu<<<schd, instance, ccuStream>>>(
      externalVars, externalEvents, inputToken, outputAddress, outputToken,
      transferBytes);
  if (status == CCU_STATUS_SUCCESS) {
    launch_fused_aicore(aicoreStream, varVas, eventVas, inputAddress,
                        outputAddress, transferBytes);
    aclrtSynchronizeStream(aicoreStream);
    status = ccu_synchronize(instance, ccuStream, kTimeoutMs);
  }
}
return status;
```

## 相关接口

- [Kernel启动](launch.md)
- [同步、超时与清理](synchronize.md)
- [CCU资源申请与操作](../resource_allocation_operation/README.md)
- [Event等待](../synchronization/event_wait.md)
