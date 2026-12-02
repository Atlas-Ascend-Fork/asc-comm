# 预留接口

本章节列出的接口均为预留接口，后续可能存在变更，暂不推荐开发者使用。

## Host CommRW

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_make_multi_channel_handle | 创建批量接口多通道模式所需的通信资源，并返回Device侧使用的multi_channel_handle；提供HCCL（Huawei Collective Communication Library，华为集合通信库）通信域和Hcomm Endpoint两种重载。 |
| asccomm_destroy_multi_channel_handle | 释放通过asccomm_make_multi_channel_handle的Endpoint重载创建的多通道资源。 |

## AI CPU CommRW

### 本地操作

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_local_copy_on_thread | 本地内存拷贝：将src指向的长度为len的内存数据，拷贝到dst所指向的相同长度的内存中。 |
| asccomm_local_reduce_on_thread | 本地归约：将src中的count个dataType类型元素与dst中的对应元素按reduceOp进行计算，并将结果写回dst。 |

### 远端操作

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_write_on_thread | 在指定Channel上发起单边写：将本端src指向的len字节数据写入远端dst指向的内存，接口调用方为src所在节点。 |
| asccomm_write_reduce_on_thread | 在指定Channel上发起归约写：将本端src中的count个dataType类型元素写入远端dst，并与dst中的对应元素按reduceOp计算，结果写回dst。 |
| asccomm_write_with_notify_on_thread | 在指定Channel上发起带通知的单边写：将本端数据写入远端通信内存，同时向远端发送通知。 |
| asccomm_write_reduce_with_notify_on_thread | 在指定Channel上发起带通知的归约写：写归约的同时向远端发送通知。 |
| asccomm_read_on_thread | 在指定Channel上发起单边读：将远端src指向的len字节数据读取到本端dst指向的内存，接口调用方为dst所在节点。 |
| asccomm_read_reduce_on_thread | 在指定Channel上发起归约读：从远端src读取count个dataType类型的元素，与本端dst中的对应元素按reduceOp计算，并将结果写回dst。 |
| asccomm_send_on_thread（实验） | 在指定Channel上发起双边消息发送：将本端src指向的len字节数据发送至对端，实际接收位置由接收端已投递的recv（接收请求）决定；本组件仅提供发送侧send能力。 |
| asccomm_send_with_imm_on_thread（实验） | 在指定Channel上发起携带64位立即数immData的双边消息发送，其余语义同asccomm_send_on_thread。 |
| asccomm_batch_transfer_on_thread | 在指定线程和通道上异步提交一组传输任务：每个传输任务由asccomm_batch_transfer_desc描述，支持单边写、单边读、写归约、归约读、带通知的写、带通知的归约写以及通知记录等操作类型。 |

### 同步与屏障

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_thread_notify_record_on_thread | 向目标Thread的Notify发送同步信号，主要用于多Thread之间的同步等待场景。 |
| asccomm_thread_notify_wait_on_thread | 生成本地Notify等待任务，等待指定Thread上的同步信号。 |
| asccomm_thread_notify_wait_on_thread_with_default_timeout | 生成本地Notify等待任务，等待指定Thread上的同步信号，使用asccomm_set_notify_wait_timeout设置的默认超时时间。 |
| asccomm_channel_notify_record_on_thread | 向指定Channel的远端Notify发送同步信号，主要用于Channel两端同步等待场景。 |
| asccomm_channel_notify_wait_on_thread | 生成本地Notify等待任务，等待指定Channel上的同步信号。 |
| asccomm_channel_notify_wait_on_thread_with_default_timeout | 生成本地Notify等待任务，等待指定Channel上的同步信号，使用asccomm_set_notify_wait_timeout设置的默认超时时间。 |
| asccomm_channel_fence_on_thread | 在指定Channel上设置屏障标志，保证屏障前的通道读写操作先于屏障后的通道读写操作完成。 |
| asccomm_channel_drain_on_thread | 等待指定Channel上已提交的通信操作完成。 |

### 其他

