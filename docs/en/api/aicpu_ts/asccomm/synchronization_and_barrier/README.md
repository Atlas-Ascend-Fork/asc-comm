# Overview

<!-- md-trans-meta sourceCommit=fd5b9f8863518f80d989c5f5c14521b37eb5aa3b translatedAt=2026-12-22T08:08:14.152Z pushedAt=2026-12-23T09:31:20.203Z nl=2 -->

This section provides the synchronization and barrier APIs of AICPU_TS Asccomm: Thread Notify is used for synchronization between threads, Channel Notify is used for synchronization between the two ends of a communication channel, Fence is used to ensure the order of communication operations before and after the barrier, and Drain is used to wait for submitted tasks to complete.

## API List

- [asccomm_thread_notify_record_on_thread](asccomm_thread_notify_record_on_thread.md)
- [asccomm_thread_notify_wait_on_thread](asccomm_thread_notify_wait_on_thread.md)
- [asccomm_thread_notify_wait_on_thread_with_default_timeout](asccomm_thread_notify_wait_on_thread_with_default_timeout.md)
- [asccomm_channel_notify_record_on_thread](asccomm_channel_notify_record_on_thread.md)
- [asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md)
- [asccomm_channel_notify_wait_on_thread_with_default_timeout](asccomm_channel_notify_wait_on_thread_with_default_timeout.md)
- [asccomm_channel_fence_on_thread](asccomm_channel_fence_on_thread.md)
- [asccomm_channel_drain_on_thread](asccomm_channel_drain_on_thread.md)
