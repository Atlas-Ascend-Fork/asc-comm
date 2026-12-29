# ascbandwidth

简体中文 | [English](README_en.md)

ascbandwidth 是一款基于 AscendC 通信数据面的带宽和时延测试工具。

它可以测量 Host 与 NPU 之间的数据传输、NPU 本地访存和多张 NPU 之间的读写，也可以在相同负载下比较通信引擎、通道数和请求提交方式。结果反映当前系统配置下的实测性能。

## 环境要求

- Linux、Ascend 950 系列 NPU 及配套驱动。
- CANN Toolkit >=9.3.0。
- CMake 3.18 或更高版本，支持 C++17 的编译器。
- Python 3.9 或更高版本，用于运行测试套件和部署 AICPU_TS 内核。

## 构建

在项目根目录执行以下命令。请根据 CANN Toolkit 的安装位置调整环境脚本路径。

```bash
source /usr/local/Ascend/cann/set_env.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DABW_ENABLE_CANN=ON
cmake --build build -j4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

运行 AICPU_TS 用例前，请先按[设备内核部署说明](docs/zh/aicpu_ts.md)将同版内核注册到标准 AICPU 调度进程。常规构建和安装不修改 Toolkit。

仅需查看用例或生成执行计划时，可在 Linux 或 macOS 上省略加载 CANN 的步骤和 `-DABW_ENABLE_CANN=ON`，使用独立构建目录。迁移安装结果时请保留 `bin/` 和 `share/` 的相对位置。

## 用法

```bash
./build/ascbandwidth --help
./build/ascbandwidth -l
./build/ascbandwidth -l --engine aicore --prog-mode simt
./build/ascbandwidth --plan --devices 0,1 -t pm_comparison
./build/ascbandwidth --devices 0 -t h2d_runtime d2h_runtime
./build/ascbandwidth --devices 0,1 -t d2d_write_channel_simt -b 4 -i 3
./build/ascbandwidth --devices 0,1 -t wq_cooperation --coop group --json-file run.json --csv run.csv
```

不带参数运行时，会在所有可见设备上执行适用的用例。建议先用 `--plan` 核对测试规模，再在已分配的空闲设备上运行。`--devices` 接受按 rank 顺序排列的逻辑设备号。

| 参数 | 作用 |
|---|---|
| `-l`、`--list` | 列出匹配的测试用例 |
| `-t`、`--testcase` | 按名称或场景选择，可传多个值 |
| `-p`、`--testcasePrefixes` | 按名称前缀选择，与 `-t` 互斥 |
| `-b`、`--bufferSize` | 每条流的负载大小，单位 MiB。`--size` 支持多个尺寸，例如 `64KiB,1MiB` |
| `-i`、`--testSamples` | 采样次数，默认 3。`--loopCount` 设置每次采样的轮数 |
| `-s`、`--skipVerification` | 跳过数据核验，保留完成检查 |
| `-d`、`--disableAffinity` | 关闭 CPU 亲和性绑定 |
| `-m`、`--useMean` | 使用均值，默认取中位数 |
| `-v`、`--verbose` | 打印样本详情、资源复用标志和分段耗时 |
| `-j`、`--json` | 将 JSON 输出到标准输出 |

同一用例内，兼容的计划自动复用通信资源，设备默认并行初始化。使用 `--fail-fast` 时，设备按需初始化，测试按原计划顺序执行，遇到错误即停止。

## 测试场景

[64 个用例](docs/zh/testcases.md)按 Host 传输、本地访存、点对点、多端通信、队列、时延和对比测试组织。使用 `--engine`、`--api`、`--prog-mode` 和 `--protocol` 筛选通信引擎、接口层次、编程模型和协议。可组合范围见[通信能力矩阵](docs/zh/capabilities.md)。

## 测量方法

每次采样在预热后进行。单向带宽按有效载荷字节数除以传输时间计算，1 GB/s 为每秒 10⁹ 字节。并发测试分别给出公共窗口的总带宽和各流速率之和。结果矩阵中 `N/A` 表示没有测量值，`WAIVED` 表示跳过，`FAILED` 表示执行或校验失败。计时范围、同步和公式见[架构与测量方法](docs/zh/design.md)。

## 已知限制

- 当前支持单机。可执行路径取决于构建选项、实际安装的 CANN 接口和设备拓扑。`--doctor` 可查看构建信息和库路径。末行汇总 Host 库版本元数据。全部匹配为 `PASS`，存在版本差异为 `MISMATCH`，无差异但信息不全为 `UNKNOWN`，离线版为 `SKIPPED`。退出码 0 表示检查命令执行完成。该检查不验证 ABI、NPU 或通信链路。
- AICPU_TS 默认开启。设备版依赖 HCOMM 私有接口和内部结构体布局，运行时还需要调度进程能访问 RTSQ 队列。升级 CANN 或驱动后请核对[部署与版本要求](docs/zh/aicpu_ts.md)。如需关闭，配置时传入 `-DABW_ENABLE_AICPU_TS=OFF`。

[版本记录](CHANGELOG.md) · [许可协议](LICENSE) · [版权声明](NOTICE.md)
