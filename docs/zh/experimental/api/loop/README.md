# 循环与循环组

本节提供 CCU内核内的硬件循环接口。`__ccu_loop_t` 描述一条循环，`__ccu_loop_group_t` 将多条循环组织为一组提交执行，并可将指定循环复制为多个并行实例。

执行时，硬件按照循环配置重复执行循环体，并按照配置更新地址（`__ccu_addr_t`）、CCU Buffer（`__ccu_buf_block_t`）和事件（`__ccu_event_t`）的访问位置。

## 接口列表

- [loop](loop.md)
- [loop_group](loop_group.md)
