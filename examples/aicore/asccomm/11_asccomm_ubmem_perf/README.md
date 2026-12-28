# CommRW UB_MEM读写性能样例

## 概述

本样例通过HCCL Resource API建立UB_MEM通道，获取对端HCCL Buffer地址，使用AIV上的MTE搬运跨卡数据，测量不同数据量和block数下的读写时延与带宽。

样例支持单机两卡和跨机两卡两种运行方式：单机模式下可执行文件内部fork出rank 0和rank 1，分别使用Device 0和Device 1；跨机模式下两台机器各启动一个rank进程，分别指定本机Device ID（例如均为Device 0）。两个rank之间需要有可用的`COMM_PROTOCOL_UB_MEM`链路。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.3.0 |

## 目录结构介绍

```text
11_asccomm_ubmem_perf
├── CMakeLists.txt          // 编译工程文件
├── ubmem_perf.asc          // Host侧资源初始化、测试执行和结果输出
├── ubmem_perf_kernel.cpp   // AIV侧数据搬运与计时
├── ubmem_perf_def.h        // Host与Kernel共享定义
├── README.md               // 中文样例说明
└── README_en.md            // 英文样例说明
```

## 样例描述

### 功能说明

| `--test-type` | 操作 | 数据流向 | 校验方 |
| --- | --- | --- | --- |
| `read` | rank 0读取rank 1的数据 | rank 1 → rank 0 | rank 0校验`local_buf` |
| `write` | rank 0向rank 1写入数据 | rank 0 → rank 1 | rank 1校验本卡HCCL Buffer目的区 |
| `bi_read` | 两个rank分别读取对端数据 | rank 0 ↔ rank 1 | 各rank校验本卡`local_buf` |
| `bi_write` | 两个rank分别向对端写入数据 | rank 0 ↔ rank 1 | 各rank校验本卡HCCL Buffer目的区 |
| `all` | 依次执行以上四种测试（默认） | — | 同上述各类型 |

### 数据搬运方式

每个block每轮搬运`DataSize`字节，block内按`--ub_size`指定的UB缓冲区大小切分tile，使用一个UB缓冲区执行GM → UB → GM搬运。`--ub_size`默认32 KiB，取值范围32B~256KiB。每个tile先等GM→UB完成，再写回GM，最后等写回完成。读操作从对端HCCL Buffer的源区读取数据到本地缓冲区，写操作从本地缓冲区写入对端HCCL Buffer的目的区。

每张卡将HCCL Buffer等分为容量相同的源区和目的区，单区容量取两卡可见本地与对端HCCL Buffer较小值的一半，并经控制通道交换后取最小值。另申请一块本地缓冲区`local_buf`：读操作时作为落点缓冲区，写操作时作为源数据缓冲区。

相邻block的起始地址间隔为`max(DataSize, 512 B)`，编号为`b`的block访问`[b × stride, b × stride + DataSize)`。如果间隔乘以block数超过单区容量，样例将跳过该配置；间隔中的填充字节不参与搬运、校验或带宽计算。

样例根据rank和地址生成源数据，pattern在每个32字节块内编码完整块号与rank，可校验块错位及方向错误。每组测试结束后，Host逐字节校验目的缓冲区中的有效数据；两卡校验均通过后才输出性能数据，任一rank校验失败则停止后续测试。

### 性能统计方法

每次启动Kernel时，所有block先执行`min(100, rounds)`轮预热，再通过`SyncAll`完成核间同步。随后各block使用`GetSystemCycle`记录`rounds`轮搬运的总耗时`Cycles`，不含预热、Host下发与校验时间。

Host取所有block中最大的`Cycles`，计算最慢block的平均单轮耗时（时延）和本方向有效带宽；每轮等待写回完成后再开始下一轮，该带宽为单buffer串行搬运方式下的有效带宽。Ascend 950系列产品的系统计数器频率为1 GHz。

