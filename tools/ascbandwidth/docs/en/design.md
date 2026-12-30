# ascbandwidth architecture and measurement

A test runs in three stages. A test case defines a scenario, the planner expands it into transfer plans, and each backend executes its plans and returns verifiable samples. Before comparing rates, check the data direction, initiator, completion condition and timing scope of each plan.

![From test selection and plan expansion to execution and statistics](../figures/architecture.drawio.svg)

[Editable diagram (draw.io)](../figures/architecture.drawio.svg) · [Capability matrix](capabilities.md)

## Modules and dependencies

| Module | Responsibility | Output |
|---|---|---|
| CLI and test catalog | Select tests by name, group and options | `Testcase` and candidate `Variant` objects |
| Path registry and planner | Match engine, programming model, API and protocol, select devices and validate constraints | Execution path, transfer edges and sampling parameters for each `Plan` |
| Scheduler | Group compatible plans within a testcase and payload size while preserving plan IDs | Execution order and resource retention flags |
| Runner and Worker | Reuse processes by device, map ranks per plan, synchronize, warm up, measure and verify | Per-rank samples, status and diagnostics |
| Resources and backends | Set up local contexts, memory and channels, execute operations and check completion | Bytes, event duration, operation count and verification results per initiator |
| Statistics and output | Check sample completeness, compute metrics and preserve reasons for unavailable results | Terminal output, JSON and CSV |

The tool directory is a standalone CMake project. Offline builds include the catalog, path descriptions, planner and output modules without simulating device execution. Enabling CANN links the corresponding host and device implementations. Upper layers are organized by responsibility. Device code is grouped by Runtime, AI Core, AICPU_TS and CCU. Within AI Core, Direct, Channel and Work Queue use distinct resources and call paths.

## Directory layout

```text
ascbandwidth/
├── CMakeLists.txt                 Build, installation and test entry point
├── cmake/cann.cmake               CANN API detection and device compiler options
├── src/
│   ├── ascbandwidth.cpp           Command entry point
│   ├── test_settings.cpp          Argument parsing
│   ├── common/                    Paths, plans, samples and runtime environment
│   ├── testcases/                 Test and variant registration by scenario
│   ├── planner/                   Constraints, device groups and traffic direction
│   ├── execution/                 Scheduling, device workers, session reuse and timeouts
│   ├── resource/                  Channels and memory registration
│   ├── backends/
│   │   ├── registry.cpp           Path descriptions, availability and constraints
│   │   ├── runtime/
│   │   ├── aicore/
│   │   │   ├── common/            Shared channel resources, chunking and SIMD kernels
│   │   │   ├── direct/            Load/Store and MTE
│   │   │   ├── channel/           Channel SIMT
│   │   │   └── work_queue/        Work Queue SIMT
│   │   ├── ccu/
│   │   └── aicpu_ts/              Device library, packaging and version adaptation
│   ├── measurement/               Sample validation, statistics and bandwidth
│   └── output/                    Terminal matrices, JSON and CSV
├── tests/                         ut/ and package/
└── docs/                          en/ and zh/ guides, figures/ sources and previews
```

The `abw_core` library requires only a host C++ environment. The `ascbandwidth` executable links the runner and configured device code. After relocation, the project still resolves dependencies through the installed Toolkit.

## From test cases to plans

Tests are grouped by scenario. `host` measures host transfers, `local` measures local memory access, `p2p` covers two-device transfers, `multi` covers multiple peers and channel scaling, `queue` measures request submission and completion, `latency` measures dependencies or control overhead, and `comparison` compares implementations under the same load.

1. A `Testcase` defines the name, group, minimum device count, default payload, rounds and variants. Read/write names encode direction, operation and path. Comparison tests are named after the dimension under study.
2. A `Variant` specifies an operation, topology, direction, submission mode, cooperation mode and default parallelism for a candidate path. A test may define several variants. Filters enable optional matrix variants to keep each cell specific to one configuration.
3. The planner enumerates single devices, device pairs or groups according to topology. One-way matrices distinguish ordered pairs. Bidirectional matrices include both directions in one plan. Multi-device scenarios construct several edges around a central device.
4. A `Plan` fixes one backend path and its participants, including each `Edge`, chunk size, request depth, warmup rounds and sampling parameters. Different backends use separate plans. Both `--list` for test discovery and `--plan` for plan expansion work offline.

For `--devices 6,2`, a plan with device list `[6,2]` maps rank 0 to visible device 6 and rank 1 to visible device 2. Edge IDs index this list. The host has ID −1. Verify the mapping from visible IDs to physical slots separately.

