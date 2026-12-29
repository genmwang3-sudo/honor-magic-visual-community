# AGENTS.md — src/MagicCommunity（C# 桌面主程序）

先读仓库根 `AGENTS.md`；本文件只补充本目录规则。

## 1. 模块边界

- 本目录是 WPF / .NET 10 用户态主程序：桌面网格、文件操作、布局、反馈、卡片管理、设置、更新。
- 需要特权或底层系统能力时，通过既有客户端走原生后台（`Magic.System.Native/1` 命名管道）：`NativeSystemClient`、`MemoryServiceClient`。
- 不在本层 P/Invoke 私有 NT API（`NtSetSystemInformation`、`NtCreateProcessStateChange` 等只属于 `src/system-native` 与 `src/memory-service`）。
- 互联与 B 站卡片的 C# 适配在本目录（`InterconnectTopDrop.cs`、`InterconnectLanMonitor.cs`、`NativeBilibili*` 等）；服务本体在 `integrations/` 对应目录，不要把服务逻辑复制进主程序。
- 深模块原则：新引擎类对外只暴露 `Start` / `RequestXxx` / `Dispose` 级别入口，阈值、定时器、重试、日志留在模块内部（范本 `PureNaturalEngine.cs`，设计见 `docs/pure-natural-engine.md`）。

## 2. 文件与命名

- 一类一文件，PascalCase；同一类的部分实现用 `主类.主题.cs`（如 `DesktopContextMenu.Compact.cs`、`NativeWeather.Errors.cs`）。
- 对接原生后台的类沿用 `Native` 前缀（`NativeSystemClient`、`NativeDesktop`…），不要另起命名体系。
- 测试与夹具和实现同目录：`*Tests.cs`、`*Fixture.cs`。

## 3. 入口与自测

- `Program.cs` 是唯一入口。新自测 / 探针以 `--xxx-test` 分支实现，统一用 `--report <path>` 输出 JSON 回执（`StateStore.AtomicWrite`）。
- 自测只操作自有 fixture 目录；破坏性动作必须显式 `--allow-*` 开关（参照 `--desktop-group-recycle-test`）。
- 测试写法参照 `SelfTests.cs`：`Check(名称, 断言集)` + `Expect`；测试名用 kebab-case 描述句；必须覆盖失败路径（写失败、损坏、未来 schema、只读）而不仅是成功路径。
- 新自测命令要纳入 `tools/dev/check-worktree.ps1`。

## 4. 状态与数据

- 用户状态（布局 / 偏好）只经 `StateStore`：原子写、只读保护、损坏显式恢复；不要直接 `File.WriteAllText` 写状态文件。
- 未知 / 超限 / 损坏输入一律 fail-open 或结构化拒绝；不许异常外泄，也不许静默修复。
- 版本号：`MagicCommunity.csproj` 的 `<Version>` 是唯一来源（`AppController.Version` 经 `CommunityVersion.cs` 读取，脚本侧统一用 `tools/dev/get-community-version.ps1`）。

## 5. 依赖

- NuGet 源已清空（`NuGet.Config`），只用本地缓存与 BCL / WPF；新外部包需人确认并登记 `THIRD-PARTY-NOTICES.md`。
- 字体走 HONOR Sans 应用私有加载（`CommunityFont`），不注册系统字体、不改字体注册表。
- 图标套装使用既有管线（`HonorIconSchemeCards` 与 `tools/dev/generate-honor-icons.py` 生成的映射），不逐个硬编码文件路径。

## 6. 构建与检查

- 构建只经 `tools/build-preview.ps1`；手工 `dotnet build` 仅限临时编译验证，不作为交付依据。
- 改动交付前 `tools/dev/check-worktree.ps1` 全部通过。