| 接口名 | 描述 |
| ---- | ---- |
| asccomm_batch_mode_start | 开启当前AICPU执行线程的批量提交模式：批量模式期间需要下发的数据面通信任务先缓存，调用asccomm_batch_mode_end时统一提交。 |
| asccomm_batch_mode_end | 结束asccomm_batch_mode_start开启的批量提交模式：统一提交当前执行线程在该模式下缓存的通信任务，并恢复自动任务提交模式。 |
| asccomm_set_notify_wait_timeout | 设置当前AICPU执行线程通知等待的默认超时时间，应用于该线程后续调用带default_timeout后缀的Notify等待接口。 |
| asccomm_thread_res_acquire_timeout | 设置当前AICPU执行线程通信任务提交队列满时的等待超时时间：队列已满时任务提交会等待，直到有可用空间或超时。 |

## AI Core CommRW

### asccomm类

| 接口名 | 描述 |
| ---- | ---- |
| asccomm | asc命名空间下AI Core侧点对点通信接口模板，提供普通接口和批量接口两种调用链：普通接口通过ChannelHandle添加单个读、写、写通知、原子操作和归约写任务；批量接口支持添加多个任务后统一提交。 |
| asccomm_init | 初始化普通ChannelHandle接口使用的asccomm临时工作区，提交通信任务前必须调用。 |
| asccomm_make_batch_handle | 创建批量句柄，并绑定批量操作所需的UB（Unified Buffer，统一缓冲区）工作区。 |
| asccomm_get_handle_ref | 获取用于添加批量任务的batch_handle引用：多通道模式下用于选择一个逻辑通道及其远端注册内存，单通道模式下返回传入的句柄本身。 |
| asccomm_lock | 多个AI Core共享同一通信通道时，获取该通道的锁；锁已被持有则等待直至成功获取。 |
| asccomm_unlock | 释放通过asccomm_lock获取的通信通道锁。 |
| asccomm_read_nbi | 将数据从远端src读取到本端dst：普通重载直接向通道添加读任务，批量重载将读任务添加到当前批次，后续由asccomm_batch_commit统一提交。 |
| asccomm_write_nbi | 将数据从本端src写入远端dst：普通重载直接向通道添加写任务，批量重载将写任务添加到当前批次，后续由asccomm_batch_commit统一提交。 |
| asccomm_write_value_nbi | 添加点对点立即数写任务：将value按值携带在WQE中写入远端dst，不依赖本端源缓冲区。 |
| asccomm_write_with_notify_nbi | 将数据从本端src写入远端dst，并携带远端通知地址和通知值。 |
| asccomm_atomic_faa_nbi | 添加Fetch-and-add原子操作任务：对远端地址dst中的值执行原子加，并将加法前的旧值写入本端fetch_addr。 |
| asccomm_atomic_cas_nbi | 添加Compare-and-swap原子操作任务：比较远端地址dst中的值和compare_val，相等时将远端值替换为swap_val，并将替换前的旧值写入本端fetch_addr。 |
| asccomm_write_reduce_nbi | 添加带归约操作的写任务：将本端src的count个T类型元素与远端dst中的对应元素按reduce_op执行归约，结果写入远端dst。 |
| asccomm_commit | 通知指定普通通道上已准备的通信任务可以开始执行，通常在调用普通数据面接口时将commit设置为false后显式调用。 |
| asccomm_batch_commit | 提交batch_handle当前批次中的全部任务。 |
| asccomm_drain | 阻塞等待指定普通通道的通信任务完成，或等待batch_handle已提交任务生成的完成记录。 |

### SIMT asccomm类

| 接口名 | 描述 |
| ---- | ---- |
| asccomm | asc::simt命名空间下SIMT（Single Instruction Multiple Threads，单指令多线程）执行空间的点对点通信接口模板，提供与asc::asccomm相同的通信原语，适用于LocalTensor和pipe同步原语不可用的SIMT Kernel侧代码。 |
| asccomm_init | 初始化SIMT asccomm接口；COMM_PROTOCOL_UB_CTP协议下不需要临时工作区。 |
| asccomm_write_nbi | 将数据从本端src写入远端dst，提供普通channel重载、批量batch_handle重载和批量Group协作重载。 |
| asccomm_read_nbi | 将数据从远端src读取到本端dst，提供普通channel重载、批量batch_handle重载和批量Group协作重载。 |
| asccomm_write_value_nbi | 添加立即数写任务：将value按值携带在任务中写入远端dst，不依赖本端源缓冲区。 |
| asccomm_write_with_notify_nbi | 将数据从本端src写入远端dst，并携带远端通知地址和通知值。 |
| asccomm_atomic_faa_nbi | 添加Fetch-and-add原子操作任务：对远端地址dst中的值执行原子加，并将加法前的旧值写入本端fetch_addr。 |
| asccomm_atomic_cas_nbi | 添加Compare-and-swap原子操作任务：远端值与compare_val相等时替换为swap_val，并将旧值写入本端fetch_addr。 |
| asccomm_drain | 等待已提交的通信任务完成：普通重载阻塞等待普通通道上已提交任务完成，批量重载等待批量句柄已提交任务生成的完成记录。 |
| asccomm_make_batch_handle | 创建批量句柄，并绑定批量操作所需的UB工作区；返回的句柄独占使用一个通道。 |
| asccomm_batch_commit | 提交批量句柄当前批次中的全部任务，提供单线程批量重载和Group协作批量重载。 |

