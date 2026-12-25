# Development Mode of Sharing a Single Kernel Launch for Computation and Communication

<!-- md-trans-meta sourceCommit=2b91cda73cb3a8737cf60aa8727f573d622e0bf9 translatedAt=2026-12-23T02:17:44.438Z pushedAt=2026-12-23T09:31:36.845Z nl=2 -->

## Overview

Sharing a single Kernel Launch between computation and communication is the classic development mode for MC² operators. The user organizes the operator according to the custom operator project, calls the operator once on the host side through the single-operator API (aclnn), and completes computation and communication in the same operator dispatch: inside the operator kernel, the [communication high-level API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/HCCL_usage.md) is used to submit communication tasks, and the communication resource application and communication server expansion are completed uniformly by the framework based on the operator tiling information.

The communication server of this method is AICPU_TS (AI CPU+TS, where the AI CPU and the task scheduler jointly execute communication tasks); the Ascend 950PR&950DT products can also select CCU (Collective Communication Unit) as the communication server.

Compared with the [development mode that dispatches separate Kernel Launches for computation and communication](./separate_kernel_launch.md), the main differences of this method are as follows:

- Direct kernel function call through `<<<>>>` is not supported. The operator must be called through the single-operator API.
- Communication configuration is passed through operator Tiling, and there is no need to call the MC² builtin API on the host side.
- Atlas A2 products, Atlas A3 products, and Ascend 950PR&950DT products are supported.

The following uses the AllGatherMatmulCustom operator (referred to as AllGatherMatmul) as an example to introduce the development process of this method from the aspects of operator analysis, data stream analysis, creating the operator project, operator prototype definition, tiling implementation, kernel function implementation, and compile and run. The example uses the Atlas A2 products for illustration and supports only the float16 data type.

