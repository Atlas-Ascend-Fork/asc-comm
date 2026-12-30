---
okftype: concept
description: "SIMD和SIMT的Jetty接口通过模板参数config指定WQE标志和发布后的轮询方式"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: constrained_by
version: ">=9.2.0"
---
# wqe_config

## 功能说明

头文件路径：

- SIMD：`"asccomm_work_queue/asccomm_work_queue.h"`。
- SIMT：`"asccomm_work_queue/asccomm_work_queue_simt.h"`。

SIMD和SIMT的Jetty接口通过模板参数`config`指定WQE标志和发布后的轮询方式。自定义配置须为编译期常量。

## 定义原型

```cpp
namespace asc {
struct wqe_config {
    uint32_t odr : 3;
    uint32_t fence : 1;
    uint32_t se : 1;
    uint32_t cqe : 1;
    uint32_t inline_en : 1;
    uint32_t auto_poll_cq : 1;
} __attribute__((packed));
}
```

## 成员说明

| 成员 | 描述 |
| --- | --- |
| `odr` | 位0～1控制执行顺序，位2控制完成顺序。 |
| `fence` | 置1时，等待此前的WQE完成后再执行本请求。 |
| `se` | 置1时，请求远端事件通知。 |
| `cqe` | 置1时，请求一个本端完成项（CQE）。 |
| `inline_en` | `write_value_nbi`使用内联数据，须置1。其余请求须置0。 |
| `auto_poll_cq` | 置1时，发布后轮询截至本次发布的全部预期CQE。仅适用于`do_commit=true`的自动预留接口。 |

## 默认配置

各字段按结构体声明顺序排列。

| 配置常量 | 默认值 | 适用接口 |
| --- | --- | --- |
| `asc::ASCCOMM_JETTY_DEFAULT_CFG` | `{5,1,0,1,0,0}` | SIMD的`write_nbi`、`write_with_notify_nbi`、`read_nbi`、`read_reduce_nbi` |
| `asc::ASCCOMM_JETTY_INLINE_CFG` | `{5,1,0,1,1,0}` | SIMD的[write_value_nbi](./write_value_nbi.md) |
| `asc::ASCCOMM_DEFAULT_WQE_CFG` | `{1,0,0,0,0,0}` | SIMD的[write_nop_nbi](./write_nop_nbi.md)，SIMT的各重载`write_nbi`、`write_with_notify_nbi`、`read_nbi`、`atomic_faa_nbi` |
| `asc::simt::ASCCOMM_SIMT_INLINE_CFG` | `{1,0,0,0,1,0}` | SIMT的[write_value_nbi](./simt_write_value_nbi.md) |

`asc::write_config`是`asc::wqe_config`的兼容别名，`asc::ASCCOMM_DEFAULT_WRITE_CFG`引用`asc::ASCCOMM_DEFAULT_WQE_CFG`。包含`"asccomm_work_queue/asccomm_work_queue_simt.h"`后，在`asc::simt`命名空间也可使用这两个类型名和这两个常量名。

## 约束说明

- SIMD自动预留的请求须设置`cqe=1`。
- SIMT自动预留时，立即提交的请求和延迟批次的尾请求各产生一个CQE，具体规则见[WQE配置与完成语义](./simt_urma_jetty.md#wqe配置与完成语义)。
- [指定位置写](./simt_write_nbi.md#指定sq位置写的游标与容量)和[填充写](./write_nop_nbi.md)须设置`inline_en=0`、`auto_poll_cq=0`。填充写还须设置`se=0`。调用方统计本次发布区间内`cqe=1`的WQE数，作为[SIMD发布](./ring_doorbell.md)或[SIMT发布](./simt_ring_doorbell.md)的`num_cqe`。
