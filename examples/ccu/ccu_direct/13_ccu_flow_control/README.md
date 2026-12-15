# CCU Direct流程控制样例

## 概述

本样例展示CCU数据面的流程控制接口，覆盖四个应用场景：软件控制流宏、config-based硬件Loop、
call_func函数块与variable间比较。样例固定使用2个rank，每个rank输入4个FP32元素，通过编译参数`SCENARIO_NUM`选择样例场景。

- 场景1以各代码路径的bit置位验证软件控制流宏：`CCU_DO`+`CCU_WHILE`循环1遍置0b0001、独立`CCU_WHILE`循环1遍置0b0010、
  独立`CCU_IF`走true分支置0b0100、`CCU_IF`+`CCU_ELSE`走else分支置0b1000；四条路径全部按预期执行时
  `result == 0b1111`，回写output首8字节由host按位精确校验，任一路径失配则校验FAIL。
  同时演示`event_record("tag", mask)`/`event_wait("tag", mask)`的local_notify重载（同die跨kernel同步）。
- 场景2调用config-based形态的`ccu::loop`/`ccu::loop_group`（`ccu_loop_config`/`ccu_loop_group_config`
  编译期固化迭代参数），循环体为仅含本地搬运与等待的无入参lambda。
- 场景3调用`ccu::call_func`带参函数块：源/目的地址与token、长度共5个variable入参传入，函数块内
  自建address/ccu_buffer/event资源，封装"经CCU Buffer中转的两段搬运"，首次调用合成函数块，
  指令只生成一份。
- 场景4演示Ascend 960DT系列产品独有的variable间比较：`CCU_IF(var >= var)`的比较双方均为
  variable，运行期取自寄存器值；顺带覆盖960DT独有的移位（`<<`）与按位或（`|=`）运算符。
  真分支置0b11后左移两位，假分支走else按位或补低位，全部按预期时`result == 0b1111`，
  回写output首8字节由host按位精确校验。仅`dav-9201`架构支持，其他架构构建下
  运行本场景时入口直接打屏`test skip!`并退出（不执行用例）。

rank之间通过Channel交换输出地址和Token，并在Kernel结束前同步远端写入完成；场景2/3使用Event跟踪
搬运完成状态。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.1.0 |
| Ascend 960DT系列产品 | >= CANN 9.3.0 |

## 目录结构介绍

```text
13_ccu_flow_control
├── CMakeLists.txt        // 编译工程文件
├── README.md             // 中文样例说明
├── README_en.md          // 英文样例说明
├── run.sh                // 一键构建运行脚本
├── main.asc              // Host侧流程
└── ccu_flow_control_kernel.h // Kernel侧实现
```

## 样例描述

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | HCCL通信域内CCU流程控制 |
| 调用方式 | CCU Kernel直调`<<<>>>` |
| 应用场景 | 通过编译参数`SCENARIO_NUM`选择，取值1~4 |
| 数据类型 | FP32 |
| 单rank输入规模 | 4个FP32元素 |
| 支持rank数 | 固定2个 |

### 实现流程

1. 初始化ACL和HCCL通信域，固定创建2个rank。
2. rank0输入初始化为`[1, 2, 3, 4]`，rank1输入初始化为`[5, 6, 7, 8]`。
3. 基于HCCL通信域申请CCU Channel和CCU实例资源。
4. 通过`HcommCcuGetMemToken`获取输入和输出内存Token，并准备CCU任务参数。
5. 通过`CcuFlowControlKernel<<<schd, insHandle, stream>>>`直调CCU Kernel。
6. Kernel内先交换输出地址和Token，再按`SCENARIO_NUM`编译出的场景执行软件控制流宏、
   config-based硬件Loop、call_func函数块或variable间比较，使用Event跟踪搬运完成状态并同步远端写入。
7. 同步Stream后将结果拷贝回Host侧，按场景预期校验并打印`PASS`或`FAIL`。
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

  在本样例目录下执行如下命令。将`SCENARIO_NUM`分别设置为`1`~`4`可以编译并运行四个应用场景；场景4须同时设置
  `CMAKE_ASC_ARCHITECTURES=dav-9201`，例如`CMAKE_ASC_ARCHITECTURES=dav-9201 SCENARIO_NUM=4 bash run.sh`。

  ```bash
  SCENARIO_NUM=1 bash run.sh
  ```

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510`/`dav-9201` | 分别对应Ascend 950PR&950DT系列产品/Ascend 960DT系列产品，默认值为`dav-3510` |
  | `SCENARIO_NUM` | `1`~`4` | 应用场景：1软件控制流宏+local_notify、2config-based硬件Loop、3call_func函数块、4variable间比较（仅`dav-9201`），默认为`1` |

- 执行结果

  rank0输入为`[1, 2, 3, 4]`，rank1输入为`[5, 6, 7, 8]`，四个场景的预期输出如下：

  | 场景 | 接口 | rank0输出 | rank1输出 |
  | --- | --- | --- | --- |
  | 1 | 软件控制流宏 + `local_notify` | output首8字节为`0b1111` | output首8字节为`0b1111` |
  | 2 | config-based `loop`/`loop_group` | `[1, 2, 3, 4]` | `[5, 6, 7, 8]` |
  | 3 | `call_func`带参函数块 | `[1, 2, 3, 4]` | `[5, 6, 7, 8]` |
  | 4 | variable间比较 `CCU_IF(var >= var)`（含`<<`与`|=`） | output首8字节为`0b1111` | output首8字节为`0b1111` |

  每个rank都会输出`PASS`。若任意rank输出`FAIL`，说明校验结果与预期不一致。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- 运行前必须设置`HCCL_OP_EXPANSION_MODE=CCU_SCHED`。