| Operation | initiator | src | dst | Payload per round |
|---|---|---|---|---|
| Device 6 writes to device 2 | 0 | 0 | 1 | S |
| Device 2 reads from device 6 | 1 | 0 | 1 | S |
| Device 2 writes to device 6 | 1 | 1 | 0 | S |

The first two rows move data in the same direction and record events on different initiators. A bidirectional write combines the first and third rows in one plan. Host stress tests can add background edges with `target=false`. These edges participate in execution and completion waits. Only target edges contribute to the byte count.

## Backend abstraction

A `BackendDescriptor` maps each `Route` to its engine, programming model, API, path name and build status. The `Plan` derives the protocol, data movement method, requests per chunk and completion condition from the path, operation and participants. For example, Direct SIMT accesses local GM directly and uses a UB_MEM mapping to access another device. See the [capability matrix](capabilities.md) for valid combinations.

The `Transfer` interface defines four operations. Each rank's session and backend own their resources. Passive peers also participate in preparation, synchronization and verification.

| Stage | Backend responsibility |
|---|---|
| `prepare(epoch)` | Fill the source with data for the current epoch and reset the destination, completion counters and status |
| `launch(rounds)` | Enqueue all rounds for the sample on the target stream and perform backend-specific completion waits |
| `joinBackground()` | Wait for outstanding stress streams after target stream timing ends so the common window covers all participants |
| `verify(rounds)` | Check status, operation counts and data, then return any additional backend timing information |

### Completion and verification by path

| Path | Resources and operations | Completion and verification |
|---|---|---|
| Runtime | Pinned host buffers, asynchronous copies and optional independent stress streams | Wait for stream completion and compare each destination byte by byte |
| Direct SIMT | Load/Store on local GM or a mapped peer window | Wait for kernel completion. Compare all bytes for copies and writes, check thread checksums for reads and check the final position for dependent reads. |
| Direct SIMD | MTE chunks, GM → UB → GM | Enforce MTE2/MTE3 dependencies and synchronize at kernel exit. Compare entire copies. For read-only tests, sample the first word of each chunk and check each block's aggregate. |
| Channel SIMD | Nonblocking requests or batch operations through a channel | Drain according to the submission policy and verify kernel status, completion count and data. Notification tests also check acknowledgment sequence numbers. |
| Channel SIMT | 32 lanes share a batch handle and each processes a payload segment | After the group's `batch_commit`, one lane drains. Synchronize group status and verify request counts. |
| Work Queue | Construct and publish WQEs | Wait for the completion queue and check status, request count and data. SIMT distributes requests by cooperation scope. |
| AICPU_TS | Local SDMA or remote UDMA through TS queues | Validate entities and queues, explicitly drain UDMA and check RTSQ completion, cumulative counts and data |
| CCU | Two-device communication resources and CCU tasks | Check `event_wait` and the completion count per chunk. Verify status, source and destination after the task. |

UB_MEM dereferences only mapped peer windows. UB_CTP passes registered addresses to the communication API and identifies user regions by registration tag. Multi-channel paths also check handle independence and capacity. Even when plans use the same protocol, verify their physical paths against the topology. When a backend is unavailable, the tool reports the reason and never substitutes another implementation under the original label.

## Execution, synchronization and timing

1. **Setup.** The parent collects device IDs from consecutive compatible plans in one testcase. If later plans add devices, workers initialize the devices in parallel. The parent waits for initialization to finish before running plans one at a time. Each worker initializes ACL, the device context and NUMA affinity once. Each plan maps ranks from its own device list. Inactive workers sleep. The parent resets shared storage only after all participants finish. Compatible plans can share a communicator and transfer resources. CCU plans run in isolation to avoid reusing launch caches associated with previous channels. The process-only barrier runs separately without ACL or HCCL.
2. **Warmup.** Standalone `aicpu_ts` batches warm up inside each kernel before timing. Their event and host windows include warmup, so only kernel rates are reported. Other tests execute and verify warmup separately. Each measured sample uses a new data epoch. After preparation, ranks synchronize their streams and enter the ready barrier.
3. **Release.** Just before release, rank 0 records the common start time using the host `steady_clock`. Each initiator records an `ACL_EVENT_TIME_LINE` start event on its local target stream, executes R rounds and records an end event. Each device uses its own event interval. Timestamps from different devices are never subtracted.
4. **Join.** Each participant waits for its local target stream and then its background streams. Rank 0 records the common end time after all ranks pass the completion barrier. Device events can include in-stream waits and gaps between host submissions. The common window also includes release, scheduling, synchronization and the time until the slowest participant finishes. Simultaneous host release does not guarantee simultaneous hardware execution.
5. **Verification and cleanup.** Verification occurs outside the common window. A final barrier prevents buffer reuse until all reads finish. On failure, the runner notifies other ranks and the parent reaps only its own children. Timeouts, insufficient timer resolution, missing samples or failed completion checks prevent publication of valid bandwidth.

