# AscComm 参数与命令规则

以用户指定版本的 `--help`、可用时的 `--help-all` 和配套源码为准。下表描述包含 HCCL 对照、单点简写和设备同步的新版本；旧版本缺少参数时，不直接照搬。

## 常用参数

参数可以与启动器选项混合填写，无需 `--` 分隔符；参数值紧跟对应选项。所有长参数统一使用标准 `--全称` 写法（同时支持单字母简写 `-n/-p/-a/-d/-o/-b/-e/-f/-i`，并向后兼容历史单短横线 `-全称` 写法）。

| 参数（简写） | 说明 | 可选值 | 默认值 |
| --- | --- | --- | --- |
| `--mode` | 执行模式：仅 API、仅标准 HCCL 或两侧对照（默认无 HCCL 列） | `api` / `hccl` / `all` | `api` |
| `--ranks`（`-n`） | 总 Rank 数；单机传 `--devices` 或传 `--hostfile` 时可自动推导 | 正整数 | `8` |
| `--devices`（`-p`） | 每节点设备数；单机传 `--ranks` 或传 `--hostfile` 时可自动推导 | 正整数 | `8` |
| `--hostfile` | 多机节点列表（每行 `host:devices`，各节点设备数须一致） | 文件路径 | （无，单机） |
| `--op` / `--ops` | 测试算子（**必填其一**）；`--ops` 支持逗号多选或 `all` | `allgather` / `allreduce` / `reducescatter` / `alltoall` / `alltoallv` / `alltoallvwrite` / `all` | （无） |
| `--engine`（`-a`） | 通信执行引擎 | `aicpu_ts` / `ccu_sched` | `aicpu_ts` |
| `--dtype`（`-d`） | 数据类型；批跑可逗号多选或 `all`，`bfp16` 等价 `bf16` | `int8` / `int64` / `uint64` / `fp16` / `fp32` / `fp64` / `bf16` / `all` | `fp16` |
| `--reduce`（`-o`） | 归约类型（实际支持以 SDK 为准） | `sum` / `prod` / `max` / `min` | `sum` |
| `--size` | 数据量单点或范围；缺省端点自动补默认值（如 `:32M`、`1M:`），与 `-b`/`-e` 不混用 | `SIZE` / `[BEGIN]:[END]`（如 `32K`、`16:32M`） | `256K:256M`（11 档） |
| `--begin`（`-b`） / `--end`（`-e`） | 起始和目标结束字节数（与 `--size` 等价） | 带单位字节数（`B`/`K`/`M`/`G`） | `256K` / `256M` |
| `--factor`（`-f`） / `--increment`（`-i`） | 倍增因子或线性字节步长（二者互斥） | 大于 1 的有限数值（如 `1.5`、`2`） / 字节步长 | `--factor 2` |
| `--alg` | 完整对外算法名（可重复；要求单算子，仅作用于 API） | 完整算法名（如 `'sole[mesh]'`） | （无，测全部候选） |
| `--sync` | 计时轮同步方式：`mpi`（Host 放行）或 `device`（设备侧 16B 对齐轮，仅 API） | `mpi` / `device` | `mpi` |
| `--soc` | 目标芯片平台（`a5`=`ascend950`，`a6`=`ascend960dt`） | `a5` / `a6` / `ascend950` / `ascend960dt` | `a5` |
| `--query-only` | 仅查询候选（要求 API 模式、单算子单类型，不生成性能 CSV） | 开关 | 关闭 |
| `--check-env` | 环境预检，不构建算子或运行性能测试 | 开关 | 关闭 |
| `--skip-build` | 跳过算子包构建，校验并复用已安装包 | 开关 | 关闭 |
| `--collect-alg` / `--no-collect-alg` | HCCL 测量后额外算法名采集开关 | 开关 | HCCL／对照默认开启 |
| `--output-dir` | 本轮唯一的新结果目录，不可覆盖已有作业 | 目录路径 | 自动创建于 `build_out/runs/` |
| `--help` / `--help-all` | 查看常用参数 / 全部进阶与调测参数 | 开关 | （无） |

长度接受 `B/K/KB/KiB/M/MB/MiB/G/GB/GiB`，按 1024 换算。只给一个范围端点时，另一个保留默认值；不要把用户的单点需求转换为单端点范围。倍增序列包含首个不小于结束目标的点，线性序列不超过结束值。

按需核对高级参数：`--sync mpi|device`（默认 mpi，device 仅 API 性能路径）、`--warmup`、`--iterations`、`--skip-build`、`--no-profiling`、`--dry-run`、依赖根目录及 `--env KEY=VALUE`。HCCL 偏斜重试参数只作用于 HCCL，不自动添加以掩盖系统性偏差。

### 跨机场景 `--sync` 识别与选型规则

| 跨机测试场景 | 推荐 `--sync` | 说明 |
| --- | --- | --- |
| 跨机单独压测 API 小消息延迟（`--mode api`，如 `16B~1M`） | 可显式加 `--sync device` | 控制流先跑一次 16B 同算子对齐轮，把跨机 Host MPI 抖动挡在计时窗外；仅在用户关注低延迟/去偏差时推荐，若强制 `--alg` 不支持 16B 或 repeatable executor 则退回 `mpi` |
| 跨机对照标准 HCCL（`--mode all`） | **保持默认 `--sync mpi`** | HCCL 基线固定走 Host 侧同步，**禁止**为 API 单独自动追加 `--sync device`，确保两侧起跑口径一致；结果核验同时看 `node_local` 与 `cross_node_residual` 两列启动偏差 |
| 单机或大消息带宽压测（如 `≥ 1M`） | **保持默认 `--sync mpi`** | Host 启动偏差相对毫秒级耗时可忽略，避免每轮额外执行一次对齐轮及倍增 trace |