```text
TotalSize (B) = DataSize × BlockDim
AvgCycles = Cycles / Rounds
SingleCoreTime (us) = AvgCycles / 1000
Bandwidth (GB/s) = TotalSize / SingleCoreTime / 1000
```

单向测试仅rank 0输出结果。双向测试中，每个rank单独报告本方向的带宽，不对两个方向求和。

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | `--test-type`选择单向（`read`/`write`，仅rank 0发起）或双向（`bi_read`/`bi_write`，两卡同时发起），`all`覆盖四者 |
| 调用方式 | HCCL Resource API创建UB_MEM通道 + AIV侧AscendC DataCopy |
| 测试类型 | `read`、`write`、`bi_read`、`bi_write` |
| 性能口径 | 单轮时延（`SingleCoreTime`）与有效带宽（`Bandwidth`），每轮等待写回完成后开始下一轮 |
| UB缓冲区 | 单缓冲区，大小由`--ub_size`配置，取值范围32B~256KiB |
| 支持rank数 | 2 |
| 部署形态 | 单机两卡/跨机两卡 |
| 数据规模 | `DataSize`为8B~256MB且`BlockDim × max(DataSize, 512 B)`不超过单区容量，默认8B~128KB |

## 编译运行

在本样例根目录下执行如下步骤，编译并运行样例。本样例仅支持NPU运行模式。

- 配置环境变量

  请根据当前环境上CANN开发套件包的[安装方式](../../../../docs/quick_start.md)配置环境变量。

  ```bash
  source ${install_path}/cann/set_env.sh
  ```

  > **说明：** `${install_path}`为CANN包安装目录，未指定安装目录时默认安装至`/usr/local/Ascend`。

- 单机两卡运行

  在本样例目录下执行如下命令。单机模式下可执行文件内部fork出rank 0和rank 1，分别使用Device 0和Device 1，直接运行即可：

  ```bash
  mkdir -p build
  cd build
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  cd ..
  ./build/ubmem_perf tcp://127.0.0.1:29627
  ./build/ubmem_perf tcp://127.0.0.1:29627 -t read,bi_write --block_dim 1,8,16 --exponent-range 10 20
  ./build/ubmem_perf tcp://127.0.0.1:29627 -t bi_read --block_dim 1,8,16 --exponent-range 15 24
  ```

- 跨机两卡运行

  两台机器各有一张NPU时，分别在两台机器上启动一个rank进程。`<tcp://ip:port>`统一指向rank 0所在机器，rank 0所在机器先启动，rank 1先启动会在重试后连接失败；两台机器需要传入相同的测量选项：

  ```bash
  # 机器A：rank 0，使用本机Device 0
  ./build/ubmem_perf tcp://<机器A_IP>:29627 2 0 0 -t all --block_dim 1,8,16 --exponent-range 10 20
  # 机器B：rank 1，使用本机Device 0
  ./build/ubmem_perf tcp://<机器A_IP>:29627 2 1 0 -t all --block_dim 1,8,16 --exponent-range 10 20
  ```