Parallel startup counts toward the first plan's timeout. A device ACL error is reported on first use. A startup timeout fails the first plan and lists the pending devices. If the first plan with parallel startup fails, subsequent plans initialize devices on demand. With `--fail-fast`, devices initialize on first use. With `-v`, `init_ms` reports each device's initialization time and `parallel_init_ms` reports wall time for the group startup. The first plan's total includes startup. Bandwidth measurements exclude it.

Each plan has its own timeout budget covering setup, execution and cleanup. Workers reset their devices and finalize ACL at testcase exit. Failed, timed out or invalid plans invalidate the entire worker group. With `--keep-going`, the next plan starts fresh. Reaping a process in an uninterruptible driver wait can exceed the timeout budget.

`-v` prints device setup and reuse, communicator setup, resource preparation, execution (including warmup and verification) and cleanup per rank on stderr. It also reports worker shutdown and total time per plan in milliseconds. Rank intervals overlap. These diagnostics do not enter bandwidth calculations.

`-s` skips payload comparison. Enabled checks for status, completion counts, dependent chains and ACKs still apply. A sample's `verified` flag covers only the checks performed. Inspect `skip_verification` alongside it in JSON. `control_overhead` provides baselines for empty events, barriers and small requests. These values are never subtracted automatically.

## Plan grouping and resource reuse

Within one testcase and payload size, the scheduler runs groups in first-seen order and preserves order within each group. For example, on eight devices `batch_vs_normal` compares four depths and two submission methods per operation (read or write) for each unordered pair. Its 448 plans form 56 groups, each requiring one communicator.

| Scope | Resources and constraints |
|---|---|
| Worker | Bound to a visible device. Rank may change between groups. |
| ExecutionGroup | Same ordered devices, route, protocol, operation, ordered edges, payload, chunk size, channel count, measurement window and sampling configuration. |
| CommSession | Each rank owns a communicator, stream, events and transfer. Release the transfer before destroying the communicator and freeing registered memory. |
| Plan | Reapply submission mode, depth, completion policy and cooperation settings. Each plan has independent warmup, measurement, verification and timeout. |

- Channel and Work Queue reads and writes share registered memory and channels. All ranks must complete queue operations and verification before switching. Keep hardware cursors, update request settings and data epochs, and upload fresh status fields. Split groups before cumulative usage can exceed 32-bit counters. SIMT budgets include additional queue blocks.
- AICPU_TS shares the loaded kernel, communication thread and local buffers or peer channels and CCL buffers. Bidirectional UDMA reserves notifications for in-kernel warmup at group setup. Each sample initializes reports and payloads again. Each plan retains its warmup policy.
- Runtime, Direct, CCU, ACK and barrier plans do not share communication or transfer resources. A failed plan is never replayed. Later plans start with fresh workers.

`--plan`, `--plan-index`, matrices, JSON and CSV retain original plan IDs and order. `--fail-fast` preserves execution order and only groups consecutive compatible plans. Verbose stderr follows execution order. The flags `reused` and `comm_reused` report device session and communicator reuse respectively.

## Bandwidth defaults

At 1 MiB, ordinary two-device matrices use these settings. Explicit arguments take precedence. Inspect the resolved settings with `--plan`. Comparison, queue pressure and latency tests keep their own settings.

| Path | Warmup rounds | Measured rounds | Concurrency |
|---|---:|---:|---|
| Direct MTE | 100 | 1000 | 4 blocks, or 1 if the size is not a multiple of 128 B |
| Channel SIMD and WQ SIMD | 100 | 1000 | Depth 1000 |
| Channel SIMD batch | 100 | 1024 | Depth 1024 |
| WQ SIMT | 10 | 10 | Depth 10 for thread and warp, fixed at 4 for group |
| Standalone `aicpu_ts` | 100 | 16 immediate, 1000 batch | Depth 1 for immediate and 1000 for batch |

