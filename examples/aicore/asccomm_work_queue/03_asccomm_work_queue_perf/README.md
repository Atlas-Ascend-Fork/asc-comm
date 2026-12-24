# Jetty asccomm_work_queue 性能样例

## 概述

本样例测量 Jetty SIMD 路径 `asccomm_work_queue` 四个接口的性能：

| 接口 | 说明 |
| --- | --- |
| `write_nbi` | 普通写，数据来自本端注册内存 |
| `read_nbi` | 从对端注册内存读取数据到本端，经 drain 后校验 |
| `write_value_nbi` | 内联值写（1B / 2B / 4B / 8B / 16B），不依赖本地 source |
| `write_with_notify_nbi` | 写数据并在完成后向对端 notify 地址写一个 64 位值 |

每个接口支持两种提交方式：

| 提交方式 | 说明 |
| --- | --- |
| `inline` | `do_commit=true`，每次提交即敲 DB |
| `final` | `do_commit=false`，计时段末尾统一 `ring_doorbell` |

每个接口支持两种口径：

| 口径 | 计时段范围 | 用途 |
| --- | --- | --- |
| `lat` | 只含提交，不含 `drain` | 接口下发时延 |
| `bw` | 含提交和 `drain` | 端到端带宽 |

`--api all`（默认）跑 `write`、`read` 和 `notify`。`write_value` 的 `DataSize` 恒为 `sizeof(T)`（1B / 2B / 4B / 8B / 16B），不参与 exponent 长度扫描，
必须用 `--api value` 单独跑，不能与 write/read/notify 混合。

拓扑支持 `p2p`（两卡互打）和 `ring`（环形收发）。结果按 `PERF_DATA` 行打印，并由 rank 0 汇总落盘到 `perf_data.csv`。

## 本样例支持的产品及 CANN 软件版本

| 产品 | CANN 软件版本 |
| --- | --- |
| Ascend 950PR&950DT 系列产品 | >= CANN 9.3.0 |
| Ascend 960DT系列产品 | >= CANN 9.3.0 |

## 目录结构

```text
03_asccomm_work_queue_perf
├── CMakeLists.txt                    // 编译工程文件
├── asccomm_work_queue_perf.asc       // Host 侧：参数解析、建链、逐档执行、结果收集
├── asccomm_work_queue_perf_kernel.cpp// Device 侧：warmup、lat/bw 计时、数据提交
├── asccomm_work_queue_perf_def.h     // Host/Kernel 共享定义（内存布局、接口掩码、结果结构）
├── README.md                         // 中文样例说明
└── README_en.md                      // 英文样例说明
```

## 内存布局

每张卡注册 2304MB+8B 内存，各档共用，每档执行前重铺初值（比例与 channel 12 号性能样例一致：
source 256MB、每个落点区 512MB，最大档 256MB 只占落点区前半）：

```text
[0, 256MB)              source：本卡发送源（write/notify 的源、read 的对端读源），填 100+rank（int32）
[256MB, 768MB)          write 落点区
[768MB, 1280MB)         read 落点区（read_nbi 把对端 source 拉回这里）
[1280MB, 1792MB)        write_value 落点区（只用首 16B）
[1792MB, 2304MB)        notify 数据落点区
[2304MB, 2304MB+8B)     notify flag 槽
```

## 实现流程

1. Host 解析命令行，建立通信域，注册内存，按拓扑建 AIV channel。
2. 每个数据档位执行前重铺初值（落点区清 0、source 重填 pattern），全体 barrier 对齐。
3. Kernel 对每个选中接口依次执行：warmup（固定提交 + drain）→ `lat` 档 → `bw` 档；`write_value_nbi` 按 value 宽度（1B / 2B / 4B / 8B / 16B）展开，只跑一档。
   `read_nbi` 使用 recv 方向的 channel，从 `recv_rank`（ring 下为上游）的 source 区读取，落到本端 `READ_BASE`；提交方式（`inline` / `final`）作为独立维度，与接口、口径正交组合。
