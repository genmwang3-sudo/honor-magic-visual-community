# AGENTS.md — tools（构建、检查、安装与维护脚本）

先读仓库根 `AGENTS.md`；本文件只补充本目录规则。

## 1. 目录分工

| 位置 | 用途 |
| --- | --- |
| `tools/*.ps1` | 一级入口：构建、激活版本、应用配置、生命周期 |
| `tools/dev/` | 开发与检查脚本；检查命名 `check-*.ps1`，构建命名 `build-*.ps1` |
| `tools/dev/<名称>/` + `*.csproj` | C# 检查小程序（如 `native-system-check`） |
| `tools/distribution/` | 安装器（Inno Setup `.iss`、`Setup.ps1`、`Win32Install.ps1`） |
| `tools/maintenance/`、`tools/releases/`、`tools/p0/` | 归档回收、发行清单、P0 诊断 |
| `tools/review/` | 原生 UI 检查头（inline C++ 检查函数，编译进检查程序执行；改动原生 UI 时同步扩展对应 `native-*-checks.h`） |

## 2. 脚本规范

- 目标 PowerShell 7，`pwsh -NoProfile` 可运行；文件 kebab-case；Python 用 snake_case。
- 统一 `$ErrorActionPreference = 'Stop'`；失败即 throw，并把失败语义写进错误信息（如「构建失败，未更新入口。」——入口 / 指针只在全部步骤成功后才更新）。
- 路径处理：`Join-Path` + `-LiteralPath`；计算出的输出目录必须做项目根前缀校验（参照 `build-preview.ps1` 的 `StartsWith` 越界检查）；版本输出目录已存在即报错，不覆盖已验收构建。
- 联网默认禁止；确需网络（如更新清单 `--fetch`）必须显式参数，且默认可离线运行。
- 检查 / 构建输出机器可读 JSON 回执到 `evidence/` 或 `artifacts/`，含 `allPass` / 逐项结果；脚本退出码与回执一致。

## 3. 工具链与缓存

- .NET 用 `tools/dotnet/`（`bootstrap_dotnet.py` 安装），版本锁定记录 `tools/dotnet.lock.json`；包缓存 `tools/nuget-packages/`、npm 缓存 `tools/npm-cache/`，均 gitignored。不要改用全局环境或在线源。
- 版本输入取 `src/MagicCommunity/MagicCommunity.csproj` 的 `<Version>`（统一经 `tools/dev/get-community-version.ps1` / `community-version.mjs` 读取，会拒绝歧义版本属性）。
- 哈希统一用 `tools/file-hash.ps1` 的 `Get-MagicSHA256`。
- Widget 构建依赖 `experiments/p0/seelen-widget/node_modules`，这是仓库内唯一允许正式代码引用 `experiments/` 的位置（构建链例外，见根 AGENTS.md 第 2 节）。

## 4. 改动检查

- 修改任何脚本后，至少跑一次其目标场景的 dry / 只读路径再交付。
- 修改 `check-worktree.ps1` / `check-native-system.ps1` 自身时，既有检查项语义不得丢失（只增不减；确需删除须在提交说明写明依据）。
