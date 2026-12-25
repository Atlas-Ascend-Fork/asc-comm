# Device-Side API

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:18:28.007Z pushedAt=2026-12-23T09:31:20.152Z nl=2 -->

Device-side point-to-point communication API class. It supports submitting read, write, write-notify, atomic operation, and reduction-write tasks through `ChannelHandle`, and batch submission through `batch_handle` (the UB_CTP protocol supports single-channel or multi-channel batching, and the RoCE protocol supports single-channel batching).
