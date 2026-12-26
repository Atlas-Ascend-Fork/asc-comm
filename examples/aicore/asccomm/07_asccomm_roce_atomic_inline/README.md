# Asccomm AIV RoCE Atomic/Inline MPI样例

## 概述

本样例在Ascend C AIV Kernel中直接调用Asccomm RoCE普通接口，覆盖`atomic_faa_nbi`、`atomic_cas_nbi`、`write_value_nbi`、`init`、`commit`和`drain`。`atomic_faa_nbi`与`atomic_cas_nbi`验证`int64_t`与`uint64_t`；`write_value_nbi`验证全部支持的数据类型：`int8_t`、`uint8_t`、`int16_t`、`uint16_t`、`half`、`bfloat16_t`、`int32_t`、`uint32_t`、`float`、`int64_t`、`uint64_t`和`double`。Host侧使用MPI管理多进程，负责初始化HCCL通信域、注册通信内存、创建RoCE P2P通道，并在Kernel执行完成后校验结果。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
|------|-------------|
| Ascend 950PR&950DT系列产品 | >= CANN 9.3.0 |

## 目录结构

```text
07_asccomm_roce_atomic_inline
├── CMakeLists.txt
├── README.md
├── README_en.md
├── roce_atomic_inline.asc
├── roce_atomic_inline_def.h
└── roce_atomic_inline_kernel.cpp
```

## 功能说明

rank i 与 rank i + N/2 两两成对通信，其中 N 为 rank 总数。每个rank只创建到唯一对端的RoCE通道。

Kernel内的调用顺序为：

```cpp
asccomm.init(...);                                  // 初始化Asccomm UB工作空间
asccomm.atomic_faa_nbi<uint64_t, false>(...);      // 延迟提交远端fetch-and-add
asccomm.atomic_cas_nbi<uint64_t, false>(...);      // 延迟提交远端compare-and-swap
asccomm.write_value_nbi<int8_t, false>(...);       // 依次覆盖12种inline标量类型
// ...
asccomm.write_value_nbi<double, false>(...);
asccomm.commit<PIPE_S>(channel);                   // 统一触发doorbell
asccomm.drain<PIPE_MTE3>(channel);                // 等待CQE完成
```

## 数据布局

每个rank注册一块4096字节通信内存，各区域偏移如下：

| 偏移 | 用途 |
| --- | --- |
| `[0, 16)` | `atomic_faa_nbi` 结果，`uint64_t` 和 `int64_t` 各占 8 字节 |
| `[128, 192)` | `atomic_faa_nbi` 的本地 fetch buffer，不校验 |
| `[192, 208)` | `atomic_cas_nbi` 结果，`uint64_t` 和 `int64_t` 各占 8 字节 |
| `[320, 384)` | `atomic_cas_nbi` 的本地 fetch buffer，不校验 |
| `[384, 576)` | `write_value_nbi` 的 12 个独立槽位，每个槽位16字节，前8字节为值区，值区未写入部分填充 `0xA5`，槽位 `+8` 为哨兵 |
| `[576, 592)` | inline 写入区域末尾的越界哨兵，初值 `0xDEADBEEFCAFEBABE`，不参与写入 |

窄类型和64位类型分别写入独立槽位。值区初始填充 `0xA5A5A5A5A5A5A5A5`，Host 侧检查 `sizeof(T)` 到8字节之间的填充是否保持不变，并检查每个槽位的 `+8` 哨兵。
槽位顺序从偏移 `384` 开始，依次为 `int8_t`、`uint8_t`、`int16_t`、`uint16_t`、`half`、`bfloat16_t`、`int32_t`、`uint32_t`、`float`、`int64_t`、`uint64_t` 和 `double`，相邻槽位间隔 16 字节。

Kernel结束后，Host侧校验FAA与CAS的4个原子操作结果、12个inline值以及每个槽位的哨兵。

末尾哨兵区 `[576, 592)` 用于发现整个 inline 区域的越界写。`write_value_nbi` 只应写入 `sizeof(T)` 字节；如果实际写入长度超出类型大小，额外数据会覆盖当前槽位的哨兵，Host 侧会报告对应槽位的偏移。

## 编译

```bash
cd examples/aicore/asccomm/07_asccomm_roce_atomic_inline
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

如果要使能 `ASCENDC_DEBUG`，请将 CMakeLists.txt 中的 ASCENDC_DEBUG 设置为 ON。
如需启用支持 CX7 网卡的 RoCE 后端，请将 CMakeLists.txt 中的 ASCCOMM_ROCE_BACKEND_MLX5 设置为 ON。

RoCE 后端由 Kernel 侧模板参数选择：`asc::asccomm<asc::COMM_PROTOCOL_ROCE>` 默认使用 1825 网卡（`COMM_PROTOCOL_ROCEV2_HNS1825` 为其别名），`asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` 使用支持 CX7 网卡的 RoCE 后端。本样例默认在 Kernel 侧使用 1825 网卡，已覆盖 `atomic_faa_nbi`、`atomic_cas_nbi` 和 `write_value_nbi`。Host 侧创建通信通道仍使用 `COMM_PROTOCOL_ROCE`，与实际 NIC 类型无关。

## 使能MPI环境变量

此处内容根据实际环境中MPI安装路径进行调整。

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## 运行

```bash
cd examples/aicore/asccomm/07_asccomm_roce_atomic_inline
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_atomic_inline
```

运行成功时输出：

```text
[rank 0] asccomm_roce_atomic_inline | peer=2 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
[rank 1] asccomm_roce_atomic_inline | peer=3 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
[rank 2] asccomm_roce_atomic_inline | peer=0 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
[rank 3] asccomm_roce_atomic_inline | peer=1 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
RESULT | Example=asccomm_roce_atomic_inline | Status=PASS
```

## 注意事项

- 运行需要至少2张NPU，rank数必须为偶数且不超过当前可用NPU数量。
- Host 侧通道必须使用 `COMM_PROTOCOL_ROCE`；Kernel 侧默认选择 1825 网卡，构建时可通过 `ASCCOMM_ROCE_BACKEND_MLX5` 选择支持 CX7 网卡的 RoCE 后端。
- 三个数据面接口均使用 `commit=false`，`commit` 是必要步骤；`drain` 返回后才校验数据。
- 本样例验证每个rank被对端修改的远端结果，不校验fetch buffer内容。
