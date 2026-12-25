# Quick Start

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:29:25.011Z pushedAt=2026-12-23T09:31:28.285Z nl=2 -->

## Overview

For large model training and inference scenarios on large-scale NPU clusters, cross-device communication is the core bottleneck of cluster throughput. Preset general communication operators are difficult to adapt to the differentiated requirements of various models and parallel strategies, and customized communication implementations are required to fully unleash hardware capabilities.
Ascend C provides a device-oriented data-plane communication foundation, and exposes supporting APIs to support custom communication operator development. It helps developers focus on the data transmission logic of communication while shielding the complex implementation details of the underlying chip. Architecturally, it works in division of labor with [HCOMM](https://gitcode.com/cann/hcomm/blob/9.3.0/README.md): HCOMM assumes the control-plane responsibilities and provides topology information query and communication resource management.

Ascend C provides data-plane communication capabilities covering three types of communication engines: AIV, AI CPU+TS, and CCU. By programming level, they are divided into Rank-oriented programming and Channel-oriented programming:

- **Rank-oriented programming (AIN, MC²)**: Uses the communication entity (Rank) as the core communication object, and provides two types of programming entry points: one-sided communication and collective communication:
  - **AIN API**: A one-sided communication API based on Symmetric Window and Team. It automatically resolves the communication channel and communication memory address based on the peer Rank ID, and provides remote read/write, local-side synchronization, point-to-point synchronization, and barrier synchronization capabilities. Currently it only supports the AIV engine directly driving URMA.
  - **MC² API** (Matrix Computation & Communication): A collective communication implementation in proxy mode. The AI Core Kernel acts as a Client and submits communication tasks through the MC² high-level API, while AI CPU+TS or CCU acts as a Server to advance the communication. It provides collective communication APIs such as AllGather, AllReduce, ReduceScatter, AlltoAll, and AlltoAllV, covering general collective communication scenarios.
- **Channel-oriented programming (CommRW, urma_jetty, CCU)**: Uses the communication channel (Channel) as the core communication object, and is divided into two layers from top to bottom:
  - **Programming API with unified semantics (CommRW)**: Provides CommRW communication primitives with unified semantics, such as remote read/write, notification synchronization, atomic operations, batch submission, and completion wait. It currently covers the AIV and AI CPU+TS engines. AIV provides C++ APIs, and AI CPU+TS provides C language APIs.
  - **Underlying open APIs (urma_jetty, CCU)**: Expose more underlying hardware capabilities and are more flexible than the unified-semantics APIs. The underlying APIs expose control over queues, resources, and execution processes, support customizing communication behavior by scenario, and fully unleash hardware communication potential. They include the following two types:
    - **urma_jetty underlying programming API**: Directly constructs and submits WQE communication tasks to the work queue, and exposes control over queue, submission, and completion timing to the user. It is the most flexible programming level closest to the hardware queue, oriented to deep customization scenarios of custom high-performance communication operators.
    - **CCU underlying programming API**: Provides resource abstractions such as variables, events, and Buffers, as well as data movement, reduction, synchronization, and process control primitives. The communication logic is compiled and then executed by the CCU hardware.

The following uses the **AIN** API as an example to walk you through the complete process from environment setup to running the first point-to-point communication operator between NPUs.

Before development, see [Environment Preparation](./environment_setup.md) to install the CANN basic environment.

## First Sample Program: AIN Point-to-Point Communication<a name="first-example"></a>

This section uses the [basic_ring](../../../../examples/aicore/ain/01_basic_ring/README_en.md) sample of the AIN API as an example to introduce how to write and run the simplest point-to-point communication operator between NPUs.

### Sample Overview

`nranks` ranks form a ring topology, and each rank performs two steps of one-sided communication:

1. **`put`**: Writes the local rank identifier to `recv_window[rank_id]` of the next rank.
2. **`get`**: Reads data from `send_window[0]` of the previous rank to `recv_window[rank_num + rank_id]` of the local rank.

After the communication completes, `ain_barrier_session::sync` completes synchronization between ranks, and the host side reads back `recv_buf` to verify the results of `put` and `get`.

### Core Code Analysis

The following is the most core AIN call code on the kernel side:

```cpp
#include "ain/ain.h"

// 1. Construct the ain object (context_index corresponds to the communication engine context number used)
asc::ain ain(0);

// 2. One-sided write (`put`): Write 1 byte of data from the local device's send_window to the specified offset of the peer's recv_window
//    Parameters in order: team handle, peer rank number, peer window, peer offset, local window, local offset, byte count,
//             post-write remote action (`ain_remote_none{}` means no additional remote action), UB workspace descriptor
ain.put(ain_team, peer, recv_window, static_cast<uint64_t>(rank_id), send_window, 0U, 1U,
        asc::ain_remote_none{}, asccomm_ubuf);

// 3. One-sided read (`get`): Read from the previous rank's send_window to the local device's recv_window
ain.get(ain_team, prev, recv_window, get_dst_offset, send_window, 0U, 1U, asccomm_ubuf);

// 4. Wait for the communication task to complete
ain.flush(ain_team);

// 5. Complete synchronization between ranks through ain_barrier_session
asc::ain_barrier_session ain_barrier(&ain, ain_team, 0U);
ain_barrier.sync(asc::AIN_MEMORY_ORDER_RELAX, asccomm_ubuf);
```

**Key points**:

- `asccomm_ubuf` is the UB temporary workspace descriptor, and the workspace size must be not less than 512B.
- `put`/`get` are asynchronous APIs and return immediately after enqueueing; `flush` blocks and waits for all enqueued tasks on the current engine to complete.
- `ain_barrier_session::sync` implements ring synchronization between ranks: after signaling all other ranks, it calls wait_signal to wait for all to arrive.

### Environment and Dependencies

- **Product**: Ascend 950PR & 950DT products
- **CANN version**: >= 9.3.0
- **NPU quantity**: At least 2 devices are required for running; a single device only supports compile verification.
- **Communication engine**: `COMM_ENGINE_AIV`, protocol `COMM_PROTOCOL_UB_CTP`

### Compilation and Execution

Enter the root directory of the [asc-comm](https://gitcode.com/cann/asc-comm) open-source repository, download the source code, and compile it:

```bash
git clone https://gitcode.com/cann/asc-comm.git
cd asc-comm
bash build.sh
```

Enter the AIN sample directory to compile and run:

```bash
source /path/to/cann/set_env.sh
cd examples/aicore/ain/01_basic_ring
mkdir -p build
cd build
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
./basic_ring_demo tcp://127.0.0.1:29622 <nranks>
```

When execution succeeds, the output is as follows:

```text
[rank 0] basic_ring | PUT recv_buf[1]=1, GET recv_buf[2]=1 | PASS
[rank 1] basic_ring | PUT recv_buf[0]=0, GET recv_buf[3]=0 | PASS
RESULT | Example=basic_ring | Status=PASS
```

### Startup Parameters

| Parameter | Default Value | Description |
| --- | --- | --- |
| `<ip:port>` | No default | Control channel address that rank 0 listens on (in `tcp://ip:port` format), used for root info exchange; stagger the port when running multiple instances in parallel |
| `<nranks>` | No default | Number of ranks to start, which must be an integer not less than 2 and not exceed the number of currently available NPUs |

### Next Steps

- To understand the Ascend C communication programming model and hardware architecture basis, see [Programming Model](../programming_model/README.md).
- To understand the detailed information of each module's APIs, see [API Reference](../../api/index.md).
- To understand how to implement communication operators based on the APIs of each engine, see [Communication Operator Development](../communication_op_dev/README.md).
- To understand more communication samples of each engine, see [Sample Directory](../../../../examples/README_en.md).
