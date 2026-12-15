# CCU Direct AllToAllVC样例

## 概述

本样例展示如何基于HCCL通信域和CCU数据面接口，以直调`<<<>>>`方式实现基于count matrix的AllToAllVC。

每个rank向各对端发送的数据量由count matrix指定，收到的数据段按源rank顺序拼接成输出。count matrix的
`(src, dst)`元素表示rank `src`向rank `dst`发送的元素个数。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.1.0 |
| Ascend 960DT系列产品 | >= CANN 9.3.0 |

## 目录结构介绍

```text
07_all_to_all_vc
├── CMakeLists.txt    // 编译工程文件
├── README.md         // 中文样例说明
├── README_en.md      // 英文样例说明
├── run.sh            // 一键构建运行脚本
├── main.asc          // Host侧流程
└── ccu_all_to_all_vc_kernel.h // Kernel侧实现
```

## 样例描述

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | HCCL通信域内CCU AllToAllVC |
| 调用方式 | CCU Kernel直调`<<<>>>` |
| 数据类型 | FP32 |
| count matrix | `rankSize * rankSize`，`count(src, dst) = src + dst + 1` |
| 单peer数据块 | 不超过256 MiB |
| 支持rank数 | 不超过`CCU_MAX_RANK_SIZE`，当前样例中为16 |

### 实现流程

1. 初始化ACL和HCCL通信域，获取当前环境中的NPU数量。
2. 每个Device创建一个rank，从count matrix的本rank行计算`sendCounts/sendDispls`，从本rank列计算
   `recvCounts/recvDispls`，并将输入元素按目标peer分段初始化。
3. 单rank场景退化为本地拷贝；多rank场景基于HCCL通信域申请CCU Channel和CCU实例资源。
4. 组装`ccu_kernel_arg`指向的结构体，携带`sendBytes/sendOffsets/recvOffsets`等动态参数。
5. 通过`CcuAllToAllVCMesh1DKernel<<<schd, instanceHandle, stream>>>`直调CCU Kernel。
6. Kernel内先通过`ccu::write_variable_with_notify`向各peer发布已加上接收偏移的output地址，并通过
   `ccu::notify_wait`等待所有地址就绪；随后本地数据块用`ccu::local_copy`完成，远端数据块用
   `ccu::write`写入，并等待全部传输完成。
7. 同步Stream后将结果拷贝回Host侧，按源rank逐块校验，打印`PASS`或`FAIL`。
8. 销毁HCCL通信域、Stream和Device侧内存。

## 编译运行

在本样例根目录下执行如下步骤，编译并运行样例。本样例仅支持NPU运行模式。

- 配置环境变量

  请根据当前环境上CANN开发套件包的安装方式配置开发环境，并开启CCU调度模式。

  ```bash
  source ${install_path}/cann/set_env.sh
  export HCCL_OP_EXPANSION_MODE=CCU_SCHED
  ```

  > **说明：** `${install_path}`为CANN包安装目录，未指定安装目录时默认安装至`/usr/local/Ascend`。

- 样例执行

  在本样例目录下执行如下命令。

  ```bash
  bash run.sh
  ```

  `run.sh`会完成CMake配置、编译并运行样例。

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510`/`dav-9201` | 分别对应Ascend 950PR&950DT系列产品/Ascend 960DT系列产品，默认值为`dav-3510` |

- 执行结果

  两卡场景下，`count(src, dst) = src + dst + 1`时运行成功后终端会输出类似以下信息：

  ```text
  Found 2 NPU device(s) available
  rankId: 0, output: [ 0 1000 1001 ]
  rankId: 0 PASS
  rankId: 1, output: [ 100 101 1100 1101 1102 ]
  rankId: 1 PASS
  ```

  每个rank均输出`PASS`，表示样例执行成功。若任意rank输出`FAIL`，表示执行结果与预期不一致。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- 运行前必须设置`HCCL_OP_EXPANSION_MODE=CCU_SCHED`。
