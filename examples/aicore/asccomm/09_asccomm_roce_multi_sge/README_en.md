# Asccomm RoCE Multi-SGE Read/Write Example

## Overview

This example submits scattered memory segments through the multi-SGE `write_nbi` and `read_nbi` overloads on a RoCE channel. It supports both batch and normal modes, selected by `--mode batch|normal`; batch is the default. The test cases cover the three SGE-count boundary values 1, 8, and 24, defined in `TEST_SGE_COUNTS` in `roce_multi_sge_def.h`. Both the 1825 NIC and the RoCE backend for the CX7 NIC support normal multi-SGE.
MPI manages the processes, exchanges HCCL root information, and synchronizes each phase.

## Supported Products and CANN Software Versions

| Product | CANN Software Version |
| --- | --- |
| Ascend 950PR&950DT products | >= CANN 9.3.0 |

## Example Behavior

- In batch mode, `write_nbi` and `read_nbi` are each called 128 times. For each SGE scenario, every call passes the selected number of 64-byte scattered segments, and the remote region is contiguous.
- In batch mode, all calls except the last `write_nbi` and the last `read_nbi` use the `cqe=0`
  configuration to suppress completion events. Those two calls use the default config template
  parameter, whose `cqe` is `1`, so the write path and read path each produce one CQE. The `poll_cq`
  inside `drain` handles only the corresponding completion event.
- In normal mode, `write_nbi` and `read_nbi` are each called once. The request is posted with
  `commit=false`, then published by one `commit`, and completed by one `drain`.
- In batch mode, all 128 `write_nbi` or `read_nbi` calls are added to the same batch handle, then
  submitted with one `batch_commit` and completed with one `drain`.
- Rank i communicates with rank i + N/2. In each pair, the lower rank issues the writes and the higher rank verifies the remote data. The higher rank then issues the reads and verifies its local scattered segments.

## Directory Structure

```text
09_asccomm_roce_multi_sge
├── CMakeLists.txt
├── README.md
├── README_en.md
├── roce_multi_sge.asc
├── roce_multi_sge_def.h
└── roce_multi_sge_kernel.cpp
```

## Data Layout

Each rank registers a 1179648-byte communication buffer reserved for the maximum of 24 SGEs and divided into four regions:

| Offset | Size | Purpose |
| --- | ---: | --- |
| `[0, 393216)` | 393216B | Local scattered source data: 128 calls × 24 segments, 64B each with 128B stride |
| `[393216, 589824)` | 196608B | Contiguous source data: 128 messages of up to 1536B; initialized by the lower rank and read by the higher rank in each pair |
| `[589824, 786432)` | 196608B | Destination on the higher rank for the 128 contiguous messages of up to 1536B written by the lower rank |
| `[786432, 1179648)` | 393216B | Local scattered result of `read_nbi`: 64B segments with 128B stride |

The `128 * 7 * 64` byte VECOUT UB buffer is reserved for seven WQEBBs at the maximum of 24 SGEs. It is the contiguous WQE staging area in batch mode and the single-WQE construction area in normal mode.

## Build

As in sample 08, this sample directly uses the asc-comm headers installed in the CANN environment.
That installation must contain the RoCE batch multi-SGE interfaces.

```bash
cd examples/aicore/asccomm/09_asccomm_roce_multi_sge
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

To enable `ASCENDC_DEBUG`, set ASCENDC_DEBUG to ON in CMakeLists.txt.
To enable the RoCE backend for the CX7 NIC, set ASCCOMM_ROCE_BACKEND_MLX5 to ON in CMakeLists.txt.

The kernel side defaults to the 1825 NIC with `asc::asccomm<asc::COMM_PROTOCOL_ROCE>` (`COMM_PROTOCOL_ROCEV2_HNS1825` is its alias). The host side always creates communication channels with `COMM_PROTOCOL_ROCE`, independent of the NIC type. The 1825 data plane now supports normal multi-SGE, so `--mode normal` invokes normal multi-SGE `write_nbi/read_nbi`, `commit`, and `drain`.


## Enable MPI Environment Variables

Adjust the following settings according to the actual MPI installation path.

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## Run

```bash
cd examples/aicore/asccomm/09_asccomm_roce_multi_sge
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_multi_sge

Use the normal path:

mpirun -n 4 $(pwd)/build/asccomm_roce_multi_sge --mode normal

Select batch mode explicitly:

mpirun -n 4 $(pwd)/build/asccomm_roce_multi_sge --mode batch
```

`--mode` must be passed as two arguments, that is the option, a space, and the value. The joined form such as `--mode=normal` is not recognized and falls back to the default, batch. The SGE counts are fixed at 1, 8, and 24 and cannot be changed from the command line.

`-n 4` starts four MPI processes, that is, four communication ranks; each process uses the NPU with the same index by default. Replace 4 with the actual NPU count; the value must be an even number greater than or equal to 2.

Only the higher rank of each pair (`writerRank == false`) prints the result lines. The lower rank issues the write and acts as the read source, and prints nothing.

By default the sample runs the three SGE-count cases 1, 8, and 24 in order. Each rank prints one write line and one read line per case.

In batch mode, the sample prints:

```text
[rank 1] asccomm_roce_multi_sge | peer=0 mode=batch write_nbi=128 SGEs=1 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=batch read_nbi=128 SGEs=1 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=batch write_nbi=128 SGEs=1 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=batch read_nbi=128 SGEs=1 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=batch write_nbi=128 SGEs=8 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=batch read_nbi=128 SGEs=8 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=batch write_nbi=128 SGEs=8 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=batch read_nbi=128 SGEs=8 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=batch write_nbi=128 SGEs=24 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=batch read_nbi=128 SGEs=24 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=batch write_nbi=128 SGEs=24 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=batch read_nbi=128 SGEs=24 | PASS
RESULT | Example=asccomm_roce_multi_sge | Status=PASS
```

In normal mode, the sample prints:

```text
[rank 1] asccomm_roce_multi_sge | peer=0 mode=normal write_nbi=1 SGEs=1 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=normal read_nbi=1 SGEs=1 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=normal write_nbi=1 SGEs=1 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=normal read_nbi=1 SGEs=1 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=normal write_nbi=1 SGEs=8 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=normal read_nbi=1 SGEs=8 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=normal write_nbi=1 SGEs=8 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=normal read_nbi=1 SGEs=8 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=normal write_nbi=1 SGEs=24 | PASS
[rank 1] asccomm_roce_multi_sge | peer=0 mode=normal read_nbi=1 SGEs=24 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=normal write_nbi=1 SGEs=24 | PASS
[rank 3] asccomm_roce_multi_sge | peer=1 mode=normal read_nbi=1 SGEs=24 | PASS
RESULT | Example=asccomm_roce_multi_sge | Status=PASS
```

## Notes

- Running the sample requires at least two NPUs; the rank count must be even and must not exceed the available NPU count.
- Every pair of rank i and rank i + N/2 must have a RoCE link, and the channel protocol must be COMM_PROTOCOL_ROCE.
- The CANN installation must contain the RoCE batch multi-SGE interfaces.
- In batch mode, all 128 write_nbi or read_nbi calls are submitted through one batch handle and then drained together.
- In normal mode, no batch handle is created; write_nbi or read_nbi is issued once, then committed and
  drained, and all scattered segments (64B each) of the current `sgeCount` are verified.
- Local segment addresses and lengths are described by srcDescs/dstDescs; every segment must lie in registered communication memory.
