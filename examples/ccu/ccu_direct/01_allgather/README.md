# CCU Direct AllGather样例

## 概述

本样例展示如何基于HCCL通信域和CCU数据面接口，以直调`<<<>>>`方式实现AllGather。

所有rank的输入按rank顺序拼接，每个rank都得到一份完整的数据。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.1.0 |
| Ascend 960DT系列产品 | >= CANN 9.3.0 |

## 目录结构介绍

```text
01_allgather/
├── CMakeLists.txt    // 编译工程文件
├── README.md         // 中文样例说明
├── README_en.md      // 英文样例说明
├── run.sh            // 一键构建运行脚本
├── main.asc          // Host侧流程和CCU AllGather Kernel直调入口
└── ccu_allgather_kernel.h // CCU AllGather Kernel侧实现
```

## 样例描述

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | HCCL通信域内CCU AllGather |
| 调用方式 | CCU Kernel直调`<<<>>>` |
| 数据类型 | FP32 |
| 单rank输入规模 | `rankSize`个FP32元素 |
| 输出规模 | `rankSize * rankSize`个FP32元素 |
| 支持rank数 | 不超过`CCU_MAX_RANK_SIZE`，当前样例中为16 |

### 实现流程

1. 初始化ACL和HCCL通信域，获取当前环境中的NPU数量。
2. 每个Device创建一个rank，并初始化输入Buffer。
3. 基于HCCL通信域申请CCU Channel和CCU实例资源。
4. 通过`HcommCcuGetMemToken`获取输入内存Token，并准备CCU任务参数。
5. 通过`CcuAllGatherMesh1DMem2MemKernel<<<schd, insHandle, stream>>>`直调CCU Kernel。
6. 同步Stream后将结果拷贝回Host侧并打印。
7. 销毁HCCL通信域、Stream和Device侧内存。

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

  等价的手动命令为（在Ascend 960DT系列产品上构建时把架构替换为`dav-9201`，`bash run.sh`可通过环境变量`CMAKE_ASC_ARCHITECTURES=dav-9201`覆盖默认值）：

  ```bash
  mkdir -p build
  cd build
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  cmake --build . -j$(nproc)
  cd ..
  exec build/ccu_allgather
  ```

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510`/`dav-9201` | 分别对应Ascend 950PR&950DT系列产品/Ascend 960DT系列产品，默认值为`dav-3510` |

- 执行结果

  两卡场景下，运行成功后终端输出类似以下信息：

  ```text
  Found 2 NPU device(s) available
  rankId: 0, input: [ 0 0 ]
  rankId: 1, input: [ 1 1 ]
  rankId: 0, recvBuf: [ 0 0 1 1 ]
  rankId: 1, recvBuf: [ 0 0 1 1 ]
  ```

  每个rank的`recvBuf`均包含所有rank输入，表示样例执行成功。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- 运行前必须设置`HCCL_OP_EXPANSION_MODE=CCU_SCHED`。
- 当前样例会使用环境中可见的全部NPU设备，设备数量不能超过`CCU_MAX_RANK_SIZE`。