- 启动参数说明

  单机模式：

  ```bash
  ./build/ubmem_perf <tcp://ip:port> [options]
  ```

  跨机模式：

  ```bash
  ./build/ubmem_perf <tcp://ip:port> <rank_size> <rank> <device> [options]
  ```

  | 参数 | 默认值 | 说明 |
  | --- | --- | --- |
  | `<tcp://ip:port>` | 无默认 | rank 0监听的控制通道地址，用于root info交换与Host侧barrier；跨机时指向rank 0所在机器的IP和端口；并行运行多个实例时错开端口 |
  | `<rank_size>` | 无（仅跨机模式） | 全局rank总数，本样例固定为2 |
  | `<rank>` | 无（仅跨机模式） | 本进程的rank编号，取值为0或1 |
  | `<device>` | 无（仅跨机模式） | 本机Device ID，两台机器可以使用相同的Device ID |
  | `--exponent-range` | `3 17` | 单个block的数据量幂数范围（`DataSize` = 2^exp，含两端；支持3~28，默认3 17即8B~128KB） |
  | `--exponent` | 无 | 单个幂数（等价`--exponent-range exp exp`，只跑一档） |
  | `-t`/`--test-type` | `all` | 测哪些测试类型：`all`或`read`/`write`/`bi_read`/`bi_write`逗号分隔；`read`/`write`仅rank 0发起搬运，`bi_read`/`bi_write`两卡同时发起 |
  | `--block_dim` | `1` | 每个发起端的AIV核数，取值为1～64，多个值用逗号分隔。 |
  | `--ub_size` | `32768` | 单个UB缓冲区大小（字节），用于切分tile；取值范围32～262144 |
  | `--rounds` | `1000` | 每档计时轮数（warmup固定`min(100, rounds)`，不对外开放） |

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu`（默认） | 运行模式，本样例仅支持NPU运行 |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` | NPU架构，对应Ascend 950PR&950DT系列产品 |

- 执行结果

  日志顺序可能因多进程并发而不同，数值随环境变化。每个「测试类型 × 数据量 × block数」组合打一行`PERF_DATA`，其中`DataSize/B`是单个block的数据量，`UBBytes`是UB缓冲区字节数，`TotalSize/B`是一轮的总搬运量，`Direction`为`uni`或`bi`，例如：

  以下数值仅用于说明输出格式，不代表实测性能。

  ```text
  PERF_DATA | Rank=0 | API=read | DataSize/B=4096 | BlockDim=1 | UBBytes=32768 | TotalSize/B=4096 | Direction=uni | Rounds=1000 | Cycles=2100000 | AvgCycles=2100.0000 | SingleCoreTime/us=2.100000 | Bandwidth/GB/s=1.9505
  [rank 0] case=4096B op=read direction=uni block_dim=1 validation: PASS
  PERF_DATA | Rank=0 | API=write | DataSize/B=131072 | BlockDim=8 | UBBytes=32768 | TotalSize/B=1048576 | Direction=bi | Rounds=1000 | Cycles=31000000 | AvgCycles=31000.0000 | SingleCoreTime/us=31.000000 | Bandwidth/GB/s=33.8250
  [rank 0] case=131072B op=write direction=bi block_dim=8 validation: PASS
  RESULT | Example=ubmem_perf | Status=PASS
  ```

  只有产生`PERF_DATA`的rank才会在运行目录下写入`perf_data_rank<rank>.csv`。仅运行单向测试时，只有rank 0写入CSV。跨机模式下每个rank进程独立输出自己的日志、`PERF_DATA`和`RESULT`行；双向测试时两台机器的rank都会在各自工作目录下写CSV，需要分别收集。`RESULT`行为`PASS`且各档校验均`PASS`表示样例执行成功。

## 注意事项

- 运行样例总共需要2张NPU（单机两张或跨机每台一张）；单卡环境仅支持编译验证。
- 单机模式需要Device 0与Device 1可用；跨机模式需要在两台机器上分别指定可用的本机Device ID。rank 0与rank 1之间必须存在`COMM_PROTOCOL_UB_MEM`链路；出现`no UB_MEM link found`表示当前两个rank之间没有可用的`COMM_PROTOCOL_UB_MEM`链路。
- 跨机运行时，两台机器必须使用相同的`<rank_size>`与`<tcp://ip:port>`（指向rank 0所在机器），`<rank>`必须覆盖0和1且不能重复，测量选项需要保持一致。
- `<tcp://ip:port>`控制通道只用于分发`HcclRootInfo`与Host侧同步，不参与HCCL数据链路选择。
- `--block_dim`最大为64，且不得超过发起端可用的AIV核数。
- `--ub_size`取值范围为32B~256KiB。
- 编译依赖CANN ASC CMake能力，并在链接阶段依赖CANN `hcomm`库。