## 查询规则

保留用户是否显式指定长度和算法，不能为了“补齐默认参数”改变查询范围。

| 用户输入 | 查询行为 | 命令生成要求 |
| --- | --- | --- |
| 指定完整算法名，无论是否指定长度 | `dataLen=0`，核对名称是否在候选中 | 保留 `--alg` 和用户给出的长度，不伪造长度筛选 |
| 未指定算法和长度 | `dataLen=0`，查询当前条件的全部候选 | 不补 `-b/-e/--size` |
| 未指定算法，指定单点 | 透传该点字节数 | 用 `--size L` 或 `-b L -e L` |
| 未指定算法，指定范围 | 按步长逐点查询，候选去重取并集 | 保留起止范围及倍增或线性步长 |

查询还受拓扑、算子、引擎、数据类型与归约类型约束，`dataLen=0`不表示查询所有类型和归约组合。以下查当前条件的全部候选，不触发实测：

```bash
bash run_alg_bench.sh --ranks 8 --devices 8 --query-only --op allgather --engine ccu_sched
```

用户只给 Mesh、NHR 或执行器类名时，先交付或执行相同条件的查询；存在多个匹配时让用户选择。查询未命中就提示不支持，不猜测算法、不绕过查询去执行。

## 支持范围与组合约束

| 引擎 | API 算子 | 实测类型 |
| --- | --- | --- |
| `aicpu_ts` | allgather、allreduce、reducescatter、alltoall、alltoallv | int8、int64、uint64、fp16、fp32、fp64、bf16 |
| `ccu_sched` | 上述五类及 alltoallvwrite | int8、fp16、fp32、bf16 |

- HCCL 无 AllToAllVWrite 基线，CCU HCCL 不启用 bf16，HCCL AllReduce／ReduceScatter 跳过 int8；`all` 模式保留可执行的 API 结果。
- `--alg` 不与多算子组合；仅查询不能组合多个类型、多个算子或 `--mode hccl/all`，也不追加 `--sync`。`--sync device` 不能用于 HCCL-only 模式。
- API 实测未指定算法时，由工具查询并测试候选；不需要 Agent 额外先查询一遍。HCCL 自行选算法，不受 API 候选数量或 `--alg` 控制，相同条件的 HCCL 基线不会按 API 候选重复测量。
- AICPU 默认 comm-only；CCU 默认 profiling 流程已启用探针，无需为普通使用追加 `--comm-only`。`--no-profiling` 下仅按实际产物报告基础结果，不期待完整 profiling 指标。

## 环境与执行规则

只生成命令时不要求用户先完成环境确认。代执行时遵循下列规则：

- 首次 CANN／MPICH／工具路径未由用户亲口给出或在本会话确认时，**必须停下来先向用户询问**（可将环境变量与本机探测到的路径作为候选项列出供确认），合并路径、目标机、多机 Hostfile、适用时的 qrun 策略一次性问完并等待回复；已确认的信息直接沿用。
- 环境变量 `ASCEND_HOME_PATH`、`MPI_HOME` **仅作为候选值展示给用户确认，不可未经确认直接采用**；Host HCCL 独立安装时使用 `HCCL_DIR`，标准测试程序独立放置时用 `HCCL_TEST_DIR`。需要覆盖时用对应的根目录参数。
- 临时补齐已确认 SDK 的 PATH 或加载环境仅作用于本次子 shell，不改 `~/.bashrc`。示例路径不是用户已经选择的安装目录。
- 共享集群首次需要明确是否用 qrun；确认使用后查目标机真实的 `qrun --help` 或用户模板，不猜参数。
- 多机 Hostfile 使用本轮唯一临时文件，首项为实际启动节点，每行如 `server-a:8`。远端须采用匹配的 SDK、MPI、目录布局与非交互 SSH；可用 remote-npu-test 时才使用它，不把外部 skill 当作必备依赖。
- 不擅自安装驱动或 SDK、修改权限、配置密钥、覆盖全局配置或终止他人进程。只读 hccl_test 需要重编译时，可提出复制到可写目录的方案，按用户授权执行。
- 旧版本没有 `--check-env` 时，说明能力差异并检查对应依赖，不把“不认识参数”归类为 CANN 或硬件故障。

`--skip-build` 只在已有可用构建产物、源码及构建相关环境与配置匹配时建议使用；核对相应构建记录，不能只根据“第二次运行”或 Git 工作区干净推断缓存有效。CANN／MPI／依赖、引擎、`--soc`（`a5`/`a6`，工具会校验包 marker 中的 `compute_unit`）或包配置变化后，按工具校验结果重新构建；不强行绕过缓存校验。

## 常用命令

已配置环境时，只需在工具目录执行：

```bash
# 单点 API 测试；旧版本可用 -b 32K -e 32K。
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine aicpu_ts --size 32K

# 多算子、多类型批跑。
bash run_alg_bench.sh --ranks 8 --devices 8 --ops allreduce,allgather --engine aicpu_ts --dtype fp16,fp32 --size 1M

# API 与标准 HCCL 对照。
bash run_alg_bench.sh --mode all --ranks 8 --devices 8 --op allreduce --engine aicpu_ts --size 32K:1M

# 多机 API 设备侧同步（小消息低偏差）；Hostfile 内容须与实际环境一致。
bash run_alg_bench.sh --hostfile /实际/hostfile --op allreduce --engine ccu_sched --sync device --size 32K:1M
```

结果识别、指标解释与 AB 规则统一见[结果判定与 AB 对比](results-and-ab.md)，失败初诊见[分诊手册](triage-playbook.md)。
