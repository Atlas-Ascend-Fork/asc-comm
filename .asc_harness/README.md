# asc-comm 通信能力模块（`.asc_harness`）

本目录是 asc-comm 对外交付给 asc-harness 的通信能力真源：Jetty / asccomm_work_queue 公开 API 查询、昇腾 NPU 通信硬件事实库，以及通信算子的设计、诊断与优化方法论 Skill。资源路径、Skill 清单与检查命令均由本仓的 [provider.json](provider.json) 维护，asc-harness 通过 [provider.py](provider.py) 读取清单后同步与挂载。

本仓自身的开发 Skill（知识录入、知识治理）放在仓根 `.agent/skills/`，与本目录分工见 [modules/README.md](modules/README.md)。

## 入口导航

| 读者 | 入口 | 用途 |
| --- | --- | --- |
| 开发者 | 本文件 | 能力版图、一键接入与本地验证 |
| Coding Agent | [AGENT_GUIDE.md](AGENT_GUIDE.md) | 按问题类型选择查询入口与配套 Skill |
| 机器契约 | [provider.json](provider.json) · [PROVIDER.md](PROVIDER.md) | 导出清单、Skill 归属与准入规范 |

## 能力总览

| 模块 | 契约版本 | 内容 | 入口 |
| --- | --- | --- | --- |
| [`modules/apis/`](modules/apis/README.md) | `apis.v1` | 实时扫描 `include/` 的 Jetty 公开 API 声明与 Doxygen 标注；文档检索、评测与检索审计 | [apis/README.md](modules/apis/README.md) |
| [`modules/facts/`](modules/facts/README.md) | `facts.v1` | 通信硬件事实库：规格、约束、特性、数据通路与来源复核，CSV → SQLite | [facts/README.md](modules/facts/README.md) |
| [`modules/skills/`](modules/skills/README.md) | `skill-spec.v1` | 5 个对外 Skill：2 个 Query、1 个 Design、1 个 Debug、1 个 Optimize | [skills/README.md](modules/skills/README.md) |

API 查询实时解析头文件、不落 SQL；硬件事实走 CSV → SQLite。两条路径不共享表，接口签名变化不会牵动事实库。

## 接入 asc-harness

asc-harness 已在 `harness/providers.json` 登记 `asc-comm` 为可选 provider。安装 asc-harness 后，把本仓检出的路径交给它即可：

```sh
asc-harness providers sync --asc-comm /path/to/asc-comm
asc-harness init -w /path/to/workspace
asc-harness providers check
```

未安装 asc-harness 时，可直接用 provider 入口挂载到 Agent 工作区：

```sh
python3 .asc_harness/provider.py mount --workspace /path/to/workspace
```

挂载后工作区 `.agents/skills/` 下出现 5 个 `asc-comm-*` Skill 链接，`.asc_harness/resources/` 下出现 `asc-comm`（事实库）与 `asc-comm-skills` 两个资源链接。重复执行复用已有链接，不覆盖用户内容。

## 本地验证

```sh
# 完整门禁：API 契约、检索评测、文档索引、事实库、provider 清单、端到端冒烟
bash check.sh

# 只校验导出清单
python3 .asc_harness/provider.py exports
```

所有脚本只依赖 Python 3.7+ 标准库（含 `sqlite3`）。派生索引与 SQLite 数据库写入 `.cache/` 或 `ASCCOMM_KNOWLEDGE_CACHE_DIR`，不提交仓库。