> [!NOTE] Note
> The [AllGatherMatmulV2 example](https://gitcode.com/cann/ops-transformer/tree/master/mc2/all_gather_matmul_v2) is another MC² operator with similar semantics, and is not the complete version of the example in this chapter. The two differ in the operator name, the input and output parameter naming (`a`/`b` correspond to `x1`/`x2`), the supported data types, and the product scope, and cannot be read directly in comparison. This example is delivered for production scenarios, additionally supports capabilities such as low-precision quantization data types, and relies on internal common libraries for its implementation. It can serve as a reference for production-grade MC² operators, and its specific usage is subject to its own README.

## Support Scope

| Item | Description |
| --- | --- |
| Communication client | AI Core |
| Communication server | AICPU_TS; Ascend 950PR&950DT products also support CCU |
| Operator Invocation Methods | Single-Operator API Call |

For the product models supported by this method, see the product support status in [MC² Operator Development Mode Overview](./overview.md#support-scope).

> [!NOTE] Note
> A single-device environment supports only compilation verification. Actual multi-rank communication running requires at least two NPUs.

## Overall Process

The development process of this method is the same as the development process of custom operators in [Ascend C Operator Development (Computation)](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/index.md), with the differences concentrated in the three stages of operator prototype, Tiling, and Kernel.

1. Operator analysis: specify the mathematical expression, input and output, communicator attribute, and kernel function name of the operator.
2. Data stream analysis: determine the data tiling strategy and pipeline orchestration of communication and computation.
3. Create the operator project: set up the directory and build scripts according to the organization of the custom operator project.
4. Operator prototype definition: declare the operator as a MC² operator through the `MC2().HcclGroup` API, and specify the communicator name attribute.
5. Tiling implementation: complete the communication tiling strategy, the Matmul tiling strategy, and the communication tiling configuration.
6. Kernel function implementation: initialize the communication client object, submit communication tasks, and orchestrate computation and communication according to data dependencies.
7. Compile and run: compile and deploy the custom operator package, and call it through the single-operator API.

## Operator Analysis

Operator analysis refers to specifying information such as the mathematical expression, input, output, and kernel function name of the operator.

1. Specify the mathematical expression and communication-computation logic of the operator.

    The AllGatherMatmul operator implements the fusion of [AllGather](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/AllGather.md) communication and [Matmul](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/cube_compute/Matmul_Kernel/Matmul_Kernel.md) matrix multiplication. The operator logic is as follows: AllGather communication is performed on the input communication cube a to obtain the left cube of the Matmul computation, that is, the communication result gather_out, and then Matmul operation is performed on gather_out and the right cube b to obtain the output c. The corresponding mathematical expression is:

    ```text
    gather_out = AllGather(a)
    c = gather_out * b
    ```

2. Specify the input, output, and attributes.
    - a and b are source operands. a is the input cube of communication, with the shape [M, K]; b is the right cube of Matmul, with the shape [K, N]. In the example, M, K, and N are fixed to 512, 5120, and 640, respectively.
    - gather_out is the destination operand, which stores the AllGather communication result, with the shape [M * rankDim, K], where rankDim is the number of devices in the communicator, fixed to 8 in the example.
    - c is the destination operand, which stores the Matmul operation result, with the shape [M * rankDim, N].
    - The data type of the operator input and output is float16, and the format is ND. For related concepts, see [Data Layout](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/technical_appendix/concepts_and_terms/neural_networks_and_operators/data_layout.md).
    - group is an operator attribute, which represents the communicator name and specifies the communicator in which the operator runs at runtime.

3. Determine the kernel function name and parameters.
    - In the example, the kernel function is named `all_gather_matmul_custom`.
    - Based on the analysis of the operator input and output, the parameters of the kernel function are determined as `aGM`, `bGM`, `cGM`, `gatherOutGM`, `workspaceGM`, and `tilingGM`. Among them, `aGM` and `bGM` are the memory addresses of the inputs in Global Memory, `cGM` and `gatherOutGM` are the memory addresses of the outputs in Global Memory, and `workspaceGM` and `tilingGM` are the addresses of the workspace and tiling data in Global Memory, respectively.
    - The kernel function parameters are the memory addresses of the inputs and outputs in Global Memory, while the types of the inputs and outputs when the single-operator API is called are aclTensor. The two are not completely consistent in naming and type.

4. Determine the APIs required for the operator implementation. The input, output, attributes, and kernel function name of the operator are summarized in [Table 1](#tab-agm-spec).
    - The operator involves AllGather communication, which is implemented using the communication high-level API.
    - The operator involves data movement of the Matmul left and right cubes between external storage and internal storage, which is implemented using [DataCopy](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/basic_api/data_move_guide/overview/data_move_concept.md).
    - The computation process involves cube computation operations, which are implemented using the [Matmul high-level API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/cube_compute/Matmul_Kernel/Matmul_Kernel.md).

**Table 1** AllGatherMatmulCustom operator specification<a id="tab-agm-spec"></a>

| Item | Content |
| --- | --- |
| Operator type (OpType) | AllGatherMatmulCustom |
| Input a | Shape [512, 5120], data type float16, format ND |
| Input b | Shape [5120, 640], data type float16, format ND |
| Output c | Shape [4096, 640], data type float16, format ND |
| Output gather_out | Shape [4096, 5120], data type float16, format ND |
| Operator attribute | group (char*), a string identifying the communicator on the host side, representing the communicator name |
| Kernel function name | all_gather_matmul_custom |

## Data Flow Analysis

The data of the AllGatherMatmul operator undergoes AllGather communication between devices and Matmul computation within a device. Communication and computation are performed multiple times according to the main blocks and tail blocks after data tiling, and the pipelines overlap each other. During the analysis, it is assumed that the communication cube is split along the M axis, and after tiling the number of main blocks (tileCnt) is 2 and the number of tail blocks (tailCnt) is 1. These values are used only to illustrate the overlap relationship between communication and computation, and the communication-computation overlap diagram can be obtained, as shown in [Figure 1](#fig-agm-overlap).

**Figure 1** AllGatherMatmul communication-computation overlap diagram<a id="fig-agm-overlap"></a>

![AllGatherMatmul communication-computation overlap diagram](./figures/agm_overlap.png "AllGatherMatmul communication-computation overlap diagram")

The function of AllGather is to reorder the inputs of all devices in the communicator according to the device ID, concatenate them, and then send the result to all devices. Therefore, the result of AllGather contains the local device data, that is, the input communication cube a of the local device. The operator does not need to wait for the communication of this part of the data to complete, nor does it need to split the data, and can directly perform Matmul computation based on the complete communication cube a. The AllGatherMatmul operator first performs the Matmul computation of the local device data. The benefit of doing so is that the communication of main block 1 can overlap with the Matmul computation; at the same time, the computation of main block 1, main block 2, and tail block 1 no longer needs to include the Matmul computation of the local device data, which can reduce the computation amount of the subsequent main and tail blocks, increase the overlap rate of communication and computation, and thereby improve performance.

Not all MC² operators are suitable for performing the Matmul computation of the local device data first. The communication of the AllGatherMatmul operator precedes the computation, so performing the Matmul computation of the local device data first can achieve overlap between the local device data computation and the first communication. If it is an operator where computation precedes communication, such as MatmulAllReduce, it is recommended to place the computation of the local device data at the end to overlap with the last communication, as shown in [Figure 2](#fig-mm-allreduce).

**Figure 2** MatmulAllReduce communication-computation overlap diagram<a id="fig-mm-allreduce"></a>

![MatmulAllReduce communication-computation overlap diagram](./figures/mm_allreduce.png "MatmulAllReduce communication-computation overlap diagram")

The logic analysis of the AllGatherMatmul operator is as follows, and the overall communication flow of the MC² operator is shown in [Figure 3](#fig-comm-fusion-flow).

1. The AI Core writes the communication information to be executed into the message area in Global Memory to deliver the task. The message area is Global Memory at a specific address. The AI Core and the AI CPU implement message passing between the two execution entities by writing to and polling the message area. These operations are uniformly encapsulated in the communication high-level API.

    **Figure 3** Communication flow diagram of the MC² operator<a id="fig-comm-fusion-flow"></a>

    ![Communication flow diagram of the MC² operator](./figures/comm_fusion_flow.png "Communication flow diagram of the MC² operator")

2. The AI CPU reads all communication task information from the message area and starts executing the first round of AllGather collective communication tasks based on links such as HCCS (Huawei Cache Coherence System, used for high-speed interconnection between the CPU and the NPU) or RoCE (RDMA technology carried over converged Ethernet, that is, RDMA communication across Ethernet). At the same time, the AI Core starts performing Matmul computation on the local device data.

    As shown in [Figure 4](#fig-agm-round1), when the number of communication devices is 4, this is the diagram of the first round of communication and the local device computation. tile 1 indicates that the diagram shows the processing flow of the first round of communication and the matrix multiplication computation that overlaps with it. In the diagram, the numbers in the form of X-Y in the small cubes after tiling indicate that the data block they are in corresponds to the Y-th block of data of the X-th device.

    **Figure 4** Diagram of the first round of AllGatherMatmul communication and the local device data matrix multiplication on rank0<a id="fig-agm-round1"></a>

    ![Diagram of the first round of AllGatherMatmul communication and the local device data matrix multiplication on rank0](./figures/agm_round1.png "Diagram of the first round of AllGatherMatmul communication and the local device data matrix multiplication on rank0")

3. After the AI CPU completes the first round of communication tasks, it writes a message indicating that the first round of communication tasks is complete into the message area, and starts executing the second round of communication tasks. At the same time, after completing the Matmul computation of the local device data, the AI Core waits for the message indicating that the first round of communication tasks is complete by polling the message area, and starts the Matmul computation of the first round of communication result, that is, main block 1.

    As shown in [Figure 5](#fig-agm-round2), when the number of communication devices is 4, this is the diagram of the second round of communication and the rank0 computation. tile 2 indicates that the diagram shows the processing flow of the second round of communication and the matrix multiplication computation that overlaps with it.

    **Figure 5** Diagram of the second round of AllGatherMatmul communication and the matrix multiplication of main block 1 on rank0<a id="fig-agm-round2"></a>

    <img src="./figures/agm_round2.png" alt="Diagram of the second round of AllGatherMatmul communication and the matrix multiplication of main block 1 on rank0" width="920px" height="427px">

4. Similar to step 3, gradually complete the communication and computation of all remaining data blocks.

## Creating an Operator Project

The project directory and CMakeLists.txt for creating a MC² operator are the same as those for a general operator. They can be written step by step by following [Creating an Operator Project](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/programming_guide/advanced_programming/aclnn_operator_development/aclnn_quick_start.md#create-project). Replace the AddCustom prototype and kernel function in the example with the AllGatherMatmulCustom implementation in this chapter, and set the corresponding `OP_TYPE` and the actual kernel function file name in `npu_op_kernel_sources`.

The input, output, and attributes of the operator are declared directly through [Operator Prototype Definition](#operator-prototype-definition): the inputs are `a` and `b`, the outputs are `c` and `gather_out`, and the required string attribute `group` indicates the communicator name. Both `AddConfig` in the host prototype and the build target in CMake should be configured with the `soc_series` supported by this example. For other compilation configurations and dependencies required by MC², see the [AllGatherMatmulV2 example](https://gitcode.com/cann/ops-transformer/tree/master/mc2/all_gather_matmul_v2).

## Operator Prototype Definition

Compared with a general operator, a MC² operator has the following constraints when implementing [Operator Prototype Definition](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/programming_guide/advanced_programming/aclnn_operator_development/design_and_implementation/operator_prototype_definition.md):

- An attribute that indicates the communicator name of the operator must be defined. A communicator is the context in which collective communication is executed, managing the corresponding communication entities (for example, an NPU is a communication entity) and the resources required for communication.
- The operator must be registered as a MC² operator through the `MC2().HcclGroup` API of the operator prototype, and the communicator name of the operator must be configured.

The AllGatherMatmul operator uses the `group` attribute to indicate the communicator name of the operator, which is defined in the operator prototype as follows:

```cpp
// "group" is an attribute of the MC² operator, indicating the communicator name. The String type in the prototype definition corresponds to the char* type in the single-operator API.
this->Attr("group").AttrType(REQUIRED).String();
...
// Configure the "group" attribute as the communicator name of the operator.
this->MC2().HcclGroup("group");
```

The complete prototype definition of the AllGatherMatmul operator is as follows:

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

        // Communicator name attribute, required.
        this->Attr("group").AttrType(REQUIRED).String();

        // Register AllGatherMatmulCustomTilingFunc as the tiling entry function.
        this->AICore().SetTiling(AllGatherMatmulCustomTilingFunc);
        // Replace ascendxxx with the corresponding AI processor model.
        this->AICore().AddConfig("ascendxxx");
        // Register as a MC² operator and specify the communicator name attribute.
        this->MC2().HcclGroup("group");
    }
};
OP_ADD(AllGatherMatmulCustom);
}
```

## Tiling Implementation

The tiling strategy of a MC² operator mainly includes the communication tiling strategy and the Matmul multi-core tiling and intra-core tiling strategy.

- Communication tiling strategy: The size of the communication data block in each round has a significant impact on the performance of the MC² operator. In the example, the M axis of the communication cube a is tiled according to the main block M axis length 448. For how to determine the tiling strategy in a specific scenario, see [MC² Operator Performance Tuning Case](../../reference/mc_operator_tuning.md).
- Matmul multi-core tiling and intra-core tiling:
    - Multi-core tiling: According to the current number of cores, the M, K, and N of the input shape are tiled across multiple cores to obtain the single-core shape sizes singleCoreM, singleCoreK, and singleCoreN.
    - Intra-core tiling: According to the size constraint of Local Memory, the shape within a single core is further tiled to obtain the shape sizes baseM, baseN, and baseK of the A, B, and C cubes participating in one matrix multiplication instruction.

The communication cube is tiled into a main block and a tail block. The communication results of the main block and the tail block, as well as the local device data, need to be computed by Matmul separately. As shown in [Figure 6](#fig-agm-matmul), the lengths of the main block, tail block, and local device data on the M axis are tileM, tailM, and rankM respectively. That is, the left cube in Matmul computation has three different shapes. Therefore, the sizes of the communication cube main block, tail block, and local device data block must be used as the input shapes of matrix multiplication respectively, and the tiling API provided by the Matmul high-level API must be called to obtain the multi-core tiling and intra-core tiling strategies corresponding to these three shapes. For the introduction of concepts such as singleCoreM and baseM and related principles, see [Basics](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/operator_practice/simd_operator_impl/matrix_advanced_api/basics.md).

**Figure 6** Matrix multiplication diagram of the AllGatherMatmul operator on rank0<a id="fig-agm-matmul"></a>

![Matrix multiplication diagram of the AllGatherMatmul operator on rank0](./figures/agm_matmul.png "Matrix multiplication diagram of the AllGatherMatmul operator on rank0")

The key steps of the tiling implementation are as follows.

1. Define the tiling structure of the AllGatherMatmul operator.

    The tiling structure of a MC² operator generally includes the following three parts:

    - [Tiling structure of the communication high-level API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/TilingData_struct.md). Define the `Mc2InitTiling` and `Mc2CcTiling` parameters. `Mc2InitTiling` is used to initialize the communication task configuration and must be defined as the first parameter of the operator tiling structure. `Mc2CcTiling` is the parameter configuration of each communication task. The AllGatherMatmul operator has only one communication task, AllGather, so only one `Mc2CcTiling` parameter needs to be defined.
    - [TCubeTiling, the tiling structure of the Matmul high-level API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/cube_compute/Matmul_Tiling/TCubeTiling_struct.md). The shapes of the main block, tail block, and local device data are different, while TCubeTiling can only store the result obtained by tiling computation for one input shape. Therefore, the tiling structures of the main block, tail block, and local device data block must be defined separately.
    - The custom structure `AllGatherMatmulTiling` additionally required by the AllGatherMatmul operator.

    The complete tiling structure definition of the AllGatherMatmul operator is as follows:

    ```cpp
    // Custom tiling structure additionally required by the operator.
    struct AllGatherMatmulTiling {
        uint32_t rankM;   // Length of the M axis of cube a
        uint32_t rankN;   // Length of the N axis of cube b
        uint32_t rankK;   // Length of the K axis of cubes a and b
        uint32_t tileNum; // Number of main blocks
        uint32_t tailM;   // M axis length of the tail block
        uint32_t tailNum; // Number of tail blocks (0 or 1)
    };

    class AllGatherMatmulCustomTilingData {
    public:
        Mc2InitTiling mc2InitTiling; // Communication task initialization configuration, must be the first parameter
        Mc2CcTiling mc2CcTiling;     // AllGather communication task configuration
        TCubeTiling localTiling;     // Matmul tiling strategy of the local device data
        TCubeTiling tileTiling;      // Matmul tiling strategy of the main block
        TCubeTiling tailTiling;      // Matmul tiling strategy of the tail block
        AllGatherMatmulTiling cfg;   // Custom parameters of the operator
    };
    ```

2. Obtain the pointer to the tiling structure object of the AllGatherMatmul operator.

    ```cpp
    AllGatherMatmulCustomTilingData *tiling = context->GetTilingData<AllGatherMatmulCustomTilingData>();
    ```

    context is the object pointer of TilingContext, which is automatically passed in by the framework from the registered tiling entry function `AllGatherMatmulCustomTilingFunc`. The tiling implementation obtains the input and output shapes, attributes, and other parameters required for tiling computation through context, and then saves the tiling results (for example, TilingKey and TilingData) to context for use during operator execution.

3. Set the custom tiling structure parameters of the operator.

    ```cpp
    // TILE_M is a constant 448 in the example, indicating the length of the main block on the M axis after tiling the communication data block.
    tiling->cfg.tileNum = rankM / TILE_M;
    tiling->cfg.tailM = rankM % TILE_M;
    tiling->cfg.tailNum = (rankM % TILE_M == 0) ? 0 : 1;
    tiling->cfg.rankM = rankM;
    tiling->cfg.rankN = rankN;
    tiling->cfg.rankK = rankK;
    ```

4. Set the tiling structure of the Matmul high-level API.

    Obtain the TCubeTiling structure through `matmul_tiling::MultiCoreMatmulTiling`: first create the multi-core tiling object `mmTiling`, then set the parameter type information of A, B, and C and the M, N, and K shape information, and finally call the [GetTiling](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/cube_compute/Matmul_Tiling/GetTiling.md) API to obtain the tiling information. For details, see [Matmul Tiling Class](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/cube_compute/Matmul_Tiling/Matmul_Tiling.md). The AllGatherMatmul operator encapsulates the preceding logic into the `matmulTilingFunc` function, and then calls this function according to the shape sizes of the main block, tail block, and local device data respectively to obtain the corresponding TCubeTiling parameters.

    ```cpp
    // Encapsulate the setting logic of the TCubeTiling structure.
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

    // Set the Matmul TCubeTiling structure of the local device data.
    if (!matmulTilingFunc(rankM, rankN, rankK, tiling->localTiling)) {
        ERROR_LOG("Get local matmul tiling failed");
        return ge::GRAPH_FAILED;
    }
    // Set the Matmul TCubeTiling structure of the main block.
    if (!matmulTilingFunc(TILE_M, rankN, rankK, tiling->tileTiling)) {
        ERROR_LOG("Get tile matmul tiling failed");
        return ge::GRAPH_FAILED;
    }
    // Set the Matmul TCubeTiling structure of the tail block.
    if (!matmulTilingFunc(rankM % TILE_M, rankN, rankK, tiling->tailTiling)) {
        ERROR_LOG("Get tail matmul tiling failed");
        return ge::GRAPH_FAILED;
    }
    ```

5. Set the tiling structure of the communication high-level API.

    Create an `Mc2CcTilingConfig` class object according to the communication task type and algorithm configuration, and pass in the references of the `mc2InitTiling` and `mc2CcTiling` members in the operator tiling structure through the [GetTiling](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/GetTiling.md) method to obtain the `Mc2InitTiling` and `Mc2CcTiling` parameters that need to be passed to the kernel side. For details, see [Communication Tiling Usage](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/HCCL_Tiling_usage.md).

    ```cpp
    uint32_t opType = HCCL_CMD_ALLGATHER;                  // Set the communication task type
    std::string algConfig = "AllGather=level0:doublering"; // Set the communication algorithm. This is a reserved field on Atlas A2 products.
    // Set the Reduce operation type. It is valid only for communication tasks with a reduction operation. AllGather can be configured with the default value HCCL_REDUCE_SUM.
    uint32_t reduceType = HCCL_REDUCE_SUM;
    AscendC::Mc2CcTilingConfig mc2CcTilingConfig(group, opType, algConfig, reduceType);
    mc2CcTilingConfig.GetTiling(tiling->mc2InitTiling);
    // The output gather_out must contain the local cube a, so set it to 0.
    mc2CcTilingConfig.SetSkipLocalRankCopy(0);
    mc2CcTilingConfig.GetTiling(tiling->mc2CcTiling);
    ```

<!-- npu="950" id1 -->
> [!NOTE] Note
> On Ascend 950PR&950DT products, the algorithm configuration (`algConfig` or [SetAlgConfig](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetAlgConfig.md)) is an effective field, and its value is related to the communication server type and networking topology. On Atlas A3 products, the value is in the form of `AllGather=level0:doublering`. On Atlas A2 products, this parameter is a reserved field and does not take effect after configuration, and the FullMesh algorithm is used by default. If the CCU server is required, use [SetCommEngine](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Tiling/SetCommEngine.md) to set the communication engine to CCU scheduling mode and configure the algorithm supported by the CCU server.
<!-- end id1 -->

## Kernel Function Implementation

The kernel function of the AllGatherMatmul operator needs to perform Matmul operations on left cubes of three shapes: local device data, communication main block, and communication tail block. To avoid duplicate code, a general Matmul computation function applicable to different input shapes is abstracted. Before designing this function, the basic information required for Matmul computation needs to be considered:

- Addresses of input cubes A and B and output cube C.
- TCubeTiling structure: contains information such as the shapes and data types of cubes A, B, and C, as well as the inter-core and intra-core split strategies for Matmul operations on cubes A and B.

To quickly implement Matmul cube multiplication, the Matmul object in the Matmul high-level API is used to perform the computation. If the Matmul object is defined in the Matmul computation function, the Matmul object is instantiated and resources are released each time this function is called, causing significant runtime overhead. Therefore, this object is also passed as a parameter of the Matmul computation function to achieve object reuse.

The general Matmul computation function is as follows. The function name is defined as `MatmulKernel`. The input parameters `aGM`, `bGM`, and `cGM` represent the addresses of the original input and output cubes involved in the operation. The input parameter `tiling` represents the TCubeTiling structure. The input parameter `mm` corresponds to the implementation class of the Matmul high-level API. `MATMUL_TYPE` is a type alias that specializes the MatmulType template.

```cpp
using MATMUL_TYPE = MatmulType<AscendC::TPosition::GM, CubeFormat::ND, half>;

__aicore__ inline void MatmulKernel(__gm__ uint8_t* aGM, __gm__ uint8_t* bGM, __gm__ uint8_t* cGM, TCubeTiling &tiling,
                                    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> &mm)
```

The implementation steps of the Matmul computation function are as follows.

1. The TCubeTiling structure stores the number of cores required for Matmul computation. Cores that do not need to compute return directly.

    ```cpp
    if (GetBlockIdx() >= tiling.usedCoreNum) {
        return;
    }
    ```

2. The Matmul high-level API requires GlobalTensor as the input and output cubes. Therefore, `aGlobal`, `bGlobal`, and `cGlobal` are defined as three GlobalTensors according to the addresses of cubes A, B, and C in Global Memory.

    ```cpp
    GlobalTensor<half> aGlobal, bGlobal, cGlobal;
    aGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(aGM), tiling.M * tiling.Ka);
    bGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(bGM), tiling.Ka * tiling.N);
    cGlobal.SetGlobalBuffer(reinterpret_cast<__gm__ half *>(cGM), tiling.M * tiling.N);
    ```

3. To implement multi-core parallelism, the cube data is split and assigned to different cores for processing. A split strategy that does not split the K axis and only splits the M and N axes is adopted, as shown in [Figure 7](#fig-mm-split). Each core needs to compute the offset of the cube data to be processed relative to the original cube, and use the offset cube as the input parameters of cubes A, B, and C. Meanwhile, to support tail block data processing after core splitting, each core needs to compute the actual singleCoreM and singleCoreN sizes to be processed, which are set through the Matmul high-level API in the next step.

    **Figure 7** Matmul computation core split diagram<a id="fig-mm-split"></a>

    ![Matmul computation core split diagram](./figures/mm_split.png "Matmul computation core split diagram")

    ```cpp
    int mSingleBlocks = (tiling.M + tiling.singleCoreM - 1) / tiling.singleCoreM;
    int mCoreIndex = GetBlockIdx() % mSingleBlocks;
    int nCoreIndex = GetBlockIdx() / mSingleBlocks;
    // Compute the offset of the cube data to be processed by the current core relative to the original cube.
    int offsetA = mCoreIndex * tiling.Ka * tiling.singleCoreM;
    int offsetB = nCoreIndex * tiling.singleCoreN;
    int offsetC = mCoreIndex * tiling.N * tiling.singleCoreM + nCoreIndex * tiling.singleCoreN;
    // Compute singleCoreM and singleCoreN of the current core as input parameters of the subsequent SetTail API.
    int tailM = Std::min(tiling.M - mCoreIndex * tiling.singleCoreM, tiling.singleCoreM);
    int tailN = Std::min(tiling.N - nCoreIndex * tiling.singleCoreN, tiling.singleCoreN);
    ```

4. Call the Matmul high-level API to set the original complete shape, the input and output cube addresses processed by the current core, and the actual singleCoreM and singleCoreN sizes to complete the cube multiplication operation.

    ```cpp
    mm.SetOrgShape(tiling.M, tiling.N, tiling.Ka, tiling.Kb);
    mm.SetTensorA(aGlobal[offsetA]);
    mm.SetTensorB(bGlobal[offsetB]);
    mm.SetTail(tailM, tailN);
    mm.IterateAll(cGlobal[offsetC]);
    ```

The kernel function of the AllGatherMatmul operator is defined as follows. The meanings of the `aGM`, `bGM`, `cGM`, and `gatherOutGM` parameters are as described in [Operator Analysis](#operator-analysis).

```cpp
extern "C" __global__ __aicore__ void all_gather_matmul_custom(__gm__ uint8_t* aGM, __gm__ uint8_t* bGM, __gm__ uint8_t* cGM,
                                                               __gm__ uint8_t* gatherOutGM, __gm__ uint8_t* workspaceGM,
                                                               __gm__ uint8_t* tilingGM)
```

The implementation steps of the main process are as follows.

1. Matmul computation depends on AIC cores. Therefore, the operator logic runs only on AIC. The `ASCEND_IS_AIV` macro is used to determine whether the current core is an AIV core. If so, it returns directly.

    ```cpp
    if ASCEND_IS_AIV {
        return;
    }
    ```

2. Register the operator tiling structure, obtain the Tiling, and initialize TPipe.

    ```cpp
    REGISTER_TILING_DEFAULT(AllGatherMatmulCustomTilingData);
    GET_TILING_DATA(tilingData, tilingGM);
    TPipe pipe;
    ```

3. Define and assign the variables required for subsequent computation.

    ```cpp
    auto &&localTiling = tilingData.localTiling;
    auto &&tileTiling = tilingData.tileTiling;
    auto &&tailTiling = tilingData.tailTiling;
    const auto tileNum = tilingData.cfg.tileNum;                          // Number of main blocks
    const auto tailNum = tilingData.cfg.tailNum;                          // Number of tail blocks
    const auto aTileEleCnt = tileTiling.M * tileTiling.Ka;                // Number of main block elements of the communication cube
    const auto aTileSize = tileTiling.M * tileTiling.Ka * sizeof(half);   // Number of main block bytes of the communication cube
    const auto cTileSize = tileTiling.M * tileTiling.N * sizeof(half);    // Number of bytes of the main block of the communication cube corresponding to the output cube
    const auto aTailEleCnt = tailTiling.M * tailTiling.Ka;                // Number of tail block elements of the communication cube
    const auto aRankEleCnt = localTiling.M * localTiling.Ka;              // Number of elements of the communication cube
    const auto aRankSize = localTiling.M * localTiling.Ka * sizeof(half); // Number of bytes of the communication cube
    const auto cRankSize = localTiling.M * localTiling.N * sizeof(half);  // Number of bytes of the communication cube corresponding to the output cube
    ```

4. Initialize the communication client object and deliver the AllGather communication task.

    The communication context address passed in by the framework is obtained through `GetHcclContext<0>()`, and initialization is completed through `InitV2`. `SetCcTilingV2` passes in the offset of `Mc2CcTiling` in the tiling structure so that the communication algorithm configuration is sent to the server along with the communication task. `AllGather<true>` indicates that Commit is performed immediately after Prepare. The `repeat` parameter of `AllGather` indicates the number of communication tasks delivered at once. When `repeat` is greater than 1, the number of subsequent `Wait` calls must equal the value of `repeat`.

    ```cpp
    Hccl hccl;
    __gm__ uint8_t* contextGM = GetHcclContext<0>();
    hccl.InitV2(contextGM, &tilingData);
    hccl.SetCcTilingV2(offsetof(AllGatherMatmulCustomTilingData, mc2CcTiling));
    // Main block communication task.
    auto handleId = hccl.AllGather<true>(aGM, gatherOutGM, aTileEleCnt, HcclDataType::HCCL_DATA_TYPE_FP16, aRankEleCnt, tileNum);
    // Tail block communication task.
    HcclHandle tailHandleId = -1;
    if (tailNum > 0) {
        tailHandleId = hccl.AllGather<true>(aGM + tileNum * aTileSize, gatherOutGM + tileNum * aTileSize, aTailEleCnt,
                                           HcclDataType::HCCL_DATA_TYPE_FP16, aRankEleCnt, tailNum);
    }
    ```

5. Initialize the Matmul object and perform Matmul computation on the local device data. This computation is executed in parallel with the first round of communication.

    ```cpp
    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> mm;
    REGIST_MATMUL_OBJ(GetTPipePtr(), GetSysWorkSpacePtr(), mm);
    mm.Init(&localTiling);
    MatmulKernel(aGM, bGM, cGM + hccl.GetRankId() * cRankSize, localTiling, mm);
    ```

6. Wait for the communication of the main block to complete round by round, and perform Matmul computation on it.

    ```cpp
    auto aAddr = gatherOutGM;
    auto cAddr = cGM;
    mm.Init(&tileTiling);
    for (uint32_t i = 0; i < tileNum; i++) {
        hccl.Wait(handleId);
        for (uint32_t rankId = 0; rankId < hccl.GetRankDim(); rankId++) {
            if (rankId == hccl.GetRankId()) {
                continue; // The local device data has been computed in step 5.
            }
            MatmulKernel(aAddr + rankId * aRankSize, bGM, cAddr + rankId * cRankSize, tileTiling, mm);
        }
        aAddr += aTileSize;
        cAddr += cTileSize;
    }
    ```

7. Wait for the communication of the tail block to complete, and perform Matmul computation on it.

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

8. Release resources. After the computation and communication results are consumed, call `Finalize` to end collaboration with the communication server.

    ```cpp
    mm.End();
    hccl.Finalize();
    ```

Integrating the preceding code, the complete kernel function is as follows.

```cpp
#define ASCENDC_CUBE_ONLY
#include "kernel_operator.h"
#include "lib/matmul_intf.h"
#include "all_gather_matmul_custom_tiling.h"
using namespace AscendC;
using MATMUL_TYPE = MatmulType<AscendC::TPosition::GM, CubeFormat::ND, half>;

// General Matmul computation function applicable to different input shapes.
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

    // Do not split the K axis; only split the M and N axes, and compute the offset and tail block size of the current core.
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
    // Matmul computation depends on AIC cores; AIV cores return directly.
    if ASCEND_IS_AIV {
        return;
    }
    REGISTER_TILING_DEFAULT(AllGatherMatmulCustomTilingData);
    GET_TILING_DATA(tilingData, tilingGM);
    TPipe pipe;

    auto &&localTiling = tilingData.localTiling;
    auto &&tileTiling = tilingData.tileTiling;
    auto &&tailTiling = tilingData.tailTiling;
    const auto tileNum = tilingData.cfg.tileNum;                          // Number of main blocks
    const auto tailNum = tilingData.cfg.tailNum;                          // Number of tail blocks
    const auto aTileEleCnt = tileTiling.M * tileTiling.Ka;                // Number of main block elements of the communication cube
    const auto aTileSize = tileTiling.M * tileTiling.Ka * sizeof(half);   // Number of main block bytes of the communication cube
    const auto cTileSize = tileTiling.M * tileTiling.N * sizeof(half);    // Number of bytes of the main block of the output cube.
    const auto aTailEleCnt = tailTiling.M * tailTiling.Ka;                // Number of tail block elements of the communication cube.
    const auto aRankEleCnt = localTiling.M * localTiling.Ka;              // Number of elements of the communication cube on a single device.
    const auto aRankSize = localTiling.M * localTiling.Ka * sizeof(half); // Number of bytes of the communication cube on a single device.
    const auto cRankSize = localTiling.M * localTiling.N * sizeof(half);  // Number of bytes of the output cube on a single device.

    // Initialize the communication client object and deliver the AllGather communication tasks for the main block and tail block.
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

    // The local device data does not need to wait for communication and can directly perform Matmul computation in parallel with the first round of communication.
    Matmul<MATMUL_TYPE, MATMUL_TYPE, MATMUL_TYPE> mm;
    REGIST_MATMUL_OBJ(GetTPipePtr(), GetSysWorkSpacePtr(), mm);
    mm.Init(&localTiling);
    MatmulKernel(aGM, bGM, cGM + hccl.GetRankId() * cRankSize, localTiling, mm);

    // Wait for the main block communication to complete round by round, and perform Matmul computation on the data blocks of other devices.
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

    // Wait for the tail block communication to complete, and perform Matmul computation on the tail block.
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

## Compilation and Execution

The following describes the AllGatherMatmulCustom example in three steps: compilation, installation, and running.

1. **Compilation**

    For a project written manually as described in this chapter, first add the source files and dependencies related to communication, Tiling, and the kernel function to the CMake configuration, and then compile and generate the operator installation package by following the [Basic Compilation and Deployment Process](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/programming_guide/advanced_programming/aclnn_operator_development/compilation_and_deployment/basic_process.md).

    If you refer to the [AllGatherMatmulV2 example](https://gitcode.com/cann/ops-transformer/tree/master/mc2/all_gather_matmul_v2), execute the build command corresponding to the project according to its README. The build entry, dependencies, directory organization, and output locations are subject to its own description.

2. **Installation**

    Before deploying the custom operator package, ensure that the environment variable `ASCEND_OPP_PATH`, which specifies the default deployment path of the custom operator package, exists in the environment.

    ```bash
    # Check the environment variable output
    echo $ASCEND_OPP_PATH

    # If there is no output, set the environment variable. ASCEND_INSTALL_PATH is the installation path of the CANN software package
    source [ASCEND_INSTALL_PATH]/set_env.sh

    # Switch to the directory where the compiled custom operator installation package is located, and install the custom operator package
    ./custom_opp_<target os>_<target architecture>.run
    ```

    After the command is executed successfully, the related files in the custom operator package are deployed to the vendors/customize directory pointed to by `ASCEND_OPP_PATH`.

3. **Execution**

    When running the example in this chapter, write the single-operator API call code in a separate example project. After the compilation and deployment in the first two steps are completed, the single-operator API is automatically generated and can be directly called in the example project. The operator API is generally a "two-phase API":

    ```cpp
    // Obtain the workspace size used by the operator
    aclnnStatus aclnnAllGatherMatmulCustomGetWorkspaceSize(
        const aclTensor *a,
        const aclTensor *b,
        const char *group,
        aclTensor *cOut,
        aclTensor *gatherOutOut,
        uint64_t *workspaceSize,
        aclOpExecutor **executor);
    // Execute the operator
    aclnnStatus aclnnAllGatherMatmulCustom(
        void *workspace,
        uint64_t workspaceSize,
        aclOpExecutor *executor,
        aclrtStream stream);
    ```

    `aclnnAllGatherMatmulCustomGetWorkspaceSize` is the first-stage API, which is used to calculate the workspace memory size required for this API call. After applying for Device-side memory of that size, call the second-stage API `aclnnAllGatherMatmulCustom` to perform the computation. For details, see [Single-Operator API Call](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/guide/programming_guide/advanced_programming/aclnn_operator_development/invocation/single_operator_api_call.md).

    In the MC² scenario, the single-operator API call code needs to call the [Communicator Creation and Management API](https://gitcode.com/cann/hcomm/blob/master/docs/en/api_ref/comm_mgr_c/README.md) to create a communicator, and execute the AllGatherMatmul operator on multiple threads. The following describes the key steps of the main function and the thread call function.

    ```cpp
    int main(int argc, char **argv)
    {
        // 1. Initialize AscendCL
        if (aclInit(NULL) != ACL_SUCCESS) {
            ERROR_LOG("aclInit failed");
            return FAILED;
        }
        // 2. Create runtime resources such as context and stream by device number
        aclrtContext contexts[RANK_DIM];
        aclrtStream streams[RANK_DIM];
        for (uint32_t rankId = 0; rankId < RANK_DIM; rankId++) {
            (void)aclrtSetDevice(rankId);
            (void)aclrtCreateContext(&contexts[rankId], rankId);
            (void)aclrtCreateStream(&streams[rankId]);
        }
        // 3. Create the communicator. RANK_DIM is the number of devices, which is 8 in this example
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
        // 4. Create multiple threads to call the AllGatherMatmul operator on all devices in the communicator
        std::vector<std::unique_ptr<std::thread>> threads(RANK_DIM);
        for (uint32_t rankId = 0; rankId < RANK_DIM; rankId++) {
            threads[rankId].reset(new(std::nothrow) std::thread(&RunOp, rankId,
                std::ref(comms[rankId]), contexts[rankId], streams[rankId]));
        }
        for (uint32_t rankId = 0; rankId < RANK_DIM; rankId++) {
            threads[rankId]->join();
        }
        // 5. Deinitialize AscendCL
        (void)aclFinalize();
        return SUCCESS;
    }
    ```

    The main function first creates runtime resources such as context and stream by device number, and then uses `HcclCommInitAll` to create the communicator for RANK_DIM devices in the current process, with one device corresponding to one thread. Each thread calls the `RunOp` function, which binds the current thread to the context of the corresponding device and is responsible for the two-phase API call of the single-operator API.

    ```cpp
    bool RunOp(uint32_t rankId, HcclComm &comm, aclrtContext context, aclrtStream stream)
    {
        // 1. Bind the current thread to the context of the corresponding device
        aclrtSetCurrentContext(context);

        // 2. Obtain the communicator name of the device corresponding to the current thread
        char group[128] = {0};
        HcclGetCommName(comm, group);

        // 3. Apply for Device-side memory to store the operator input and output
        // ......

        // 4. Calculate the workspace size and apply for memory
        size_t workspaceSize = 0;
        aclOpExecutor *handle = nullptr;
        auto ret = aclnnAllGatherMatmulCustomGetWorkspaceSize(a, b, group, c, gatherOut, &workspaceSize, &handle);
        void *workspace = nullptr;
        if (workspaceSize != 0) {
            aclrtMalloc(&workspace, workspaceSize, ACL_MEM_MALLOC_HUGE_FIRST);
        }

        // 5. Execute the operator
        ret = aclnnAllGatherMatmulCustom(workspace, workspaceSize, handle, stream);

        // 6. Wait for synchronization. 10000 ms is the stream synchronization timeout
        ret = aclrtSynchronizeStreamWithTimeout(stream, 10000);

        // 7. Release the Device-side memory such as operator input, output, and workspace
        // ......

        // 8. Release resources such as communicator, stream, and context
        (void)HcclCommDestroy(comm);
        (void)aclrtDestroyStream(stream);
        (void)aclrtResetDevice(rankId);
        (void)aclrtDestroyContext(context);
        return true;
    }
    ```

## Precautions

- This development method does not support direct kernel function invocation through `<<<>>>`; the operator must be called through the single-operator API.
- The operator prototype must be registered as a MC² operator through `this->MC2().HcclGroup("group")`, and the communicator name defined in the attribute must be consistent with the actual communicator.
- `Mc2InitTiling` must be the first parameter of the operator tiling structure. Each communication task corresponds to one `Mc2CcTiling` parameter, and the kernel side passes in its offset through `SetCcTilingV2`.
- `SetSkipLocalRankCopy` determines whether the communication result includes the local device data. In this example, the local device data is computed separately later, so it is set to 0 so that gather_out includes the local device a cube. If it is set to 1 to skip the local device data copy, the consumption logic on the kernel side must be adjusted accordingly to avoid reading a data block that has not been written.
- A valid `HcclHandle` only indicates that the communication request has been accepted. The communication result can be read only after it is confirmed by the corresponding `Wait`.
- The communication split strategy directly affects the performance gain. The main block size must be determined based on the communication data volume and the Matmul computation volume. For the specific method, see [MC² Operator Performance Tuning Case](../../reference/mc_operator_tuning.md).
- After communication is complete, call `Finalize` to end collaboration with the communication server. Calling it too early will cause subsequent operations that access the communication context to fail to complete.
