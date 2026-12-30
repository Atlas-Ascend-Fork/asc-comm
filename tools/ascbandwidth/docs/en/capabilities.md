# Communication capability matrix

Select the initiator, API, programming model and protocol for a test. For example, AI Core SIMT can access mapped memory directly, submit batches through a Channel or operate a Work Queue. Each path has its own resource requirements, request counts and completion criteria.

![Relationships between communication engines, APIs, programming models and protocols](../figures/capabilities.drawio.svg)

[Editable diagram (draw.io)](../figures/capabilities.drawio.svg) · [Architecture and measurement](design.md)

Solid lines indicate implemented paths. Dashed lines indicate potential extensions. The diagram also shows how other engines issue operations and which paths support local access. Only the values in the table below are valid filter arguments.

| Dimension | Option | Values |
|---|---|---|
| Communication engine | `--engine` | `runtime`, `aicore`, `aicpu_ts` or `ccu` executes the operation |
| API layer | `--api` | AI Core direct memory access (`direct`), Channel (`channel`) or Work Queue (`wq`) |
| Programming model | `--prog-mode` | AI Core `simd` or `simt`, represented internally by `ProgrammingModel` |
| Data movement | `--transport` | `load_store` or `mte` for Direct, `sdma` or `udma` for AICPU_TS |
| Communication protocol | `--protocol` | `ub_mem` maps peer memory. `ub_ctp` accesses the peer through communication resources. |
| Request submission | `--mode` | `immediate` publishes immediately, `deferred` delays publication, `batch` groups requests |
| Thread cooperation | `--coop` | `thread`, `warp` or `group` determines the scope of SIMT cooperation |

## Paths and scenarios

“Yes” or a named operation indicates an implementation and a test case. “No” indicates a combination the tool does not cover. A dash (—) marks an inapplicable dimension. Actual execution depends on build options, CANN version, connectivity, memory registration and available queues. `--plan` performs offline planning only.

| Engine | API | Model | Host ↔ NPU | Local NPU | Peer UB_MEM | Peer UB_CTP | Peer RoCE |
|---|---|---|---|---|---|---|---|
| runtime | — | — | Yes | Copy | No | No | No |
| aicore | direct | simd | No | MTE copy, read | MTE read/write | No | No |
| aicore | direct | simt | No | Load/Store copy, read, write | Load/Store read/write, dependent reads | No | No |
| aicore | channel | simd | No | No | No | Read/write, notification and acknowledgment | No |
| aicore | channel | simt | No | No | No | Batched reads/writes | No |
| aicore | wq | simd | No | No | No | Read/write | No |
| aicore | wq | simt | No | No | No | Read/write subject to cooperation mode | No |
| aicpu_ts | — | — | No | SDMA copy | No | UDMA read/write | No |
| ccu | — | — | No | No | No | Two-device read/write, single die | No |

- **Local and host paths** have no peer protocol. H2D and D2H specify direction. SDMA and UDMA specify data movement. Direct CCU calls do not require the AI Core option `--api direct`.
- **Two-device reads and writes** support one-way and bidirectional transfers. Multi-device fan-in and fan-out cover Direct SIMT and Channel SIMD. `channel_scaling` varies the number of channels per peer on Channel SIMD. Two-device support alone does not imply support for multiple peers or channels.
- **[AICPU_TS](aicpu_ts.md)** is enabled by default. Offline builds can list and plan its tests. Device builds compile and run the backend. It uses private HCOMM interfaces and requires successful device loading, version checks and queue checks.
- **Potential extensions** include RoCE via Channel and Put/Get operations on symmetric windows via AIN. Neither has a selectable path or CLI value yet.

## Request submission and thread cooperation

The rows below describe registered variants. Individual tests may restrict the choices further. For example, `notify_ack` tests notification and acknowledgment only. Immediate publication still requires separate completion confirmation.

| Path | Cooperation | immediate | deferred | batch | Requests per chunk | Completion condition |
|---|---|---|---|---|---|---|
| Channel SIMD | — | Read/write | Read/write | Read/write | 1 | Drain according to configuration |
| Channel SIMT | group | No | No | Read/write | 32 | The group commits and one lane drains |
| WQ SIMD | — | Read/write | Read/write | No | 1 | Publish a WQE and wait for a CQE |
| WQ SIMT | thread | No | Write only | No | 1 | One thread constructs the request. The warp publishes and waits together. |
| WQ SIMT | warp | Read/write | Read/write | No | 1 | One warp issues the request and waits together |
| WQ SIMT | group | No | Write only | No | 4 | Four warps each handle a segment. The group waits together. |
| AICPU_TS | — | Copy, read/write | No | Copy, read/write | 1 | RTSQ completion plus a drain for UDMA |

