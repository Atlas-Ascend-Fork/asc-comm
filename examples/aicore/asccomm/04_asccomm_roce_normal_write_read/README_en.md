# Asccomm AIV RoCE write_nbi/read_nbi MPI Sample

## Overview

This sample calls the Asccomm RoCE interfaces directly in an Ascend C AIV kernel, covering init, write_nbi, read_nbi, commit, drain, lock, and unlock. The length constraint depends on the RoCE backend selected at build time:

- Default 1825 NIC (`ASCCOMM_ROCE_BACKEND_MLX5=OFF`): `0 bytes <= len <= 2147483647 bytes (2G-1)`
- CX7 NIC (`ASCCOMM_ROCE_BACKEND_MLX5=ON`): `len > 0 bytes && len <= 1G bytes`

The default lengths are stored in the `TEST_DATA_SIZES` constant array in `roce_normal_rw_def.h`; the array automatically takes the lower bound, the regular 256-byte case, and the upper bound of the selected backend, and can be adjusted manually. The `--data-sizes` runtime option still overrides them temporarily; the option and its value must be passed as two separate arguments, and the value must be within `[MIN_DATA_SIZE, MAX_DATA_SIZE]`, that is `[0, 2147483647]` for the default build. MPI manages the multiple host processes. Each process initializes the HCCL communicator, registers communication memory, creates a RoCE P2P channel, and validates the data after the kernel completes.

## Supported Products and CANN Software Versions

| Product | CANN Software Version |
|---------|-----------------------|
| Ascend 950PR&950DT products | >= CANN 9.3.0 |

## Files

```text
04_asccomm_roce_normal_write_read
├── CMakeLists.txt
├── README.md
├── README_en.md
├── roce_normal_rw_def.h
├── roce_normal_write_read.asc
└── roce_normal_write_read_kernel.cpp
```

## Behavior

Rank i communicates with rank i + N/2, where N is the total rank count:

- 2 ranks: rank 0 ↔ rank 1
- 4 ranks: rank 0 ↔ rank 2, rank 1 ↔ rank 3
- 8 ranks: rank 0 ↔ rank 4, rank 1 ↔ rank 5, rank 2 ↔ rank 6, rank 3 ↔ rank 7

Each rank creates only its channel to the unique peer. The kernel calls the interfaces in this order:

```cpp
asccomm.init(...);                   // Initialize the Asccomm UB workspace
asccomm.lock(channel);               // Acquire the channel lock
asccomm.write_nbi<false>(...);       // Post a deferred RoCE WRITE
asccomm.read_nbi<false>(...);       // Post a deferred RoCE READ
asccomm.commit<PIPE_S>(channel);     // Trigger the doorbell once
asccomm.unlock(channel);            // Flush channel counters and release the lock
asccomm.drain<PIPE_MTE3>(channel);  // Wait for CQE completion
```

The communication buffer has three segments: seg0 stores the local source, seg1 receives data written by the peer, and seg2 stores data read back from the peer. After the kernel, the host validates the rank pattern in both result segments byte by byte.

## Data Layout

For each length, every rank dynamically allocates and registers `3 * dataSize` bytes of communication memory, with a 64-byte minimum and a maximum of `3 * MAX_DATA_SIZE` (about 6.4GB for the default 1825 backend, 3GB for the CX7 backend). Source data starts from a 1024-byte repeating pattern, initializes 32MB first, and then fills the full range from the initialized prefix. Validation reads the result in 32MB chunks to avoid a giant host allocation. The layout is:

| Offset | Purpose |
| --- | --- |
| `[0, dataSize)` | Source data owned by this rank |
| `[dataSize, 2*dataSize)` | `write_nbi` result from the peer |
| `[2*dataSize, 3*dataSize)` | Data read back from the peer |

The kernel's Asccomm workspace is 512 bytes in VECOUT UB.

## Build

Configure the CANN environment, then build in this directory:

```bash
cd examples/aicore/asccomm/04_asccomm_roce_normal_write_read
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

To enable `ASCENDC_DEBUG`, set ASCENDC_DEBUG to ON in CMakeLists.txt.

To enable the RoCE backend for the CX7 NIC, set ASCCOMM_ROCE_BACKEND_MLX5 to ON in CMakeLists.txt.

Select the RoCE backend with the template argument: `asc::asccomm<asc::COMM_PROTOCOL_ROCE>` uses the default 1825 NIC (`COMM_PROTOCOL_ROCEV2_HNS1825` is its alias), and `asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` uses the RoCE backend for the CX7 NIC. This example defaults to the 1825 NIC. The host side always creates communication channels with `COMM_PROTOCOL_ROCE`, independent of the NIC type.

## Enable MPI Environment Variables

Adjust the following settings according to the actual MPI installation path.

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## Run

Start the sample with MPI. The rank count must be an even number greater than or equal to 2:

```bash
cd examples/aicore/asccomm/04_asccomm_roce_normal_write_read
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_normal_write_read

Cover the protocol length boundaries explicitly:

mpirun -n 4 $(pwd)/build/asccomm_roce_normal_write_read --data-sizes 0,256,2147483647
```

A successful run prints the following. With the default 1825 backend, the sample runs the three lengths in `TEST_DATA_SIZES`, that is 0, 256, and 2147483647 (2G-1), in order. Each rank prints one line per length, and the last line is the overall result:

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

## Notes

- Running the sample requires at least two NPUs; the rank count must be even and must not exceed the available NPU count.
- The host channel must use `COMM_PROTOCOL_ROCE`; select the kernel template argument according to the supported NIC type.
- MPI Bcast distributes the root info generated by HcclGetRootInfo to all ranks.
- write_nbi and read_nbi are posted with commit=false, so commit is required. Data is validated only after drain returns.
- Each rank creates a channel only to rank i + N/2, and both result segments use that peer's pattern.
