# AICPU_TS 后端

`aicpu_ts` 在每张卡上测本地 SDMA copy，在双卡间分别测 UDMA read 和 write。双向模式下，两个发起端各搬运一份有效载荷。`engine_comparison` 复用相同的 UDMA 单向 immediate 路径，和其他引擎按同一数据流方向、字节数及计时口径比较。

本后端使用独立的设备库、固定长度参数、按深度分批、设备内计时、Host 流事件计时和逐样本内容校验。本地 SDMA 源和目的缓冲区分别至少申请 2 MiB，采用大页优先策略。实际传输、校验和带宽计算只使用指定的有效载荷。

标准与自定义加载均使用 `AscbandwidthTs` 入口。Host 与设备内核的参数和报告布局必须匹配。升级或回退时，请使用同一次构建的可执行文件和设备包，重新部署后启动新进程。

## 构建与部署

`ABW_ENABLE_AICPU_TS` 默认为 `ON`。离线版只列举用例和生成计划，启用 `ABW_ENABLE_CANN` 后才编译设备后端。若已有构建目录缓存了旧值 `OFF`，请显式传入 `-DABW_ENABLE_AICPU_TS=ON` 或使用新的构建目录。

在已加载 CANN Toolkit 环境的 Linux 主机上，可按以下方式仅构建 Runtime 和 AICPU_TS。完整的 `engine_comparison` 对比还需要启用 NBI 和 CCU。

```sh
cmake -S . -B build-ts -DABW_ENABLE_CANN=ON \
  -DABW_ENABLE_DIRECT=OFF -DABW_ENABLE_NBI=OFF -DABW_ENABLE_CCU=OFF
cmake --build build-ts -j
./build-ts/ascbandwidth --plan -t aicpu_ts --devices 0 --op copy --size 64KiB
./build-ts/ascbandwidth --plan -t aicpu_ts --devices 0,1 --op read --mode batch --depth 1000 --size 1MiB
```

`--plan` 只展开计划。移除 `--plan` 才会占用所选逻辑设备。设备二进制和描述文件位于可执行文件同级的 `aicpu_ts/libascbandwidth_ts.{so,json}`。从构建目录直接运行或以 `cmake --install build-ts --prefix <独立目录>` 部署时，均须保留这一相对位置。运行时需要先加载对应 CANN 环境，并保留 `ASCEND_HOME_PATH`。

在 x86_64 Linux 上，`abw_ts_kernel` 使用 Toolkit 自带的 `toolkit/toolchain/hcc/bin/aarch64-target-linux-gnu-g++` 交叉编译 AArch64 设备库。Host 库继续使用项目的 C++ 编译器。仅需重建设备库时可运行 `cmake --build build-ts --target abw_ts_kernel`。AArch64 主机采用本机 C++ 编译器。部署时还需保留 `bin/aicpu_ts/standard/libascbandwidth_ts.json` 供标准模式使用。

## AICPU 加载与部署

默认使用 `ABW_TS_LOADER=standard`。HCOMM 在标准 AICPU 调度进程中初始化通信线程。ABW 通过模式 0 注册 `aicpu_ts/standard/libascbandwidth_ts.json` 中的 `AICPUKernel`，使 `AscbandwidthTs` 在同一进程中查询并使用 RTSQ。模式 0 不上传本地动态库。设备必须能在初始化时加载同版内核及其 asc-comm 依赖。

在项目根目录生成设备包。下文使用 `build-ts`，完整构建时替换为实际构建目录。需要 GNU tar。

```sh
cmake --build build-ts --target abw_ts_package
```

该目标仅生成未签名的 `aicpu_ts/aicpu_ascbandwidth_ts.tar.gz`。要求签名的环境应通过平台规定的签名和部署流程安装同版内核。构建、安装和运行均不会更改驱动验签策略。

仅当个人 Toolkit 允许未签名包时，才使用以下命令。部署前停止使用该 Toolkit 的任务，避免并发安装。脚本要求 Python 3.9 及以上版本。

```sh
python3 scripts/deploy_aicpu_ts.py --build build-ts --cann-home "$ASCEND_HOME_PATH" --install-unsigned
python3 scripts/deploy_aicpu_ts.py --build build-ts --cann-home "$ASCEND_HOME_PATH"
```

