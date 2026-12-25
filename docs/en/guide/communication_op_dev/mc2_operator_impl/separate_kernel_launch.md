# Development Mode of Dispatching Separate Kernel Launches for Computation and Communication

<!-- md-trans-meta sourceCommit=2b91cda73cb3a8737cf60aa8727f573d622e0bf9 translatedAt=2026-12-22T07:13:43.782Z pushedAt=2026-12-23T09:31:28.279Z nl=2 -->

## Overview

Dispatching computation and communication Kernel Launches separately is a development mode that supports `<<<>>>` programming for MC² operators on the Ascend 950PR&950DT products. On the host side, communication parameter configuration and communication resource request are completed through the [MC² built-in API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/HCCL_MC2_usage.md) (the host-side communication configuration and resource request API), and the communication server is dispatched to a task stream. On the AI Core side, the communication client kernel is dispatched to another task stream through the `<<<>>>` kernel function call operator. The communication resource context `ccResCtx` is the only link between the two dispatch paths: the host side passes it to [Mc2CcKernelLaunch](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/Mc2CcKernelLaunch.md) to start the communication server, and the kernel side passes it to `Hccl::InitV2` to access the communication resources.

Compared with the [development mode that dispatches computation and communication in a single Kernel Launch](./single_kernel_launch.md), the main differences of this mode are as follows:

- It supports direct call of `<<<>>>` kernel functions, and the overlap of communication and computation is precisely orchestrated by the user within the kernel based on data dependency.
- Communication parameters are provided through host-side API calls, without depending on the operator project and the tiling framework.
- Only the Ascend 950PR&950DT products are supported.

The following uses the AllGatherAdd example for illustration. The host and kernel code are expanded along two server paths, AICPU_TS (AI CPU+TS, where the AI CPU and the task scheduler collaboratively execute communication tasks) and CCU (Collective Communication Unit, a collective communication acceleration unit). The example projects are as follows:

- AICPU_TS path: [AICPU_TS built-in example](../../../../../examples/cc/aicpu_ts_builtin/README_en.md), where [02_allgather_add](../../../../../examples/cc/aicpu_ts_builtin/02_allgather_add/README_en.md) demonstrates the combination of AllGather and Add computation.
- CCU path: [CCU built-in example](../../../../../examples/cc/ccu_builtin/README_en.md), where [02_allgather_add](../../../../../examples/cc/ccu_builtin/02_allgather_add/README_en.md) demonstrates the post-computation of the AllGather result under the CCU server.

The examples are built with `CMAKE_ASC_ARCHITECTURES=dav-3510`. The computation part in the examples is represented by replaceable example functions, which can be replaced with other Vector or Matrix computation logic.

## Support Scope

| Item | Description |
| --- | --- |
| Communication client | AI Core |
| Communication server | AICPU_TS, CCU |
| Programming mode | Direct call of `<<<>>>` kernel functions |

