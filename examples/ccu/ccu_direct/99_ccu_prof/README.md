# CCU 数据面接口时延/带宽打点样例

## 概述

本样例面向CCU数据面接口的性能测量，两个目的：**接口时延**（单次调用的全流程耗时）与**数据搬运接口的带宽**（单位时间搬运字节数）。测量手段：msprof采集Kernel内打点的trace，经`ccu_marker.py`自动分析，打屏循环次数、总耗时与平均单次循环耗时；带宽由`搬运字节数 / 平均单次循环耗时`直接得出。样例仅做性能测量，不校验数据；打点提取成功即打屏`test pass`（供冒烟脚本判定）。

通过两条编译参数正交选择测量模式与被测原语（多场景写法同10_ccu_transfer）：`SCENARIO_NUM`选测量模式，`CCU_API`在被测原语家族中选接口（经CMake映射为`CCU_API_ID`注入）：

- 场景1（默认，Mem2Mem家族，默认`ReadMem2Mem`）：Kernel顶层用起点/终点探针（零耗时`event_wait`打点）夹住`CCU_PROF_REPEAT`次串行被测原语（每次完成`event_wait`确认），配对探针的interval即单次调用全流程时延，适合测**mem2mem接口的时延与带宽**。可选原语：
  - `ReadMem2Mem`：`read(ch, local, remote)`——对端片上内存 -> 本端；
  - `LocalMem2Mem`：`local_copy(local, local)`——本端原地拷贝（不跨卡）；
  - `LocalReduceMem2Mem`：`local_reduce(local, local)`——本端原地归约（FP32 SUM，不跨卡）；
  - `WriteMem2Mem`：`write(ch, remote, local)`——本端 -> 对端片上内存；
  - `WriteReduceMem2Mem`：`write_reduce(ch, remote, local)`——本端 -> 对端归约写（FP32 SUM）；
  - `ReadReduceMem2Mem`：`read_reduce(ch, local, remote)`——对端 -> 本端归约读（FP32 SUM）。
- 场景2（ccu_buffer家族，默认`ReadMem2Buf`）：用1个config-based loop加`loop_group`克隆（clone_num=15，max_loop_num=16）展开出16个并发clone，每个clone使用自己32KB（8片连续MS，单CCUA段内搬运上限）的ccu_buffer区域与独立event，按`segBytes = 搬运总字节/16`切分覆盖整个搬运窗口（Read/Write家族为对端窗口、Local家族为本端窗口）：大段（segBytes>32KB）每迭代整32KB交错覆盖（clone间+32KB、迭代间+512KB），小段一clone一段连续覆盖。多并发clone充分占满链路与LoopEngine，适合测**涉及ccu_buffer的数据搬运接口的带宽**。场景2不加探针（loop体内的`event_wait`不产生type15打点）：`loop_group`自身产生type16 `LoopGroup` trace事件，其`dur`即整个并发搬运耗时。可选原语：
  - `ReadMem2Buf`：`read(ch, ccu_buffer, remote)`——对端片上内存 -> 本端CCU Buffer；
  - `WriteBuf2Mem`：`write(ch, remote, ccu_buffer)`——本端CCU Buffer -> 对端片上内存；
  - `LocalMem2Buf`：`local_copy(ccu_buffer, local)`——本端片上内存 -> 本端CCU Buffer（不跨卡）；
  - `LocalBuf2Mem`：`local_copy(local, ccu_buffer)`——本端CCU Buffer -> 本端片上内存（不跨卡）。

两场景共用同一套建链与前同步流程：rank1用`write_variable_with_notify`把源地址与token写入rank0变量槽（硬件保证先写值后发通知）；rank0侧Kernel先`notify_wait`前同步，再按场景执行被测搬运。CCU实例不走自动创建，而是显式创建并定制CCU_BUF（memory slice）为1536（每die全量MS：4个CCUA各1.5M可用 / 4KB），创建后回读各die实际资源数打屏确认。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.1.0 |

## 目录结构介绍