脚本拒绝写入 `/usr` 或 `/opt/Ascend` 下的系统安装。若已存在内容不同的同名包或描述文件，请先核实版本及签名要求。确认可以替换时，在安装命令中追加 `--replace-existing`。

脚本核对 `ASCEND_HOME_PATH`、构建缓存中的 Toolkit 路径、AArch64 设备库、包内 SHA-256 清单和标准 JSON。不加 `--install-unsigned` 时只检查本次构建的未签名包是否已部署。显式安装时，脚本先将需要替换的文件备份至构建目录下的 `abw-ts-backup-*`，再写入以下文件。遇到冲突的登记项时停止，写入异常时尝试回滚。

- `opp/vendors/cust/aicpu/kernel/aicpu_ascbandwidth_ts.tar.gz`
- `opp/vendors/cust/aicpu/config/libascbandwidth_ts.json`
- `conf/ascend_package_load.ini`

重新构建内核或升级 Toolkit 后需重新核对部署。使用新的进程运行短测。`--doctor` 仅检查 Host 环境。设置 `ABW_TS_TRACE=1` 后，可在同一设备日志中核对 `RunAicpuIndOpThreadInit` 与 `AscbandwidthTs` 的调度进程 PID 以及 `RTSQ mapping` 和 `transfer` 的返回值。

```sh
./build-ts/ascbandwidth --doctor
./build-ts/ascbandwidth -t aicpu_ts --devices 0 --op copy --mode immediate --size 1MiB -i 1 --warmup 1 --loopCount 2
```

仅在诊断时显式指定 `ABW_TS_LOADER=custom`。该实验模式使用模式 2 预加载 Toolkit 中的 `libasccomm_aicpu.so`，再以模式 1 加载本地内核。自定义调度进程可能无法访问标准进程的 RTSQ。任一模式失败均不会自动切换或重复提交。

## 运行约束

- **SDMA** 使用单 rank HCCL 通信域获取 TS 线程，源和目标由 `aclrtMalloc` 独立分配。通信域需支持单 rank 的 AICPU_TS 线程申请。无需远端通道。
- **UDMA** 在两端以同一顺序选择 UB_CTP 路径。两端都须申请通道，单向操作仅由发起方执行内核。单向每端至少需要 `S` 字节 CCL buffer，双向至少需要 `2S` 字节以分离收发区。核内预热还需独立的目的区，因此每端单向预留 2S，双向预留 3S。容量不足时减小负载或用 `--warmup 0` 关闭预热。
- **AICPU_TS_PRIVATE_ABI** 表示 `compat.h` 依赖 CANN 的 `pkg_inc/hcomm/hcomm_res_entity_defs.h` 和 HAL。设备侧检查实体的版本、魔数、长度、引擎、队列类型以及 UDMA 保留槽的类型和大小。升级 HCOMM、Runtime、asc-comm 或驱动后需要重新构建并做短测。后续应由 asc-comm 对外提供可确认完成或明确失败的接口，移除实体解引用和 HAL 轮询。

## 同步、计时与校验

独立 `aicpu_ts` 的 batch 用例默认在每个样本的同一 Kernel 内预热 100 轮。1 MiB 下，正式计时覆盖 1000 轮、深度为 1000 的单批。预热与正式批共享只读源，分别校验目的区和完成计数。双向 UDMA 在预热结束后和正式计时停止后，分别使用通道通知 2、3 与对端同步并等待本地 RTSQ。单向传输不等待被动端通知。immediate 和跨引擎对比沿用独立预热。

若 `warmup_in_kernel=true`，仅 `kernel_ns` 对应正式负载。原始 `elapsed_ns`、`coordinated_ns` 包含预热和同步，此时不输出下表中的 Event 和公共窗口带宽。队列预检按分片上界、单批最大请求数及 drain 预留检查 RTSQ 和 UDMA JFS。容量不足或缺失 JFS 上下文时报告 -12，减小 `--depth` 或 `--chunk` 后重试。