### 数据结构

| 接口名 | 描述 |
| ---- | ---- |
| CommProtocol | 定义通信协议类型枚举，用于指定asc::asccomm模板的通信协议，当前仅COMM_PROTOCOL_ROCE与COMM_PROTOCOL_UB_CTP可用于该模板。 |
| wqe_entry | WQE（Work Queue Element，工作队列元素）控制配置结构，作为asccomm数据面接口的config模板参数，控制任务的下发顺序、fence、完成记录生成与数据内联行为；旧类型WqeEntry为兼容别名，已废弃。 |
| buf_desc | 描述一个本端GM（Global Memory，全局内存）内存段，用作批量多SGE接口（asccomm_write_nbi、asccomm_read_nbi、asccomm_write_with_notify_nbi）的离散内存段描述；旧类型BufDesc为兼容别名。 |
| asccomm_urma_reduce_op | 定义写归约操作的归约算子类型，用作asccomm_write_reduce_nbi的模板参数。 |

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
| asccomm_ccu_get_launch_hash_tag | 将任意标签字符串哈希为uint64_t，传入nullptr时返回0；返回值用作Kernel下发配置asccomm_ccu_schd中binary_cache_tag字段的取值。 |

### Device侧接口

#### 资源创建与操作

| 接口名 | 描述 |
| ---- | ---- |
| variable | CCU kernel内通用寄存器的C++包装类，用于保存标量值，支持赋值、加法运算，以及供CCU_IF/CCU_WHILE/CCU_DO等控制流宏使用的比较运算。 |
| event | CCU kernel内同步寄存器槽位的C++包装类，用于标记异步操作（如数据搬运）的完成状态。 |
| address | CCU kernel内地址寄存器的C++包装类，用于保存地址值，支持赋值和加法运算。 |
| ccu_buffer | CCU kernel内片上CCU Buffer的C++包装类，每个切片固定4096个字节，用于在片上内存与对端之间中转数据，或作为多ccu_buffer归约的操作数。 |
| local_addr | CCU kernel内本端片上内存地址的C++包装类，是"地址（address）+ token（variable）"的复合对象。 |
| remote_addr | CCU kernel内对端片上内存地址的C++包装类，是"地址（address）+ token（variable）"的复合对象，结构与local_addr相同。 |
| array | CCU kernel内批量持有物理连续资源的C++模板类。 |
| get_res_by_channel | 在CCU kernel内获取指向channel共享variable槽位的句柄。 |

#### 参数加载/存储

| 接口名 | 描述 |
| ---- | ---- |
| load_arg | 在kernel函数体内调用，将host下发的参数加载到variable：host每次通过<<<>>>下发Kernel时通过taskArgs数组传入参数，Kernel开始执行前由硬件将taskArgs[arg_id]的值写入目标variable对应的寄存器。 |
| load | 在CCU kernel内从片上内存地址读取一个或多个uint64_t值写入variable。 |
| store | 在CCU kernel内将一个或多个variable的uint64_t值写入片上内存地址。 |

#### 数据搬运

| 接口名 | 描述 |
| ---- | ---- |
| local_copy | 支持本端片上内存、本端CCU Buffer之间的异步数据拷贝，数据在传输过程中保持原始内容不变。 |
| local_reduce | 将源数据与目标内存或多个ccu_buffer按指定算子合并（异步）。 |
| read | 通过已建链的ChannelHandle从对端片上内存异步读取数据到本端。 |
| read_reduce | 通过已建链的ChannelHandle从对端片上内存异步读取数据，并与本端片上内存现有数据按指定算子合并。 |
| write | 通过已建链的ChannelHandle将本端数据异步写入对端片上内存。 |
| write_reduce | 将本端数据异步写入对端片上内存，同时按op_type指定的算子与对端现有数据进行归约。 |

