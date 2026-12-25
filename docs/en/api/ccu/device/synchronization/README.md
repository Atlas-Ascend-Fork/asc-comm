# Overview

<!-- md-trans-meta sourceCommit=6c62b4aff2ca91cc98477684ca9ec57942c57d0c translatedAt=2026-12-22T08:46:10.270Z pushedAt=2026-12-23T09:31:20.240Z nl=2 -->

This section describes the synchronization APIs in the CCU kernel. When dependencies need to be established between asynchronous operations such as data transfer, the producer side calls the record API to write a completion signal, and the consumer side calls the wait API to block until the signal arrives. Based on the scope of the signal, these APIs are classified into two categories:

| Type | Application Scenario | Producer-Side API | Consumer-Side API |
| --- | --- | --- | --- |
| Local event | Within the same kernel: waits for the completion of asynchronous transfer initiated within this kernel | [event_record](event_record.md) | [event_wait](event_wait.md) |
| Local notify | Across kernels within the same die: coordinates the order between different kernels, paired by a string tag | [local_notify_record](local_notify_record.md) | [local_notify_wait](local_notify_wait.md) |
| Remote notify | Across dies (including across devices and across nodes): delivers signals through a channel | [notify_record](notify_record.md) | [notify_wait](notify_wait.md) |

[write_variable_with_notify](write_variable_with_notify.md) is an extension API of remote notify. It combines "writing a remote variable value" and "triggering remote notify" into an atomic operation, and is used in scenarios where a scalar value needs to be sent to the peer together with the completion signal.

## API List

- [event_record](event_record.md)
- [event_wait](event_wait.md)
- [local_notify_record](local_notify_record.md)
- [local_notify_wait](local_notify_wait.md)
- [notify_record](notify_record.md)
- [notify_wait](notify_wait.md)
- [write_variable_with_notify](write_variable_with_notify.md)
