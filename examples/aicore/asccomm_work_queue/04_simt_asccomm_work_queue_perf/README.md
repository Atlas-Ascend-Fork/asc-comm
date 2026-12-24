# SIMT work_queue 接口性能样例

简体中文 | [English](./README_en.md)

## 概述

本样例测量 `write_nbi`、SGE 版 `write_nbi`、`write_value_nbi` 和
`write_with_notify_nbi`。两张卡同时向对端写入，各自校验本地落点；输出是双向并发口径。
默认运行提交时延和端到端带宽用例，添加 `--lat-only` 或 `--bw-only` 可单独运行对应的用例。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN 软件版本 |
| --- | --- |
| Ascend 950PR 和 950DT 系列 | ≥ 9.3.0 |
| Ascend 960DT 系列 | ≥ 9.3.0 |

## 目录结构介绍

| 文件 | 用途 |
| --- | --- |
| `CMakeLists.txt` | 配置 ASC 编译和链接，查找 asc-comm 头文件 |
| `README.md`、`README_en.md` | 中文和英文使用说明 |
| `simt_work_queue_api_perf.asc` | 建链、生成用例、裁剪轮数、校验数据并输出结果 |
| `op_kernel.cpp` | 查询队列参数，执行预热和计时 |
| `simt_work_queue_api_perf_def.h` | 定义 Host 和设备共享的数据结构及常量 |

## 样例描述

### 组合与口径

| 协作粒度 | 提交方式 | 每种配置时延用例数 | 每种配置带宽用例数 |
| --- | --- | ---: | ---: |
| thread（lane 0 入队，warp 发布） | final | 7 | 26 |
| warp（32 线程） | inline、final | 12 | 77 |
| group（128 线程，4 warp） | final | 12 | 77 |

门铃发布要求至少 16 个 lane 同时参与，inline 发布还要求协作范围不超过一个 warp。
只有 warp 和 group 支持 SGE 版 `write_nbi`。四组配置合计 43 个时延用例、257 个带宽用例，每张卡各执行一遍。

- thread + final 启动 32 个线程，只有 lane 0 用单线程接口连续入队，每轮一条。
  每批结束后广播入队结果，成功时全 warp 调用一次门铃并等待完成。时延窗包含批末广播。
  该组合不测多段 SGE，带宽只测普通写。对比 warp + final 同尺寸结果可观察协作填充 WQE 的收益。
- 普通写和写带通知测 8 B、1 MiB，SGE 测 1、2、4、8、12 段且每段 4 KiB，
  写立即数测 4、8、16 B。
- 带宽测普通 `write_nbi`、SGE4 和 SGE12，按每条请求的总载荷从 8 B 到 256 MiB 逐档翻倍。
  SGE 将余数字节逐个分给前几段，保证总长与普通写的同档一致。SGE12 每段至少 1 B，从 16 B 起测。
- lat 计提交循环和末次协作组同步，覆盖所有 warp 的提交。inline 每条请求的门铃在计时窗内，
  final 的批量门铃和 drain 在窗外。bw 计入提交、门铃和 drain。每档先 warmup 再计时。
- 时延基准为 1000 轮。带宽低于 1 MiB 时为 1000 轮，从 1 MiB 起为 10 轮。
  预热最多 100 轮，受申请轮数和 SQ 容量限制。group 每轮由四个 warp 各发一条。

建链后，每个 rank 在计时前运行一次查询 kernel，读取 SQ 深度、初始游标和各操作的
`num_slots`。时延和 final 带宽的轮数上限为 `(sqDepth - 2) / BBPerRound`，向下取整。
final 每批预留 2 个 BB 发布门铃。inline 每条另计 2 个 BB，带宽测试允许在预留时回收已完成的请求。

### 数据校验

每个 rank 注册 2304 MiB + 64 B，包含 256 MiB 只读源区、各 1 GiB 的预热区和正式落点区，
以及两组各 4 个 8 B 的通知标志。源数据随 rank 和字偏移变化，便于检查 SGE 段顺序。

每档启动前清零正式落点和本档使用的通知标志。不同 warp 独立写入，同一 warp 各轮复用落点。
`--solo-sge8` 的 lat 和 bw 分开存放。计时结束后逐个 warp、逐个阶段检查最终内容，
每条载荷 ≤1 MiB 时全量比对，更大时抽查 5 个 4 KiB 页。全量比对也无法证明每一轮都写入成功。
所有档位结束后再抽查源区。

## 构建与运行

### 配置环境变量

