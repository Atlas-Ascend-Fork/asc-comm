# Asccomm AIV RoCE 批量 write_nbi/read_nbi 样例

## 概述

本样例使用 MPI 管理多进程，在每个 MPI rank 上选择一张 NPU，并通过 RoCE
`COMM_PROTOCOL_ROCE` 通道验证 `asccomm.h` 提供的批量接口：

- `make_batch_handle`
- 入参为 `asc::roce_batch_handle` 的 `write_nbi`
- 入参为 `asc::roce_batch_handle` 的 `read_nbi`
- `batch_commit`
- `drain`

rank i 与 rank i + N/2 两两成对通信，其中 N 为 rank 总数：

- 2 卡：rank 0 ↔ rank 1
- 4 卡：rank 0 ↔ rank 2，rank 1 ↔ rank 3
- 8 卡：rank 0 ↔ rank 4，rank 1 ↔ rank 5，rank 2 ↔ rank 6，rank 3 ↔ rank 7

每个 rank 只与唯一对端建立通道。在同一个 batch handle 中连续调用 1000 次
`write_nbi` 和 1000 次 `read_nbi`；第 `i` 次调用在段内的地址偏移为 `i * 64` 字节。
`write_nbi` 从本 rank 源数据段的 `i * 64` 处读出，写入对端 write 结果段的 `i * 64` 处；
`read_nbi` 从对端源数据段的 `i * 64` 处读出，写入本 rank read 结果段的 `i * 64` 处。
提交和完成等待结束后，各 rank 校验对端 rank 写入的 1000 个数据片段以及从同一对端读回的
1000 个数据片段。
除最后一次 `write_nbi` 和最后一次 `read_nbi` 外，其余 WQE 均通过 `cqe=0` 配置关闭完成事件
生成；最后两次操作使用默认 config 模板参数，其 `cqe=1`。因此整批 2000 个 WQE 只产生
2 个 CQE，`drain` 内的 `poll_cq` 只需等待并处理这 2 个完成事件。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
|------|-------------|
| Ascend 950PR&950DT系列产品 | >= CANN 9.3.0 |

## 目录结构

```text
05_asccomm_roce_batch_write_read
├── CMakeLists.txt
├── roce_batch_write_read.asc // MPI、ACL、HCCL 通道和结果校验
├── roce_batch_write_read_kernel.cpp // AIV Kernel 批量接口调用
├── roce_batch_write_read_def.h    // Host/Kernel 共享常量和上下文
├── README.md
└── README_en.md
```

## 数据布局

每个 rank 注册一块通信内存，大小为 `3 * 1000 * 64` 字节：

| 区域 | 用途 |
| --- | --- |
| `[0, 64000)` | 本 rank 的源数据 |
| `[64000, 128000)` | 接收对端 rank 的 `write_nbi` 结果 |
| `[128000, 192000)` | 保存本 rank 从对端读回的 `read_nbi` 结果 |

批量 WQE 缓冲区位于 Kernel 的 VECOUT UB 中，大小为 `2000 * 64` 字节。

## 编译

先加载 CANN 环境，然后在本目录执行：

```bash
cd examples/aicore/asccomm/05_asccomm_roce_batch_write_read
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

如果要使能 `ASCENDC_DEBUG`，请将 CMakeLists.txt 中的 ASCENDC_DEBUG 设置为 ON。
如需启用支持 CX7 网卡的 RoCE 后端，请将 CMakeLists.txt 中的 ASCCOMM_ROCE_BACKEND_MLX5 设置为 ON。

编译本样例要求 MPI C++ 编译器（`mpicxx`）可用。

RoCE 后端由模板参数选择：`asc::asccomm<asc::COMM_PROTOCOL_ROCE>` 默认使用 1825 网卡（`COMM_PROTOCOL_ROCEV2_HNS1825` 为其别名），`asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` 使用支持 CX7 网卡的 RoCE 后端。本样例默认使用 1825 网卡；Host 侧创建通信通道固定使用 `COMM_PROTOCOL_ROCE`，与实际网卡类型无关。

## 使能MPI环境变量

此处内容根据实际环境中MPI安装路径进行调整。

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## 运行

在单机多卡环境中，用 MPI 启动进程数个数的 rank，每个 rank 使用同编号的 NPU。rank数必须是大于等于2的偶数：

```bash
cd examples/aicore/asccomm/05_asccomm_roce_batch_write_read
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_batch_write_read
```

`-n 4` 表示启动4个MPI进程，即4个通信rank；每个进程默认使用同编号的NPU。4可按实际NPU数量替换，必须是大于等于2的偶数。

运行前需要确保 NPU 间的 RoCE 链路可用，MPI rank 数量不超过本机 NPU 数量，并为 MPI 进程
设置访问 NPU 所需的环境变量。运行成功时输出：

```text
[rank 0] asccomm_roce_batch_write_read | peer=2 write_nbi=1000 read_nbi=1000 | PASS
[rank 1] asccomm_roce_batch_write_read | peer=3 write_nbi=1000 read_nbi=1000 | PASS
[rank 2] asccomm_roce_batch_write_read | peer=0 write_nbi=1000 read_nbi=1000 | PASS
[rank 3] asccomm_roce_batch_write_read | peer=1 write_nbi=1000 read_nbi=1000 | PASS
RESULT | Example=asccomm_roce_batch_write_read | Status=PASS
```

## 注意事项

- 运行需要至少2张NPU，rank数必须为偶数且不超过当前可用NPU数量。
- Host 侧通道必须使用 `COMM_PROTOCOL_ROCE`；Kernel 侧模板参数根据当前支持的网卡类型选择。
- HcclGetRootInfo生成的root info由MPI Bcast分发给所有rank。
- 1000次write_nbi和1000次read_nbi使用同一个batch handle提交；只有最后一次write_nbi和最后一次read_nbi使用默认config并请求CQE，drain返回后才校验数据。
- 每个rank只与 rank i + N/2 建立通道，写结果和读结果校验同一个对端。
