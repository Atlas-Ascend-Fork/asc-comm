# AscComm API性能测试工具使用指南

简体中文 | [English](../en/usage.md)

本指南介绍内置后端的日常使用。算子和引擎范围见《[工具说明](../../README.md#支持范围)》，两机执行见《[跨机使用指南](./multinode.md)》。

## 配置环境

需要匹配的CANN开发包、Host HCCL（主机侧集合通信库）、MPICH兼容的MPI多进程环境，以及Python 3.9+。还需要CMake 3.19+、C++11编译器和算子包安装目录的读写权限。各设备须空闲。

API测试使用的CANN开发包须包含正式查询接口`Mc2GetSupportAlgList`、`Mc2SetCcDataLenRange`及匹配的`libmc2_client.so`。默认profiling（设备性能数据采集）需要SDK提供ACL采集接口和`libmsprofiler.so`；CCU原始数据导出还需要匹配SDK的`msprof`。AICPU直接分析原始采集数据，无需导出时间轴。

在Bash中设置安装路径，并进入工具目录。将下面的CANN、MPI和源码路径替换为实际位置；已有这些依赖时不需要重新安装：

```bash
export ASCEND_HOME_PATH=/usr/local/Ascend/cann
export MPI_HOME=/usr/local/mpi/mpich
cd /path/to/asc-comm/tools/asccomm_api_bench
```

工具在构建和设备进程启动时加载所选CANN的环境，并补充MPI的可执行文件和动态库搜索路径。变量名区分大小写；已有正确的环境变量时，可直接使用。

Host HCCL是主机侧集合通信库，默认使用所选CANN目录中的头文件和动态库。仅在Host HCCL独立安装时，额外设置其安装根目录：

```bash
export HCCL_DIR=/实际/HostHCCL安装目录
```

构建优先使用CANN自带的makeself打包工具，再查系统PATH，通常无需单独配置。标准布局下，CCU所需的`libhcomm.so`会自动链接。

首次使用可先执行`bash run_alg_bench.sh --check-env`快速检查环境，然后跳到《[执行单机测试](#执行单机测试)》，先运行AICPU例子并《[查看性能结果](#查看性能结果)》；下方参数和查询说明按需查阅。

## 放置命令参数

所有长参数统一使用`--全称`写法（同时支持单字母简写`-n/-p/-a/-d/-o/-b/-e/-f/-i`，并向后兼容历史单短横线`-全称`写法），不需要分隔符；参数顺序可以调整，但参数值必须紧跟对应选项。

```bash
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine ccu_sched --size 1M
```

### 常用参数（`run_alg_bench.sh`）

| 参数（简写） | 说明 | 可选值 | 默认值 |
| --- | --- | --- | --- |
| `--mode` | 执行模式：仅API、仅标准HCCL或两侧对照 | `api` / `hccl` / `all` | `api` |
| `--ranks`（`-n`） | 总Rank数；单机仅传`--devices`或传`--hostfile`时可自动推导 | 正整数 | `8` |
| `--devices`（`-p`） | 每节点设备数；单机仅传`--ranks`或传`--hostfile`时可自动推导 | 正整数 | `8` |
| `--hostfile` | 跨机主机列表文件（每行`host:devices`） | 文件路径 | （无，单机） |
| `--op` / `--ops` | 测试算子（**必填其一**）；`--ops`支持逗号分隔或`all` | `allgather` / `allreduce` / `reducescatter` / `alltoall` / `alltoallv` / `alltoallvwrite` / `all` | （无） |
| `--engine`（`-a`） | 通信执行引擎 | `aicpu_ts` / `ccu_sched` | `aicpu_ts` |
| `--dtype`（`-d`） | 数据类型；批跑支持逗号分隔或`all`（各引擎范围见下表） | `int8` / `int64` / `uint64` / `fp16` / `fp32` / `fp64` / `bf16` / `all` | `fp16` |
| `--reduce`（`-o`） | 归约类型（实际支持范围由SDK决定） | `sum` / `prod` / `max` / `min` | `sum` |
| `--size` | 数据量单点或范围；缺省端点自动补默认值（如`:32M`、`1M:`） | `SIZE` / `[BEGIN]:[END]`（如`32K`、`16:32M`） | `256K:256M` |
| `--begin`（`-b`） / `--end`（`-e`） | 起始和目标结束字节数（与`--size`等价） | 带单位字节数（`B`/`K`/`M`/`G`） | `256K` / `256M` |
| `--factor`（`-f`） / `--increment`（`-i`） | 倍增因子或线性字节步长（二者互斥） | 大于1的有限数值（如`1.5`、`2`） / 字节步长 | `--factor 2` |
| `--alg` | 指定查询返回的完整算法名（可重复） | 完整算法名（如`'sole[mesh]'`） | （无，测全部候选） |
| `--sync` | 计时轮同步方式：`mpi`（Host放行）或`device`（设备侧对齐） | `mpi` / `device` | `mpi` |
| `--soc` | 目标芯片平台（`a5`=`ascend950`，`a6`=`ascend960dt`） | `a5` / `a6` / `ascend950` / `ascend960dt` | `a5` |
| `--query-only` | 仅查询候选算法，不构建算子包、不运行性能测试 | 开关 | 关闭 |
| `--check-env` | 检查CANN、MPI、HCCL与多机SSH环境，不运行性能测试 | 开关 | 关闭 |
| `--skip-build` | 跳过算子包构建，直接校验并复用已安装包 | 开关 | 关闭 |
| `--no-collect-alg` | 跳过HCCL测量后的额外算法名采集（保留已有证据） | 开关 | 关闭 |
| `--output-dir` | 新结果目录，不能覆盖已有作业 | 目录路径 | 自动创建于`build_out/runs/` |
| `--help` / `--help-all` | 查看常用参数 / 全部进阶与调测参数 | 开关 | （无） |

实测数据类型按引擎选择：

| 引擎 | 支持的数据类型 |
| --- | --- |
| `aicpu_ts` | `int8`、`int64`、`uint64`、`fp16`、`fp32`、`fp64`、`bf16` |
| `ccu_sched` | `int8`、`fp16`、`fp32`、`bf16` |

`bfp16`与`bf16`等价，报告统一使用`bf16`。未指定`--dtype`或`--reduce`时，查询和实测均使用SDK默认的`fp16`或`sum`；显式指定时使用用户值。例如增加`--dtype fp32 --reduce max`可按FP32和MAX查询并实测。具体算子、算法和归约类型的组合须由安装的SDK支持；仅查询模式可以使用更宽的SDK数据类型范围。

### 计时同步模式（`--sync`）

- **`--sync mpi`（默认）**：每轮计时前各Rank先将算子入队，再通过Host侧`MPI_Allreduce`确认全员提交后放行。与标准HCCL基线（`hccl_test`）对齐口径一致，推荐用于`--mode all`两侧对照以及大消息带宽测试。
- **`--sync device`**：放行前在控制流额外执行一次同算子极小尺寸（16B）对齐轮，利用NPU数据面通信完成全卡对齐后再打开计时门控，可将跨机Host侧启动偏差挡在计时窗外。该模式**仅对API路径生效**（HCCL基线固定为`mpi`），推荐用于单独压测API小消息延迟（`--mode api`）或排查高启动偏差场景；若被测强制算法不支持16B小包或可复用执行器，请退回默认`--sync mpi`。

长度支持`B`、`K`、`KB`、`KiB`、`M`、`MB`、`MiB`等后缀，按1024倍数计算。单点可用`--size 32K`（或同时设置`--begin`/`--end`）；只设置一个端点时，另一个仍使用默认值。倍增扫描包含首个不小于目标结束值的点，线性扫描不超过结束值。默认范围（256KiB至256MiB）共11个点。

请求字节数不一定等于每Rank的输入和输出大小：AllGather表示接收总量，ReduceScatter表示输入总量，AllToAll类表示每Rank发送总量。后端按Rank数和数据类型核对可均分条件；AllToAllV使用等分数据。

## 查询并选择算法

本节为可选步骤。若需先查看候选再选择算法，使用与首次实测相同的AICPU、两张设备和32KiB条件：

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 --query-only \
  --op allreduce --engine aicpu_ts --size 32K
```

上述命令按32KiB单点筛选。省略`--size`查询当前条件的全部候选，按范围筛选可用`--size 32K:128K`。查询规则如下，查询长度称为`dataLen`：

| 用户输入 | 查询行为 |
| --- | --- |
| 指定`--alg`，无论是否指定数据量 | 只以`dataLen=0`查询一次，核对算法名是否命中 |
| 不指定算法和数据量 | 以`dataLen=0`查询当前条件的全部候选 |
| 不指定算法，指定单点 | 将该点字节数传给查询接口 |
| 不指定算法，指定范围 | 按步长逐点查询，算法名去重取并集 |

查询条件还包含数据类型和归约类型，`dataLen=0`仅跳过长度筛选，不代表查询所有类型和归约组合。

仅查询仍需要真实设备和通信域，但不构建算子包、不预热、不计时，也不生成性能CSV。结果打印到终端并写入本轮`query_summary.json`。

终端汇总会展示支持算法；指定`--alg`时额外展示命中与不支持项，便于核对。

性能测试会重新查询，命中才进入实测；未命中提示不支持并跳过，不在工具侧另行兜底。范围查询得到的候选并集在完整测量长度序列上测试，不能把查询返回理解为每个长度都保证执行成功。

需要指定算法时，从相同算子和引擎的查询结果复制完整名称。例如，仅当上面的AICPU查询返回`sole[mesh]`时，才使用：

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --size 32K --alg 'sole[mesh]'
```

## 执行单机测试

下面命令均使用两张设备和32KiB单点，不指定算法，由工具自动查询并测试该条件下的候选。无需先执行仅查询命令。

AICPU AllReduce：

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --size 32K
```

CCU AllReduce：

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine ccu_sched --size 32K
```

CCU AllToAllVWrite：

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op alltoallvwrite --engine ccu_sched --size 32K
```

AllToAllVWrite支持CCU表中的数据类型，输入、输出及查询类型与`--dtype`一致，默认`fp16`；每个元素的字节数用于计算传输大小及通信窗口布局。通信窗口由SDK提供并校验容量。先在单机验证；不要直接套用两机16Rank示例，实际支持范围以SDK查询为准。

其他常规算子只需替换`--op`。入口自动准备对应引擎的算子包、编译测试程序、查询、预热、测量、校验并生成报告，无需额外构建或解析命令。每个测试项在正式轮结束后校验末次输出。

重复运行会创建新的结果目录，无需删除之前的记录。

一次测试多个算子和数据类型时，使用逗号分隔：

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --ops allreduce,allgather --engine aicpu_ts --dtype fp16,fp32 --size 32K:1M
```

上述命令依次执行四种算子与类型组合。指定`--alg`时只能选择一个算子；仅查询模式使用单个算子和类型。各组合的详细结果保存在`scenarios/`下，总表仍为顶层`report/report.csv`。

## 执行HCCL对照测试

HCCL测试使用所选CANN下的`tools/hccl_test`。工具自动构建所需程序；若目录没有源码和Makefile，则使用已有二进制。从源码构建需要Make和C++编译器。独立安装时设置`HCCL_TEST_DIR`：

```bash
export HCCL_TEST_DIR=/实际/hccl_test目录
```

只测试HCCL：

```bash
bash run_alg_bench.sh --mode hccl --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --dtype fp16 --size 32K:1M
```

同时测试HCCL与API：

```bash
bash run_alg_bench.sh --mode all --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --dtype fp16 --size 32K:1M
```

省略`--mode`等同于`--mode api`，只运行API测试，CSV不包含HCCL列。`hccl`模式不调用API查询接口，也不构建自定义算子包；`all`模式共用同一份HCCL性能基线，与各API候选算法结果对照。`--alg`只选择API算法，可与`--mode all`配合使用；`--query-only`仅用于`api`模式。

HCCL模式支持`allgather`、`allreduce`、`reducescatter`、`alltoall`和`alltoallv`，实际可用范围以标准程序及SDK为准。AllToAllVWrite没有HCCL基线；CCU的HCCL基线不提供`bf16`，HCCL AllReduce和ReduceScatter跳过`int8`。对照模式在这些组合下保留API结果。

结果保存在本轮`report/report.csv`。选择`hccl`或`all`时增加HCCL性能列，HCCL通信耗时和带宽来自标准测试程序，API保留自身统计口径。

`hccl算法`从运行日志提取。默认在测量后另行采集算法名，名称描述该次额外采集运行；正式测量已有算法证据时优先保留，无法确认时留空。添加`--no-collect-alg`可跳过额外采集，仍保留正式测量已有的算法证据和性能数据。

## 查看性能结果

终端打印本轮`Run directory:`、执行进度和性能表，默认结果目录位于`build_out/runs/<时间戳>_<场景>/`，并自动更新`build_out/runs/latest`指向最近一次运行。测试结束后，使用Excel或WPS打开本轮结果目录中的`report/report.csv`查看性能数据。

| 文件 | 用途 |
| --- | --- |
| `report/report.csv` | 性能数据总表 |
| `report/summary.txt` | 终端结果汇总与同数据量算法对比表（批跑含全场景汇总） |
| `report/summary.json` | 本轮测试结果和测量数量 |
| `report/diagnostics.json` | 运行问题和错误详情 |
| `console.log` | 本轮完整打屏与过程日志（设置`MC2_BENCH_VERBOSE=1`可同步在终端打印详细过程） |
| `collected/ranks/rank_*/stdout.log`、`stderr.log` | 各Rank的标准输出与错误日志 |
| `collected/ranks/rank_*/logs/{debug,run}/plog/plog-*.log` | 各Rank的CANN plog日志（HCCL测速在`hccl/attempts/attempt_*/`下，算法采集在`hccl/algorithm_collection/attempt_*/`下） |

`api算法`展示实际执行算法的对外名称，例如`sole[mesh]`。发生算法回退时展示实际执行的算法，无法确认时留空。

使用`--sync device`时，工具根据各Rank的`native_samples.json`中记录的主机时间，排除小数据量对齐算子在构建和提交时产生的选算法日志。执行器的对外名称优先取自本次运行的SDK日志，缺少映射时才查内置注册表。

如果某个测试条目的对齐时间区间缺失、重叠或越界，该条目的算法名留空，已测得的性能数据照常保留。其他条目仍可根据各自的日志确认算法。CCU需要重新观察到上下文创建或明确的缓存命中，才能恢复自动沿用上下文。若不同条目的外层日志区间重叠，工具会弃用该Rank的全部算法证据。可在`report/diagnostics.json`的`algorithm_observation.errors`中按Rank查看原因。

耗时单位为微秒（us），带宽单位为GB/s。主要指标含义如下：

| 指标 | 含义 |
| --- | --- |
| AICPU头、通信、尾耗时 | 通信前准备、通信执行和通信后收尾的耗时 |
| CCU通信耗时 | 调用方等待通信完成所用的时间 |
| CCU框架耗时 | 整算子耗时中位于通信等待区间之外的时间 |
| CCU LoopGroup耗时 | 设备侧通信指令事件的累计耗时 |
| api算法执行段耗时(us) | 从`Probe(0)`结束到`Probe(1)`开始，包含该区间内的同步开销。CSV沿用列名`api纯算法耗时(us)` |
| api KFC 算法后处理段耗时(us) | 从`Probe(1)`结束到`Probe(5)`开始。CSV沿用列名`api KFC 完成信号段耗时(us)` |
| 通信带宽 | 通信数据的传输速率 |
| kernel启动偏差p95/max | 节点内各Rank启动时间差的95分位值和最大值 |

`CcuSchedAllGatherSoleNHR`提前发出turn-end时，CCU在算法执行段内通知客户端，随后继续执行`PostSync`和`MissionPostSync`。`Probe(1)`和`Probe(5)`可能晚于客户端退出。比较客户端等待时间时请看`api通信耗时(us)`。

多算法测试会在终端展示同一测试条件、同一数据量下的算法对比（最优与次优算法、耗时及领先幅度：AICPU按`api通信耗时(us)`，CCU开启探针且可比时按`api纯算法耗时(us)`即终端主表`api算法执行段耗时(us)`，无探针时回退按`api通信耗时(us)`），并同步写入`report/summary.txt`；多场景批跑结束后会在终端末尾集中汇总全部场景的对比表。

指标显示`-`表示未获得该项数据，`NA`表示不适用，`PARSE_FAIL`表示解析失败。若提示`NO MEASUREMENTS`，表示本轮没有可用性能数据，可查看错误详情和运行日志排查。

## 排查常见问题

| 现象 | 处理 |
| --- | --- |
| 查询头文件或接口缺失 | 核对安装SDK的头文件和查询库是否配套，查看后端构建目录的`query_probe.log`；仅更新源码不会更新安装包 |
| makeself未找到 | 核对所选CANN的安装是否完整，以及PATH是否正确 |
| 算子包或测试程序构建失败 | 按首条错误检查对应`build.log`，核对SDK、Host HCCL和编译依赖 |
| 查询无候选或算法未命中 | 先用`--query-only`核对拓扑、引擎和候选，不能把跳过作为性能通过 |
| 性能列为空或解析失败 | 查看`report/diagnostics.json`和各Rank运行日志中的错误信息 |
| CCU导出失败 | 核对SDK的msprof及其依赖是否配套 |

### plog日志路径与日志级别控制

工具在启动每个Rank时自动设置`ASCEND_PROCESS_LOG_PATH=<rank_dir>/logs`，执行结束后统一回收到本轮运行目录（默认`build_out/runs/<时间戳>_<场景>/`，软链为`build_out/runs/latest/`）：

| 阶段 | plog路径（`rank_000000`为0卡，多卡依次类推） |
| --- | --- |
| API测速（`--mode api` / `--mode all`） | `<运行目录>/collected/ranks/rank_000000/logs/{debug,run}/plog/plog-*.log` |
| HCCL基准测速（`--mode hccl` / `--mode all`） | `<运行目录>/hccl/attempts/attempt_0000/collected/ranks/rank_000000/logs/{debug,run}/plog/plog-*.log` |
| HCCL算法采集子任务（`--mode hccl` / `--mode all`） | `<运行目录>/hccl/algorithm_collection/attempt_0000/collected/ranks/rank_000000/logs/{debug,run}/plog/plog-*.log` |

默认日志级别为`ASCEND_GLOBAL_LOG_LEVEL=3`（`ERROR`），`ASCEND_SLOG_PRINT_TO_STDOUT=0`（仅写文件）。可通过环境变量导出或启动器`--env`参数覆盖：

- 日志级别取值：`0`（DEBUG）、`1`（INFO）、`2`（WARNING）、`3`（ERROR，默认）、`4`（NULL，关闭）。
- 导出环境变量方式（`ASCEND_GLOBAL_LOG_LEVEL`与`ASCEND_SLOG_PRINT_TO_STDOUT`自动透传至各Rank）：

```bash
export ASCEND_GLOBAL_LOG_LEVEL=1
export ASCEND_SLOG_PRINT_TO_STDOUT=0
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine aicpu_ts --size 256K:16M
```

- 按次通过`--env`传入（也支持分模块控制，例如仅开启HCCL模块DEBUG以减少日志量）：

```bash
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine aicpu_ts --size 256K:16M \
  --env ASCEND_GLOBAL_LOG_LEVEL=3 --env ASCEND_MODULE_LOG_LEVEL=HCCL:0
```

> 说明：HCCL算法采集子任务为获取选路日志会内部强制使用`ASCEND_GLOBAL_LOG_LEVEL=0`；正式测速阶段开启`DEBUG(0)`会显著增加小包耗时，性能测试建议保持默认`3`。

常用命令参数可执行`bash run_alg_bench.sh --help`查看，进阶与调测参数可执行`bash run_alg_bench.sh --help-all`查看。
