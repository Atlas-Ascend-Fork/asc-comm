# 版本升级

切换 CANN 大版本、目标架构或 ref 时走本流程。同一分支上的常规推进走[增量同步](incremental-sync.md)。

## 触发条件

- CANN 大版本变化（如 9.2.0 → 9.3.0）
- 新增目标架构（如首次支持 3510 之外的芯片）
- 切换基线分支（如从 master 切到 release 分支）

## 流程

1. **冻结旧基线**：记录旧版本号、旧架构列表、旧 commit，作为对照基准。
2. **识别架构差异**：用 `query.py compare --a <旧架构> --b <新架构>` 看已有差异；差异为空不代表没变化，只说明本库尚未登记。
3. **登记新架构**：在 `data/identity/npu_arch.csv` 增加一行，`arch` 用架构号，`dav_name` 用编译目标名。
4. **迁移事实**：逐条判断旧架构的规格在新架构上是否成立。成立的补 `arch_feature` 行，不成立的登记为 `arch_change`（impact 用 removed / unsupported / restricted / affected）。
5. **更新平台映射**：如果新架构有新的产品名或 `npu` 标记，同步更新 `references/platform-identification.md`。
6. **回归**：`bash check.sh` 全绿，并跑一次目标架构的检索确认能召回。

## 注意

- 不要把旧架构的规格直接复制到新架构。每条都要有新架构自己的来源。
- `arch_change` 的 `from_arch` / `to_arch` 是有向的；同一对架构可能需要登记多条不同领域的变更。
- 版本号（`version` 字段）描述 API 生命周期，与芯片架构无关，不要混用。
