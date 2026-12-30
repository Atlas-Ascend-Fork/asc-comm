# 命令与 SQL 速查

接到同类问题时先按这里的命令查，不要凭记忆回答。示例在仓库根目录运行，
入口是 `python3 .asc_harness/modules/facts/query.py`。

速查表覆盖不到时，运行 `query.py dictionary` 看表和字段含义，或直接写只读 SQL。

## 按问题选命令

| 要回答的问题 | 命令参数 |
| --- | --- |
| 有哪些架构、各自覆盖什么 | `discover [--arch A]` |
| 某个组件的规格或数值 | `specs --arch A --component K [--metric M]` |
| 某个接口受哪些硬件约束影响 | `constraints --arch A --api API [--category C]` |
| 存储单元之间的数据通路 | `paths --arch A --src K --dst K [--status S]` |
| 某个协议或操作码支不支持 | `features --arch A --feature C` |
| 跨架构迁移变更 | `changes --from A --to B [--area X]` |
| 文档分歧登记 | `conflicts [--arch A] [--topic T]` |
| 一条事实的出处与原文摘录 | `evidence KEY [--kind spec\|constraint]` |
| 来源清单，或对照本地源码复核行号与摘录 | `sources [--key K] [--verify-root REPO]` |
| 跨领域全文检索 | `search 关键词` |
| 表、视图与字段含义 | `dictionary [--table T]` |
| 只读 SQL | `sql "SELECT ..."` |

## 示例

### 队列与描述符格式

**3510 上一个 WQEBB 多大？DWQE 占几个 WQEBB？**

```bash
python3 query.py specs --arch 3510 --component WQEBB
```

```sql
SELECT spec_key, value_numeric, unit, evidence FROM v_spec WHERE component_key = 'WQEBB'
```

WQEBB 64 字节（`ASCCOMM_URMA_WQE_BB_SIZE`，asccomm_inner_def.h:89），
DWQE 128 字节占 2 个 WQEBB（`ASCCOMM_URMA_DWQE_BB_CNT`，同文件 :91）。

**SIMT 单个槽位最多容纳多少字节的 WQE？最多几个 SGE？**

```bash
python3 query.py specs --arch 3510 --metric max_wqe_bytes,max_sges

# `--component` 和 `--metric` 支持逗号分隔的多值，也支持 `*` 通配
python3 query.py specs --arch 3510 --metric '*depth*'
python3 query.py specs --arch 3510 --component 'WQ*'
```

```sql
SELECT spec_key, value_numeric, unit, notes FROM v_spec WHERE metric IN ('max_wqe_bytes', 'max_sges') AND arch = '3510'
```

4 个 WQEBB = 256 字节；单 WQE 最多 13 个 SGE，由 (256-48)/16 推导（SQE 48 字节、SGE 16 字节）。

### 门铃与约束

**SIMT 调 ring_doorbell 时 group 至少要多少个线程？**

```bash
python3 query.py constraints --api wq.simt.ring_doorbell
```

```sql
SELECT k.constraint_key, k.category, k.summary, k.rationale, k.source_path, k.source_line
  FROM v_constraint k
 WHERE EXISTS (SELECT 1 FROM constraint_api ca WHERE ca.constraint_key = k.constraint_key AND ca.override_id = 'wq.simt.ring_doorbell')
```

第一个 warp 的 lane 0~15 必须同时活跃，group size < 16 会 trap。
原因是 DWQE 128 字节，每条 lane 提供一个 64 位字。
同一查询还会返回「每队列一个 group」和「非空批次额外占 2 个 WQEBB」两条约束。

### 传输上限

**单次 WRITE 最多多少字节？URMA 和 ROCE 一样吗？**

```bash
python3 query.py specs --arch 3510 --metric max_transfer_bytes
```

```sql
SELECT spec_key, value_text, unit, notes, source_line FROM v_spec WHERE metric = 'max_transfer_bytes' AND arch = '3510'
```

URMA 族 256 MiB（含），ROCE 族 2 GiB - 1。两者上限不同，不能混用。

### 容量规划

**SQ 深度 32768 时，一批最多能发多少 WQEBB 的载荷？**

```bash
python3 query.py constraints --api wq.simt.drain_until
```

空 SQ 最大载荷 32766（预留 2 个 WQEBB 给 DWQE）；若这 2 个已占用则为 32764。
`drain_until` 的 `free_sqes` 只传载荷数，函数内部会额外检查 2 个 WQEBB。

### 空白领域

**3510 上 GM 能不能直接到 SQ？**

```bash
python3 query.py paths --arch 3510 --src GM --dst SQ
```

当前 `path` 领域是带表头的空 CSV，查询返回退出码 3。
回答应说「本库尚未登记该架构的数据通路」，不能说「不支持」。
