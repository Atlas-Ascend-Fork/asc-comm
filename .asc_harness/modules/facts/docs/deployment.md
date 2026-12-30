# 部署、缓存与使用

事实库只用 Python 标准库，要求 Python 3.10 及以上且自带 `sqlite3` 模块，
不需要 NPU、CANN 或第三方包。

## 缓存与按需构建

首次查询时，如果默认缓存目录下尚未存在与当前数据指纹匹配的 SQLite 数据库，
`query.py` 会自动调用 `build_db.py` 执行表结构约束和全部数据校验，
并把 CSV 数据构建到用户缓存目录：

```
~/.cache/asc-comm-knowledge/hardware/hardware-<数据指纹>.sqlite3
```

（Windows 原生为 `%LOCALAPPDATA%\asc-comm-knowledge\cache\hardware\`；
也可通过环境变量 `ASC_HARDWARE_DB` 直接指定数据库文件。所有派生 SQLite 缓存均写入
本地缓存目录，严禁提交到仓库。）

数据或 `schema.sql` 变化时，数据指纹自动变更，下次查询自动构建新指纹数据库。
未变化时直接以只读方式复用已有缓存。

手动预构建：

```bash
python3 .asc_harness/modules/facts/build_db.py
```

## 只读部署

需要只读沙盒时，先在可写环境预构建数据库，再通过 `--database` 或 `ASC_HARDWARE_DB`
指向该文件。查询命令以只读模式打开，不会尝试写入。

## 接入上层 Provider

`bundle.json` 声明了 `facts.v1` 契约：

| 字段 | 含义 |
| --- | --- |
| `bundle_id` | 唯一标识，当前 `asc-comm-hardware` |
| `provider_id` | 提供方，当前 `asc-comm` |
| `contract_version` | 契约版本，当前 `facts.v1` |
| `cache_namespace` | 缓存子目录，当前 `hardware` |
| `build_cache` | 预构建命令 |
| `skills` | 配套的原子 Query Skill 及其分类、模块与契约版本 |

迁入 `cannbot-knowledge` 时需要修改 `repository` 和 `subpath`，
并接入共享的 `skill-spec.json` 校验；数据模型本身不需要改。