This mode only supports the Ascend 950PR&950DT products. For the support status of other products, see [Overview of MC² Operator Development Modes](./overview.md#support-scope).

> [!NOTE] Note
> A single-device environment only supports compilation verification. Actual multi-rank communication execution requires at least two NPUs. The specific product, CANN version, and API support scope are subject to the current version of the API reference.

## Overall Process

This development mode consists of two parts: host-side resource preparation and kernel-side communication and computation execution.

Host-side process:

1. Initialize the ACL operating environment, bind the device, and create a task stream.
2. Create a communicator.
3. Allocate communication and computation buffers.
4. Configure MC² communication parameters and request a communication resource context.
5. Start the communication server.
6. Dispatch the AI Core client kernel carrying the communication context through `<<<>>>`.
7. Synchronize the task stream, reclaim the results, and release resources.

Kernel-side process:

1. Initialize the communication client.
2. Prepare the communication task. When asynchronous commit is used, call `Commit` after the communication source data is ready.
3. Execute computation based on data dependencies: the computation that generates the communication source data is executed before `Commit`; the computation unrelated to the communication output can be executed in parallel with communication; the computation that depends on the communication output is executed after the corresponding communication result is ready.
4. After communication and computation are complete, perform inter-core synchronization and call `Finalize` to end the communication collaboration with the server.

The client and server are two independent device-side execution entities. The host is responsible for task dispatch and synchronization, and does not directly execute device-side communication tasks.

## Host-Side Resource Preparation

### Initializing the ACL Operating Environment

When a process initializes the ACL runtime, each rank is bound to the corresponding device, and `streamAiv` is created for dispatching the AI Core client kernel.

```cpp
uint32_t deviceId;   // ID of the current device

ACLCHECK(aclInit(nullptr));
ACLCHECK(aclrtSetDevice(deviceId));

// Create the AI Core client task stream.
aclrtStream streamAiv = nullptr;
ACLCHECK(aclrtCreateStream(&streamAiv));
```

### Creating a Communicator

`rankId` indicates the logical ID of the current rank in the communicator, and `rankSize` indicates the total number of ranks in the communicator. Each rank in the same communicator uses a unique `rankId`, and all ranks use the same `rankSize`.

The rank with `rankId == 0` is designated as the root rank. The root rank calls `HcclGetRootInfo` to generate the `HcclRootInfo` structure, which contains the information required for each rank to initialize the same communicator.

After all ranks in the communicator obtain the same `rootInfo` generated by the root rank, each rank calls `HcclCommInitRootInfo`. This API initializes the `HcclComm` handle of the current rank based on `rankSize`, `rankId`, and `rootInfo`. This handle is used for subsequent MC² communication resource requests.

```cpp
uint32_t rankId;        // ID of the current rank in the communicator
uint32_t rankSize;      // Total number of ranks in the communicator
HcclRootInfo rootInfo;  // The same information generated by the root rank and distributed to the current rank

HcclComm comm = nullptr;
HCCLCHECK(HcclCommInitRootInfo(
    rankSize,
    &rootInfo,
    rankId,
    &comm));
```

### Allocating Communication and Computation Memory

An MC² operator needs to allocate device GM buffers: the communication source buffer stores the data sent by the current rank; the communication destination buffer stores the communication result; and the computation input buffer and the communication source temporary buffer are accessed by the AI Core.

The buffer size is calculated based on the number of elements and the data type, and must satisfy the address alignment and accessible range requirements of the communication API. The communication source buffer must not be overwritten before communication completes; the communication destination buffer must not be read or overwritten before the corresponding result is written.

The following example uses float32 data, where the communication source `tmpBuf` is generated from the computation result of `x1Buf + x2Buf`.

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

// Allocate the host input buffer and initialize it according to the operator input.
void* hostBuf = nullptr;
ACLCHECK(aclrtMallocHost(&hostBuf, sendSize));
float* hostInput = static_cast<float*>(hostBuf);
for (uint64_t i = 0; i < sendCount; ++i) {
    hostInput[i] = static_cast<float>(rankId) + 1;
}

// In the example, x1 and x2 use the same copy of input data.
ACLCHECK(aclrtMemcpy(x1Buf, sendSize, hostBuf, sendSize, ACL_MEMCPY_HOST_TO_DEVICE));
ACLCHECK(aclrtMemcpy(x2Buf, sendSize, hostBuf, sendSize, ACL_MEMCPY_HOST_TO_DEVICE));
ACLCHECK(aclrtFreeHost(hostBuf));
```

### Configuring MC² Communication Resources

On the host side, an MC² communication parameter object must be created first, the communication configuration must be completed in the parameter object, and then the communication resource context must be allocated.

`ccArgs` points to the host-side temporary parameter object used when allocating the communication resource context `ccResCtx`, and is created by `Mc2GetCcArgs`.

After creating the parameter object, set the communication execution engine through `Mc2SetCcCommEngine`, set the communication source and destination data types through `Mc2SetCcSrcDataType` and `Mc2SetCcDstDataType` respectively, and set the communication algorithm configuration through `Mc2SetCcAlgConfig`. These APIs write the configuration into the parameter object pointed to by `ccArgs` for later use when allocating the communication resource context.

[Mc2AcquireCcResCtx](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/Mc2AcquireCcResCtx.md) is used to allocate the communication resource context for this communication. It takes the communication handle, the communication task type, and `ccArgs` as input, and outputs the communication resource context `ccResCtx` and its size `ccResCtxSize`. `ccResCtx` must subsequently be passed to the server startup API and the AI Core kernel to access the communication resources corresponding to this communication.

After the communication resource context is allocated, call `Mc2FreeCcArgs` to release the temporary parameter object.

The following is an example for the AICPU_TS path:

```cpp
void* ccArgs = nullptr;
void* ccResCtx = nullptr;
uint32_t ccResCtxSize = 0;

constexpr uint8_t kAicpuTsEngine = 2U;  // OpExecuteConfig::AICPU_TS
const uint8_t ccType = static_cast<uint8_t>(
    AscendC::HcclCMDType::HCCL_CMD_ALLGATHER);

// Create the host-side MC² communication parameter object.
HCCLCHECK(Mc2GetCcArgs(&ccArgs));

// Set the communication execution engine to AICPU_TS.
HCCLCHECK(Mc2SetCcCommEngine(ccArgs, kAicpuTsEngine));

// Set the communication source data type.
HCCLCHECK(Mc2SetCcSrcDataType(ccArgs, HCCL_DATA_TYPE_FP32));

// Set the communication destination data type.
HCCLCHECK(Mc2SetCcDstDataType(ccArgs, HCCL_DATA_TYPE_FP32));

// Request the communication resource context based on the communication handle, communication task type, and communication configuration.
HCCLCHECK(Mc2AcquireCcResCtx(
    comm, ccType, ccArgs, &ccResCtx, &ccResCtxSize));

// Release the host-side communication parameter object.
HCCLCHECK(Mc2FreeCcArgs(ccArgs));
```

When `Mc2SetCcAlgConfig` is not called or an empty string is passed in, the algorithm selector automatically selects an algorithm based on the network topology. The CCU path requires an algorithm supported by the CCU server. It is recommended to explicitly specify the algorithm through `Mc2SetCcAlgConfig` before calling `Mc2AcquireCcResCtx` to avoid the automatically selected result being inapplicable to the CCU server.

The following is an example of the communication engine and algorithm configuration for the CCU path, where `ccArgs`, `ccType`, and `comm` reuse the definitions in the AICPU_TS path example:

```cpp
constexpr uint8_t kCcuSchedEngine = 6U;  // OpExecuteConfig::CCU_SCHED
const uint8_t ccType = static_cast<uint8_t>(
    AscendC::HcclCMDType::HCCL_CMD_ALLGATHER);
char allGatherAlg[] = "sole[mesh]";

// Set the communication execution engine to the CCU scheduling engine.
HCCLCHECK(Mc2SetCcCommEngine(ccArgs, kCcuSchedEngine));

// Set the CCU AllGather algorithm configuration.
HCCLCHECK(Mc2SetCcAlgConfig(ccArgs, allGatherAlg));
```

The value of the algorithm configuration is related to the communication task type, the communication server type, and the network topology. For the specific available values, see [SetAlgConfig](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetAlgConfig.md).

Before allocating the communication resource context on the CCU path, `CheckOpResSufficient` can be called to pre-check whether the resources are sufficient. When `HCCL_SUCCESS` is returned, `Mc2AcquireCcResCtx` can be called to continue. When another non-zero error code is returned, it indicates that resources are temporarily insufficient, parameters are incorrect, or an internal HCCL exception has occurred, and the error must be handled before continuing.

```cpp
const HcclResult checkRet = CheckOpResSufficient(comm, ccType, ccArgs);
if (checkRet != HCCL_SUCCESS) {
    // Perform degradation or exception handling based on the error code.
}
```

### Starting the Communication Server

Within the same communicator, different AI CPU communication tasks share the AI CPU unfold stream. When HCCL communication tasks also exist in the communicator, the AI CPU communication tasks and the HCCL communication tasks share the same unfold stream. The host can obtain the AI CPU unfold stream `unfoldStream` bound to the unfold thread of the communicator to dispatch AI CPU server tasks. If notify is used for synchronization between the AI Core and the AICPU, note that concurrently executed communication tasks must not share the same notify.

On the host side, `Mc2CcKernelLaunch` is called first to start the server, and then the AI Core client kernel is dispatched to `streamAiv` through `<<<>>>`. Both the server startup API and the client kernel use the communication resource context `ccResCtx` returned by `Mc2AcquireCcResCtx`.

The stream parameter of `Mc2CcKernelLaunch` is set based on the communication path:

- AICPU_TS path: `unfoldStream` must be passed in, and this stream is different from the `streamAiv` used by the client.
- CCU path: `nullptr` can be passed in to use the communication thread pre-allocated in the communication resource context; alternatively, a task stream can be passed in, and the communication thread is established by this task stream. The client kernel is always dispatched to `streamAiv`.

The following uses the AICPU_TS path as an example. The client kernel receives the computation and communication buffer addresses, the communication resource context, and parameters such as the communication scale at the same time.

```cpp
// GetUnfoldThread and AcquireUnfoldStream are host-side helper functions in the AICPU_TS example,
// used to obtain the unfold thread of the communicator and its bound unfold stream. They are not public MC² APIs.
ThreadHandle unfoldThread = 0;
aclrtStream unfoldStream = nullptr;
HCCLCHECK(GetUnfoldThread(comm, &unfoldThread));
HCCLCHECK(AcquireUnfoldStream(comm, unfoldThread, &unfoldStream));

// Start the AICPU_TS server on the unfold stream managed by the communicator.
HCCLCHECK(Mc2CcKernelLaunch(unfoldStream, ccResCtx, ccResCtxSize));

// Dispatch the AI Core client kernel.
all_gather_add_kernel<<<1, nullptr, streamAiv>>>(
    x1Buf, x2Buf, tmpBuf, recvBuf, ccResCtx, sendCount);
```

### Synchronizing and Destroying Communication Resources

The AI Core client kernel consumes the communication result and executes computation. The communication result is written to GM by the server, and the computation result is written out by the client. On the host side, the client stream is synchronized first. The completion of client kernel synchronization indicates that the communication result consumption and `Finalize` have been executed.

On the AICPU_TS path, the server exits after receiving `Finalize`. Therefore, after synchronizing the client stream, the server stream must also be synchronized to confirm that the server task has exited.

```cpp
ACLCHECK(aclrtSynchronizeStream(streamAiv));
ACLCHECK(aclrtSynchronizeStream(unfoldStream));

void* hostResult = nullptr;
ACLCHECK(aclrtMallocHost(&hostResult, recvSize));
ACLCHECK(aclrtMemcpy(
    hostResult, recvSize, recvBuf, recvSize,
    ACL_MEMCPY_DEVICE_TO_HOST));
```

Resources are released in dependency order: release the buffers, destroy the communicator, destroy the streams, reset the device, and finally perform ACL deinitialization.

`ccResCtx` is returned by `Mc2AcquireCcResCtx` and is managed by the communicator lifecycle. The MC² API does not provide a separate user release API for it, and the user does not directly release `ccResCtx`. Before destroying the communicator, the client kernel synchronization must be completed first, and the server synchronization must be completed according to the corresponding server path, to ensure that all communication tasks within the communicator have ended.

On the AICPU_TS path, `unfoldStream` is the unfold stream bound to the communicator unfold thread. It is managed by the communicator and released together with the communicator. Users do not call `aclrtDestroyStream` to destroy this stream.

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

## Kernel-Side Implementation

### Client Kernel Entry

The MC² client runs on the AI Core. The following uses a Vector computation scenario as an example. The kernel uses the `__vector__` entry, and the communication client and the computation logic are written in the same kernel.

The kernel entry parameters are passed in by the host when starting the kernel, and typically include the communication source GM address, the communication destination GM address, the computation input/output GM addresses, the MC² communication resource context, and the communication scale. `contextGM` uses the communication resource context address returned by the host-side `Mc2AcquireCcResCtx`, and the client uses this context through `InitV2` to access the communication resources.

On the AICPU_TS path, the client uses the `AscendC::HcclServerType::HCCL_SERVER_TYPE_AICPU` server type, and the second parameter of `InitV2` is passed `nullptr` (this development mode does not pass communication initialization parameters through tiling):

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

    // Prepare the communication task, execute the computation that generates the communication source data, and then Commit.
}
```

On the CCU path, the client uses the `AscendC::HcclServerType::HCCL_SERVER_TYPE_CCU` server type, and `InitV2` receives only the communication context:

```cpp
AscendC::Hccl<AscendC::HcclServerType::HCCL_SERVER_TYPE_CCU> hccl;
hccl.InitV2((GM_ADDR)contextGM);
```

### Preparing and Committing Communication Tasks

After the client completes `InitV2` initialization, it calls the communication high-level API to create the communication task. The communication API is determined by the specific communication operation. AllGather is used as an example for illustration.

The communication API returns `HcclHandle`, indicating that the communication request has been accepted. `AllGather<true>` commits immediately after preparation, while `AllGather<false>` only completes preparation. Regardless of which commit method is used, the returned handle does not indicate that the data in the destination GM is already available. The communication result must be confirmed through `Wait`.

The communication high-level API supports two commit modes:

- Synchronous commit: uses `AllGather<true>`, which commits immediately after preparation is complete. It applies to scenarios where the communication source data is already ready before the communication API is called.
- Asynchronous commit: uses `AllGather<false>`, which does not commit during the preparation phase. After `HcclHandle` is returned, computation that generates the communication source data can continue. After the source data is ready, `Commit` is explicitly called.

The following example uses asynchronous commit, where the communication source `tmpGM` is generated by the subsequent `AddCompute`:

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

// Generate the communication source data: tmp = x1 + x2.
AddCompute((GM_ADDR)x1GM, (GM_ADDR)x2GM, (GM_ADDR)tmpGM, sendCount);

// After the communication source data is ready, publish the execution condition of this communication task to the server.
hccl.Commit(handleId);
```

When `<false>` is used, `Commit` must be called after the communication source data is ready. A communication task for which `Commit` is not called will not start data transmission.

The CCU example uses synchronous commit:

```cpp
// sendBuf is the communication source GM, and yGM is the AllGather destination GM.
AscendC::HcclHandle handleId =
    hccl.AllGather<true>(
        (GM_ADDR)sendBuf,
        (GM_ADDR)yGM,
        sendCount,
        AscendC::HcclDataType::HCCL_DATA_TYPE_FP32,
        0);
```

When executing other communication operations, replace them with the corresponding communication API, and set parameters such as the number of elements, data type, reduction type, offset, or number of repetitions according to the definition of that API.

### Executing Computation Based on Data Dependencies

The computation in an MC² operator must be divided based on data dependency:

- Computation that generates communication source data: can be executed after preparation and before commit.
- Computation independent of the communication output: can be executed after commit and before waiting.
- Computation that depends on the communication output: must be executed after the corresponding communication task or communication shard is complete.

`Wait` is used to confirm that the communication task of the corresponding `HcclHandle` has completed. After `Wait` returns successfully, the result written by that communication task in the destination GM can be read.

```cpp
// 1. Prepare the communication task.
AscendC::HcclHandle handleId =
    hccl.AllGather<false>(
        (GM_ADDR)tmpGM,
        (GM_ADDR)recvGM,
        sendCount,
        AscendC::HcclDataType::HCCL_DATA_TYPE_FP32,
        0);

// 2. Execute the computation that generates the communication source data.
AddCompute((GM_ADDR)x1GM, (GM_ADDR)x2GM, (GM_ADDR)tmpGM, sendCount);

// 3. Commit after the communication source data is ready.
hccl.Commit(handleId);

// 4. Execute the computation unrelated to the communication output.
ComputeIndependent(...);

// 5. Wait for communication completion. When the return value is non-zero, the destination GM cannot be read, and the kernel exits directly here;
// in an actual project, the other participating cores in the same communicator must also be notified to avoid waiting at the subsequent synchronization point.
if (hccl.Wait(handleId) != HCCL_SUCCESS) {
    return;
}

// 6. Consume the communication result and execute the computation that depends on the communication output.
ConsumeCommunicationOutput((GM_ADDR)recvGM, ...);
```

`AddCompute`, `ComputeIndependent`, and `ConsumeCommunicationOutput` are the compute functions in the example. You can replace them with other Ascend C computation logic based on the operator functionality.

For multi-round or chunked communication, establish the data dependency of "source data ready, communication submitted, communication completed, result consumed, buffer reused" for each shard. Once a shard is complete, its result can be consumed. The destination GM corresponding to an incomplete shard must not be read in advance or handed over to the compute phase; otherwise, incomplete data may be read. The source buffer and destination buffer still in use by the communication must not be overwritten or reused in advance either; otherwise, read/write conflicts between communication and computation may occur.

### Ending Communication Collaboration

After the communication result consumption and computation are complete, call `AscendC::SyncAll<true>` to synchronize the participating cores. This synchronization is used to coordinate the execution progress of the participating cores and does not replace the `Wait` of the communication API. After the synchronization is complete, call `hccl.Finalize()` to end the communication collaboration between the client and the server.

```cpp
// The current AIV has completed the Wait and result consumption of its own communication task.
/* ... Communication result consumption and dependent computation ... */

// Wait for all participating AIVs to complete the communication result consumption and computation of this round.
AscendC::SyncAll<true>();

// End the communication collaboration between the client and the server.
hccl.Finalize();
```

If the client calls `Finalize` or exits prematurely before the communication result is fully consumed, the communication collaboration may end early, and subsequent operations that access the communication context cannot be completed. Therefore, the client should enter the end process only after the communication result consumption and computation are complete.

## Precautions

- On the AICPU_TS path, the server task must use an expansion dispatch stream that is independent of the AI Core client execution stream.
- When using asynchronous commit APIs such as `AllGather<false>`, `Commit` must be called after the communication source data is ready; a communication task that is not committed will not perform data transfer.
- A valid `HcclHandle` only indicates that the communication request has been accepted. Whether it has been committed is determined by the API template parameter, and the communication result must be confirmed by the corresponding `Wait` before it can be read.
- The destination GM cannot be consumed before `Wait` returns; the source GM cannot be overwritten or the destination GM reused before the communication is complete.
- When multiple AIVs participate in communication together, the communication call order, the number of `Wait` calls, the inter-core synchronization, and the `Finalize` timing of each participating core must be consistent.
- The communication engine, algorithm configuration, server startup mode, and client template type differ between the AICPU_TS and CCU paths. When switching paths, both the host configuration and the kernel-side client type must be modified at the same time.
- The total number of calls to all **Prepare** APIs within a communicator must not exceed 63. When the communication server is CCU, the maximum communication data volume between any two devices in a single communication task must not exceed 256 MB.
