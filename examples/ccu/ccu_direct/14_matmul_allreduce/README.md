# CCU自定义计算MatMul + AllReduce性能样例

## 概述

本样例展示如何通过AICore执行MatMul计算，并以计算结果作为输入，通过CCU以直调`<<<>>>`方式执行AllReduce通信，实现计算与通信融合。

- 输入`A[M,K]`、`B[K,N]`为`half`，输出`C[M,N]`为`float32`；`B`以转置形式`B^T[N,K]`存放。
- K轴按rank切分：`KLocal = KK / rankSize`，由环境可见NPU设备数决定rankSize。
- 计算侧按N方向多核切分（`SINGLE_CORE_N = NN / 8`），M方向由单核覆盖（`SINGLE_CORE_M = MM`）。
- `tempGm`采用ping-pong双buffer复用：只申请`PP_NUM * BASE_M * NN * sizeof(float)`。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
| --- | --- |
| Ascend 950PR&950DT系列产品 | >= CANN 9.1.0 |

## 目录结构介绍

```text
14_matmul_allreduce
├── CMakeLists.txt    // 编译工程文件
├── README.md         // 中文样例说明
├── README_en.md      // 英文样例说明
├── run.sh            // 一键构建运行脚本
├── main.asc          // Host侧流程
├── data_utils.h      // 文件读写与切片读取工具
├── matmul_kernel.h   // MatMul Kernel侧实现及CcuMappedAddrs
├── allreduce_kernel.h // CCU AllReduce Kernel侧实现
└── scripts
    ├── gen_data.py   // 输入与golden数据生成脚本
    └── verify_result.py // 结果校验脚本
```

## 样例描述

### 样例规格

| 项目 | 说明 |
| --- | --- |
| 通信模式 | HCCL通信域内CCU AllReduce |
| 调用方式 | AICore Kernel直调`<<<>>>`，CCU Kernel直调`<<<>>>` |
| 数据类型 | 输入A/B为half，输出C为float32 |
| 矩阵规格 | 由`M/K/N`参数指定，支持场景见下表 |
| 支持rank数 | 由环境可见NPU设备数决定，不超过`CCU_MAX_RANK_SIZE`，且`K`可被`rankSize`整除 |

本样例目标场景如下（代码不做shape限制）：

| 场景 | 瓶颈类型 | 输入A shape / dtype | 输入B shape / dtype | 输出C shape / dtype |
| --- | --- | --- | --- | --- |
| 场景1（默认） | 计算bound（计算时间大于通信时间） | `[4096, 16384]` / `half` | `[16384, 8192]` / `half` | `[4096, 8192]` / `float32` |
| 场景2 | 通信bound（通信时间大于计算时间） | `[4096, 8192]` / `half` | `[8192, 8192]` / `half` | `[4096, 8192]` / `float32` |

两种场景M、N相同，输出及AllReduce通信数据量相同；场景1的K更大，MatMul计算时间大于通信时间；场景2的K减半，通信时间大于计算时间。

### 实现流程

1. 环境与通信域初始化
   - 初始化ACL和HCCL通信域，获取当前环境中的NPU数量并确定`rankSize`。
   - 每个Device创建一个rank，按`KLocal = KK / rankSize`读取输入文件（`input/x1_gm.bin`、`input/x2_gm.bin`）的本rank分片，得到`A_local[M,KLocal]`与`B^T_local[N,KLocal]`。
2. 数据准备（Host）
   - 申请`tempGm`（ping/pong两块，每块`BASE_M * NN * sizeof(float)`）和完整`outGm`（`MM * NN * sizeof(float)`）。
   - 为`tempGm`、`outGm`申请CCU内存Token；预留CKE event：正向就绪（按buffer与核分组复用）和反向free（ping/pong）。
   - 基于HCCL通信域申请CCU Channel、CCU实例，组装`CcuMappedAddrs`（`eventVa[]`、`freeEventVa[]`、`kLocal`）与`CcuAllReduceKernelArg`（通道、地址/token、`eventMask`等）。
3. AIC MatMul计算
   - AIC按`baseM × baseN`子块计算，K方向按`baseK`累加，fp32结果`Fixpipe`到`tempGm`；循环顺序为`mBlockIdx`（row-block/通信tile）外层、`nBlockIdx`内层、`kBlockIdx`最内。
   - 每个row-block大小为`BASE_M × NN`；`CopyOut`按tile奇偶写入ping/pong：tile `t`写入`buffer[t & 1]`。
   - Kernel模板保留基础切分参数为编译期常量，`kLocal = KK / rankSize`作为运行期参数经`CcuMappedAddrs.kLocal`传入，用于GM偏移、`kLoopCount`与`DataCopy`步长，便于适配不同`rankSize/KK`。
4. 正向同步（AIC → CCU）
   - 写回完成后，各N方向核心在对应buffer的CKE event上置入自己的bit（当前8核写bit0..7，掩码`0xFF`），由CCU等待全部bit置满。
   - `SignalTile`使用`SetFlag/WaitFlag<HardEvent::FIX_S>`做PIPE_S等待PIPE_FIX，确保`Fixpipe`写完`tempGm`后再写event。
   - 正向就绪event按ping/pong buffer复用，`ccu::event_wait`消费后自动清零；AIC复用同一buffer前会等待反向free事件，因此不会与未消费的旧bit冲突。
