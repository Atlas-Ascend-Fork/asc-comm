# Jetty / asccomm_work_queue API 注释规则（Schema v3）

本文件是 Jetty 层设备侧 API 的注释契约总纲，机读真源为
[`jetty-api-schema.json`](../schema/jetty-api-schema.json)。

定位与 asc-devkit 的 `modules/apis/comments/rule.md` 一致：

1. **单 API 声明级原子字段**：写在 `include/` 下每个 public 声明旁，只描述该声明自身；
2. **常驻组契约**：同类 API 共享的执行域、队列模型、同步基线集中在本文件声明一次，
   不在单 API 注释中重复；
3. **索引与扫描的唯一真源**：查询工具直接解析 `.h` 注释，不依赖外部表格。

---

## 1. 全局不变量

以下规则适用于 Jetty 层全部 public API，**只在本文档声明一次，严禁在单 API 注释中重复**：

1. **执行域**：`__aicore__` 接口运行于核函数作用域（AIV）；`__simt_callee__` 接口运行于
   SIMT 线程。两类接口不可互相调用。SIMT 侧的批量语义以 `coop_group` 为单位，
   门铃类操作要求 group 内至少 16 条 lane 参与。
2. **队列模型**：每个 jetty 持有一条 SQ 与一条 CQ。WQE 以 WQEBB（64 字节）为最小占用单位。
   `doCommit=false` 的写接口只把 WQE 写入 staging buffer 并推进本地 PI，
   **不敲门铃**，必须由后续 `ring_doorbell` 或 `doCommit=true` 的写接口发布。
3. **完成语义**：`doCommit=true` 的写接口返回 `async`，调用方需 `drain` 等待 CQE。
   `drain` 只推进 CQ 消费位置，不改变 SQ 状态。
4. **地址空间**：远端地址由 `HcommPeer` / `asccomm_peer` 解析，调用方不得自行拼接。
5. **UB 生命周期**：`jettyInfo` / `wq_buff` 与 `ubufSqe` / `wqe_buff` 由调用方分配并保活，
   接口不复制、不接管所有权。
6. **单重载自描述红线**：每条注释只写该重载自身，**严禁**在括号里补充其他重载、
   兄弟接口的参数形态或约束；无依赖时直接省略该字段。跨重载差异由各自声明的注释承载。
7. **零内部符号泄露**：注释中不得出现 `JettyImpl`、`HcommJettyImpl`、`*_impl.h`、
   `platform_v310/` 等实现细节。

---

## 2. Profile 与字段契约

每条声明**只属一个 profile**，由 `@ingroup` 指定。profile 决定必填/禁止字段：

| Profile | 用途 | 必填 | 禁止 |
| --- | --- | --- | --- |
| `jetty_write` | 向远端写数据 | `publish_mode` `completion` `wqe_cost` | — |
| `jetty_completion` | 等待/回收/推进完成位置 | — | `publish_mode` `completion` `wqe_cost` |
| `jetty_metadata` | 队列/对端元数据构造与查询 | — | `publish_mode` `completion` `wqe_cost` |
| `jetty_doorbell` | 发布已入队 WQE | — | `publish_mode` `completion` `wqe_cost` |
| `jetty_read` | 从远端读数据 | `publish_mode` `completion` `wqe_cost` | — |
| `jetty_atomic` | 远端原子操作 | `publish_mode` `completion` `wqe_cost` | — |
| `jetty_cursor` | 只读游标查询，不推进任何位置 | — | `publish_mode` `completion` `wqe_cost` |
| `jetty_simt_batch` | SIMT 批量组接口（保留扩展位） | — | `publish_mode` `completion` |

通用必填字段（所有 profile）：`@override_id`、`@archs`、`@ingroup`。

---

## 3. 标注示例

```cpp
/*!
 * @brief Enqueue a URMA write WQE on the jetty SQ without waiting for completion.
 * @ingroup jetty_write
 * @override_id wq.simd.write_nbi
 * @archs 3510
 * @publish_mode deferred
 * @completion async:none
 * @wqe_cost 1
 * @paired_api wq.simd.ring_doorbell
 * @tparam timeoutCycles: Cycles to wait before trapping while polling CQEs.
 * @tparam doCommit: false 只入队不发布，需后续 ring_doorbell。
 * @param [in] peer: The remote peer resolved by HcommPeer.
 * @param [out] dstAddr: The externally supplied remote device address.
 * @param [in] srcAddr: The local source device address.
 * @param [in] numBytes: The length of the data to write in bytes.
 * @return 0 indicates success and -1 indicates failure.
 */
```

注意 `@publish_mode deferred` 表示**该接口支持延迟提交形态**（通过 `doCommit=false`），
而非“总是延迟”。语义以 `@tparam doCommit` 的说明为准。

`@completion` 采用 `主值[:子值]` 格式，一个字段同时表达完成方式和通知机制：

| 写法 | 含义 |
| --- | --- |
| `async:none` | 立即返回，需显式 drain，不额外通知 |
| `async:inline` | 立即返回，通知值随 WQE 内联携带 |
| `async:separate` | 立即返回，由独立通知 WQE 通知 |
| `blocking:none` | 内部轮询到完成 |

省略子值等同于 `none`。

副作用、前置条件、调用注意事项统一写 `@note`，不设单独的 `@side_effect` 标签。

---

## 4. ID 稳定性规则

`@override_id` 是外部引用锚点，必须稳定：

1. **参数类型变化但语义不变**（如 `uint32_t` → `uint64_t` 的容量扩展）：ID 不变。
2. **语义变化**（如从 async 变 blocking、新增必填参数）：新增 ID，旧 ID 保留在 `alias` 表。
3. **重载**：每个重载独立 ID，用参数形态区分（`wq.simd.write_nbi` /
   `wq.simd.write_value_nbi`）。
4. **命名**：`{class}.{model}.{method}[_{disambiguator}]`，全小写下划线。当前 `asccomm_work_queue`
   统一使用 `wq.` 前缀，`asccomm_peer` 使用 `wq.{model}.peer_*`。

`@wqe_cost` 表示单次调用占用的 WQEBB 数量，取正整数；SGE 数量在运行时决定占用时写闭区间，
如 `@wqe_cost 1..4`。上限必须与 `num_slots` 的实现一致。

---

## 5. 校验

```bash
python3 .asc_harness/modules/apis/scripts/api_lint.py
```

校验项（任一 error 即失败）：

- 每条 public 声明必须有 `@override_id`、`@archs`、`@ingroup`；
- `@ingroup` 必须是已声明 profile；
- profile 必填字段齐全；
- profile 禁止字段不得出现；
- `@override_id` 全局唯一；
- `@archs` 取值必须来自 `known_archs`；
- `@publish_mode` 取值必须来自枚举；
- `@completion` 的主值和子值必须分别来自枚举；
- `@wqe_cost` 必须是正整数或闭区间；
- `@paired_api` 引用的 ID 必须存在；
- 注释中不得出现内部符号（规则 1.7）。

未标注的声明报 warning 并在检索结果中降权，不阻断构建。
