# 计算与通信共用一次Kernel Launch的开发方式

## 概述

计算与通信共用一次Kernel Launch是MC²通算算子的经典开发方式。用户按自定义算子工程组织算子，在Host侧通过单算子API（aclnn）调用一次算子，计算和通信在同一次算子下发中完成：算子Kernel内部使用[通信高阶API](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/HCCL_usage.md)提交通信任务，通信资源申请和通信服务端展开由框架依据算子Tiling信息统一完成。

该方式的通信服务端为AICPU_TS（AI CPU+TS，由AI CPU与任务调度器协同执行通信任务）。以下产品还可以选择CCU（Collective Communication Unit，集合通信加速单元）作为通信服务端：

<!-- npu="960" id8 -->
- Ascend 960DT系列产品
<!-- end id8 -->
<!-- npu="950" id9 -->
- Ascend 950PR&950DT系列产品
<!-- end id9 -->

与[计算与通信分别下发Kernel Launch的开发方式](./separate_kernel_launch.md)相比，该方式的主要差异如下：

- 不支持`<<<>>>`核函数直接调用，需通过单算子API调用。
- 通信配置通过算子Tiling传递，不需要在Host侧调用MC² builtin接口。
- 支持以下产品：

    <!-- npu="960" id10 -->
    - Ascend 960DT系列产品
    <!-- end id10 -->
    <!-- npu="950" id11 -->
    - Ascend 950PR&950DT系列产品
    <!-- end id11 -->
    <!-- npu="A3" id12 -->
    - Atlas A3系列产品
    <!-- end id12 -->
    <!-- npu="910b" id13 -->
    - Atlas A2系列产品
    <!-- end id13 -->

下文以AllGatherMatmulCustom算子（简称AllGatherMatmul）为例，从算子分析、数据流分析、创建算子工程、算子原型定义、Tiling实现、核函数实现、编译和运行等方面介绍该方式的开发流程。示例以Atlas A2系列产品为例讲解，仅支持float16数据类型。