```text
99_ccu_prof
├── CMakeLists.txt          // 编译工程文件
├── README.md               // 中文样例说明
├── README_en.md            // 英文样例说明
├── run.sh                  // 一键构建 + msprof采集 + trace导出 + 时延/带宽汇总
├── main.asc                // Host侧流程（通信域/Channel/CCU实例/Kernel下发）
├── ccu_prof_probe_kernel.h // Kernel侧实现（场景1探针 + 场景2 loop_group）
├── run_bw.py               // 带宽扫描脚本
└── ccu_marker.py           // trace打点提取与汇总（探针配对/LoopGroup事件，成功打屏test pass）

## 样例描述

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | HCCL通信域内CCU数据搬运（读/写/本地拷贝/归约） |
| 调用方式 | CCU Kernel直调`<<<>>>` |
| 应用场景 | 通过编译参数`SCENARIO_NUM`（取值1~2）与`CCU_API`（十选一）选择 |
| 被测接口 | Mem2Mem家族：`ccu::read`/`write`/`local_copy`/`read_reduce`/`write_reduce`/`local_reduce`；buffer家族：`ccu::read`/`write`/`local_copy`的ccu_buffer重载 |
| 测量项 | 场景1：接口时延与带宽；场景2：涉及ccu_buffer的搬运带宽 |
| 支持rank数 | 固定2个 |
| 结果判定 | 仅测性能不校验数据；打点提取成功打屏`test pass` |

### 实现流程

1. 初始化ACL，固定创建2个rank线程；rank1填充源缓冲（确定性模式）并经H2D拷入Device。
2. 申请到对端的CCU Channel，显式创建定制CCU实例（CCU_BUF=1536）并绑定通信域。
3. rank1下发前同步Kernel（写源地址/token并notify）；rank0下发被测Kernel：
   - 场景1：前同步后探针(0x1) -> 循环`CCU_PROF_REPEAT`次被测原语+完成等待(0x4) -> 探针(0x2)（被测原语由`CCU_API`在Mem2Mem家族六选一）；
   - 场景2：前同步后提交loop_group（16并发clone按段切分覆盖整个搬运窗口，循环体每次执行被测原语到/自本clone的ccu_buffer区域后`event_wait`确认；被测原语由`CCU_API`在buffer家族四选一）。
4. run.sh用msprof包裹应用采集trace（`--task-time=l1 --hccl=on`）并导出Chrome trace JSON。
5. 自动调用`ccu_marker.py --summary`提取打点：场景1配对探针（mask 1->2），场景2提取`LoopGroup`事件dur；打屏循环次数、总耗时、平均单次循环耗时，并按提取结果打屏`test pass`/`test fail`。

## 编译运行

在本样例根目录下执行如下步骤，编译并采集运行。本样例仅支持NPU运行模式。

- 配置环境变量

  ```bash
  source ${install_path}/cann/set_env.sh
  ```

- 样例执行

  ```bash
  bash run.sh                        # 场景1 ReadMem2Mem：read(ch, local, remote) 测时延/带宽
  CCU_API=WriteMem2Mem bash run.sh   # 场景1 换测其他 Mem2Mem 原语
  SCENARIO_NUM=2 bash run.sh         # 场景2 ReadMem2Buf：read(ch, ccu_buffer, remote) loop_group 测带宽
  SCENARIO_NUM=2 CCU_API=LocalBuf2Mem bash run.sh # 场景2 换测其他 ccu_buffer 原语
  ```

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` | 对应Ascend 950PR&950DT系列产品，默认值为`dav-3510`（msprof采集目前仅支持`dav-3510`） |
  | `SCENARIO_NUM` | `1`/`2` | 测量模式：1 mem2mem原语串行探针打点（测时延/带宽）、2 ccu_buffer原语loop_group 16并发clone（测带宽），默认为`1` |
  | `CCU_API` | 见上文API清单 | 被测原语：场景1取Mem2Mem家族（默认`ReadMem2Mem`），场景2取ccu_buffer家族（默认`ReadMem2Buf`）；家族与场景不匹配时报错退出 |
  | `CCU_PROF_REPEAT` | 正整数 | 场景1被测原语循环次数（编译期注入），默认`100`；场景2不使用 |
  | `CCU_PROF_BYTES` | 正整数 | 搬运字节数（默认`1048576`）：场景1为单次搬运长度，场景2为16并发clone覆盖的搬运窗口（Read/Write家族为对端窗口，Local家族为本端窗口） |

  除`CMAKE_ASC_ARCHITECTURES`经cmake变量传入外，其余选项均可用同名环境变量在run.sh处覆盖；build与prof数据目录按场景与API独立（`build-s<N>_<API>`、`prof_data_s<N>_<API>`）。

- 执行结果

  运行打屏依次包含：CCU实例各die资源数、被测搬运规模，以及打点汇总的三项统计与`test pass`。场景1：

  ```text
  循环次数: 100
  interval_us 总耗时: 2172.418
  平均单次循环耗时: 21.724180
  test pass
  ```

  场景2：

  ```text
  循环次数: 1
  interval_us 总耗时: 27.381699
  平均单次循环耗时: 27.381099
  test pass
  ```

  采集的trace JSON位于`prof_data_s<N>_<API>/PROF_*/mindstudio_profiler_output/`；如需逐对探针明细（场景1）或带marker泳道的trace副本，可手动执行`python3 ccu_marker.py <trace.json> [-o markers.json | --mark-trace]`。

## 时延与带宽测算

- 场景1（探针模式）：接口时延 = `平均单次循环耗时`（一次被测原语的下发 + 搬运 + 完成确认全流程，Local家族无跨卡段）；带宽 = `CCU_PROF_BYTES / 平均单次循环耗时`。
- 场景2（loop_group模式）：全窗口并发搬运耗时 = `LoopGroup`事件`dur`（即汇总中的`平均单次循环耗时`）；带宽 = `CCU_PROF_BYTES / LoopGroup事件dur`（Local家族测的是本端窗口搬运带宽）。
- 扫尺寸看带宽：对`CCU_PROF_BYTES`取一系列递增值分别执行（如512KB/1MB/2MB/4MB），按上式计算各尺寸带宽，观察带宽随尺寸的饱和曲线。注意场景2要求窗口被16整除且超过512KB时被512KB（16×32KB）整除（512KB、1MB、2MB、4MB均满足）。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证（`BUILD_ONLY=1 bash run.sh`）。
- 运行前必须设置`HCCL_OP_EXPANSION_MODE=CCU_SCHED`（run.sh默认已带）。
- 场景2的切分约束：`CCU_PROF_BYTES`须被16整除；超过512KB时须被512KB整除，否则样例打屏报错退出（默认1MB满足约束）。
- 场景1 trace中mask=0x6的Wait为前同步等待、mask=0x4的Wait为单次搬运完成等待，均不计入被测区间；缺Mask字段的Wait事件为上报层背景事件，`ccu_marker.py`已自动跳过；rank1源侧泳道无带Mask的Wait，属预期。
- 场景2 trace中无mask 1/2探针（loop体内`event_wait`不产生type15打点），时延统计取type16 `LoopGroup`事件；场景1与场景2的统计口径见上文"时延与带宽测算"。
