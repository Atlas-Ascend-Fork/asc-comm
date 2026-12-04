# Changelog

This document records major changes to the asc-comm repository.

## 9.3.0 (2026-12)

### Added

- Exposes the urma_jetty communication interface, supporting remote write, inline-value write and write-with-notify tasks.
- Exposes CCU communication interfaces, covering resource management, parameter load/store, data movement, reduction, synchronization and flow control.
- Exposes a unified CommRW communication-computation data plane programming API, covering the AI Core and AI CPU+TS communication engines: the AI Core side provides remote read/write, multi-SGE scattered read/write, remote write-with-reduce, atomic operations, notification synchronization and batch submission; the AI CPU+TS side provides local/remote read/write and reduce, notification synchronization, barriers and batch transfer.
- Updated the AIN one-sided communication API, covering remote read/write, signal synchronization and barrier synchronization.
- Provides urma_jetty, CCU, CommRW, AIN and MC² communication samples, covering one-sided communication, collective communication and communication-computation fusion scenarios.
- Added the communication programming guide and API reference.

### Compatibility Notes

- Hcomm interfaces changed to CommRW: legacy interface names (`Init`, `WriteNbi`, `ReadNbi`, etc.) are retained as compatibility aliases, marked deprecated since 9.3.0 (scheduled for removal after 2027/12/31), and remain callable via `hcomm/hcomm.h` — calls log an INFO-level deprecation message and forward to the corresponding `asccomm*` interfaces. Both sets share the same underlying implementation; new code is recommended to use the new CommRW (`asccomm*`) spellings.
- AIN interface naming adjustment: the interface class changed from `AscendC::Ain` to `asc::ain`, with method names lower-cased accordingly (e.g. `put`, `get`, `flush`); legacy spellings are retained as compatibility aliases — the `AscendC::Ain`/`AscendC::AinBarrierSession` wrapper classes and PascalCase method aliases remain usable (scheduled for removal after 2027/12/31). New code is recommended to use the new `asc::ain` spellings.