> [!NOTE]说明
> [AllGatherMatmulV2样例](https://gitcode.com/cann/ops-transformer/tree/master/mc2/all_gather_matmul_v2)是另一个语义相近的通算融合算子，并非本章示例的完整版。二者在算子名、输入输出参数命名（`a`/`b`对应`x1`/`x2`）、支持的数据类型和产品范围上均不相同，不能直接对照阅读。该样例面向生产场景交付，额外支持低精度量化数据类型等能力，并依赖内部公共库组织实现，可作为生产级通算融合算子的参考，具体用法以其自身README为准。

## 支持范围

| 项目 | 说明 |
| --- | --- |
| 通信客户端 | AI Core |
| 通信服务端 | AICPU_TS；以下产品还支持CCU：<br><!-- npu="960" id14 -->Ascend 960DT系列产品<br><!-- end id14 --><!-- npu="950" id15 -->Ascend 950PR&950DT系列产品<!-- end id15 --> |
| 算子调用方式 | 单算子API调用 |

该方式支持的产品型号，参见[MC²通算算子开发方式概述](./overview.md#支持范围)中的产品支持情况。

> [!NOTE]说明
> 单卡环境仅支持编译验证，实际多rank通信运行至少需要2张NPU。

## 总体流程

该方式的开发流程与[《Ascend C算子开发（计算类）》](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/index.md)中自定义算子的开发流程相同，区别集中在算子原型、Tiling和Kernel三个环节。

1. 算子分析：明确算子的数学表达式、输入输出、通信域属性和核函数名称。
2. 数据流分析：确定通信与计算的数据切分策略和流水编排方式。
3. 创建算子工程：按自定义算子工程的组织方式搭建目录和构建脚本。
4. 算子原型定义：通过`MC2().HcclGroup`接口声明为通算融合算子，并指定通信域名称属性。
5. Tiling实现：完成通信切分策略、Matmul切分策略以及通信Tiling配置。
6. 核函数实现：初始化通信客户端对象，提交通信任务，按数据依赖编排计算与通信。
7. 编译和运行：编译部署自定义算子包，通过单算子API调用。

## 算子分析

算子分析是指明确算子的数学表达式、输入、输出和核函数名称等信息。

1. 明确算子的数学表达式及通信计算逻辑。

    AllGatherMatmul算子实现了[AllGather](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/AllGather.md)通信和[Matmul](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/cube_compute/Matmul_Kernel/Matmul_Kernel.md)矩阵乘法的融合。算子逻辑为：对输入的通信矩阵a做AllGather通信得到Matmul计算的左矩阵，即通信结果gather_out，再将gather_out和右矩阵b做Matmul运算得到输出c。对应的数学表达式为：

    ```text
    gather_out = AllGather(a)
    c = gather_out * b
    ```

2. 明确输入、输出和属性。
    - a、b为源操作数。a为通信的输入矩阵，形状为[M, K]；b为Matmul的右矩阵，形状为[K, N]。示例中M、K、N分别固定为512、5120、640。
    - gather_out为目的操作数，存放AllGather通信结果，形状为[M * rankDim, K]，其中rankDim为通信域内的卡数，示例中固定为8。
    - c为目的操作数，存放Matmul运算结果，形状为[M * rankDim, N]。
    - 算子输入输出的数据类型为float16，format为ND，相关概念参见[数据排布](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/technical_appendix/concepts_and_terms/neural_networks_and_operators/data_layout.md)。
    - group为算子属性，表示通信域名称，明确算子运行时所在的通信域。

3. 确定核函数名称和参数。
    - 示例中核函数命名为`all_gather_matmul_custom`。
    - 根据对算子输入输出的分析，确定核函数的参数为`aGM`、`bGM`、`cGM`、`gatherOutGM`、`workspaceGM`和`tilingGM`。其中`aGM`、`bGM`为输入在Global Memory上的内存地址，`cGM`、`gatherOutGM`为输出在Global Memory上的内存地址，`workspaceGM`和`tilingGM`分别为workspace空间和Tiling数据在Global Memory上的地址。
    - 核函数参数是输入输出在Global Memory上的内存地址，而单算子API调用时输入输出的类型是aclTensor，两者在命名和类型上并不完全一致。

4. 确定算子实现所需接口。算子的输入、输出、属性和核函数名称汇总如[表1](#tab-agm-spec)所示。
    - 算子涉及AllGather通信，使用通信高阶API实现。
    - 算子涉及Matmul左右矩阵在外部存储和内部存储间的数据搬运，使用[DataCopy](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/basic_api/data_move_guide/overview/data_move_concept.md)实现。
    - 计算过程涉及矩阵计算操作，使用[Matmul高阶API](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/cube_compute/Matmul_Kernel/Matmul_Kernel.md)实现。

**表1** AllGatherMatmulCustom算子规格<a id="tab-agm-spec"></a>

| 项目 | 内容 |
| --- | --- |
| 算子类型（OpType） | AllGatherMatmulCustom |
| 输入a | 形状[512, 5120]，数据类型float16，format为ND |
| 输入b | 形状[5120, 640]，数据类型float16，format为ND |
| 输出c | 形状[4096, 640]，数据类型float16，format为ND |
| 输出gather_out | 形状[4096, 5120]，数据类型float16，format为ND |
| 算子属性 | group（char*），Host侧标识通信域的字符串，表示通信域名称 |
| 核函数名称 | all_gather_matmul_custom |

## 数据流分析

AllGatherMatmul算子的数据在卡间进行AllGather通信，在卡内进行Matmul计算，通信和计算按照数据切分后的主块、尾块分多次进行，流水互相掩盖。分析过程中，假定通信矩阵按M轴切分，切分后主块数（tileCnt）为2、尾块数（tailCnt）为1，该取值仅用于说明通信计算之间的掩盖关系，可得到通信计算掩盖示意图，如[图1](#fig-agm-overlap)所示。

**图1** AllGatherMatmul通信计算掩盖示意图<a id="fig-agm-overlap"></a>

![AllGatherMatmul通信计算掩盖示意图](./figures/agm_overlap.png "AllGatherMatmul通信计算掩盖示意图")

AllGather的功能为将通信域内所有卡的输入按照卡id重新排序，然后拼接起来，再将结果发送到所有卡。因此，AllGather的结果中包含本卡数据，即本卡输入的通信矩阵a。算子无需等待这部分数据的通信完成，也无需对数据进行切分，可以直接基于完整的通信矩阵a进行Matmul计算。AllGatherMatmul算子首先做本卡数据的Matmul计算，这样做的好处在于主块1的通信能与Matmul计算互相掩盖；同时，主块1、主块2、尾块1的计算无需再包括对本卡数据的Matmul计算，可以减少后续主尾块的计算量，增加通信计算的掩盖率，从而提高性能。

不是所有的通算融合算子都适合首先进行本卡数据的Matmul计算。AllGatherMatmul算子的通信在计算之前，因此先进行本卡数据的Matmul计算，可以实现本卡数据计算和第一次通信之间的互相掩盖。如果是计算在通信前的算子，如MatmulAllReduce，建议将本卡数据的计算放在最后，与最后一次通信互相掩盖，如[图2](#fig-mm-allreduce)所示。

**图2** MatmulAllReduce通信计算掩盖示意图<a id="fig-mm-allreduce"></a>

![MatmulAllReduce通信计算掩盖示意图](./figures/mm_allreduce.png "MatmulAllReduce通信计算掩盖示意图")

AllGatherMatmul算子的逻辑分析如下，通算融合算子的整体通信流程如[图3](#fig-comm-fusion-flow)所示。

1. AI Core将要执行的通信信息写入Global Memory中的消息区，实现任务下发。消息区是特定地址的Global Memory，AI Core和AI CPU通过向其写入和轮询读取来实现消息在两个执行实体间的传递，这些操作统一封装于通信高阶API中。

    **图3** 通算融合算子通信流程示意图<a id="fig-comm-fusion-flow"></a>

    ![通算融合算子通信流程示意图](./figures/comm_fusion_flow.png "通算融合算子通信流程示意图")

2. AI CPU从消息区读取到所有通信任务信息，开始基于HCCS（华为缓存一致性系统，用于CPU和NPU之间的高速互联）或RoCE（承载在融合以太网上的RDMA技术，即跨越以太网的RDMA通信方式）等链路执行第一轮AllGather集合通信任务。与此同时，AI Core开始对本卡数据进行Matmul计算。

    如[图4](#fig-agm-round1)所示，通信卡数为4时，第一轮通信与本卡计算的示意图。tile 1表示图示为第一轮通信和与其相互掩盖的矩阵乘计算的处理流程。图中切分后的小矩阵中形如X-Y的数字表示它所在的数据块对应于第X张卡第Y块数据。

    **图4** AllGatherMatmul第一轮通信与rank0上的本卡数据矩阵乘示意图<a id="fig-agm-round1"></a>

    ![AllGatherMatmul第一轮通信与rank0上的本卡数据矩阵乘示意图](./figures/agm_round1.png "AllGatherMatmul第一轮通信与rank0上的本卡数据矩阵乘示意图")

3. AI CPU完成第一轮通信任务后，向消息区写入第一轮通信任务已完成的消息，并开始执行第二轮通信任务。同时，AI Core在完成本卡数据的Matmul计算后，通过轮询消息区等到第一轮通信任务已完成的消息，开始进行第一轮通信结果即主块1的Matmul计算。

    如[图5](#fig-agm-round2)所示，通信卡数为4时，第二轮通信与rank0计算的示意图。tile 2表示图示为第二轮通信和与其相互掩盖的矩阵乘计算的处理流程。

    **图5** AllGatherMatmul第二轮通信与rank0上主块1的矩阵乘示意图<a id="fig-agm-round2"></a>

    <img src="./figures/agm_round2.png" alt="AllGatherMatmul第二轮通信与rank0上主块1的矩阵乘示意图" width="920px" height="427px">

4. 类似步骤3，逐步完成剩余所有数据块的通信和计算。

## 创建算子工程

创建通算融合算子的工程目录和CMakeLists.txt与一般算子相同，可按[创建算子工程](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/programming_guide/advanced_programming/aclnn_operator_development/aclnn_quick_start.md#create-project)逐步编写。将示例中的AddCustom原型和核函数替换为本章的AllGatherMatmulCustom实现，并在`npu_op_kernel_sources`中设置对应的`OP_TYPE`和实际核函数文件名。

算子的输入、输出和属性直接通过[算子原型定义](#算子原型定义)声明：输入为`a`、`b`，输出为`c`、`gather_out`，必选字符串属性`group`表示通信域名称。Host原型中的`AddConfig`与CMake中的构建目标均应配置为本样例支持的`soc_series`。通算融合所需的其他编译配置和依赖，可参考[AllGatherMatmulV2样例](https://gitcode.com/cann/ops-transformer/tree/master/mc2/all_gather_matmul_v2)。

## 算子原型定义

相比于一般算子，通算融合算子在实现[算子原型定义](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/programming_guide/advanced_programming/aclnn_operator_development/design_and_implementation/operator_prototype_definition.md)时，有如下约束：

- 必须定义一个表示算子通信域名称的属性。通信域是集合通信执行的上下文，管理对应的通信实体（例如一个NPU就是一个通信实体）和通信所需的资源。
- 必须通过算子原型的`MC2().HcclGroup`接口注册该算子为通算融合算子，并配置该算子的通信域名称。

AllGatherMatmul算子使用`group`属性表示该算子的通信域名称，其在算子原型中定义如下：

```cpp
// "group"为通算融合算子的属性，表示通信域名称，原型定义中的String类型对应单算子API中的char*类型。
this->Attr("group").AttrType(REQUIRED).String();
...
// 将"group"属性配置为该算子的通信域名称。
this->MC2().HcclGroup("group");
```

AllGatherMatmul算子的完整原型定义如下：

```cpp
namespace ops {
class AllGatherMatmulCustom : public OpDef {
public:
    explicit AllGatherMatmulCustom(const char *name) : OpDef(name)
    {
        this->Input("a")
            .ParamType(REQUIRED)
            .DataType({ge::DT_FLOAT16})
            .Format({ge::FORMAT_ND})
            .UnknownShapeFormat({ge::FORMAT_ND});
        this->Input("b")
            .ParamType(REQUIRED)
            .DataType({ge::DT_FLOAT16})
            .Format({ge::FORMAT_ND})
            .UnknownShapeFormat({ge::FORMAT_ND})
            .IgnoreContiguous();
        this->Output("c")
            .ParamType(REQUIRED)
            .DataType({ge::DT_FLOAT16})
            .Format({ge::FORMAT_ND})
            .UnknownShapeFormat({ge::FORMAT_ND});
        this->Output("gather_out")
            .ParamType(REQUIRED)
            .DataType({ge::DT_FLOAT16})
            .Format({ge::FORMAT_ND})
            .UnknownShapeFormat({ge::FORMAT_ND});

        // 通信域名称属性，必选。
        this->Attr("group").AttrType(REQUIRED).String();

        // 注册AllGatherMatmulCustomTilingFunc为Tiling入口函数。
        this->AICore().SetTiling(AllGatherMatmulCustomTilingFunc);
        // ascendxxx请修改为对应的AI处理器型号。
        this->AICore().AddConfig("ascendxxx");
        // 注册为通算融合算子，并指定通信域名称属性。
        this->MC2().HcclGroup("group");
    }
};
OP_ADD(AllGatherMatmulCustom);
}
```

## Tiling实现

通算融合算子的Tiling策略主要包括通信切分策略、Matmul多核切分和核内切分策略。

- 通信切分策略：每轮通信数据块的大小，对通算融合算子的性能有较大影响。示例中按照主块M轴长度448对通信矩阵a的M轴进行切分。具体场景中如何确定切分策略，请参考[MC²算子性能调优案例](../../reference/mc_operator_tuning.md)。
- Matmul多核切分和核内切分：
    - 多核切分：根据当前核数，对输入shape的M、K、N进行多核切分，得到单核内shape大小singleCoreM、singleCoreK、singleCoreN。
    - 核内切分：根据Local Memory的大小约束，对单核内的shape进一步切分，得到A、B、C矩阵参与一次矩阵乘指令的shape大小baseM、baseN、baseK。

通信矩阵被切分为主块和尾块，主块、尾块的通信结果以及本卡数据需要分别进行Matmul计算。如[图6](#fig-agm-matmul)所示，主块、尾块和本卡数据在M轴的长度分别为tileM、tailM和rankM，即Matmul计算时的左矩阵存在三种不同的形状，因此需要分别以通信矩阵主块、尾块和本卡数据块的大小为矩阵乘的输入形状，调用Matmul高阶API提供的Tiling接口，得到对应这三种形状的多核切分和核内切分策略。singleCoreM、baseM等概念和相关原理的介绍请参考[基础知识](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/operator_practice/simd_operator_impl/matrix_advanced_api/basics.md)。

**图6** AllGatherMatmul算子在rank0的矩阵乘示意图<a id="fig-agm-matmul"></a>

![AllGatherMatmul算子在rank0的矩阵乘示意图](./figures/agm_matmul.png "AllGatherMatmul算子在rank0的矩阵乘示意图")

Tiling实现的关键步骤如下。

1. 定义AllGatherMatmul算子的Tiling结构体。

    通算融合算子的Tiling结构体一般包括以下三部分：

    - [通信高阶API的Tiling结构体](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/TilingData_struct.md)。定义`Mc2InitTiling`和`Mc2CcTiling`参数。`Mc2InitTiling`用于初始化通信任务配置，必须定义为算子Tiling结构体的第一个参数；`Mc2CcTiling`为每个通信任务的参数配置，AllGatherMatmul算子中只有AllGather一个通信任务，因此仅需定义一个`Mc2CcTiling`参数。
    - [Matmul高阶API的Tiling结构体TCubeTiling](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/cube_compute/Matmul_Tiling/TCubeTiling_struct.md)。主块、尾块和本卡数据的shape不同，而TCubeTiling只能存储对一个输入形状进行Tiling计算得到的结果，因此需要分别定义主块、尾块和本卡数据块的Tiling结构体。
    - AllGatherMatmul算子额外需要的自定义结构体`AllGatherMatmulTiling`。

    AllGatherMatmul算子的完整Tiling结构体定义如下：

    ```cpp
    // 算子额外需要的自定义Tiling结构体。
    struct AllGatherMatmulTiling {
        uint32_t rankM;   // a矩阵M轴的长度
        uint32_t rankN;   // b矩阵N轴的长度
        uint32_t rankK;   // a、b矩阵K轴的长度
        uint32_t tileNum; // 主块个数
        uint32_t tailM;   // 尾块的M轴长度
        uint32_t tailNum; // 尾块个数（0或1）
    };

    class AllGatherMatmulCustomTilingData {
    public:
        Mc2InitTiling mc2InitTiling; // 通信任务初始化配置，必须是第一个参数
        Mc2CcTiling mc2CcTiling;     // AllGather通信任务配置
        TCubeTiling localTiling;     // 本卡数据的Matmul切分策略
        TCubeTiling tileTiling;      // 主块的Matmul切分策略
        TCubeTiling tailTiling;      // 尾块的Matmul切分策略
        AllGatherMatmulTiling cfg;   // 算子自定义参数
    };
    ```

2. 获取AllGatherMatmul算子的Tiling结构体对象指针。

    ```cpp
    AllGatherMatmulCustomTilingData *tiling = context->GetTilingData<AllGatherMatmulCustomTilingData>();
    ```

    context为TilingContext的对象指针，由框架自动从注册的Tiling入口函数`AllGatherMatmulCustomTilingFunc`传入。Tiling实现通过context获取计算Tiling所需的输入输出shape、属性等参数，然后将Tiling结果（例如TilingKey、TilingData）保存至context中，供算子执行时使用。

3. 设置算子自定义的Tiling结构体参数。

    ```cpp
    // TILE_M在示例中为常量448，表示通信数据块切分后的主块在M轴的长度。
    tiling->cfg.tileNum = rankM / TILE_M;
    tiling->cfg.tailM = rankM % TILE_M;
    tiling->cfg.tailNum = (rankM % TILE_M == 0) ? 0 : 1;
    tiling->cfg.rankM = rankM;
    tiling->cfg.rankN = rankN;
    tiling->cfg.rankK = rankK;
    ```

4. 设置Matmul高阶API Tiling结构体。

    通过`matmul_tiling::MultiCoreMatmulTiling`获取TCubeTiling结构体：先创建多核Tiling对象`mmTiling`，再设置A、B、C的参数类型信息以及M、N、K形状信息，最后调用[GetTiling](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/cube_compute/Matmul_Tiling/GetTiling.md)接口获取Tiling信息，具体方法详见[Matmul Tiling类](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/cube_compute/Matmul_Tiling/Matmul_Tiling.md)。AllGatherMatmul算子将上述逻辑封装为`matmulTilingFunc`函数，再分别根据主块、尾块和本卡数据的形状大小调用该函数，得到对应的TCubeTiling参数。

    ```cpp
    // 封装TCubeTiling结构体的设置逻辑。
    auto matmulTilingFunc = [&](int64_t m, int64_t n, int64_t k, TCubeTiling &cubeTiling) -> bool {
        matmul_tiling::MultiCoreMatmulTiling mmTiling;
        mmTiling.SetAType(matmul_tiling::TPosition::GM, matmul_tiling::CubeFormat::ND, matmul_tiling::DataType::DT_FLOAT16);
        mmTiling.SetBType(matmul_tiling::TPosition::GM, matmul_tiling::CubeFormat::ND, matmul_tiling::DataType::DT_FLOAT16);
        mmTiling.SetCType(matmul_tiling::TPosition::GM, matmul_tiling::CubeFormat::ND, matmul_tiling::DataType::DT_FLOAT16);
        mmTiling.SetBias(false);
        mmTiling.SetDim(aicCoreNum);
        mmTiling.SetShape(m, n, k);
        mmTiling.SetOrgShape(m, n, k);
        mmTiling.SetBufferSpace(L1_BUFFER_SIZE);
        if (mmTiling.GetTiling(cubeTiling) != 0) {
            return false;
        }
        return true;
    };

    // 设置本卡数据的Matmul TCubeTiling结构体。
    if (!matmulTilingFunc(rankM, rankN, rankK, tiling->localTiling)) {
        ERROR_LOG("Get local matmul tiling failed");
        return ge::GRAPH_FAILED;
    }
    // 设置主块的Matmul TCubeTiling结构体。
    if (!matmulTilingFunc(TILE_M, rankN, rankK, tiling->tileTiling)) {
        ERROR_LOG("Get tile matmul tiling failed");
        return ge::GRAPH_FAILED;
    }
    // 设置尾块的Matmul TCubeTiling结构体。
    if (!matmulTilingFunc(rankM % TILE_M, rankN, rankK, tiling->tailTiling)) {
        ERROR_LOG("Get tail matmul tiling failed");
        return ge::GRAPH_FAILED;
    }
    ```

5. 设置通信高阶API的Tiling结构体。

    根据通信任务类型和算法配置创建`Mc2CcTilingConfig`类对象，通过[GetTiling](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/GetTiling.md)方法传入算子Tiling结构体中`mc2InitTiling`和`mc2CcTiling`成员的引用，完成需要传递到Kernel侧的`Mc2InitTiling`和`Mc2CcTiling`参数获取。具体使用方法详见[通信Tiling使用说明](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/HCCL_Tiling_usage.md)。

    ```cpp
    uint32_t opType = HCCL_CMD_ALLGATHER;                  // 设置通信任务类型
    std::string algConfig = "AllGather=level0:doublering"; // 设置通信算法，Atlas A2系列产品下为预留字段
    // 设置Reduce操作类型，仅对有归约操作的通信任务有效，AllGather可配置默认值HCCL_REDUCE_SUM。
    uint32_t reduceType = HCCL_REDUCE_SUM;
    AscendC::Mc2CcTilingConfig mc2CcTilingConfig(group, opType, algConfig, reduceType);
    mc2CcTilingConfig.GetTiling(tiling->mc2InitTiling);
    // 输出gather_out需带有本卡的a矩阵，因此设置为0。
    mc2CcTilingConfig.SetSkipLocalRankCopy(0);
    mc2CcTilingConfig.GetTiling(tiling->mc2CcTiling);
    ```

> [!NOTE]说明
> 各产品上算法配置（`algConfig`或[SetAlgConfig](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetAlgConfig.md)）的生效情况如下：
>
> <!-- npu="960" id7 -->
> - Ascend 960DT系列产品：`algConfig`为生效字段，取值与通信服务端类型、组网拓扑相关；若需要使用CCU服务端，通过[SetCommEngine](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetCommEngine.md)设置通信引擎为CCU调度模式，并配置CCU服务端支持的算法。
> <!-- end id7 -->
> <!-- npu="950" id1 -->
> - Ascend 950PR&950DT系列产品：`algConfig`为生效字段，取值与通信服务端类型、组网拓扑相关；若需要使用CCU服务端，通过[SetCommEngine](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetCommEngine.md)设置通信引擎为CCU调度模式，并配置CCU服务端支持的算法。
> <!-- end id1 -->
> <!-- npu="A3" id16 -->
> - Atlas A3系列产品：`algConfig`取值形如`AllGather=level0:doublering`。
> <!-- end id16 -->
> <!-- npu="910b" id17 -->
> - Atlas A2系列产品：`algConfig`为预留字段，配置后不生效，默认使用FullMesh算法。
> <!-- end id17 -->

## 核函数实现

AllGatherMatmul算子的核函数需要对本卡数据、通信主块、通信尾块共三种形状的左矩阵进行Matmul运算。为避免重复代码，抽象出一个适用于不同输入形状的通用Matmul计算函数。设计该函数前，需要考虑Matmul计算需要的基本信息：

- 输入A、B矩阵和输出C矩阵的地址。
- TCubeTiling结构体：包含矩阵A、B、C的形状、数据类型等信息，以及A、B矩阵进行Matmul运算时在核间和核内的切分策略。

为了快速实现Matmul矩阵乘法，使用Matmul高阶API中的Matmul对象执行计算。如果Matmul对象在Matmul计算函数中定义，每次调用该函数时都会实例化Matmul对象并释放资源，产生较大的运行时开销。因此，将该对象也作为Matmul计算函数的参数，实现对象复用。

通用的Matmul计算函数如下。其中函数名定义为`MatmulKernel`，入参`aGM`、`bGM`、`cGM`表示参与运算的原始输入输出矩阵地址，入参`tiling`表示TCubeTiling结构体，入参`mm`对应Matmul高阶API的实现类。`MATMUL_TYPE`是特化了MatmulType模板的类型别名。

```cpp
using MATMUL_TYPE = MatmulType<AscendC::TPosition::GM, CubeFormat::ND, half>;

__aicore__ inline void MatmulKernel(__gm__ uint8_t* aGM, __gm__ uint8_t* bGM, __gm__ uint8_t* cGM, TCubeTiling &tiling,
                                    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> &mm)
```

Matmul计算函数的实现步骤如下。

1. TCubeTiling结构体存储了Matmul计算所需的核数，无需计算的核直接返回。

    ```cpp
    if (GetBlockIdx() >= tiling.usedCoreNum) {
        return;
    }
    ```

2. Matmul高阶API要求使用GlobalTensor作为输入输出矩阵，因此根据A、B、C矩阵在Global Memory的地址分别定义`aGlobal`、`bGlobal`、`cGlobal`三个GlobalTensor。

    ```cpp
    GlobalTensor<half> aGlobal, bGlobal, cGlobal;
    aGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(aGM), tiling.M * tiling.Ka);
    bGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(bGM), tiling.Ka * tiling.N);
    cGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(cGM), tiling.M * tiling.N);
    ```

3. 为实现多核并行，将矩阵数据切分并分配到不同的核上处理。这里采用不切分K轴、仅切分M、N轴的切分策略，如[图7](#fig-mm-split)所示。每个核需要计算待处理矩阵数据相对于原始矩阵的偏移量，并将偏移后的矩阵作为A、B、C矩阵的入参；同时，为支持分核后的尾块数据处理，每个核需要计算实际处理的singleCoreM、singleCoreN大小，在下一步中通过Matmul高阶API设置。

    **图7** Matmul计算分核示意图<a id="fig-mm-split"></a>

    ![Matmul计算分核示意图](./figures/mm_split.png "Matmul计算分核示意图")

    ```cpp
    int mSingleBlocks = (tiling.M + tiling.singleCoreM - 1) / tiling.singleCoreM;
    int mCoreIndex = GetBlockIdx() % mSingleBlocks;
    int nCoreIndex = GetBlockIdx() / mSingleBlocks;
    // 计算当前核需要处理的矩阵数据相对于原始矩阵的偏移。
    int offsetA = mCoreIndex * tiling.Ka * tiling.singleCoreM;
    int offsetB = nCoreIndex * tiling.singleCoreN;
    int offsetC = mCoreIndex * tiling.N * tiling.singleCoreM + nCoreIndex * tiling.singleCoreN;
    // 计算当前核的singleCoreM、singleCoreN，作为后续SetTail接口的入参。
    int tailM = Std::min(tiling.M - mCoreIndex * tiling.singleCoreM, tiling.singleCoreM);
    int tailN = Std::min(tiling.N - nCoreIndex * tiling.singleCoreN, tiling.singleCoreN);
    ```

4. 调用Matmul高阶API设置原始完整形状、当前核处理的输入输出矩阵地址和实际singleCoreM、singleCoreN大小，完成矩阵乘运算。

    ```cpp
    mm.SetOrgShape(tiling.M, tiling.N, tiling.Ka, tiling.Kb);
    mm.SetTensorA(aGlobal[offsetA]);
    mm.SetTensorB(bGlobal[offsetB]);
    mm.SetTail(tailM, tailN);
    mm.IterateAll(cGlobal[offsetC]);
    ```

AllGatherMatmul算子的核函数定义如下，`aGM`、`bGM`、`cGM`、`gatherOutGM`参数含义如[算子分析](#算子分析)中所述。

```cpp
extern "C" __global__ __aicore__ void all_gather_matmul_custom(__gm__ uint8_t* aGM, __gm__ uint8_t* bGM, __gm__ uint8_t* cGM,
                                                               __gm__ uint8_t* gatherOutGM, __gm__ uint8_t* workspaceGM,
                                                               __gm__ uint8_t* tilingGM)
```

主流程的实现步骤如下。

1. Matmul计算依赖AIC核，因此算子逻辑仅运行于AIC中。通过`ASCEND_IS_AIV`宏判断当前核是否为AIV核，若是则直接返回。

    ```cpp
    if ASCEND_IS_AIV {
        return;
    }
    ```

2. 注册算子Tiling结构体、获取Tiling，并初始化TPipe。

    ```cpp
    REGISTER_TILING_DEFAULT(AllGatherMatmulCustomTilingData);
    GET_TILING_DATA(tilingData, tilingGM);
    TPipe pipe;
    ```

3. 定义并赋值后续计算所需的变量。

    ```cpp
    auto &&localTiling = tilingData.localTiling;
    auto &&tileTiling = tilingData.tileTiling;
    auto &&tailTiling = tilingData.tailTiling;
    const auto tileNum = tilingData.cfg.tileNum;                          // 主块数量
    const auto tailNum = tilingData.cfg.tailNum;                          // 尾块数量
    const auto aTileEleCnt = tileTiling.M * tileTiling.Ka;                // 通信矩阵主块元素数
    const auto aTileSize = tileTiling.M * tileTiling.Ka * sizeof(half);   // 通信矩阵主块字节数
    const auto cTileSize = tileTiling.M * tileTiling.N * sizeof(half);    // 通信矩阵主块对应在输出矩阵的字节数
    const auto aTailEleCnt = tailTiling.M * tailTiling.Ka;                // 通信矩阵尾块元素数
    const auto aRankEleCnt = localTiling.M * localTiling.Ka;              // 通信矩阵元素数
    const auto aRankSize = localTiling.M * localTiling.Ka * sizeof(half); // 通信矩阵字节数
    const auto cRankSize = localTiling.M * localTiling.N * sizeof(half);  // 通信矩阵对应在输出矩阵的字节数
    ```

4. 初始化通信客户端对象并下发AllGather通信任务。

    通过`GetHcclContext<0>()`获取框架传入的通信上下文地址，通过`InitV2`完成初始化；`SetCcTilingV2`传入`Mc2CcTiling`在Tiling结构体中的偏移，使通信算法配置随通信任务发送到服务端。`AllGather<true>`表示Prepare后立即Commit。其中，`AllGather`的`repeat`参数表示一次下发的通信任务个数，当`repeat`大于1时，后续需要调用`Wait`的次数等于`repeat`的值。

    ```cpp
    Hccl hccl;
    __gm__ uint8_t* contextGM = GetHcclContext<0>();
    hccl.InitV2(contextGM, &tilingData);
    hccl.SetCcTilingV2(offsetof(AllGatherMatmulCustomTilingData, mc2CcTiling));
    // 主块通信任务。
    auto handleId = hccl.AllGather<true>(aGM, gatherOutGM, aTileEleCnt, HcclDataType::HCCL_DATA_TYPE_FP16, aRankEleCnt, tileNum);
    // 尾块通信任务。
    HcclHandle tailHandleId = -1;
    if (tailNum > 0) {
        tailHandleId = hccl.AllGather<true>(aGM + tileNum * aTileSize, gatherOutGM + tileNum * aTileSize, aTailEleCnt,
                                           HcclDataType::HCCL_DATA_TYPE_FP16, aRankEleCnt, tailNum);
    }
    ```

5. 初始化Matmul对象，对本卡数据进行Matmul计算。该计算与第一轮通信并行执行。

    ```cpp
    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> mm;
    REGIST_MATMUL_OBJ(GetTPipePtr(), GetSysWorkSpacePtr(), mm);
    mm.Init(&localTiling);
    MatmulKernel(aGM, bGM, cGM + hccl.GetRankId() * cRankSize, localTiling, mm);
    ```

6. 逐轮等待主块的通信完成，并对其进行Matmul计算。

    ```cpp
    auto aAddr = gatherOutGM;
    auto cAddr = cGM;
    mm.Init(&tileTiling);
    for (uint32_t i = 0; i < tileNum; i++) {
        hccl.Wait(handleId);
        for (uint32_t rankId = 0; rankId < hccl.GetRankDim(); rankId++) {
            if (rankId == hccl.GetRankId()) {
                continue; // 本卡数据已在步骤5计算完成。
            }
            MatmulKernel(aAddr + rankId * aRankSize, bGM, cAddr + rankId * cRankSize, tileTiling, mm);
        }
        aAddr += aTileSize;
        cAddr += cTileSize;
    }
    ```

7. 等待尾块的通信完成，并对其进行Matmul计算。

    ```cpp
    aAddr = gatherOutGM + tileNum * aTileSize;
    cAddr = cGM + tileNum * cTileSize;
    if (tailNum > 0) {
        mm.Init(&tailTiling);
        hccl.Wait(tailHandleId);
        for (uint32_t rankId = 0; rankId < hccl.GetRankDim(); rankId++) {
            if (rankId == hccl.GetRankId()) {
                continue;
            }
            MatmulKernel(aAddr + rankId * aRankSize, bGM, cAddr + rankId * cRankSize, tailTiling, mm);
        }
    }
    ```

8. 释放资源。计算和通信结果消费完成后，调用`Finalize`结束与通信服务端的协作。

    ```cpp
    mm.End();
    hccl.Finalize();
    ```

整合前述代码，完整核函数如下。

```cpp
#define ASCENDC_CUBE_ONLY
#include "kernel_operator.h"
#include "lib/matmul_intf.h"
#include "all_gather_matmul_custom_tiling.h"
using namespace AscendC;
using MATMUL_TYPE = MatmulType<AscendC::TPosition::GM, CubeFormat::ND, half>;

// 适用于不同输入形状的通用Matmul计算函数。
__aicore__ inline void MatmulKernel(__gm__ uint8_t* aGM, __gm__ uint8_t* bGM, __gm__ uint8_t* cGM, TCubeTiling &tiling,
                                    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> &mm)
{
    if (GetBlockIdx() >= tiling.usedCoreNum) {
        return;
    }

    GlobalTensor<half> aGlobal, bGlobal, cGlobal;
    aGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(aGM), tiling.M * tiling.Ka);
    bGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(bGM), tiling.Ka * tiling.N);
    cGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(cGM), tiling.M * tiling.N);

    // 不切分K轴，仅切分M、N轴，计算当前核的偏移量和尾块大小。
    int mSingleBlocks = (tiling.M + tiling.singleCoreM - 1) / tiling.singleCoreM;
    int mCoreIndex = GetBlockIdx() % mSingleBlocks;
    int nCoreIndex = GetBlockIdx() / mSingleBlocks;
    int offsetA = mCoreIndex * tiling.Ka * tiling.singleCoreM;
    int offsetB = nCoreIndex * tiling.singleCoreN;
    int offsetC = mCoreIndex * tiling.N * tiling.singleCoreM + nCoreIndex * tiling.singleCoreN;
    int tailM = Std::min(tiling.M - mCoreIndex * tiling.singleCoreM, tiling.singleCoreM);
    int tailN = Std::min(tiling.N - nCoreIndex * tiling.singleCoreN, tiling.singleCoreN);

    mm.SetOrgShape(tiling.M, tiling.N, tiling.Ka, tiling.Kb);
    mm.SetTensorA(aGlobal[offsetA]);
    mm.SetTensorB(bGlobal[offsetB]);
    mm.SetTail(tailM, tailN);
    mm.IterateAll(cGlobal[offsetC]);
}

extern "C" __global__ __aicore__ void all_gather_matmul_custom(__gm__ uint8_t* aGM, __gm__ uint8_t* bGM, __gm__ uint8_t* cGM,
                                                               __gm__ uint8_t* gatherOutGM, __gm__ uint8_t* workspaceGM,
                                                               __gm__ uint8_t* tilingGM)
{
    // Matmul计算依赖AIC核，AIV核直接返回。
    if ASCEND_IS_AIV {
        return;
    }
    REGISTER_TILING_DEFAULT(AllGatherMatmulCustomTilingData);
    GET_TILING_DATA(tilingData, tilingGM);
    TPipe pipe;

    auto &&localTiling = tilingData.localTiling;
    auto &&tileTiling = tilingData.tileTiling;
    auto &&tailTiling = tilingData.tailTiling;
    const auto tileNum = tilingData.cfg.tileNum;                          // 主块数量
    const auto tailNum = tilingData.cfg.tailNum;                          // 尾块数量
    const auto aTileEleCnt = tileTiling.M * tileTiling.Ka;                // 通信矩阵主块元素数
    const auto aTileSize = tileTiling.M * tileTiling.Ka * sizeof(half);   // 通信矩阵主块字节数
    const auto cTileSize = tileTiling.M * tileTiling.N * sizeof(half);    // 输出矩阵主块字节数
    const auto aTailEleCnt = tailTiling.M * tailTiling.Ka;                // 通信矩阵尾块元素数
    const auto aRankEleCnt = localTiling.M * localTiling.Ka;              // 单卡通信矩阵元素数
    const auto aRankSize = localTiling.M * localTiling.Ka * sizeof(half); // 单卡通信矩阵字节数
    const auto cRankSize = localTiling.M * localTiling.N * sizeof(half);  // 单卡输出矩阵字节数

    // 初始化通信客户端对象，下发主块和尾块的AllGather通信任务。
    Hccl hccl;
    __gm__ uint8_t* contextGM = GetHcclContext<0>();
    hccl.InitV2(contextGM, &tilingData);
    hccl.SetCcTilingV2(offsetof(AllGatherMatmulCustomTilingData, mc2CcTiling));
    auto handleId = hccl.AllGather<true>(aGM, gatherOutGM, aTileEleCnt, HcclDataType::HCCL_DATA_TYPE_FP16, aRankEleCnt, tileNum);
    HcclHandle tailHandleId = -1;
    if (tailNum > 0) {
        tailHandleId = hccl.AllGather<true>(aGM + tileNum * aTileSize, gatherOutGM + tileNum * aTileSize, aTailEleCnt,
                                           HcclDataType::HCCL_DATA_TYPE_FP16, aRankEleCnt, tailNum);
    }

    // 本卡数据无需等待通信，直接进行Matmul计算，与第一轮通信并行。
    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> mm;
    REGIST_MATMUL_OBJ(GetTPipePtr(), GetSysWorkSpacePtr(), mm);
    mm.Init(&localTiling);
    MatmulKernel(aGM, bGM, cGM + hccl.GetRankId() * cRankSize, localTiling, mm);

    // 逐轮等待主块通信完成，并对其他卡的数据块进行Matmul计算。
    auto aAddr = gatherOutGM;
    auto cAddr = cGM;
    mm.Init(&tileTiling);
    for (uint32_t i = 0; i < tileNum; i++) {
        hccl.Wait(handleId);
        for (uint32_t rankId = 0; rankId < hccl.GetRankDim(); rankId++) {
            if (rankId == hccl.GetRankId()) {
                continue;
            }
            MatmulKernel(aAddr + rankId * aRankSize, bGM, cAddr + rankId * cRankSize, tileTiling, mm);
        }
        aAddr += aTileSize;
        cAddr += cTileSize;
    }

    // 等待尾块通信完成，并对尾块进行Matmul计算。
    aAddr = gatherOutGM + tileNum * aTileSize;
    cAddr = cGM + tileNum * cTileSize;
    if (tailNum > 0) {
        mm.Init(&tailTiling);
        hccl.Wait(tailHandleId);
        for (uint32_t rankId = 0; rankId < hccl.GetRankDim(); rankId++) {
            if (rankId == hccl.GetRankId()) {
                continue;
            }
            MatmulKernel(aAddr + rankId * aRankSize, bGM, cAddr + rankId * cRankSize, tailTiling, mm);
        }
    }

    mm.End();
    hccl.Finalize();
}
```

## 编译和运行

下面从编译、安装、运行三个步骤介绍AllGatherMatmulCustom示例。

1. **编译**

    对于按本章手写的工程，先将通信、Tiling和核函数相关源文件与依赖加入CMake配置，再按[编译与部署基本流程](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/programming_guide/advanced_programming/aclnn_operator_development/compilation_and_deployment/basic_process.md)编译生成算子安装包。

    若参考[AllGatherMatmulV2样例](https://gitcode.com/cann/ops-transformer/tree/master/mc2/all_gather_matmul_v2)，请按其README执行工程对应的构建命令，构建入口、依赖、目录组织及产物位置以其自身说明为准。

2. **安装**

    部署自定义算子包前，请确保环境中存在自定义算子包默认部署路径的环境变量`ASCEND_OPP_PATH`。

    ```bash
    # 查看环境变量输出
    echo $ASCEND_OPP_PATH

    # 若无输出，则需设置环境变量，ASCEND_INSTALL_PATH为CANN软件包安装路径
    source [ASCEND_INSTALL_PATH]/set_env.sh

    # 切换到编译出的自定义算子安装包所在目录，安装自定义算子包
    ./custom_opp_<target os>_<target architecture>.run
    ```

    命令执行成功后，自定义算子包中的相关文件将部署至`ASCEND_OPP_PATH`指向的vendors/customize目录中。

3. **运行**

    运行本章示例时，请在独立的样例工程中编写单算子API调用代码。完成前两个步骤的编译部署后，会自动生成单算子API，该API可以直接在样例工程中调用。算子API一般为“两段式接口”：

    ```cpp
    // 获取算子使用的workspace空间大小
    aclnnStatus aclnnAllGatherMatmulCustomGetWorkspaceSize(
        const aclTensor *a,
        const aclTensor *b,
        const char *group,
        aclTensor *cOut,
        aclTensor *gatherOutOut,
        uint64_t *workspaceSize,
        aclOpExecutor **executor);
    // 执行算子
    aclnnStatus aclnnAllGatherMatmulCustom(
        void *workspace,
        uint64_t workspaceSize,
        aclOpExecutor *executor,
        aclrtStream stream);
    ```

    其中`aclnnAllGatherMatmulCustomGetWorkspaceSize`为第一段接口，用于计算本次API调用需要的workspace内存大小；按该大小申请Device侧内存后，再调用第二段接口`aclnnAllGatherMatmulCustom`执行计算。详细内容请参考[单算子API调用](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/programming_guide/advanced_programming/aclnn_operator_development/invocation/single_operator_api_call.md)。

    通算融合场景下，单算子API调用代码需要调用[通信域创建与管理接口](https://gitcode.com/cann/hcomm/blob/master/docs/zh/api_ref/comm_mgr_c/README.md)创建通信域，并在多线程上执行AllGatherMatmul算子。以下给出main函数和线程调用函数的关键步骤。

    ```cpp
    int main(int argc, char **argv)
    {
        // 1. AscendCL初始化
        if (aclInit(NULL) != ACL_SUCCESS) {
            ERROR_LOG("aclInit failed");
            return FAILED;
        }
        // 2. 按卡号创建context、stream等运行时资源
        aclrtContext contexts[RANK_DIM];
        aclrtStream streams[RANK_DIM];
        for (uint32_t rankId = 0; rankId < RANK_DIM; rankId++) {
            (void)aclrtSetDevice(rankId);
            (void)aclrtCreateContext(&contexts[rankId], rankId);
            (void)aclrtCreateStream(&streams[rankId]);
        }
        // 3. 通信域创建，RANK_DIM为卡数，示例中为8
        HcclComm comms[RANK_DIM];
        int32_t devices[RANK_DIM];
        for (int32_t i = 0; i < RANK_DIM; i++) {
            devices[i] = i;
        }
        if (HcclCommInitAll(RANK_DIM, devices, comms) != HCCL_SUCCESS) {
            ERROR_LOG("Hccl comm init failed.");
            (void)aclFinalize();
            return FAILED;
        }
        // 4. 创建多线程，在通信域的所有卡上调用AllGatherMatmul算子
        std::vector<std::unique_ptr<std::thread>> threads(RANK_DIM);
        for (uint32_t rankId = 0; rankId < RANK_DIM; rankId++) {
            threads[rankId].reset(new(std::nothrow) std::thread(&RunOp, rankId,
                std::ref(comms[rankId]), contexts[rankId], streams[rankId]));
        }
        for (uint32_t rankId = 0; rankId < RANK_DIM; rankId++) {
            threads[rankId]->join();
        }
        // 5. AscendCL去初始化
        (void)aclFinalize();
        return SUCCESS;
    }
    ```

    main函数先按卡号创建context、stream等运行时资源，再通过`HcclCommInitAll`在当前进程统一创建RANK_DIM张卡的通信域，一张卡对应一个线程。每个线程调用`RunOp`函数，由该函数将当前线程绑定到对应卡的context上，并负责单算子API二阶段接口调用。

    ```cpp
    bool RunOp(uint32_t rankId, HcclComm &comm, aclrtContext context, aclrtStream stream)
    {
        // 1. 将当前线程绑定到对应卡的context
        aclrtSetCurrentContext(context);

        // 2. 获取当前线程对应卡的通信域名称
        char group[128] = {0};
        HcclGetCommName(comm, group);

        // 3. 申请Device侧内存存放算子的输入输出
        // ......

        // 4. 计算workspace大小并申请内存
        size_t workspaceSize = 0;
        aclOpExecutor *handle = nullptr;
        auto ret = aclnnAllGatherMatmulCustomGetWorkspaceSize(a, b, group, c, gatherOut, &workspaceSize, &handle);
        void *workspace = nullptr;
        if (workspaceSize != 0) {
            aclrtMalloc(&workspace, workspaceSize, ACL_MEM_MALLOC_HUGE_FIRST);
        }

        // 5. 执行算子
        ret = aclnnAllGatherMatmulCustom(workspace, workspaceSize, handle, stream);

        // 6. 同步等待，10000ms为流同步超时时间
        ret = aclrtSynchronizeStreamWithTimeout(stream, 10000);

        // 7. 释放算子输入、输出和workspace等Device侧内存
        // ......

        // 8. 释放通信域、stream、context等资源
        (void)HcclCommDestroy(comm);
        (void)aclrtDestroyStream(stream);
        (void)aclrtResetDevice(rankId);
        (void)aclrtDestroyContext(context);
        return true;
    }
    ```

## 注意事项

- 该开发方式不支持`<<<>>>`核函数直调，需通过单算子API调用。
- 算子原型必须通过`this->MC2().HcclGroup("group")`注册为通算融合算子，并保证属性中定义的通信域名称与实际通信域一致。
- `Mc2InitTiling`必须是算子Tiling结构体的第一个参数；每个通信任务对应一个`Mc2CcTiling`参数，Kernel侧通过`SetCcTilingV2`传入其偏移。
- `SetSkipLocalRankCopy`决定通信结果是否包含本卡数据。本样例后续对本卡数据单独计算，因此设置为0使gather_out包含本卡a矩阵；若设置为1跳过本卡数据拷贝，需同步调整Kernel侧的消费逻辑，避免读取到未写入的数据块。
- `HcclHandle`有效只代表通信请求已被接受，通信结果必须经过对应`Wait`确认后才能读取。
- 通信切分策略直接影响性能收益。主块大小需要结合通信数据量和Matmul计算量确定，具体方法参见[MC²算子性能调优案例](../../reference/mc_operator_tuning.md)。
- 通信完成后应调用`Finalize`结束与通信服务端的协作，过早调用会导致后续访问通信上下文的操作无法完成。
