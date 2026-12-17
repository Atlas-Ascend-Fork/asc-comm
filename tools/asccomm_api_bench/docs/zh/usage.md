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

所有参数统一填写，不需要分隔符；参数顺序可以调整，但参数值必须紧跟对应选项。

```text
bash run_alg_bench.sh -n 8 -p 8 --op allreduce -a ccu_sched -b 1M -e 1M
```

| 参数 | 含义与默认值 |
| --- | --- |
| `--mode` | `api`只测试API，`hccl`只测试标准HCCL，`all`执行两侧对照，默认`api` |
| `-n`、`-p` | 总Rank数、每节点设备数，均默认8；单机只传其一时自动对齐，传`--hostfile`时可自动推导 |
| `--query-only` | 只查询候选，不运行性能测试 |
| `--check-env` | 检查CANN、MPI、HCCL与多机SSH环境，不运行性能测试 |
| `--output-dir` | 新结果目录，省略时自动创建，不能覆盖已有作业 |
| `--op`或`--ops` | 单个算子、逗号分隔的多个算子或`--ops all`（按引擎展开全部支持算子），必须指定其一 |
| `-a` | 引擎：`aicpu_ts`或`ccu_sched`，默认`aicpu_ts` |
| `-d` | 数据类型，默认`fp16`（16位浮点），批跑可用逗号分隔或`-d all`，支持范围见下表 |
| `-o` | 归约类型：`sum`、`prod`、`max`、`min`，默认`sum`；实际支持范围由SDK决定 |
| `-b`、`-e`或`--size` | 起始和目标结束字节数（默认32KiB和256MiB），支持`--size 32K`单点或`--size 16:32M`范围简写 |
| `-f`或`-i` | 倍增因子或线性字节步长，二者互斥，默认`-f 2` |
| `--sync` | 计时轮同步方式：`mpi`（默认，Host侧放行）或`device`（设备侧对齐，降低多机/小包启动偏差） |
| `--alg` | 查询返回的完整算法名，省略时测试全部候选，可重复指定 |

实测数据类型按引擎选择：

| 引擎 | 支持的数据类型 |
| --- | --- |
| `aicpu_ts` | `int8`、`int64`、`uint64`、`fp16`、`fp32`、`fp64`、`bf16` |
| `ccu_sched` | `int8`、`fp16`、`fp32`、`bf16` |

`bfp16`与`bf16`等价，报告统一使用`bf16`。未指定`-d`或`-o`时，查询和实测均使用SDK默认的`fp16`或`sum`；显式指定时使用用户值。例如增加`-d fp32 -o max`可按FP32和MAX查询并实测。具体算子、算法和归约类型的组合须由安装的SDK支持；仅查询模式可以使用更宽的SDK数据类型范围。

长度支持`B`、`K`、`KB`、`KiB`、`M`、`MB`、`MiB`等后缀，按1024倍数计算。单点须同时设置`-b/-e`；只设置一个端点时，另一个仍使用默认值。倍增扫描包含首个不小于目标结束值的点，线性扫描不超过结束值。默认范围共14个点。

请求字节数不一定等于每Rank的输入和输出大小：AllGather表示接收总量，ReduceScatter表示输入总量，AllToAll类表示每Rank发送总量。后端按Rank数和数据类型核对可均分条件；AllToAllV使用等分数据。

## 查询并选择算法

本节为可选步骤。若需先查看候选再选择算法，使用与首次实测相同的AICPU、两张设备和32KiB条件：

```bash
bash run_alg_bench.sh -n 2 -p 2 --query-only \
  --op allreduce -a aicpu_ts -b 32K -e 32K
```

上述命令按32KiB单点筛选。省略`-b/-e`查询当前条件的全部候选，按范围筛选可用`-b 32K -e 128K`。查询规则如下，查询长度称为`dataLen`：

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
bash run_alg_bench.sh -n 2 -p 2 \
  --op allreduce -a aicpu_ts -b 32K -e 32K --alg 'sole[mesh]'
```

## 执行单机测试

下面命令均使用两张设备和32KiB单点，不指定算法，由工具自动查询并测试该条件下的候选。无需先执行仅查询命令。

AICPU AllReduce：

```bash
bash run_alg_bench.sh -n 2 -p 2 \
  --op allreduce -a aicpu_ts -b 32K -e 32K
```

CCU AllReduce：

```bash
bash run_alg_bench.sh -n 2 -p 2 \
  --op allreduce -a ccu_sched -b 32K -e 32K
```

CCU AllToAllVWrite：

```bash
bash run_alg_bench.sh -n 2 -p 2 \
  --op alltoallvwrite -a ccu_sched -b 32K -e 32K
```

AllToAllVWrite支持CCU表中的数据类型，输入、输出及查询类型与`-d`一致，默认`fp16`；每个元素的字节数用于计算传输大小及通信窗口布局。通信窗口由SDK提供并校验容量。先在单机验证；不要直接套用两机16Rank示例，实际支持范围以SDK查询为准。

其他常规算子只需替换`--op`。入口自动准备对应引擎的算子包、编译测试程序、查询、预热、测量、校验并生成报告，无需额外构建或解析命令。每个测试项在正式轮结束后校验末次输出。

重复运行会创建新的结果目录，无需删除之前的记录。

一次测试多个算子和数据类型时，使用逗号分隔：

```bash
bash run_alg_bench.sh -n 2 -p 2 \
  --ops allreduce,allgather -a aicpu_ts -d fp16,fp32 -b 32K -e 1M
```

上述命令依次执行四种算子与类型组合。指定`--alg`时只能选择一个算子；仅查询模式使用单个算子和类型。各组合的详细结果保存在`scenarios/`下，总表仍为顶层`report/report.csv`。

## 执行HCCL对照测试

HCCL测试使用所选CANN下的`tools/hccl_test`。工具自动构建所需程序；若目录没有源码和Makefile，则使用已有二进制。从源码构建需要Make和C++编译器。独立安装时设置`HCCL_TEST_DIR`：

```bash
export HCCL_TEST_DIR=/实际/hccl_test目录
```

只测试HCCL：

```bash
bash run_alg_bench.sh --mode hccl -n 2 -p 2 \
  --op allreduce -a aicpu_ts -d fp16 -b 32K -e 1M
```

同时测试HCCL与API：

```bash
bash run_alg_bench.sh --mode all -n 2 -p 2 \
  --op allreduce -a aicpu_ts -d fp16 -b 32K -e 1M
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
| `collected/ranks/rank_*/stdout.log`、`stderr.log` | 各Rank的运行日志 |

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

多算法测试会在终端展示同一测试条件、同一数据量下的算法对比（最优与次优算法、`api通信耗时(us)`及领先幅度），并同步写入`report/summary.txt`；多场景批跑结束后会在终端末尾集中汇总全部场景的对比表。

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

常用命令参数可执行`bash run_alg_bench.sh --help`查看，进阶与调测参数可执行`bash run_alg_bench.sh --help-all`查看。
