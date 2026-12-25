# Overview

<!-- md-trans-meta sourceCommit=2b91cda73cb3a8737cf60aa8727f573d622e0bf9 translatedAt=2026-12-22T07:12:31.825Z pushedAt=2026-12-23T09:31:28.278Z nl=2 -->

MC² (Matrix Computation & Communication) is a specific implementation of the proxy mode in Ascend C communication programming. The host initializes the ACL runtime and creates a communicator. The AI Core kernel, acting as the communication client, submits communication tasks through the [communication high-order API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/HCCL_usage.md). AICPU_TS (AI CPU+TS, where the AI CPU and the task scheduler jointly execute communication tasks) or CCU (Collective Communication Unit) acts as the communication server to receive client requests, drive the communication path to complete data transmission, and publish the completion status to the client. For the responsibilities of the preceding execution entities, see [Abstract Hardware Architecture](../../programming_model/abstract_hardware_architecture.md#communication-engine). For the communication model and execution mechanism of the proxy mode, see [Communication Model](../../programming_model/communication_model.md#proxy-mode) and [Execution Model](../../programming_model/execution_model.md#proxy-mode).

The core value of an MC² operator is the overlap of communication and computation. After a communication task is submitted, the communication data transfer is executed by the AICPU_TS or CCU server, and the AI Core can continue to execute computations that have no dependency on the communication result of the current round. After the communication result is ready, the AI Core reads the communication output and executes the dependent computation, thereby overlapping part of the communication time with the computation time, reducing serial waiting, and improving the overall operator performance.

Based on how computation and communication are delivered, MC² operators support the following two development modes:

- Mode 1: Computation and communication share a single Kernel Launch for delivery. The `<<<>>>` programming mode is not supported. Atlas A2 products, Atlas A3 products, and Ascend 950PR&950DT products are supported.
- Mode 2: Computation and communication are delivered separately through their respective Kernel Launch. The `<<<>>>` programming mode is supported. Only Ascend 950PR&950DT products are supported.

## Support Scope

| Item | Mode 1 | Mode 2 |
| --- | --- | --- |
| Communication client | AI Core | AI Core |
| Communication server | AICPU_TS; Ascend 950PR&950DT products also support CCU | AICPU_TS or CCU |
| `<<<>>>` programming mode | Not supported | Supported |
| Operator delivery form | Custom operator project, called through the single-operator API | Executable file, delivered directly by the host |

The product support is as follows:

<!-- npu="950" id1 -->
- Ascend 950PR&950DT products: Both mode 1 and mode 2 are supported. In mode 2, the communication server can be AICPU_TS or CCU.
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3 products: Only mode 1 is supported, with AICPU_TS as the communication server.
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2 products: Only mode 1 is supported, with AICPU_TS as the communication server.
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2 inference products: MC² operator development is not supported.
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas inference products: MC² operator development is not supported.
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas training products: MC² operator development is not supported.
<!-- end id6 -->

## Two Development Modes

### Mode 1 (Computation and Communication Share a Single Kernel Launch)

The user organizes the operator in the form of a custom operator project and calls the operator once on the host through the single-operator API (aclnn). Computation and communication are completed in the same operator delivery. Inside the operator kernel, the [communication high-order API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_Kernel/HCCL_usage.md) is used to submit communication tasks. The allocation of communication resources and the expansion of the communication server are completed uniformly by the framework based on the operator tiling information during operator delivery. The user does not need to call the [MC² built-in API](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/HCCL_MC2_usage.md) (the host-side communication configuration and resource allocation API), nor deliver communication tasks separately.

The main features of this mode are as follows:

- Communication configuration is passed through operator tiling. The operator tiling structure contains the `Mc2InitTiling` and `Mc2CcTiling` parameters.
- The operator prototype must be declared as an MC² operator through the `MC2().HcclGroup` API, and an attribute specifying the communicator name must be set.
- Direct kernel function call through `<<<>>>` is not supported. The operator must be called through the single-operator API.
- Atlas A2 products, Atlas A3 products, and Ascend 950PR&950DT products are supported.

### Mode 2 (Computation and Communication Delivered Separately Through Their Respective Kernel Launch)

On the host, the user prepares communication resources through the MC² built-in API and delivers the communication server separately to one task stream. On the AI Core side, the communication client kernel is delivered directly to another task stream through the `<<<>>>` kernel function call operator. The two task streams use the same communication resource context `ccResCtx`. The host passes it to [Mc2CcKernelLaunch](https://gitcode.com/cann/asc-devkit/blob/master/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_MC2/Mc2CcKernelLaunch.md) to start the communication server, and the kernel side passes it to `Hccl::InitV2` to access the communication resources.

The main features of this mode are as follows:

- The `<<<>>>` programming mode is supported. The computation kernel and the communication server are delivered separately, and the overlap of communication and computation is precisely orchestrated by the user based on data dependencies.
- Communication parameters are provided on the host through API call. Configuration and resource request are completed by the `Mc2GetCcArgs`, `Mc2SetCc*` series APIs, and `Mc2AcquireCcResCtx`.
- There is no dependency on the operator project, operator prototype, or tiling framework. The host-side and kernel-side code can be written in the same source file.
- Only Ascend 950PR&950DT products are supported. The communication server can be AICPU_TS or CCU.

### Comparison and Selection

The main differences between the two development modes are described in [Table 1](#tab-mc2-dev-modes).

**Table 1** Comparison of the two MC² development modes<a id="tab-mc2-dev-modes"></a>

| Comparison Item | Mode 1 | Mode 2 |
| --- | --- | --- |
| Delivery mode | Computation and communication share a single Kernel Launch | Computation and communication are delivered separately through their respective Kernel Launch |
| Programming entry | Custom operator project + single-operator API call | MC² built-in API + `<<<>>>` direct kernel function call |
| `<<<>>>` programming mode | Not supported | Supported |
| Communication resource preparation | Requested by the framework based on tiling information | Requested by the user through `Mc2AcquireCcResCtx` |
| Communication server startup | Expanded by the framework during operator delivery | Started by the user through `Mc2CcKernelLaunch` |
| Communication parameter passing | Passed through operator tiling | Configured through host-side API call |
| Product support | Atlas A2 products, Atlas A3 products, Ascend 950PR&950DT products | Ascend 950PR&950DT products |

Advantages and disadvantages of mode 1:

- Advantages: It is delivered as a standard custom operator project, integrating the operator prototype, tiling, and kernel, and can be directly called by upper layers through the single-operator API. Communication resource request and communication server expansion are handled uniformly by the framework, so the user code only needs to focus on communication task orchestration. It covers Atlas A2 products, Atlas A3 products, and Ascend 950PR&950DT products, and existing products can be directly reused.
- Disadvantages: Direct kernel function call through `<<<>>>` is not supported, which limits the operator scheduling method. The operator project, operator prototype, and tiling framework must be followed, resulting in higher development and joint debugging costs. Communication parameters are passed through tiling, so adjusting the communication configuration requires modifying both the host-side tiling and the kernel-side value retrieval.

Advantages and disadvantages of mode 2:

- Advantages: Direct kernel function call through `<<<>>>` is supported. The host can directly control the task stream, communication engine, and communication algorithm, making parameter debugging more direct. The operator project, operator prototype, and tiling are not required, and the host-side and kernel-side code can run when written in the same source file. The computation kernel and the communication server are delivered separately to different task streams, and the overlap of communication and computation is precisely orchestrated by the user based on data dependencies.
- Disadvantages: Only Ascend 950PR&950DT products are supported, and it cannot directly run on Atlas A2 products or Atlas A3 products. The user must prepare the communication resource context, start the communication server, and ensure the synchronization order and resource lifecycle of the two task streams. The operator delivery form differs from mode 1, so the operator project of mode 1 cannot be directly reused.

Selection recommendations:

1. Select mode 1 when the operator needs to be delivered as a custom operator, called by the single-operator API or framework, or developed on Atlas A2 products or Atlas A3 products.
2. Select mode 2 when direct call development through `<<<>>>` is required on Ascend 950PR&950DT products, or when fine-grained control over the task stream and communication algorithm is required.
3. When the same operator needs to be delivered across multiple product generations, the mode 2 implementation cannot be directly migrated to Atlas A2 products or Atlas A3 products. The operator project should be reorganized according to mode 1.

## General Constraints

- The number of ranks in a communicator must be greater than 1. A single-device environment supports only compilation verification. Actual multi-rank communication execution requires at least two NPUs.
- The communication result must be confirmed through `Wait` before it is read. Before communication completion, the communication source data must not be overwritten, and the communication destination buffer must not be reused in advance.
- For the multiple AI Core kernels participating in communication, the communication call order, `Wait` count, inter-core synchronization, and `Finalize` timing must be consistent.
- Multiple communication tasks executed concurrently in the same communicator must not share the same notify.
- The total call count of all **Prepare** APIs in a communicator must not exceed 63. When the communication server is CCU, the maximum communication data volume between any two devices in a single communication task must not exceed 256 MB.
- The overlap of communication and computation depends on data partitioning. For each partitioned data block, a complete data dependency must be established for "source data ready, communication submitted, communication completed, result consumed, buffer reused".
