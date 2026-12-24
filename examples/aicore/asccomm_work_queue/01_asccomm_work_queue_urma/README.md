# WORK QUEUE WRITE/READ样例

## 概述

本样例演示如何在AIV Kernel中直接向SQ提交WQE，完成多卡间的点对点单边通信。样例采用多rank
对称执行方式：每个rank向其余所有rank各执行一次`asccomm_work_queue::write_nbi`和一次
`asccomm_work_queue::write_value_nbi`，再从每个peer的send区执行一次`asccomm_work_queue::read_nbi`，
并对每个peer的reduce源区执行一次`asccomm_work_queue::read_reduce_nbi`（uint32按元素SUM归约），
逐peer通过`asccomm_work_queue::drain`等待对应WQE完成。Host侧准备通信域、注册内存并建立URMA
Channel，数据面执行期间不需要Host逐次参与；各rank随后校验收到与读回的数据，主进程最后汇总
所有rank的执行结果。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.3.0 |
| Ascend 960DT系列产品 | >= CANN 9.3.0 |

## 目录结构介绍

```text
01_asccomm_work_queue_urma
├── CMakeLists.txt          // 编译工程文件
├── asccomm_work_queue.asc  // Host侧资源准备、AIV Kernel侧asccomm_work_queue调用与共享定义
├── README.md               // 中文样例说明
└── README_en.md            // 英文样例说明
```

## 样例描述

### 功能说明

每个rank把本端一段数据写入其余所有rank的接收槽位，并向独立的marker地址写入一个标识值；同时
从每个peer的send区读回一段数据到本地read结果槽，并把每个peer的reduce源区按uint32元素归约
到本地reduce结果槽（槽内先由Host填好初值，归约结果为初值与源数据按算子计算的结果）。Kernel侧
用`asccomm_peer<COMM_PROTOCOL_UB_CTP>`和`asccomm_work_queue<COMM_PROTOCOL_UB_CTP>`直接构造并提交WQE：
每个peer按启动参数选定的mode依次调用`write_nbi`（搬运256字节数据）、`write_value_nbi`（写入
8字节marker）、`read_nbi`（读回256字节）与`read_reduce_nbi`（归约64个uint32元素，算子由
`--reduce-op`选择SUM/MAX/MIN），随后调用`drain`等待本peer全部WQE完成。所有rank的WQE落地后，
各rank按mode校验收到的数据槽、marker，以及本地read/reduce结果槽是否与约定值一致。

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | 全体rank两两互读互写的多对多点对点通信 |
| 通信协议 | `COMM_PROTOCOL_UB_CTP` |
| 通信引擎 | `COMM_ENGINE_AIV` |
| 调用方式 | AIV Kernel内`asccomm_work_queue::write_nbi`/`write_value_nbi`/`read_nbi`/`read_reduce_nbi`/`drain` |
| 测试模式 | `write`、`write_value`、`read`、`read_reduce`单接口模式与`all`全接口模式（默认） |
| 可配置项 | 归约算子（`--reduce-op`），仅对含归约接口的mode有意义，默认`sum` |
| 数据校验 | 按mode校验来自所有peer的数据槽与marker，以及本地read/reduce结果槽 |
| 支持rank数 | 2至16，且不超过本机可用NPU数量 |

### 实现流程

1. 可执行文件直接拉起全部rank进程（进程内fork，参见`examples/aicore/utils/process_manager.h`）；
   rank间通过命令行指定的TCP控制通道（`examples/aicore/utils/rank_sync.h`）交换root info并
   创建通信域。
2. 各rank准备待发送数据、reduce源区数据与reduce结果槽初值，注册通信内存，并为每个peer构造
   `COMM_PROTOCOL_UB_CTP`的Channel描述后建立Channel。
3. 各rank把全部work queue handle写入一张device侧表，并按peer下发context：本端buffer地址、远端
   数据槽地址、远端marker地址与marker值，以及read/read_reduce的远端源地址与本地结果槽地址。
4. 全体建链完成后下发kernel，Kernel侧按mode逐个peer调用`write_nbi`、`write_value_nbi`、
   `read_nbi`与`read_reduce_nbi`，并用`drain`等待完成。
5. 各rank回读通信buffer，校验所有peer写入的数据槽与marker，以及本地read/reduce结果槽，主进程
   汇总所有rank的执行结果。