1. Host 在计时前使用带 rank 和样本编号的不同数据填充源区，并用另一模式初始化目标区。清空结果记录。所有 rank 就绪后开始。
2. Host 在同一流上依次下发起始事件、AICPU 内核和结束事件。内核在提交前按 HCOMM 的顺序只读查询当前线程的 RTSQ head、tail、depth 和 base，核对本进程映射与 HCOMM 已发布的队列信息。任一查询失败或映射不一致均禁止提交。immediate 每次提交一条，batch 每组最多提交 `depth` 条，支持 1 至 1000，最后不足一组也等待完成。
3. UDMA 在本地 RTSQ 上追加 `asccomm_channel_drain_on_thread`，批模式在 `asccomm_batch_mode_end` 时发布。SDMA 无远端 drain。两种路径都检查本地 RTSQ 的 head 到达本组 tail，超过时限即失败。
4. 流同步并完成跨 rank 屏障后，Host 校验结果版本、样本编号、原语次数、完成组数及计时有效性。每端完整比对源区和目标区，单向的被动接收方也执行校验。验证覆盖每个样本的最终内容，无法区分同一样本内多次写入相同值的先后。

设单方向有效载荷为 `S` 字节，分片上限为 `C`，循环次数为 `R`。每个发起端提交 `N = R × ceil(S / C)` 次，等待 `ceil(N / depth)` 组完成。

| 指标 | 计算方式与口径 |
| --- | --- |
| `submit_ns_per_op` | 设备上用 `CNTVCT_EL0` 计每个原语调用前后之差，累积值乘 `10⁹ / CNTFRQ_EL0 / N`。不含 batch 起止和 drain 等待。 |
| `kernel_interval_us` | 设备内首组开始到末组等待完成的时间，按计数器频率换算后跨样本取中位数。排除内核下发、队列初始化和 Host 校验。 |
| `payload_GBps` | 独立 `aicpu_ts` 按 `S × R / T_kernel_ns` 计算单向速率。同步保留 `event_payload_GBps`，包含内核下发和设备等待。`engine_comparison` 统一采用流事件。 |
| `read_write_estimate_GBps` | SDMA 本地 copy 的读写流量估算为有效载荷带宽的两倍。 |
| `sum_of_rates_GBps` | 双向时，将各方向的核内带宽分别聚合后相加。对应的事件结果为 `event_device_N_GBps` 和 `event_sum_of_rates_GBps`。 |
| `coordinated_GBps` | 双向每个样本按共同的 Host 屏障窗口取 `2 × S × R / T_host_ns`，再跨样本取中位数。 |

`test_schedule.cpp` 在无 CANN 的 Host 上验证分片、尾批、失败路径和计时边界。它不覆盖设备库加载、实际 DMA 或链路性能。设备侧自定义失败码 `-1` 至 `-7` 分别为线程实体不兼容、UDMA drain 资源不可用、设备 ID 转换失败、读取 tail 失败、读取 head 失败、等待超时、参数无效。`-8` 表示 HAL 查询 RTSQ 基址失败，`-9` 表示基址为空或映射不匹配，`-10` 表示查询深度失败，`-11` 表示深度或队列位置不一致。其余原语错误码原样返回。

自定义进程在首次提交前已确认映射不匹配，或 HAL 明确报告当前操作不支持、无权限、处理器类型不允许时，该计划返回 `UNSUPPORTED`。其他 HAL 错误保留为 `FAILED`，例如 `HAL=3` 表示 `DRV_ERROR_INVALID_VALUE`。诊断信息中 `head/tail/depth/base_rc` 为各自的 HAL 返回码，只有对应返回码为零时相应读数有效。日志不输出队列基址。

需要排查设备故障时，可使用 `ABW_TS_TRACE=1` 开启阶段日志。若工具包提供 `DlogRecord`，可在设备运行日志中搜索 `[ascbandwidth] TS`。诊断日志有额外开销，正式测量时保持关闭。

## 已知限制

自定义进程可能无法访问分配给标准调度进程的队列。若首次只读查询返回 `DRV_ERROR_INVALID_VALUE` 且提交数为零，检查加载模式和内核部署。映射未确认时工具不会提交 DMA、尝试其他队列或输出带宽。标准调度进程的可用性也需要在目标版本和设备上单独验证。
