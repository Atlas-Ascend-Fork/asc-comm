# Asccomm AIV RoCE Batched write_nbi/read_nbi Sample

## Overview

This sample uses MPI to manage multiple processes. Each MPI rank selects one NPU and validates the
batch interfaces provided by `asccomm.h` over a `COMM_PROTOCOL_ROCE` channel:

- `make_batch_handle`
- `write_nbi` with an `asc::roce_batch_handle` argument
- `read_nbi` with an `asc::roce_batch_handle` argument
- `batch_commit`
- `drain`

Rank i communicates with rank i + N/2, where N is the total rank count:

- 2 ranks: rank 0 ↔ rank 1
- 4 ranks: rank 0 ↔ rank 2, rank 1 ↔ rank 3
- 8 ranks: rank 0 ↔ rank 4, rank 1 ↔ rank 5, rank 2 ↔ rank 6, rank 3 ↔ rank 7

Each rank connects only to its unique peer. One batch handle receives 1000 `write_nbi` calls and
1000 `read_nbi` calls. Within a segment, the `i`th call uses an offset of `i * 64` bytes.
`write_nbi` reads the local source segment at `i * 64` and writes the peer write-result segment at
`i * 64`; `read_nbi` reads the peer source segment at `i * 64` and writes the local read-result
segment at `i * 64`. After the batch is committed and drained, each rank validates the 1000 slices
written by the peer and the 1000 slices read back from the same peer.
All WQEs except the last `write_nbi` and the last `read_nbi` use the `cqe=0` configuration to
suppress completion events. Those two operations use the default config template parameter,
whose `cqe` is `1`, so the whole 2000-WQE batch produces two CQEs. The `poll_cq` inside `drain`
waits for only those two completion events.

## Supported Products and CANN Software Versions

| Product | CANN Software Version |
|---------|-----------------------|
| Ascend 950PR&950DT products | >= CANN 9.3.0 |

## Files

```text
05_asccomm_roce_batch_write_read
├── CMakeLists.txt
├── roce_batch_write_read.asc // MPI, ACL, HCCL channel setup, and result validation
├── roce_batch_write_read_kernel.cpp // AIV kernel batch API calls
├── roce_batch_write_read_def.h    // Constants and context shared by host and kernel
├── README.md
└── README_en.md
```

## Data Layout

Each rank registers a `3 * 1000 * 64` byte communication buffer:

| Region | Purpose |
| --- | --- |
| `[0, 64000)` | Source data owned by this rank |
| `[64000, 128000)` | Results written by the peer |
| `[128000, 192000)` | Results read from the peer |

The batch WQE buffer lives in the Kernel VECOUT UB and contains `2000 * 64` bytes.

## Build

Source the CANN environment and build from this directory:

```bash
cd examples/aicore/asccomm/05_asccomm_roce_batch_write_read
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

To enable `ASCENDC_DEBUG`, set ASCENDC_DEBUG to ON in CMakeLists.txt.
To enable the RoCE backend for the CX7 NIC, set ASCCOMM_ROCE_BACKEND_MLX5 to ON in CMakeLists.txt.

An MPI C++ compiler (`mpicxx`) is required to build this sample.

Select the RoCE backend with the template argument: `asc::asccomm<asc::COMM_PROTOCOL_ROCE>` uses the default 1825 NIC (`COMM_PROTOCOL_ROCEV2_HNS1825` is its alias), and `asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` uses the RoCE backend for the CX7 NIC. This example defaults to the 1825 NIC. The host side always creates communication channels with `COMM_PROTOCOL_ROCE`, independent of the NIC type.

## Enable MPI Environment Variables

Adjust the following settings according to the actual MPI installation path.

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## Run

On a multi-NPU host, start one MPI process per NPU. Rank `i` uses NPU `i`, and the rank count must be an even number greater than or equal to 2:

```bash
cd examples/aicore/asccomm/05_asccomm_roce_batch_write_read
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_batch_write_read
```

`-n 4` starts four MPI processes, that is, four communication ranks; each process uses the NPU with the same index by default. Replace 4 with the actual NPU count; the value must be an even number greater than or equal to 2.

The RoCE links between the NPUs must be available, the MPI rank count must not exceed the number of available NPUs, and the environment variables required for the MPI processes to access the NPUs must be set. On success, the sample prints:

```text
[rank 0] asccomm_roce_batch_write_read | peer=2 write_nbi=1000 read_nbi=1000 | PASS
[rank 1] asccomm_roce_batch_write_read | peer=3 write_nbi=1000 read_nbi=1000 | PASS
[rank 2] asccomm_roce_batch_write_read | peer=0 write_nbi=1000 read_nbi=1000 | PASS
[rank 3] asccomm_roce_batch_write_read | peer=1 write_nbi=1000 read_nbi=1000 | PASS
RESULT | Example=asccomm_roce_batch_write_read | Status=PASS
```

## Notes

- Running the sample requires at least two NPUs; the rank count must be even and must not exceed the available NPU count.
- The host channel must use `COMM_PROTOCOL_ROCE`; select the kernel template argument according to the supported NIC type.
- MPI Bcast distributes the root info generated by HcclGetRootInfo to all ranks.
- The 1000 write_nbi and 1000 read_nbi calls are submitted through one batch handle; only the last write_nbi and the last read_nbi use the default config and request CQEs, and data is validated only after drain returns.
- Each rank creates a channel only to rank i + N/2, and the write and read results are validated against the same peer.