## 编译运行

在本样例根目录下执行如下步骤，编译并运行样例。本样例仅支持NPU运行模式。

- 配置环境变量

  样例编译时使用已安装到CANN目录的asc-comm头文件。若尚未安装，先在仓库根目录生成并安装开发验证
  run包，参数说明参见[`docs/zh/compilation/build_and_test.md`](../../../../docs/zh/compilation/build_and_test.md)：

  ```bash
  bash build.sh --pkg
  ./build_out/cann-asc-comm_9.3.0_linux-<arch>.run --full
  ```

  然后加载CANN环境变量：

  ```bash
  source ${install_path}/cann/set_env.sh
  ```

  > **说明：** `${install_path}`为CANN包安装目录，未指定安装目录时默认安装至`/usr/local/Ascend`。

- 样例执行

  在本样例目录下执行如下命令。可执行文件内部fork出全部rank进程，直接运行即可。除必选的
  控制通道地址与rank数外，可通过可选的mode参数选择测试的接口：

  默认显式调用`drain`。配置CMake时加入`-DASCCOMM_EXAMPLE_AUTO_POLL_CQ=ON`，可让批尾内联写在敲SQ门铃后等待两笔写完成。两种模式都校验各peer的数据和marker。

  ```bash
  mkdir -p build
  cd build
  # 在Ascend 960DT系列产品上编译时，将下方命令中的dav-3510替换为dav-9201。
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  # 默认跑全部接口（mode=all）
  ./asccomm_work_queue tcp://127.0.0.1:29627 <rank_num>
  # 只测read_reduce，MAX归约
  ./asccomm_work_queue tcp://127.0.0.1:29627 <rank_num> read_reduce --reduce-op max
  ```

- 启动参数说明

  | 参数 | 默认值 | 说明 |
  | --- | --- | --- |
  | `<ip:port>` | 无默认 | rank 0监听的控制通道地址（`tcp://ip:port`格式），用于root info交换与Host侧barrier；并行运行多个实例时错开端口 |
  | `<rank_num>` | 无默认 | 启动的rank数量，取值范围`2-16`，不能超过本机可用NPU数量 |
  | `[mode]` | `all` | 测试的接口类型，取值`write`/`write_value`/`read`/`read_reduce`/`all`；无法识别的mode会直接报错，不会静默回退 |
  | `--reduce-op` | `sum` | `read_reduce_nbi`使用的归约算子，取值`sum`/`max`/`min`；仅对含归约接口的mode有意义，显式传入却配非归约mode会直接报错 |

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu`（默认） | 运行模式，本样例仅支持NPU运行 |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` / `dav-9201` | Ascend 950PR&950DT系列产品使用`dav-3510`（默认），Ascend 960DT系列产品使用`dav-9201`。 |
  | `ASCCOMM_EXAMPLE_AUTO_POLL_CQ` | `OFF`（默认）、`ON` | `OFF`：批尾发布后显式调用`drain()`。`ON`：批尾内联写在敲SQ门铃后轮询数据写和marker写的完成状态。 |

- 执行结果

  2卡运行成功时，每个rank输出校验通过信息，主进程最终输出：

  ```text
  [rank 0] asccomm_work_queue mode=all verified for 1 peer(s) | PASS
  [rank 1] asccomm_work_queue mode=all verified for 1 peer(s) | PASS
  RESULT | Example=asccomm_work_queue Mode=all | Status=PASS
  ```

  PASS行中的mode为本次实际执行并校验通过的接口模式。主进程输出`Status=FAIL`或任一rank报错时，
  表示本次work queue读写、归约或数据校验未通过。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- rank数量不能超过本机可用NPU数量，且运行用户需具备设备访问权限。
- 样例仅支持单机多卡运行，不支持跨节点多机运行。
- 编译依赖CANN ASC CMake能力，并在链接阶段依赖CANN `hcomm`库。

## 队列调用流程

内核按 peer 从通道表构造 SIMD 队列，再调用 set_wqe_buff(wqe_buf, EVENT_ID0) 绑定 128 字节的 WQE 暂存区。提交数据 WRITE 和一个内联的 64 位标记后，调用 drain，再处理下一个 peer。

[write_nbi](../../../../docs/zh/api/aicore/asccomm_work_queue/write_nbi.md)
