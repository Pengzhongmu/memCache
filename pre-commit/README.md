# Pre-commit 钩子说明

## 安装

项目使用 [pre-commit](https://pre-commit.com) 框架管理 git 钩子。

```bash
# 安装 pre-commit（如尚未安装）
pip install pre-commit

# 在项目根目录安装 git 钩子
pre-commit install
```

## 使用方法

安装后，每次 `git commit` 会自动执行配置的检查项。也可以通过以下命令手动触发：

```bash
# 手动运行所有钩子
pre-commit run --all-files

# 仅运行指定钩子
pre-commit run <hook-id> --all-files
```

## 检查项

当前配置的检查项定义在项目根目录的 `.pre-commit-config.yaml` 中，主要包括：

- **trailing-whitespace**：尾随空白检查
- **end-of-file-fixer**：文件末尾换行符修正
- **check-yaml** / **check-json**：YAML / JSON 格式检查
- **check-added-large-files**：大文件提交拦截
- **check-merge-conflict**：合并冲突标记检查
- **detect-private-key**：私钥泄露检测
- **ruff-check** / **ruff-format**：Python 代码检查与格式化
- **codespell**：常见拼写错误检查
- **pylint**：Python 代码质量检查
- **bandit**：Python 安全漏洞检查
- **typos**：拼写检查（配置见 `pre-commit/typos.toml`）
- **clang-format**：C/C++ 代码格式化

## 配置文件位置

| 文件 | 说明 |
| --- | --- |
| `.pre-commit-config.yaml` | pre-commit 主配置（钩子源、版本等） |
| `pre-commit/pyproject.toml` | ruff / pylint / bandit 的补充配置 |
| `pre-commit/typos.toml` | typos 拼写检查自定义配置 |

## 跳过/临时禁用钩子

```bash
# 单次提交跳过所有钩子（不推荐）
git commit --no-verify

# 单次提交跳过特定钩子
SKIP=<hook-id> git commit -m "message"

# 示例：跳过 typos 检查
SKIP=typos git commit -m "docs: update readme"
```

## 更多信息

pre-commit 官方文档：[https://pre-commit.com](https://pre-commit.com)