5. 反向同步（CCU → AIC）
   - AIC复用同一buffer前必须等CCU完成对上一个同buffer tile的读取。
   - CCU在tile的`GroupCopy`和所有对端`write_reduce`完成后，通过`ccu::event_record`置位对应buffer的free event（后续仍会复用该buffer时）。
   - AIC在写tile前（首个nBlock的`CopyOut`之前）通过`ReadGmBypassDCache`轮询free event Va的bit0（带`Nop`退避），读到位后再写ping/pong buffer；等待点放在首个nBlock计算之后、`CopyOut`之前，可让首个子块计算与CCU释放重叠。
   - CCU处理下一同buffer tile时，在等待到该tile的正向就绪（说明AIC已读取上一轮free并完成写回）后，通过`event_wait`清除上一轮free bit；轮末两个tile不再置free，轮间状态自动清空，无需Host清计数。
6. CCU AllReduce（逐tile处理，`__ccu_host__`翻译期展开）
   1. 对每个核分组执行`ccu::event_wait`，等待该buffer的AIC正向就绪信号。
   2. `GroupCopy`：本端`tempGm[tile]`经MS/ccu_buffer拷贝到本端`outGm[tile]`（使用`loop`/`loop_group`多路克隆）。
   3. `INIT_SYNC`：各rank通过`notify_record`/`notify_wait`确认`outGm[tile]`已初始化。
   4. `write_reduce`：将本端`tempGm[tile]`以FP32 SUM归约写入各对端`outGm[tile]`，并`event_wait`等全部对端完成。
   5. 释放buffer：通过`ccu::event_record`置位free event通知AIC该buffer可复用。
   - `outGm`最终为完整`[M,N]` fp32行主序结果，Host直接拷出写`output/output.bin`。
7. 双流下发与多轮执行
   - 双流下发：AIC(matmul)在`streamAic`，CCU(allreduce)在`streamCcu`并发执行，每轮结束分别synchronize。
   - 使用非0 `binary_cache_tag`演示CCU Kernel缓存命中（首轮注册，后续轮复用）。
8. 结果校验与资源释放
   - 将`outGm`拷贝回Host侧写出`output/output.bin`，打印部分输出与golden参考值，使用`scripts/verify_result.py`校验结果。
   - 销毁HCCL通信域、Stream和Device侧内存。

## 编译运行

在本样例根目录下执行如下步骤，编译并运行样例。本样例仅支持NPU运行模式。

- 配置环境变量

  请根据当前环境上CANN开发套件包的安装方式配置环境变量，并开启CCU调度模式。

  ```bash
  source ${install_path}/cann/set_env.sh
  export HCCL_OP_EXPANSION_MODE=CCU_SCHED
  ```

  > **说明：** `${install_path}`为CANN包安装目录，未指定安装目录时默认安装至`/usr/local/Ascend`。

- 样例执行

  在本样例目录下执行如下命令。

  场景1（默认，计算bound）：

  ```bash
  python3 scripts/gen_data.py
  bash run.sh
  python3 scripts/verify_result.py output/output.bin output/golden.bin
  ```

  场景2（通信bound）：

  ```bash
  python3 scripts/gen_data.py -M=4096 -K=8192 -N=8192
  bash run.sh -M=4096 -K=8192 -N=8192
  python3 scripts/verify_result.py output/output.bin output/golden.bin
  ```

  > **说明：** `run.sh`的`-M/-K/-N`为编译期宏参数，修改shape会触发重新编译；`scripts/gen_data.py`需使用相同参数重新生成输入与golden。

- 编译选项说明

  | 选项 | 可选值 | 说明 |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu`（默认） | 运行模式，本样例仅支持NPU运行 |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` | 对应Ascend 950PR&950DT系列产品，默认值为`dav-3510` |
  | `MATMUL_MM` / `MATMUL_KK` / `MATMUL_NN` | 正整数 | 矩阵M/K/N规模，默认对应场景1，可通过`run.sh -M/-K/-N`覆盖 |

- 执行结果

  运行成功后终端会输出rank写文件信息、CCU Kernel缓存命中状态（`HIT`/`MISS`）以及部分输出与golden参考值；`verify_result.py`输出`test pass!`表示结果正确。

## 注意事项

- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- 运行前必须设置`HCCL_OP_EXPANSION_MODE=CCU_SCHED`。
- 当前样例会使用环境中可见的全部NPU设备，设备数量不能超过`CCU_MAX_RANK_SIZE`。
- 同一tile的全部N方向核心需能同时驻留，`NUM_BLOCKS`不应超过设备可同时调度的AIC核数，否则可能形成调度死锁。
- 反向同步采用free event：CCU置位free，AIC轮询读取，CCU在等待下一tile就绪后清零，轮末自动清空；修改shape后需用相同`-M/-K/-N`重新生成输入数据。