#### 同步

| 接口名 | 描述 |
| ---- | ---- |
| event_record | 将本端同步寄存器中mask对应的event标志位显式设置为1，表示当前操作或阶段已完成，供同kernel内的event_wait读取完成信号。 |
| event_wait | 阻塞等待本端同步寄存器中mask对应的event标志位，直到其全部为1后继续执行，随后自动将这些标志位清零。 |
| local_notify_record | 同die内跨kernel同步信号的生产者侧接口，以字符串tag标识配对，相同tag的生产/消费两侧自动绑定到同一同步资源。 |
| local_notify_wait | 同die内跨kernel同步信号的消费者侧接口，以字符串tag标识配对，硬件执行到此处会阻塞，直到对应bit被置位后继续。 |
| notify_record | 通过channel向对端die发送完成信号，将对端同步寄存器中mask对应的notify标志位置1，供对端的notify_wait读取完成信号。 |
| notify_wait | 阻塞等待本端同步寄存器中mask对应的notify标志位，直到其全部为1后继续执行。 |
| write_variable_with_notify | 将"写对端variable值"与"触发对端notify信号"合并为单条原子操作，硬件保证"先写值后发通知"的完成顺序。 |

#### 流程控制

| 接口名 | 描述 |
| ---- | ---- |
| CCU_IF | 在CCU kernel内开始一个软件条件分支块，条件在执行期由CCU硬件计算，条件满足时执行then代码块，不满足时跳转至if块出口。 |
| CCU_ELSE | 在CCU kernel内开始CCU_IF的else分支：当CCU_IF条件不满足时执行该分支。 |
| CCU_WHILE | 预处理器宏，承担两种语义：独立使用时作为普通while循环；跟在CCU_DO后时作为do-while循环的收尾判断。 |
| CCU_DO | 在CCU kernel内开始一个do-while循环块：body至少执行一次，然后由配套的CCU_WHILE判断是否继续。 |
| loop | CCU kernel内的硬件循环类，用于描述一段需要重复执行的搬运逻辑。 |
| loop_group | CCU kernel内的硬件LoopGroup类，将多个loop对象组织为一组，共享同一份LoopEngine资源池，避免多个独立loop各自独占LoopEngine导致资源耗尽。 |
| func | 将一个lambda封装为可复用的函数块（FuncBlock）：首次调用时执行lambda合成指令块，后续每次调用只追加一条跳转指令，复用同一份指令块。 |
| call_func | 函数块的调用接口，与func配合使用。 |

#### 调试接口

| 接口名 | 描述 |
| ---- | ---- |
| CCU_PRINTF | 打印CCU kernel执行到调用位置时的variable值，用于调试；输出包含[CCU_PRINTF]前缀、文件名、行号和格式化后的变量值。 |

### 数据类型定义

| 接口名 | 描述 |
| ---- | ---- |
| ccu_result | CCU接口的统一状态码类型，用于表示接口调用或Kernel翻译的执行结果。 |
| ccu_variable_handle | CCU variable相关的句柄类型（uint64_t），同一类型分为Host侧预约句柄和Kernel内虚拟句柄两种用法，不能混用。 |
| ccu_event_handle | CCU event相关的句柄类型（uint64_t），同一类型分为Host侧预约句柄和Kernel内虚拟句柄两种用法，不能混用。 |
| ccu_address_handle | CCU address相关的句柄类型（uint64_t），用于标识Kernel函数体内通过address资源创建的地址寄存器，仅在当前Kernel内有效。 |
| ccu_buffer_handle | CCU ccu_buffer相关的句柄类型（uint64_t），用于标识Kernel函数体内通过ccu_buffer资源创建的CCU Buffer切片，仅在当前Kernel内有效。 |
| ccu_local_addr_handle | CCU local_addr相关的句柄类型（uint64_t），用于标识Kernel函数体内通过local_addr资源创建的本端片上内存地址资源，仅在当前Kernel内有效。 |
| ccu_remote_addr_handle | CCU remote_addr相关的句柄类型（uint64_t），用于标识Kernel函数体内通过remote_addr资源创建的对端片上内存地址资源，仅在当前Kernel内有效。 |
| ccu_kernel_arg | CCU Kernel函数的编排上下文参数类型（void*），用于在<<<>>>直调Kernel时向Kernel函数体传递用户自定义参数。 |
