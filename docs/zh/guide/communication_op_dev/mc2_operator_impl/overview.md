# 概述

MC²（Matrix Computation & Communication，矩阵计算与通信融合）是代理模式在Ascend C通信编程中的一类具体实现。Host侧初始化ACL运行时并创建通信域；AI Core Kernel作为通信客户端，通过[通信高阶API](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/HCCL_usage.md)提交通信任务；AICPU_TS（AI CPU+TS，由AI CPU与任务调度器协同执行通信任务）或CCU（Collective Communication Unit，集合通信加速单元）作为通信服务端接收客户端请求，驱动通信通路完成数据传输，并向客户端发布完成状态。上述执行实体的职责可参见[抽象硬件架构](../../programming_model/abstract_hardware_architecture.md#通信引擎)，代理模式的通信模型和执行机制可参见[通信模型](../../programming_model/communication_model.md#代理模式)和[执行模型](../../programming_model/execution_model.md#代理模式)。

MC²通算算子的核心价值是通信与计算重叠。通信任务提交后，通信数据传输由AICPU_TS或CCU服务端执行，AI Core可以继续执行与本轮通信结果没有依赖的计算；待通信结果就绪后，AI Core再读取通信输出并执行依赖计算，从而将部分通信时间与计算时间重叠，减少串行等待，提高算子整体性能。

按照计算与通信的下发方式，MC²通算算子有以下两种开发方式：

- 方式1：计算与通信共用一次Kernel Launch下发。不支持`<<<>>>`编程方式，该方式支持以下产品：

    <!-- npu="960" id8 -->
    - Ascend 960DT系列产品
    <!-- end id8 -->
    <!-- npu="950" id9 -->
    - Ascend 950PR&950DT系列产品
    <!-- end id9 -->
    <!-- npu="A3" id10 -->
    - Atlas A3系列产品
    <!-- end id10 -->
    <!-- npu="910b" id11 -->
    - Atlas A2系列产品
    <!-- end id11 -->

- 方式2：计算与通信分别下发各自的Kernel Launch。支持`<<<>>>`编程方式，该方式支持以下产品：

    <!-- npu="960" id12 -->
    - Ascend 960DT系列产品
    <!-- end id12 -->
    <!-- npu="950" id13 -->
    - Ascend 950PR&950DT系列产品
    <!-- end id13 -->

## 支持范围

| 项目 | 方式1 | 方式2 |
| --- | --- | --- |
| 通信客户端 | AI Core | AI Core |
| 通信服务端 | AICPU_TS；以下产品还支持CCU：<br><!-- npu="960" id14 -->Ascend 960DT系列产品<br><!-- end id14 --><!-- npu="950" id15 -->Ascend 950PR&950DT系列产品<!-- end id15 --> | AICPU_TS或CCU |
| `<<<>>>`编程方式 | 不支持 | 支持 |
| 算子交付形态 | 自定义算子工程，通过单算子API调用 | 可执行文件，Host侧直接下发 |

## 两种开发方式

### 方式1（计算与通信共用一次Kernel Launch）

用户按自定义算子工程的方式组织算子，在Host侧通过单算子API（aclnn）调用一次算子，计算和通信在同一次算子下发中完成。算子Kernel内部使用[通信高阶API](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/HCCL_usage.md)提交通信任务，通信资源的申请和通信服务端的展开由框架依据算子Tiling信息在算子下发过程中统一完成，用户不需要调用[MC² builtin接口](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/HCCL_MC2_usage.md)（Host侧通信配置与资源申请接口），也不单独下发通信任务。

该方式的主要特征如下：

- 通信配置通过算子Tiling传递，算子Tiling结构体中包含`Mc2InitTiling`和`Mc2CcTiling`参数。
- 算子原型必须通过`MC2().HcclGroup`接口声明为通算融合算子，并指定表示通信域名称的属性。
- 不支持`<<<>>>`核函数直接调用，需通过单算子API调用。

### 方式2（计算与通信分别下发各自的Kernel Launch）

用户在Host侧通过MC² builtin接口准备通信资源，并将通信服务端单独下发到一个任务流；AI Core侧的通信客户端Kernel通过`<<<>>>`核函数调用符直接下发到另一个任务流。两条任务流使用同一份通信资源上下文`ccResCtx`：Host侧把它传给[Mc2CcKernelLaunch](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/Mc2CcKernelLaunch.md)用于启动通信服务端，Kernel侧把它传给`Hccl::InitV2`用于访问通信资源。

该方式的主要特征如下：

- 支持`<<<>>>`编程方式，计算Kernel和通信服务端分别下发，通信与计算的重叠由用户按数据依赖精确编排。
- 通信参数在Host侧以接口调用方式给出，由`Mc2GetCcArgs`、`Mc2SetCc*`系列接口和`Mc2AcquireCcResCtx`完成配置与资源申请。
- 不依赖算子工程、算子原型和Tiling框架，Host侧与Kernel侧代码可写在同一个源文件中。
- 通信服务端可选AICPU_TS或CCU。

### 对比与选型

两种开发方式的主要差异如[表1](#tab-mc2-dev-modes)所示。

**表1** MC²两种开发方式对比<a id="tab-mc2-dev-modes"></a>

| 对比项 | 方式1 | 方式2 |
| --- | --- | --- |
| 下发方式 | 计算与通信共用一次Kernel Launch | 计算与通信分别下发各自的Kernel Launch |
| 编程入口 | 自定义算子工程 + 单算子API调用 | MC² builtin接口 + `<<<>>>`核函数直调 |
| `<<<>>>`编程方式 | 不支持 | 支持 |
| 通信资源准备 | 框架依据Tiling信息申请 | 用户调用`Mc2AcquireCcResCtx`申请 |
| 通信服务端启动 | 框架在算子下发过程中展开 | 用户调用`Mc2CcKernelLaunch`启动 |
| 通信参数传递 | 通过算子Tiling传递 | 通过Host侧接口调用配置 |
| 产品支持 | <!-- npu="960" id22 -->Ascend 960DT系列产品<br><!-- end id22 --><!-- npu="950" id23 -->Ascend 950PR&950DT系列产品<br><!-- end id23 --><!-- npu="A3" id24 -->Atlas A3系列产品<br><!-- end id24 --><!-- npu="910b" id25 -->Atlas A2系列产品<!-- end id25 --> | <!-- npu="960" id26 -->Ascend 960DT系列产品<br><!-- end id26 --><!-- npu="950" id27 -->Ascend 950PR&950DT系列产品<!-- end id27 --> |

方式1的优点与不足：

- 优点：以标准自定义算子工程交付，算子原型、Tiling和Kernel一体，可直接通过单算子API被上层调用；通信资源申请与通信服务端展开由框架统一处理，用户代码只需关注通信任务编排；存量产品可以直接复用。
- 不足：不支持`<<<>>>`核函数直调，算子调度方式受限；需要遵循算子工程、算子原型和Tiling框架，开发与联调成本较高；通信参数通过Tiling传递，调整通信配置需要同时修改Host侧Tiling和Kernel侧取值。

方式2的优点与不足：

- 优点：支持`<<<>>>`核函数直调，Host侧可以直接控制任务流、通信引擎和通信算法，参数调试更直接；不需要算子工程、算子原型和Tiling，Host侧与Kernel侧代码写在同一个源文件中即可运行；计算Kernel与通信服务端分别下发到不同任务流，通信与计算的重叠由用户按数据依赖精确编排。
- 不足：无法直接在Atlas A2系列产品、Atlas A3系列产品上运行；用户需要自行准备通信资源上下文、启动通信服务端，并保证两条任务流的同步顺序和资源生命周期；算子交付形态与方式1不同，不能直接复用方式1的算子工程。

选型建议：

1. 需要以自定义算子形式交付、由单算子API或框架调用，或在Atlas A2系列产品、Atlas A3系列产品上开发时，选择方式1。
2. 需要以`<<<>>>`方式直调开发，或需要对任务流和通信算法做精细控制时，选择方式2。
3. 同一算子需要在多代产品上交付时，方式2的实现无法直接迁移到Atlas A2系列产品、Atlas A3系列产品，应按方式1重新组织算子工程。

## 通用约束

- 通信域内rank数必须大于1。单卡环境仅支持编译验证，实际多rank通信运行需要至少2张NPU。
- 通信结果必须经过`Wait`确认后才能读取；通信完成前不能覆盖通信源数据，也不能提前复用通信目的缓冲区。
- 参与通信的多个AI Core核，其通信调用顺序、`Wait`次数、核间同步和`Finalize`时机必须一致。
- 同一通信域内并发执行的多个通信任务不能共用同一个notify。
- 一个通信域内所有Prepare接口的总调用次数不能超过63次；通信服务端为CCU时，单次通信任务中任意两卡之间的最大通信数据量不能超过256MB。
- 通信与计算的重叠依赖数据切分。切分后的每个数据块应为“源数据就绪、通信提交、通信完成、结果消费、缓冲区复用”建立完整的数据依赖。