MTE and the listed SIMD queues reduce default rounds for large transfers using a 1 GiB budget per flow per sample, with a minimum of 16 rounds. Variable default queue depths are capped at the sample request count. WQ SIMT publishes each immediate request and publishes deferred requests once per batch. Both wait after each batch, including a partial final batch.

## Metrics

For each sample, S is the payload in bytes per target edge per round and R is the measured round count. Vᵢ is the sum of bytes per round across initiator i's target edges multiplied by R. Tᵢ follows `rate_clock`. Standalone `aicpu_ts` uses `kernel_ns`. Other bandwidth tests, including `engine_comparison`, use local stream event time (`elapsed_ns`). W is the common window duration in nanoseconds. A denotes the median across samples or the arithmetic mean with `-m`. The tool computes rates per sample before aggregation. In decimal units, `1 B/ns = 1 GB/s`.

| Metric | Calculation and interpretation |
|---|---|
| `payload_GBps` | A(S × R / Tᵢ) for a single target flow. Background bytes are excluded even if a background edge transfers 2S per round. |
| `read_write_estimate_GBps` | Twice local copy payload bandwidth, estimating one read and one write |
| `device_total_GBps` | A(Vᵢ / Tᵢ) for one initiator with multiple targets |
| `device_N_GBps` | A(Vᵢ / Tᵢ) for logical device N among multiple initiators |
| `sum_of_rates_GBps` | Σᵢ A(Vᵢ / Tᵢ), the sum of independently timed initiator rates |
| `coordinated_GBps` | A((Σᵢ Vᵢ) / W), the total payload rate over the common window. For equal bidirectional payloads, the numerator is 2 × S × R. |
| `event_us_per_round` | A(elapsed_ns / R) / 1000 for one initiator |
| `host_window_us` | A(W) / 1000. This overlaps device time, so the two durations cannot be added. |
| `million_ops_per_sec` | A(actual operations × 1000 / Tᵢ) for one initiator. Direct kernels count one operation per edge per round. Queue paths count actual requests. |
| `submit_ns_per_op` | Convert submission counter deltas to ns, divide by actual requests and aggregate valid observations |
| `kernel_interval_us`, `host_enqueue_us` | TS device interval including group waits, and CCU host submission interval, respectively |
| `dependent_read_ns` | A(Tᵢ / R) for a dependent chain. S is the working set. Following 64-bit offsets at 128 B strides reads 8 × R bytes. No bandwidth is reported. |
| `round_trip_ns` | After READY, divide the device interval from the first request to the last ACK by R and aggregate. For R = 1 and at least 1,000 samples, the tool also reports nearest-rank P95. |
| `empty_event_us`, `barrier_us_per_round` | Empty event interval and common duration per round for process-only synchronization |

AI Core SIMD converts submission times using the 1 GHz counter on Ascend 950. It measures request construction and submission separately from deferred publication and drain. SIMT queue paths report raw `submit_ticks` through publication, excluding drain, only in tests with submission timing enabled, such as `pm_comparison`. These ticks are not nanoseconds. AICPU_TS uses the device counter frequency. Compare end-to-end performance using event intervals or common windows with the same scope.

For example, two devices each transfer 1 MB per direction per round for 10 rounds. With local event intervals of 100 µs and 125 µs and a common window of 160 µs, the initiators achieve 100 and 80 GB/s. Their rates sum to 180 GB/s. The common window gives 20 MB / 160 µs = 125 GB/s. Use this last figure to compare the total throughput of the group over the same interval.

Chunks, channels, blocks and cooperating threads share a single payload S. They can change the operation count and completion time without multiplying the byte count. Doorbells, notifications, queue metadata and verification words do not count as payload.

## Extensions and compatibility

- **New scenarios.** Reuse existing paths, topologies and edges first. Check plan counts, initiators, target bytes and incompatible filters for each new variant.
- **New backends.** Register the path and build conditions. Implement resource preparation and `Transfer`. Define operation counts, completion evidence and verification. Test valid and invalid combinations offline, then verify actual execution, error handling and resource cleanup on devices.
- **New protocols.** Define endpoint discovery, memory visibility, registration and completion semantics before reusing any existing address or wait logic.
- **CANN upgrades.** Check headers, shared libraries and device kernels for both a new tool with an older Toolkit and an older tool with a new Toolkit. AICPU_TS isolates internal structure access in its adapter. Disable the affected path or report an explicit error on a version or queue mismatch. Replace private access when public APIs can report queue availability, wait for completion and expose drain status.
