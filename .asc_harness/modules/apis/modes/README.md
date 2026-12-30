# 查询模式

按问题类型选择检索路径。模式是内部参考，不是需要逐个执行的 Skill。

| 模式 | 适用 | 入口 |
| --- | --- | --- |
| [api-selection](api-selection/MODE.md) | 要完成一次通信，还没确定具体方法，或需要比较重载 | `catalog` → `search --api` → `lookup --read` |
| [operator-implementation](operator-implementation/MODE.md) | 基于 Jetty 实现通信算子 | 类级契约 → 操作目录 → 容量约束 → 样例 |
| [failure-diagnosis](failure-diagnosis/MODE.md) | 调用报错、Trap、挂死或结果不符 | 接口契约 → 硬件约束 → 调用序列 |
| [operator-qa](operator-qa/MODE.md) | 概念、能力边界、“能不能用”类问题 | 先分概念题/契约题，再决定读卡还是读声明 |
| [performance-optimization](performance-optimization/MODE.md) | 时延或带宽不达标 | 先定位瓶颈层，再查对应规格 |

复杂任务通常要组合多个模式：先用 `api-selection` 确定接口，再用 `operator-implementation`
核对布局与约束；上线后出问题走 `failure-diagnosis`，指标不达标走 `performance-optimization`。
