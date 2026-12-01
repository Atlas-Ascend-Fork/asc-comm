# 重执行特性

为避免执行通信任务的环境中硬件闪断导致通信中断，通算融合算子可通过配置编译宏与环境变量，开启重执行能力。通算融合算子开启重执行后，AI CPU在检测到环境异常时，通过下图示意的机制，通知AI Core重新下发通信任务，避免由于硬件闪断造成的通信中断，提升通信稳定性。

## 产品支持情况

当前，通算融合算子的重执行能力在不同产品的支持情况如下：

<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：不支持
<!-- end id1 -->

<!-- npu="A3" id2 -->
- Atlas A3系列产品：支持
<!-- end id2 -->

<!-- npu="910b" id3 -->
- Atlas A2系列产品：不支持
<!-- end id3 -->

<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4 -->

<!-- npu="910" id5 -->
- Atlas训练系列产品：不支持
<!-- end id5 -->

<!-- npu="310p" id6 -->
- Atlas推理系列产品：不支持
<!-- end id6 -->

## 开启重执行

通信任务的重执行机制如下图所示：

![](figures/comm_reexec.png "通信任务重执行机制")

开启重执行的条件如下：

- 通算融合算子的输出内存地址和输入内存地址不相同。
- 通算融合算子仅存在Server间通信（Server为计算节点，通常是8卡或16卡的昇腾NPU设备组成的服务器形态的统称）。

- 算子编译时，配置编译宏AICORE\_EXCEPTION\_RESTART，如下所示。具体的编译宏配置阶段和方式请参考《Ascend C算子开发指南（计算类）》中的“[编程指南 > Aclnn算子工程化开发 > 编译部署](https://gitcode.com/cann/asc-devkit/blob/master/docs/zh/guide/programming_guide/advanced_programming/aclnn_operator_development/compilation_and_deployment/basic_process.md#%E8%87%AA%E5%AE%9A%E4%B9%89%E7%BC%96%E8%AF%91%E9%80%89%E9%A1%B9%E8%BF%9B%E9%98%B6)”。

    ```cmake
    add_ops_compile_options(ALL OPTIONS -DAICORE_EXCEPTION_RESTART)
    ```

- 配置HCCL重执行环境变量HCCL\_OP\_RETRY\_ENABLE，开启重执行的检测和上报能力，该环境变量的说明请参考[HCCL\_OP\_RETRY\_ENABLE](https://gitcode.com/cann/hccl/blob/master/docs/zh/user_guide/hccl_env/HCCL_OP_RETRY_ENABLE.md)。请在算子执行前设置该环境变量，具体配置如下：

    ```bash
    # Server间L1需配置为1，不支持跨超节点，L2配置为0。
    export HCCL_OP_RETRY_ENABLE="L1:1,L2:0"
    ```

    注意，开启重执行后，若AI Core第一次下发通信任务后通信中断，默认只重执行一次。若需修改重执行次数或重传间隔时间，请参考[HCCL\_OP\_RETRY\_PARAMS](https://gitcode.com/cann/hccl/blob/master/docs/zh/user_guide/hccl_env/HCCL_OP_RETRY_PARAMS.md)。
