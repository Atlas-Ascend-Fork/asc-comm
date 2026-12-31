# Channel

## 产品支持情况

<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：不支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2系列产品：不支持
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas推理系列产品：不支持
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas训练系列产品：不支持
<!-- end id6 -->

## 功能说明

CCU kernel中有两个内置索引数组：`__ccu_channels[i]`表示当前rank的第`i`个peer channel；`__ccu_channel_vars[i][j]`表示与该channel关联的第`j`个本端变量槽位：

```cpp
__ccu_channels[channel_index]
__ccu_channel_vars[channel_index][var_index]
```

## 下标含义

| 表达式 | 含义 |
| --- | --- |
| `__ccu_channels[i]` | 当前rank的第`i`个peer channel |
| `__ccu_channel_vars[i][j]` | 该channel对应的第`j`个本端变量槽位 |

`i`和`j`必须是编译期常量；`i`的范围是`0`到`rankSize - 2`，`j`的范围是`0`到`3`。runtime按channel顺序和HComm预留的槽位完成绑定。

## 调用示例

发送端通过[`__ccu_write_variable_with_notify`](../synchronization/write_variable_with_notify.md)把值写入对端指定的变量槽位，并同时设置对端notify信号。接收端先通过[`__ccu_notify_wait`](../synchronization/notify_wait.md)等待对应信号，再读取同一槽位。编译器不会自动填充槽位；通信双方必须约定每个槽位保存什么值，并使用匹配的channel、槽位和notify编号。

```cpp
constexpr uint16_t READY_MASK = 1;

// 发送端：把output_address写入peer channel的变量槽位1，并通知对端。
__ccu_write_variable_with_notify(__ccu_channels[peer_index], output_address,
                                 1, 0, READY_MASK);

// 接收端：peer channel的本地下标可能与发送端不同；等待后读取本端槽位1。
__ccu_notify_wait(__ccu_channels[peer_index], 0, READY_MASK);
__ccu_var_t peer_address = __ccu_channel_vars[peer_index][1];
```

## 约束说明

- 通信双方必须约定相同的槽位用途，并保证读取前对应通知已到达。
- kernel不接收物理channel ID或设备变量资源编号。
