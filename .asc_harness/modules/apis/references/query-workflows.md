# 查询与证据工作流

复杂任务不能靠一次搜索完成。按下面的流程推进，每一步都留下可复核的证据。

## 完整流程

1. **确认平台**：读平台识别，得到架构号。
2. **发现覆盖**：knowledge.py discover 看索引里真实有什么；query.py discover 看事实库各领域行数。0 行表示未登记，不是不支持。
3. **构造查询**：
   - 已知准确 API 名或 override_id：lookup <id> --read，用 --match literal。
   - 只有能力需求或现象：search --query '<实体 + 关键约束>' --match text。
   - 同名 API 有多个重载：先查准确名字，再按 override_id 或完整声明区分。
4. **读卡与补证**：先看 description 和 path，再读完整声明或正文。摘要不够时沿 dependencies 和 paired_api 继续。
5. **核对约束**：涉及容量、对齐、上限时必须查硬件事实库，并记录 evidence 等级。
6. **给出结论**：附 path:line、架构号、证据等级；未命中时说明已检索的条件和改写建议。

## 零命中处理

- 退出码 2 是参数或索引错误，先修命令。
- 退出码 3 是有效零命中，表示本库未登记。
- 精确 API 名零命中时，先确认拼写和执行模型前缀（wq.simd. / wq.simt.），再放宽为方法名末段搜索。
- 零命中不证明能力不存在；需要时回源码或文档确认后补登记。

## 复杂任务的检索审计

需要交接留痕的复杂任务（算子实现、故障诊断、性能优化）把检索过程绑定到决策，形成可复核的证据链：

1. **绑定决策查询**：每次查询带 `--decision <id>`，用 `--receipt <path>` 落盘哈希回执。回执包含请求、索引指纹和结果，拒绝覆盖已有文件。
2. **声明证据**：把 state 写成 JSON，`target` 记录实体和平台，`decisions` 每项含 `id`、`question`、`status`（covered / conflicting / insufficient / gap）、`receipts` 和 `evidence`。covered / conflicting 必须有 evidence，每条 evidence 的 `path` 和 `card_sha256` 必须出现在绑定回执中。
3. **生成 ready 回执**：`retrieval_state.py state.json --require-ready --receipt ready.json` 会重放每个回执、校验索引指纹和证据哈希；全部 covered 才生成 ready。
4. **绑定实际观测**：结论落地后，manifest 记录每个决策的 outcome（verified / rejected / inconclusive / not_run）、观测信号和产物哈希；`retrieval_outcome.py manifest.json --require-complete --receipt outcome.json` 校验后生成 outcome 回执。

任何一步校验失败都会给出结构化错误码（如 `receipt.replay`、`evidence.required`、`artifact.sha256`），不会静默通过。轻量 API 问答不创建审计文件。

沿正文链接读到的页面不会自动进入已有回执。要把它作为决策证据，用准确标题或独特术语、
同一 decision、同一架构再查一次并保存新回执，命中后引用返回的 `path` 和 `card_sha256`。
手填未出现在回执中的路径会被拒绝，修改旧回执追加命中也会在重放时失败。

头文件、实现和实验产物不是知识卡，不写入卡片 evidence；它们的路径、commit 和已读范围
记在决策说明里，只有真实执行的编译或运行结果才记入 outcome。

## 停止条件

已读证据足够回答当前问题时停止。不要为了“全面”遍历所有候选，也不要把没读过的摘要写成已核验。
