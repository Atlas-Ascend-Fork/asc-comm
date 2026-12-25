# Reserved APIs

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T08:54:17.425Z pushedAt=2026-12-23T09:31:20.253Z nl=2 -->

All APIs listed in this section are reserved and may be changed in the future. They are not recommended for developer use at present.

## CCU API

### Resource Creation and Operation

| API | Description |
| ---- | ---- |
| asccomm_ccu_host_kernel_launch | Launches a CCU kernel from the host side: matches or registers a kernel handle based on the kernel function pointer and name, and dispatches the kernel task to the specified stream for execution according to the launch configuration (number of missions, die mask, CCU instance, stream, and so on). |
| HcommCcuHostKernelLaunch | Compatibility entry of asccomm_ccu_host_kernel_launch: receives the camel-case configuration HcommLaunchKernelCfg from legacy hcomm callers, converts it field by field to asccomm_launch_kernel_cfg equivalently, and then calls asccomm_ccu_host_kernel_launch. |
| HcommCcuGetLaunchHashTag | Compatibility entry of asccomm_ccu_get_launch_hash_tag: computes a 64-bit hash value from the tag string, which is used as the binary cache tag in the launch configuration; returns 0 when tag is a null pointer. |
| asccomm_ccu_variable_reserved | Reserves a contiguous range of Variable (scalar register) resources on the specified CCU instance, completes address mapping during the reservation phase, and returns a reservation handle. |
| asccomm_ccu_variable_get_addr | Queries the process-accessible virtual address of the index-th scalar register under the Variable reservation handle; the address is mapped and cached during the reservation phase, so this API is a pure table lookup and can be called repeatedly. |
| asccomm_ccu_event_reserved | Reserves a contiguous range of Event (completion event unit) resources on the specified CCU instance. The parameters and lifecycle constraints are the same as asccomm_ccu_variable_reserved. |
| asccomm_ccu_event_get_addr | Queries the process-accessible virtual address of the index-th completion event unit under the Event reservation handle. The error codes and constraints are the same as asccomm_ccu_variable_get_addr. |

## AICPU_TS CommRW API

### Remote Operation

| API | Description |
| ---- | ---- |
| asccomm_send_on_thread | Initiates a bilateral message send on the specified Channel, sending len bytes of data pointed to by src on the local side to the peer side. The actual receive location is determined by the recv pre-posted by the receiving side. Only the UB protocol is supported. The API layer uniformly validates that a single send does not exceed 65536 bytes (64KB); if exceeded, ASCCOMM_E_PARA is returned. This limit is a validation value at the API layer. The data plane does not validate the effective per-message limit corresponding to the Channel protocol, and the send behavior is undefined when the effective protocol limit is exceeded. |
| asccomm_send_with_imm_on_thread | On the basis of asccomm_send_on_thread, initiates a bilateral message send carrying a 64-bit immediate value immData. The immediate value does not occupy the message data payload and is delivered to the receiving side along with the recv completion event. The length limit and constraints are the same as asccomm_send_on_thread. |

## CPU_TS CommRW API

### Synchronization

| API | Description |
| ---- | ---- |
| asccomm_cpu_thread_notify_record_on_thread | Submits a record task to the Notify of the target AI CPU thread, used by the Host CPU to send a startup or doorbell notification to the AI CPU. The record task is submitted to the Host Stream corresponding to `thread` and executed by the runtime on that stream. Returning 0 only indicates that the task was submitted successfully, not that the target Notify has received the synchronization signal. |
| asccomm_cpu_thread_notify_wait_on_thread | Submits the wait task of the specified Notify on the current Host CPU thread to the Host Stream corresponding to `thread` and returns immediately. It is commonly used to wait for the AI CPU executor to complete a communication or compute task and send back a completion notification. `timeOut` is the wait timeout (in seconds) and must be greater than 0. |
