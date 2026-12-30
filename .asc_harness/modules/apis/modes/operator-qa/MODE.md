# 模式：技术问答

适用：用户问“Jetty 是什么”“某个接口能不能用”“SIMD 和 SIMT 有什么区别”这类概念或能力边界问题。

## 判断顺序

1. **是概念题还是契约题**：概念题先查 concept 类型文档；契约题（参数、返回值、约束）必须查 reference.api 并读声明。
2. **是否涉及架构**：涉及就必须带 --arch，不能把 3510 的结论说成通用。
3. **是否涉及容量或能力边界**：转到硬件事实库，并附 source_key 与 evidence 等级。

## 命令

```bash
API_Q=.asc_harness/modules/apis/scripts/access.py
K=.asc_harness/modules/apis/scripts/knowledge.py
HW=.asc_harness/modules/facts

# 概念题：先看类级说明
python3 $K search --query urma_jetty --match text --k 3

# 契约题：读完整声明
python3 $API_Q lookup wq.simd.write_nbi --read

# 能力边界：查事实库
python3 $HW/query.py features --arch 3510 --json
python3 $HW/query.py specs --arch 3510 --metric max_transfer_bytes --json
```

## 回答要求

- 给出结论时附 path:line；跨架构结论必须分别注明架构号。
- 事实库条目要带 evidence（verified / partial / unverified），不能把 partial 说成确定结论。
- 查不到时明确说“本库未登记”，不要用“不支持”代替。
