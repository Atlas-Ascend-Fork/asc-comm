# CCU Direct Add + AllGather样例

## 概述

本样例展示如何先通过AICore vector kernel执行Add计算，再以计算结果作为输入，通过CCU以直调`<<<>>>`
方式执行AllGather通信。

每个rank先对本地输入逐元素加上标量1.0，各rank的计算结果再按rank顺序拼接，每个rank
都得到一份完整的数据。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.1.0 |
| Ascend 960DT系列产品 | >= CANN 9.3.0 |

## 目录结构介绍

```text
12_add_allgather
├── CMakeLists.txt    // 编译工程文件
├── README.md         // 中文样例说明
├── README_en.md      // 英文样例说明
├── run.sh            // 一键构建运行脚本
├── main.asc          // Host侧流程
├── vector_add_allgather_kernel.h // Vector Add Kernel侧实现
└── ccu_add_allgather_kernel.h // CCU AllGather Kernel侧实现
```

## 样例描述

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | HCCL通信域内CCU AllGather |
| 调用方式 | AICore Kernel直调`<<<>>>`，CCU Kernel直调`<<<>>>` |
| 数据类型 | FP32 |
| 单rank输入规模 | 256个FP32元素 |
| Add输出规模 | 256个FP32元素 |
| AllGather输出规模 | `rankSize * 256`个FP32元素 |
| 支持rank数 | 不超过`CCU_MAX_RANK_SIZE`，当前样例中为16 |

### 实现流程

1. 初始化ACL和HCCL通信域，获取当前环境中的NPU数量。
2. 每个Device创建一个rank，并初始化输入Buffer。
3. 基于HCCL通信域申请CCU Channel、CCU实例、CCU变量和CCU事件资源。
4. 通过`vector_add<<<1, nullptr, streamAiv>>>`直调AICore vector kernel，生成本地计算结果。
5. 通过`HcommCcuGetMemToken`获取`computeBuf`内存Token，并准备CCU任务参数。
6. 通过`CcuAllGatherMesh1DMem2MemKernel<<<schd, insHandle, streamCcu>>>`直调CCU Kernel完成AllGather。
7. 同步AIV和CCU Stream后将`recvBuf`拷贝回Host侧并打印。
8. 销毁HCCL通信域、Stream和Device侧内存。

## 编译运行

在本样例根目录下执行如下步骤，编译并运行样例。本样例仅支持NPU运行模式。

- 配置环境变量

  请根据当前环境上CANN开发套件包的安装方式配置环境变量，并开启CCU调度模式。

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

  等价的手动命令为：

  ```bash
  mkdir -p build
  cd build
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  cmake --build . -j$(nproc)
  cd ..
  exec build/ccu_add_allgather
  ```

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu`（默认） | 运行模式，本样例仅支持NPU运行 |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510`/`dav-9201` | 分别对应Ascend 950PR&950DT系列产品/Ascend 960DT系列产品，默认值为`dav-3510` |

- 执行结果

  两卡场景下，rank `d`的输入元素初始化为`d + 1`。运行成功后终端会输出类似以下信息：

  ```text
  Found 2 NPU device(s) available
  rankId: 0, input: [ 1 1 1 ... ]
  rankId: 1, input: [ 2 2 2 ... ]
  rankId: 0, recvBuf: [ 2 2 2 ... 3 3 3 ... ]
  rankId: 1, recvBuf: [ 2 2 2 ... 3 3 3 ... ]
  ```

  每个rank的`recvBuf`均包含所有rank执行AICore Add后的结果，表示样例执行成功。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- 运行前必须设置`HCCL_OP_EXPANSION_MODE=CCU_SCHED`。
- 当前样例会使用环境中可见的全部NPU设备，设备数量不能超过`CCU_MAX_RANK_SIZE`。
