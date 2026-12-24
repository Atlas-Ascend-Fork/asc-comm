# Asccomm AIV RoCE Atomic/Inline MPI Sample

## Overview

This sample calls the ordinary Asccomm RoCE interfaces directly in an Ascend C AIV kernel, covering `atomic_faa_nbi`, `atomic_cas_nbi`, `write_value_nbi`, `init`, `commit`, and `drain`. `atomic_faa_nbi` and `atomic_cas_nbi` validate `int64_t` and `uint64_t`. `write_value_nbi` validates all supported types: `int8_t`, `uint8_t`, `int16_t`, `uint16_t`, `half`, `bfloat16_t`, `int32_t`, `uint32_t`, `float`, `int64_t`, `uint64_t`, and `double`. MPI manages the host processes. Each process initializes an HCCL communicator, registers communication memory, creates a RoCE P2P channel, and validates the result after the kernel completes.

## Supported Products and CANN Software Versions

| Product | CANN Software Version |
|---------|-----------------------|
| Ascend 950PR&950DT products | >= CANN 9.3.0 |

## Files

```text
10_asccomm_roce_atomic_inline
├── CMakeLists.txt
├── README.md
├── README_en.md
├── roce_atomic_inline.asc
├── roce_atomic_inline_def.h
└── roce_atomic_inline_kernel.cpp
```

## Behavior

Rank i communicates with rank i + N/2. Each rank creates only its channel to the unique peer.

The kernel calls the interfaces in this order:

```cpp
asccomm.init(...);                                  // Initialize the Asccomm UB workspace
asccomm.atomic_faa_nbi<uint64_t, false>(...);      // Post a deferred remote fetch-and-add
asccomm.atomic_cas_nbi<uint64_t, false>(...);      // Post a deferred remote compare-and-swap
asccomm.write_value_nbi<int8_t, false>(...);       // Cover all 12 inline scalar types
// ...
asccomm.write_value_nbi<double, false>(...);
asccomm.commit<PIPE_S>(channel);                   // Trigger the doorbell once
asccomm.drain<PIPE_MTE3>(channel);                // Wait for CQE completion
```

## Data Layout

Each rank registers a 4096-byte communication buffer with the following regions:

| Offset | Purpose |
| --- | --- |
| `[0, 16)` | `atomic_faa_nbi` results, 8 bytes each for `uint64_t` and `int64_t` |
| `[128, 192)` | Local fetch buffer of `atomic_faa_nbi`, not validated |
| `[192, 208)` | `atomic_cas_nbi` results, 8 bytes each for `uint64_t` and `int64_t` |
| `[320, 384)` | Local fetch buffer of `atomic_cas_nbi`, not validated |
| `[384, 432)` | Results of the 12 `write_value_nbi` types, 48 bytes in total |

Within the inline result area, offsets `+10` and `+11` (bytes 394-395) are reserved holes: each type is written at its natural alignment, so these two bytes are not written with data, and the host validates that they keep the initial value 0.

After the kernel, the host validates the four FAA and CAS atomic results, the three 64-bit slots in the inline-write area (`int64_t`, `uint64_t`, and `double`), and the byte order of every narrow inline type.

## Build

```bash
cd examples/aicore/asccomm/10_asccomm_roce_atomic_inline
source ${install_path}/cann/set_env.sh
export MPI_HOME=/usr/local/mpich
mkdir build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

To enable `ASCENDC_DEBUG`, set ASCENDC_DEBUG to ON in CMakeLists.txt.
To enable the RoCE backend for the CX7 NIC, set ASCCOMM_ROCE_BACKEND_MLX5 to ON in CMakeLists.txt.


Select the RoCE backend with the kernel template argument: `asc::asccomm<asc::COMM_PROTOCOL_ROCE>` uses the default 1825 NIC (`COMM_PROTOCOL_ROCEV2_HNS1825` is its alias), and `asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` uses the RoCE backend for the CX7 NIC. This example defaults to the 1825 NIC on the kernel side and covers `atomic_faa_nbi`, `atomic_cas_nbi`, and `write_value_nbi`. The host side still creates communication channels with `COMM_PROTOCOL_ROCE`, independent of the NIC type.

## Enable MPI Environment Variables

Adjust the following settings according to the actual MPI installation path.

```bash
export MPI_HOME=/usr/local/mpich
export PATH="${MPI_HOME}/bin:${PATH}"
export LD_LIBRARY_PATH="${MPI_HOME}/lib:${LD_LIBRARY_PATH:-}"
```

## Run

```bash
cd examples/aicore/asccomm/10_asccomm_roce_atomic_inline
source ${install_path}/cann/set_env.sh
mpirun -n 4 $(pwd)/build/asccomm_roce_atomic_inline
```

A successful run prints:

```text
[rank 0] asccomm_roce_atomic_inline | peer=2 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
[rank 1] asccomm_roce_atomic_inline | peer=3 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
[rank 2] asccomm_roce_atomic_inline | peer=0 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
[rank 3] asccomm_roce_atomic_inline | peer=1 | atomic_faa_nbi=int64_t/uint64_t | atomic_cas_nbi=int64_t/uint64_t | write_value_nbi=int8_t/uint8_t/int16_t/uint16_t/half/bfloat16_t/int32_t/uint32_t/float/int64_t/uint64_t/double | PASS
RESULT | Example=asccomm_roce_atomic_inline | Status=PASS
```

## Notes

- Running the sample requires at least two NPUs; the rank count must be even and must not exceed the available NPU count.
- The host channel must use `COMM_PROTOCOL_ROCE`; the kernel side defaults to the 1825 NIC, and `ASCCOMM_ROCE_BACKEND_MLX5` selects the RoCE backend for the CX7 NIC at build time.
- All three data-plane interfaces use `commit=false`, so `commit` is required. Data is validated only after `drain` returns.
- This sample validates the remote results modified by the peer; it does not validate the fetch buffers.