在仓库根目录加载 CANN 环境。若安装目录不同，请修改默认的 `install_path`。

```bash
install_path=/usr/local/Ascend
source "${install_path}/cann/set_env.sh"
```

本样例可以单独构建，依赖仓内 `examples/aicore/utils` 和支持 SIMT `num_slots` 的 asc-comm 头文件。
若尚未安装匹配的头文件，在仓库根目录执行 `bash build.sh --pkg` 生成本地构建产物，
详见[构建与测试](../../../../docs/zh/compilation/build_and_test.md)。

### 构建和运行

```bash
cd examples/aicore/asccomm_work_queue/04_simt_asccomm_work_queue_perf
mkdir -p build
cd build
# 在Ascend 960DT系列产品上编译时，将下方命令中的dav-3510替换为dav-9201。
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j8
```

CMake 优先使用显式指定的目录，其次查找 CANN 安装目录，最后查找仓内构建产物。
如果已安装的头文件过旧，在上述 CMake 配置命令中追加
`-DASC_COMM_INCLUDE=../../../../../build/package/asc-comm/payload/asc/include/comm_api/aicore`。

在样例的 `build` 目录中任选一条命令。地址后的第一个参数是固定的 rank 数 2，随后两个参数分别是
rank 0 和 rank 1 的物理设备号。例如，使用 2、3 卡时将 `2 0 1` 改为 `2 2 3`。

```bash
./simt_work_queue_api_perf tcp://127.0.0.1:29629 2 0 1
./simt_work_queue_api_perf tcp://127.0.0.1:29629 2 0 1 --lat-only
./simt_work_queue_api_perf tcp://127.0.0.1:29629 2 0 1 --bw-only
```

### 验证结果

`PERF_DATA` 中 `Threads` 表示入队线程数，`PublishThreads` 表示调用门铃的协作组大小。
单线程入队的结果标记为 `Coop=thread | Threads=1 | PublishThreads=32 | Commit=final`。
每档按 rank 输出 `PERF_DATA`，含接口、协作粒度、提交方式、lat/bw、尺寸、轮数、cycles、
平均提交耗时、提交速率与带宽。每个 rank 在初始化时查询一次 Vector Core 频率，
以 `Cycles / ClockMHz` 估算窗口耗时（µs）。频率不可用时，该 rank 提示一次，
保留用例信息，性能指标仅输出原始 `Cycles`，测试和校验继续执行。
带宽只统计本 rank 发送的数据量。group 模式每轮提交 4 条，`AvgPost` 按
`Rounds × 4` 条请求分摊，每轮平均计数为 `Cycles / Rounds`。
仅 Metric=bw 的带宽包含完成等待。全部 case 和数据校验通过后输出
`RESULT | Example=simt_work_queue_api_perf | Status=PASS`。

## 单跑 group + final + SGE8

在样例的 `build` 目录中执行以下命令之一，只运行 `group + final + SGE8/32768B`。将最后两个设备号换成当前健康且空闲、能够建立 UB_CTP 通道的卡。

```bash
# 延迟和带宽各 1000 轮，warmup 100 轮
./simt_work_queue_api_perf tcp://127.0.0.1:29715 2 0 1 --solo-sge8

# warmup、延迟和带宽各 10 轮
./simt_work_queue_api_perf tcp://127.0.0.1:29716 2 0 1 --solo-sge8 10
```

每轮 4 个 warp 各提交一条 WRITE，每个阶段发布一次。实际轮数仍受 SQ 深度限制，
以 `DIAG_CASE` 中的 `Warmup`、`LatRounds` 和 `BwRounds` 为准。
`AB_TARGET` 输出初始 SQ/CQ 游标，`AB_RESULT` 输出两侧用例结果。
延迟或带宽阶段首次 drain 失败且此前阶段成功时，单跑模式不补发 WQE，
也不再敲 doorbell，只补等一次同一个完成。首次错误仍按失败报告。
`RetryDrain=0` 表示补等成功，`-1` 表示补等仍失败，`1` 表示未触发补等。
如果延迟阶段失败，后续带宽阶段会跳过。HCCL 在 `AB_TARGET` 前报错时，
目标用例尚未启动。省略 `--solo-sge8` 可运行原来的全量组合。

## 注意事项

- 运行需要两张空闲且能建立 UB_CTP 通道的卡。无 NPU 的主机只能验证编译和链接。
- 预热失败会终止测试。补等仅用于单跑 SGE8 时诊断首次 drain 超时，常规测试不补等。