4. `lat` 档计时段只包含提交循环，`drain` 在计时段外；`bw` 档计时段包含提交和 `drain`。
5. Kernel 回传各接口各口径的原始 cycles，Host 计算平均 cycles、单核耗时和带宽。
6. 每档结束后校验落点数据和 notify flag，全体 allgather 合并判定，任一 rank 失败即停止后续档位。
7. rank 0 汇总所有 rank 的结果行写入 `perf_data.csv`。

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

  在本样例目录下执行如下命令。可执行文件内部fork出全部rank进程，直接运行即可：

  ```bash
  mkdir -p build
  cd build
  # 在Ascend 960DT系列产品上编译时，将下方命令中的dav-3510替换为dav-9201。
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  # 并行运行多个实例时，为每个实例指定不同的控制通道端口
  # 默认2 rank，测试write/read/notify的全部数据档位
  ./asccomm_work_queue_perf tcp://127.0.0.1:29630 --ranks 2
  # 只测write_value_nbi，遍历u8/u16/u32/u64/u128五种内联值宽度
  ./asccomm_work_queue_perf tcp://127.0.0.1:29630 --ranks 2 --api value
  ```

- 启动参数说明

  | 参数 | 默认值 | 说明 |
  | --- | --- | --- |
  | `<ip:port>` | 无默认 | rank 0监听的控制通道地址（`tcp://ip:port`格式），用于root info交换与Host侧barrier；并行运行多个实例时错开端口 |
  | `--ranks` | `2` | 启动的rank数量，不能超过本机可用NPU数量 |
  | `--perf_type` | `p2p` | 拓扑类型，取值`p2p`/`ring` |
  | `--exponent-range` | `3 17` | 数据量2^exp的范围，支持3~28；默认对应8B~128KB |
  | `--exponent` | 无默认 | 只运行单一数据档位，与`--exponent-range`互斥 |
  | `--api` | `all` | 测试接口，取值`all`/`write`/`read`/`notify`/`value`；`all`表示`write`+`read`+`notify`，`value`需单独运行 |
  | `--commit` | `inline` | 提交方式，取值`inline`（每次提交即敲DB）/`final`（计时段末尾统一`ring_doorbell`） |
  | `--metric` | `all` | 测试口径，取值`all`/`lat`/`bw` |
  | `--value_type` | `all` | `write_value_nbi`的内联值宽度，取值`all`/`u8`/`u16`/`u32`/`u64`/`u128` |
  | `--rounds` | `1000` | 每档计时轮数 |

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu`（默认） | 运行模式，本样例仅支持NPU运行 |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` / `dav-9201` | Ascend 950PR&950DT系列产品使用`dav-3510`（默认），Ascend 960DT系列产品使用`dav-9201`。 |

- 执行结果

  运行成功时，每个数据档位输出校验通过信息，每个接口的每种口径输出一行`PERF_DATA`，最终输出：

  ```text
  RESULT | Example=asccomm_work_queue_perf | Status=PASS
  ```

  主进程输出`Status=FAIL`或任一rank报错时，表示本次性能测试未通过。

## 结果示例

```text
PERF_DATA | Rank=0 | API=write_nbi | DataSize/B=4096 | BatchSize=1 | Commit=inline | Topology=p2p | Metric=lat | Rounds=100 | Cycles=42623 | AvgCycles=426.2300 | SingleCoreTime/us=0.426230 | Bandwidth/GB/s=9.6098
PERF_DATA | Rank=0 | API=write_nbi | DataSize/B=4096 | BatchSize=1 | Commit=inline | Topology=p2p | Metric=bw | Rounds=100 | Cycles=70396 | AvgCycles=703.9600 | SingleCoreTime/us=0.703960 | Bandwidth/GB/s=5.8185
```

## 注意事项

- 至少需要 2 张同组 NPU；设备组之间不能建立 UBC_CTP 链路。
- 计时段内不 `drain`（`lat` 档），`rounds` 个请求须全部驻留 SQ；若 SQ 深度不足会 post 失败，可减小 `--rounds`。`final` 模式同样受此约束，计时段末尾统一 `ring_doorbell`。
- `write_value_nbi` 的 `DataSize` 和带宽按实际 value 字节数计算（`u8`/`u16`/`u32`/`u64`/`u128` = 1B/2B/4B/8B/16B）。
- 多实例并行时错开控制通道端口。