**API layers.** Direct performs Load/Store or MTE transfers at GM addresses. Channel submits requests through a communication handle and manages batches within the API. Work Queue exposes work queue entries (WQEs) and completion queue entries (CQEs) directly. Channel and Work Queue follow distinct call paths even when both use Jetty resources. Use `--api` to distinguish the three paths when selecting `--prog-mode simt`.

**Completion policy.** `--cqe` filters plans by completion policy independently of submission mode. `auto` preserves the test configuration. With `every`, each request generates a CQE. With `tail`, the group uses a completion notification at its end. One drain can wait for multiple CQEs.

| Path | immediate | deferred | batch |
|---|---|---|---|
| Channel SIMD | every or tail | tail | tail |
| Channel SIMT | — | — | every |
| WQ SIMD | every | every | — |
| WQ SIMT | every | tail | — |

**Work Queue SIMT reads** require the build to detect the SIMT `read_nbi` API in the SDK. Without that API, reads are unavailable even when writes work on the same path.

**Request counts.** Channel SIMT and WQ SIMT currently use one channel per peer. Channel SIMT issues one request per lane across 32 lanes at a fixed depth of 32. WQ SIMT issues one request per chunk for thread or warp cooperation and four requests per chunk for a group of four warps. For a single 1 MiB chunk, all three request counts represent the same 1 MiB payload. Compare request rates alongside chunk size, cooperation mode and requests per chunk.

## Planning constraints

| Path | Static checks |
|---|---|
| Direct SIMT | Payload size must be a multiple of 4 B. Dependent reads use one block and a working set larger than 128 B and aligned to 8 B. |
| Direct MTE | Tile size must be a multiple of 32 B and payload size a multiple of `32 × blocks` bytes. |
| Channel SIMD | Allocate at least 1 B per channel. ACK requires one channel, depth 1 and an unfragmented request. |
| Channel SIMD, WQ SIMD | Maximum queue depth is 1024. The backend checks actual capacity at runtime. |
| Channel SIMT | Depth is 32. Each chunk, including the last, needs at least 64 B (2 B per lane). |
| WQ SIMT | Thread and warp support depths of 1–1024 subject to SQ/CQ capacity. Group depth is fixed at 4. Each chunk, including the last, needs at least 1 B per request. |
| AICPU_TS | Immediate depth is 1. Batch depth is at most 1000, subject to RTSQ and JFS capacity. |
| CCU | Each chunk must be smaller than 256 MiB. |

Only Direct supports multiple blocks. Only Channel SIMD supports multiple channels. Static checks reject invalid configurations. At execution time the device must still provide enough independent resources for each peer.

## Comparison tests and interpretation

| Dimension | Test | Interpretation |
|---|---|---|
| Initiator | `same_direction` | Keep source and destination fixed. Compare a source-initiated write with a destination-initiated read. |
| Mapped memory and channel access | `access_paths` | Account for differences in protocol, data movement and completion. |
| Execution paths over UB_CTP | `engine_comparison` | Check API layer, programming model and submission mode when comparing engines. |
| Channel and Work Queue APIs | `api_comparison` | Group by programming model and check requests per chunk. |
| SIMD and SIMT within one API | `pm_comparison` | Hold payload size constant and account for request granularity and batch size. |
| Work Queue thread cooperation | `wq_cooperation` | Compare `thread`, `warp` and `group` for writes with deferred publication. |

### Example execution plans

The following commands generate two-device plans for Channel SIMT batch writes, cooperative Work Queue writes with four warps, and a comparison of SIMD and SIMT.

```bash
./build/ascbandwidth --plan --devices 0,1 -t d2d_write_channel_simt
./build/ascbandwidth --plan --devices 0,1 -t wq_cooperation --coop group
./build/ascbandwidth --plan --devices 0,1 -t pm_comparison
```

All filters must match. The tool never switches to a different backend when no path matches. For example, `--api direct --protocol ub_ctp` has no matching path, and `--api wq --prog-mode simt --coop thread` supports writes only.
