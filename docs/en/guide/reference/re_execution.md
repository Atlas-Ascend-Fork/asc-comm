# Re-execution Feature

<!-- md-trans-meta sourceCommit=9c21ba612fe0a349a6578aed7d4b0626e8e36cdf translatedAt=2026-12-22T07:38:26.678Z pushedAt=2026-12-23T09:31:28.297Z nl=2 -->

To avoid communication interruption caused by transient hardware faults in the environment where communication tasks are executed, the MC² operator can enable the re-execution capability by configuring compilation macros and environment variables. After enabling re-execution for the MC² operator, when the AI CPU detects an environment exception, it notifies the AI Core to deliver the communication task again through the mechanism shown in the figure below, thereby avoiding communication interruption caused by transient hardware faults and improving communication stability.

## Supported Products

Currently, the support status of the re-execution capability of the MC² operator on different products is as follows:

<!-- npu="950" id1 -->
- Ascend 950PR&950DT products: Not supported
<!-- end id1 -->

<!-- npu="A3" id2 -->
- Atlas A3 products: Supported
<!-- end id2 -->

<!-- npu="910b" id3 -->
- Atlas A2 products: Not supported
<!-- end id3 -->

<!-- npu="310b" id4 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id4 -->

<!-- npu="910" id5 -->
- Atlas training products: Not supported
<!-- end id5 -->

<!-- npu="310p" id6 -->
- Atlas inference products: Not supported
<!-- end id6 -->

## Enabling Re-execution

The re-execution mechanism of the communication task is shown in the following figure:

![](figures/comm_reexec.png "Communication task re-execution mechanism")

The conditions for enabling re-execution are as follows:

- The output memory address of the MC² operator is different from the input memory address.
- The MC² operator only involves inter-server communication (a server is a computing node, generally referring to a server form composed of 8-device or 16-device Ascend NPU devices).

- When compiling the operator, configure the compilation macro **AICORE\_EXCEPTION\_RESTART**, as shown below. For the specific compilation macro configuration stage and method, see "[Programming Guide > Aclnn Operator Engineering Development > Compilation and Deployment](https://gitcode.com/cann/asc-devkit/blob/9.3.0/docs/en/guide/programming_guide/advanced_programming/aclnn_operator_development/compilation_and_deployment/basic_process.md#%E8%87%AA%E5%AE%9A%E4%B9%89%E7%BC%96%E8%AF%91%E9%80%89%E9%A1%B9%E8%BF%9B%E9%98%B6)" in *Ascend C Operator Development Guide (Computing)*.

    ```cmake
    add_ops_compile_options(ALL OPTIONS -DAICORE_EXCEPTION_RESTART)
    ```

- Configure the HCCL re-execution environment variable **HCCL\_OP\_RETRY\_ENABLE** to enable the detection and reporting capability of re-execution. For the description of this environment variable, see [HCCL\_OP\_RETRY\_ENABLE](https://gitcode.com/cann/hccl/blob/9.3.0/docs/en/user_guide/hccl_env/HCCL_OP_RETRY_ENABLE.md). Set this environment variable before operator execution. The specific configuration is as follows:

    ```bash
    # L1 between servers must be set to 1, cross-supernode is not supported, and L2 is set to 0.
    export HCCL_OP_RETRY_ENABLE="L1:1,L2:0"
    ```

    Note that after enabling re-execution, if communication is interrupted after the AI Core delivers the communication task for the first time, re-execution is performed only once by default. To modify the number of re-executions or the retransmission interval, see [HCCL\_OP\_RETRY\_PARAMS](https://gitcode.com/cann/hccl/blob/9.3.0/docs/en/user_guide/hccl_env/HCCL_OP_RETRY_PARAMS.md).
