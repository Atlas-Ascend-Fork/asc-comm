# 预留接口

本章节列出的接口均为预留接口，后续可能存在变更，暂不推荐开发者使用。

## CCU API

### 资源创建与操作

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_ccu_host_kernel_launch | Host侧下发CCU kernel：根据kernel函数指针与名称匹配或注册kernel句柄，并按launch配置（mission个数、die掩码、CCU实例、stream等）将kernel任务下发到指定stream上执行。 |
| HcommCcuHostKernelLaunch | asccomm_ccu_host_kernel_launch的兼容入口：接收hcomm旧调用方的驼峰风格配置HcommLaunchKernelCfg，逐字段等价转换为asccomm_launch_kernel_cfg后调用asccomm_ccu_host_kernel_launch。 |
| HcommCcuGetLaunchHashTag | asccomm_ccu_get_launch_hash_tag的兼容入口：根据tag字符串计算64位哈希值，作为launch配置中的二进制缓存标签使用；tag为空指针时返回0。 |
| asccomm_ccu_variable_reserved | 在指定CCU实例上预约一段连续的Variable（标量寄存器）资源，并在预约阶段完成地址映射，返回预约句柄。 |
| asccomm_ccu_variable_get_addr | 查询Variable预约句柄名下第index个标量寄存器的进程可访问虚拟地址；地址在预约阶段已映射并缓存，本接口为纯查表，可重复调用。 |
| asccomm_ccu_event_reserved | 在指定CCU实例上预约一段连续的Event（完成事件单元）资源，参数与生命周期约束同asccomm_ccu_variable_reserved。 |
| asccomm_ccu_event_get_addr | 查询Event预约句柄名下第index个完成事件单元的进程可访问虚拟地址，错误码与约束同asccomm_ccu_variable_get_addr。 |

## AICPU_TS CommRW API

### 远端操作

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_send_on_thread | 在指定Channel上发起双边消息发送，将本端src指向的len字节数据发送至对端，实际接收位置由接收端预先投递的recv决定；仅支持UB类协议。接口层统一校验单次发送长度不超过65536字节（64KB），超过时返回ASCCOMM_E_PARA；该上限为接口层校验值，数据面不校验Channel协议对应的单消息有效上限，超过协议有效上限时发送行为未定义。 |
| asccomm_send_with_imm_on_thread | 在asccomm_send_on_thread基础上发起携带64位立即数immData的双边消息发送；立即数不占用消息数据载荷，随recv完成事件传递至接收端。长度上限及约束同asccomm_send_on_thread。 |

## CPU_TS CommRW API

### 同步

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_cpu_thread_notify_record_on_thread | 向目标AI CPU线程的Notify提交记录任务，用于Host CPU向AI CPU发送启动或门铃通知；记录任务提交到`thread`对应的Host Stream，由运行时在该流上执行，返回0仅表示任务提交成功，不表示目标Notify已收到同步信号。 |
| asccomm_cpu_thread_notify_wait_on_thread | 将本Host CPU线程上指定Notify的等待任务提交到`thread`对应的Host Stream后立即返回，常用于等待AI CPU执行器完成通信或计算任务后回送完成通知；`timeOut`为等待超时时间（单位：秒），必须大于0。 |
