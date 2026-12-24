# Asccomm AIV RoCE write_nbi/read_nbi MPI样例

## 概述

本样例在Ascend C AIV Kernel中直接调用Asccomm的RoCE接口，覆盖init、write_nbi、read_nbi、commit、drain、lock和unlock。数据长度约束由编译期选择的RoCE后端决定：

- 默认1825网卡（`ASCCOMM_ROCE_BACKEND_MLX5=OFF`）：`0字节 <= len <= 2147483647字节（2G-1）`
- CX7网卡（`ASCCOMM_ROCE_BACKEND_MLX5=ON`）：`len > 0字节 && len <= 1G字节`

默认待测数据量保存在 `roce_normal_rw_def.h` 的 `TEST_DATA_SIZES` 常量数组中，随上述后端自动取对应的下限、常规256字节和上界，可按需手动调整；运行时仍可用 `--data-sizes` 临时覆盖，该选项与取值需分成两个参数传入，取值范围为 `[MIN_DATA_SIZE, MAX_DATA_SIZE]`，默认构建即 `[0, 2147483647]`。Host侧使用MPI管理多进程，负责初始化HCCL通信域、注册通信内存、创建RoCE P2P通道，并在Kernel执行完成后校验数据。

## 本样例支持的产品及CANN软件版本

| 产品 | CANN软件版本 |
|------|-------------|
| Ascend 950PR&950DT系列产品 | >= CANN 9.3.0 |

## 目录结构

```text
07_asccomm_roce_normal_write_read
├── CMakeLists.txt
├── README.md
├── README_en.md
├── roce_normal_rw_def.h
├── roce_normal_write_read.asc
└── roce_normal_write_read_kernel.cpp
```

## 功能说明

rank i 与 rank i + N/2 两两成对通信，其中 N 为 rank 总数：

- 2 卡：rank 0 ↔ rank 1
- 4 卡：rank 0 ↔ rank 2，rank 1 ↔ rank 3
- 8 卡：rank 0 ↔ rank 4，rank 1 ↔ rank 5，rank 2 ↔ rank 6，rank 3 ↔ rank 7

每个rank只创建到唯一对端的RoCE通道。Kernel内的调用顺序为：

```cpp
asccomm.init(...);                    // 初始化Asccomm UB工作空间
asccomm.lock(channel);                // 获取通道锁
asccomm.write_nbi<false>(...);        // 延迟提交RoCE WRITE
asccomm.read_nbi<false>(...);        // 延迟提交RoCE READ
asccomm.commit<PIPE_S>(channel);      // 统一触发doorbell
asccomm.unlock(channel);              // 刷写通道计数并释放锁
asccomm.drain<PIPE_MTE3>(channel);   // 等待CQE完成
```

通信缓冲区分为三段：seg0为本地源数据，seg1接收对端rank写入的数据，seg2保存从对端rank读回的数据。Kernel结束后，Host侧逐字节校验seg1和seg2的rank pattern。

## 数据布局

每个长度场景按 `3 * dataSize` 动态分配并注册通信内存，最小64字节，最大为 `3 * MAX_DATA_SIZE`（默认1825后端约6.4GB，CX7后端3GB）。源数据按1024字节pattern生成，先初始化32MB，再用已初始化前缀按倍增方式填充全量；校验按32MB分块进行，避免Host端巨型内存分配。布局为：

| 偏移 | 用途 |
| --- | --- |
| `[0, dataSize)` | 本rank的源数据 |
| `[dataSize, 2*dataSize)` | 接收对端rank的 `write_nbi` 结果 |
| `[2*dataSize, 3*dataSize)` | 保存从对端rank读回的数据 |

Kernel的Asccomm工作空间位于VECOUT UB，大小为512字节。

## 编译

先配置CANN环境，再进入本目录编译：

```bash
cd examples/aicore/asccomm/07_asccomm_roce_normal_write_read
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

如果要使能 `ASCENDC_DEBUG`，请将 CMakeLists.txt 中的 ASCENDC_DEBUG 设置为 ON。
如需启用 支持 CX7 网卡的 RoCE 后端，请将 CMakeLists.txt 中的 ASCCOMM_ROCE_BACKEND_MLX5 设置为 ON。


RoCE 后端由模板参数选择：`asc::asccomm<asc::COMM_PROTOCOL_ROCE>` 默认使用 1825 网卡（`COMM_PROTOCOL_ROCEV2_HNS1825` 为其别名），`asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` 使用支持 CX7 网卡的 RoCE 后端。本样例默认使用 1825 网卡；Host 侧创建通信通道固定使用 `COMM_PROTOCOL_ROCE`，与实际网卡类型无关。

## 使能MPI环境变量

此处内容根据实际环境中MPI安装路径进行调整。

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## 运行

使用MPI启动，rank数必须是大于等于2的偶数：

```bash
cd examples/aicore/asccomm/07_asccomm_roce_normal_write_read
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_normal_write_read

显式覆盖协议数据长度边界：

mpirun -n 4 $(pwd)/build/asccomm_roce_normal_write_read --data-sizes 0,256,2147483647
```

`-n 4` 表示启动4个MPI进程，即4个通信rank；每个进程默认使用同编号的NPU。4可按实际NPU数量替换，必须是大于等于2的偶数。

运行成功时输出。默认1825后端依次跑 `TEST_DATA_SIZES` 中的 0、256、2147483647（2G-1）三组数据量，
每组数据量各 rank 打印一行，最后一行是整体结果：

```text
[rank 0] hcomm_roce_write_read_nbi | peer=2 | bytes=0 | PASS
[rank 1] hcomm_roce_write_read_nbi | peer=3 | bytes=0 | PASS
[rank 2] hcomm_roce_write_read_nbi | peer=0 | bytes=0 | PASS
[rank 3] hcomm_roce_write_read_nbi | peer=1 | bytes=0 | PASS
[rank 0] hcomm_roce_write_read_nbi | peer=2 | bytes=256 | PASS
[rank 1] hcomm_roce_write_read_nbi | peer=3 | bytes=256 | PASS
[rank 2] hcomm_roce_write_read_nbi | peer=0 | bytes=256 | PASS
[rank 3] hcomm_roce_write_read_nbi | peer=1 | bytes=256 | PASS
[rank 0] hcomm_roce_write_read_nbi | peer=2 | bytes=2147483647 | PASS
[rank 1] hcomm_roce_write_read_nbi | peer=3 | bytes=2147483647 | PASS
[rank 2] hcomm_roce_write_read_nbi | peer=0 | bytes=2147483647 | PASS
[rank 3] hcomm_roce_write_read_nbi | peer=1 | bytes=2147483647 | PASS
RESULT | Example=hcomm_roce_write_read_nbi | Status=PASS
```

## 注意事项

- 运行需要至少2张NPU，rank数必须为偶数且不超过当前可用NPU数量。
- Host 侧通道必须使用 `COMM_PROTOCOL_ROCE`；Kernel 侧模板参数根据当前支持的网卡类型选择。
- HcclGetRootInfo生成的root info由MPI Bcast分发给所有rank。
- write_nbi和read_nbi使用commit=false，因此commit是必要的；drain返回后才校验数据。
- 每个rank只与 rank i + N/2 建立通道，读写结果均校验该对端的rank pattern。
