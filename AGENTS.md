# AGENTS.md — Magic 视界社区版开发总规范

任何 Agent（Claude Code / Codex / DSH / Cursor / 其它）与人类协作者进入本仓库后，先读本文件，再读所在子目录的 AGENTS.md：

| 子目录 AGENTS.md | 管辖范围 |
| --- | --- |
| `src/MagicCommunity/AGENTS.md` | C# 桌面主程序 |
| `src/system-native/AGENTS.md` | 独立原生系统后台（既有文件，含该目录红线） |
| `widgets/AGENTS.md` | 桌面 Web 前端 |
| `tools/AGENTS.md` | 构建、检查与维护脚本 |
| `experiments/native-host-patch/AGENTS.md` | 上游 Seelen UI 源码（上游自带，仅在该目录内生效） |

规则冲突时，更具体的文件优先；但本文件第 5、6 节是全仓库红线，不可被任何子文件覆盖。`src/system-native/AGENTS.md` 所指「根 AGENTS.md」即本文件。

插件协议开发（`.magicplugin` 静态插件、动态提供方、卡片引用）另见 `skills/magic-plugin-dev/SKILL.md`，它是外部 Agent 的正式协议规范与校验入口。

## 1. 项目定位与架构

- Windows 11 x64 桌面社区项目：统一桌面网格、虚拟大文件夹、文件操作与通用拖放、顶栏弹窗、声明式卡片。与荣耀（HONOR）无隶属关系，商标与素材边界见 `NOTICE.md`。
- 原创代码 AGPL-3.0-only；第三方组件与 HONOR 素材适用各自许可，不因根许可证重新授权。
- 三层架构，职责不可互换：

| 层 | 位置 | 职责 | 明确禁止 |
| --- | --- | --- | --- |
| 用户态主程序 | `src/MagicCommunity`（C# / WPF / .NET 10） | 桌面适配、文件操作、布局、反馈、卡片管理、设置、更新 | 直接 P/Invoke 特权或私有 NT API |
| 原生后台 | `src/system-native`、`src/memory-service`、`src/tray-capture` 等 C/C++ | 底层 Windows 能力与特权动作 | 复制 Seelen 实现（详见各目录 AGENTS.md） |
| Web 前端 | `widgets/desktop`（ES 模块 + esbuild） | 卡片渲染、菜单、交互 | 接触任何系统 API；一切经宿主通道 |

层间协议：主程序与原生后台走 `Magic.System.Native/1` 命名管道；顶栏扩展走 `Magic.ToolbarExtension/1`（契约唯一来源为 `integrations/toolbar-extension-v1/`）；跨设备互联（顶部投送、配对、投屏、键鼠共享）在 `integrations/interconnect-topdrop/` 独立成体系，运行于安装目录 `companions/interconnect` 的内置 Node 宿主。

- 三大产品优先级，所有设计取舍先过这三条：**低占用、低延迟、低续航**。

## 2. 代码放哪里（目录路由表）

新增文件前先查表；表里没有的类型，先在本文档补登记再写代码。

| 新增内容 | 放置位置 | 备注 |
| --- | --- | --- |
| 桌面 / 文件 / 设置 / 更新等用户态功能 | `src/MagicCommunity/` | 命名见该目录 AGENTS.md |
| 需要底层 Windows API 的系统能力 | `src/system-native/` | 只用 C++ 标准库 + Windows SDK |
| LocalSystem 特权动作（内存清理、停服务、目录迁移） | `src/memory-service/` | 命令固定枚举，不加通用执行面 |
| 托盘图标采集 | `src/tray-capture/` | 独立 DLL，协议见 `protocol.h` |
| 原生渲染试验 / 新原生界面原型 | `src/composition-trial/` | 进正式发布需接通 build-preview 的 composition 通道 |
| 原生组件共享头文件 | `src/shared/` | 只放头文件 |
| 独立原生小工具（守护 / 授权 / 窗口动作） | `src/desktop-guard`、`src/taskbar-guard`、`src/notification-permission`、`src/window-action-helper`、`src/native-package-entry` | 单一职责，一目录一工具 |
| 原生顶栏硬件监控插件 | `src/MagicMonitorPlugin/` | 单文件 MSVC C++20、零 .NET 依赖，实现 `Magic.ToolbarExtension/1` |
| Win 键开始菜单样式 / 窗口动效钩子 | `src/windows-start-style/`、`src/window-motion-r1/` | 注入类组件，改动必须配隔离检查 |
| 早期启动服务 | `src/early-startup-service/` | 与 `src/native-package-entry` 的互联/资源管理配合 |
| 跨设备互联（PC↔Android 顶部投送） | `integrations/interconnect-topdrop/` | host / phone / receiver / tests 四部分，端口与安全边界见其 README |
| B 站关注动态卡片 | `integrations/bilibili-dynamic/` | Python 服务（DPAPI 存 Cookie）+ 原生卡片适配 |
| 插件开发 Skill | `skills/magic-plugin-dev/` | 协议规范、示例与校验脚本 |
| 桌面 Web 模块、卡片渲染 | `widgets/desktop/` | 见 `widgets/AGENTS.md` |
| 跨 widget 共享样式 / 脚本 | `widgets/shared/` | |
| 顶栏扩展协议 / SDK | `integrations/toolbar-extension-v1/` | 单一事实源，禁止分叉副本 |
| Seelen 上游研究与兼容探针 | `experiments/**` | 隔离区；正式代码不得引用（widget 构建链是唯一例外，见 `tools/AGENTS.md`） |
| 构建 / 检查 / 安装 / 维护脚本 | `tools/`（子目录分工见 `tools/AGENTS.md`） | |
| 组件配置包（主题 / 弹窗 / 工具栏 / 面板） | `profiles/<组件>/<语义版本>/` | 必含 `manifest.json` |
| 声明式卡片示例 | `examples/desktop-cards/<反向域名>/` | |
| 系统卡片源码交付 | 按 `templates/system-card-submission/submission.json` 结构 | |
| 子系统设计文档 | `docs/<主题>.md` | 发行说明放 `docs/releases/` |
| 图标 / 字体 / 动画等静态资源 | `assets/`、`resources/` | 新素材必须登记 NOTICE 与哈希清单 |

不承载源码的目录（gitignored 本地产物）：`versions/`、`artifacts/`、`evidence/`、`*/dist/`、`runtime/`、`logs/`、`tools/dotnet*/`、`tools/nuget-packages/`。

## 3. 命名规范

| 语言 / 位置 | 规则 | 既有示例 |
| --- | --- | --- |
| C#（src/MagicCommunity） | PascalCase；一类一文件；部分类用 `主类.主题.cs` | `DesktopContextMenu.Compact.cs`、`NativeWeather.Errors.cs` |
| C# 测试 / 夹具 | 与实现同目录，`*Tests.cs`、`*Fixture.cs` | `PureNaturalTests.cs` |
| C++（src/*） | 文件 kebab-case；私有 ABI 兼容层固定 `*-compat.cpp`；格式化遵循 `src/system-native/.clang-format` | `memory-governor.cpp`、`tray-shell-compat.cpp` |
| Web（widgets） | 模块与 CSS 均 kebab-case | `card-host.mjs`、`desktop-pages.css` |
| PowerShell | kebab-case，动词在前 | `build-preview.ps1` |
| Python | snake_case | `write-update-manifest.py` |
| 卡片 / 数据源类型 | `system.*` 或反向域名 | `system.clock`、`com.magiccommunity.example.note` |
| 扩展 / 插件 ID | 匹配 `^[a-z][a-z0-9_.-]{0,95}$`（以 `Contracts.cs` 为准）；本地插件 `local.` 前缀 | `local.studio` |
| 日志事件名 | snake_case | `pure_natural_trim` |
| Git 提交信息 | `type(scope): 中文描述` | `fix(installer): 转义安装脚本花括号` |

版本号唯一来源：`src/MagicCommunity/MagicCommunity.csproj` 的 `<Version>` 属性（`AppController.Version` 经 `CommunityVersion.cs` 只读暴露；格式校验在 csproj Target 与 `tools/dev/community-version.mjs`）。构建脚本（`tools/dev/get-community-version.ps1`）与 widget 注入都从这里读取；改版本只改 csproj 这一处。

## 4. 本地工具优先，不重复造轮子

写新代码前先确认仓库是否已有实现；有就必须复用，不得平行再造：

1. .NET 工具链：只用 `tools/dotnet/dotnet.exe`（由 `tools/bootstrap_dotnet.py` 安装的锁定版本，锁定记录见 `tools/dotnet.lock.json`）。NuGet 源已清空（`src/MagicCommunity/NuGet.Config`），包只来自 `tools/nuget-packages/` 本地缓存——**默认不新增外部包**，优先 BCL / WPF / 既有封装。
2. 构建入口：`tools/build-preview.ps1`。不要手拼 `dotnet publish`；任何一步失败时脚本保证「未更新入口」。
3. 哈希计算：复用 `tools/file-hash.ps1` 的 `Get-MagicSHA256`。
4. Widget 打包：`widgets/desktop/build.mjs`（esbuild-wasm 来自 `experiments/p0/seelen-widget/node_modules`，勿另装构建器）；卡片目录由 `build-card-catalog.mjs` 结合基线锁生成，发行基线更新用 `tools/dev/update-card-catalog-baseline.mjs`。
5. 检查：`tools/dev/check-worktree.ps1`（每次改动必跑）；原生改动加跑 `tools/dev/check-native-system.ps1`。新检查脚本放 `tools/dev/`，命名 `check-*.ps1`。
6. 诊断：进程组采样、环境收集先复用 `tools/p0/*.py`。
7. HONOR 图标管线：`tools/dev/generate-honor-icons.py`（只读 `assets/honor-icons/`），不要手写图标映射头文件。
8. 主程序内部：状态文件写入用 `StateStore` 原子写；IPC 用既有客户端（`NativeSystemClient`、`MemoryServiceClient`）；不另造 JSON / IPC / 日志框架。
9. 新第三方内容：先在 `THIRD-PARTY-NOTICES.md` 与对应目录登记许可，再引入。
10. 插件校验：交付 `.magicplugin` 前必跑 `skills/magic-plugin-dev/scripts/validate-magicplugin.ps1`（退出码 0 且输出 `VALIDATE_OK`）。
11. 图标资产：Lucide / 品牌图标用 `tools/dev/import-lucide-assets.py`、`import-brand-assets.py`、`materialize-lucide-pack.py` 导入与再生成，不要手工往 `assets/` 散放文件。
12. 互联与配套服务验收：`tools/dev/build-v079r5-acceptance.ps1`、`integrations/interconnect-topdrop/tools/check-managed-host.ps1`、`tools/check-android-source.ps1`、`tools/fetch-deps.ps1`、`tools/dev/build-bilibili-card-service.ps1`。

## 5. 性能要求

- 常驻内存：新增常驻结构必须声明硬上限与驱逐策略（既有范本：图标 48 纹理 / 4 MiB 缓存；原生侧共享队列 / 图标 / PNG 上限）。
- 轮询默认禁止。确需采样：写明频率、理由与停止条件，且优先用事件 / 系统通知替代。
- 启动路径不加阻塞工作；可延迟任务参照既有 8 / 12 / 20 / 30 / 45 / 120 秒阶梯 + 周期调度的思想。
- 电源：节电模式必须暂停非必要后台工作（复用 PureNaturalEngine 的暂停机制，不要另写一套）。
- 渲染：位图解码单边不超过 256px；动效走合成器（DirectComposition）路径；避免每帧分配。
- 桌面接管期间注意工作集（参照 `RequestInteractionTrim` 模式）。
- 性能相关改动必须给出前后数据：用 `tools/p0/measure_process_group.py` 做 A/B，回执写入 `evidence/` 或 `artifacts/`。

## 6. 安全要求（红线）

- **不隐式提权**：特权动作只经特权服务（`src/memory-service`，安装名 MagicCommunityMemoryService，LocalSystem、固定命令集 `health` / `clean` / `stop-service` / `migrate-folder`）；UI 进程不自我提权；非管理员时返回结构化拒绝并记录 Win32 / NTSTATUS 错误码。
- **无通用执行面**：协议命令、服务名、目录名、文件夹名一律白名单；未知值结构化拒绝，不猜测、不执行。
- **身份核验**：跨进程交互必须核对 PID + 进程创建时间（必要时加会话 ID、可执行镜像路径）；管道 SDDL 参照 memory-service 既有定义。
- **输入边界**：外部输入（文件 / IPC / JSON / 插件）必须有大小上限、字段白名单与控制字符检查（范本：`ToolbarProtocol.Validate`）。
- **用户数据不可损坏**：状态文件一律原子写（`StateStore`）；损坏、未来 schema、写失败一律只读保护 + 显式恢复，禁止静默改写；对应 SelfTests 必须保持通过。
- **注入与驱动类组件**（`src/windows-start-style`、`src/window-motion-r1`；内核驱动源码已从主线移除）：改动必须走隔离检查，不加载未签名产物，不绕过 Secure Boot 等系统强制策略。
- **跨设备互联**：默认不监听，必须用户在设置里显式开启；预传上限 8 MiB、整批 ≤ 10 GiB 且 ≤ 16 个文件；未提交数据只进手机私有缓存，SHA-256 校验通过才发布；配对凭据走 DPAPI / 证书，不写入布局与日志。
- **诊断与测试只操作自有 fixture**：不点击其他应用、不隐藏真实任务栏、不接管用户桌面；破坏性动作必须显式 `--allow-*` 开关。
- **素材与商标**：新增 HONOR / 第三方素材必须更新 manifest 哈希与 `NOTICE.md`；修改版再分发不得以荣耀商标作为来源标识。

## 7. 验证与交付

- 交付前：`pwsh -NoProfile -File tools/dev/check-worktree.ps1` 全部通过；涉及原生再跑 `tools/dev/check-native-system.ps1 -Integrated`。
- 新功能按既有模式暴露自测：`Program.cs` 的 `--xxx-test` 分支 + `--report` JSON 回执（原子写），并纳入 check-worktree。
- 回执诚实：`not_run` 保持 `not_run`，不得为满足格式改成 `pass`；自动检查不等于真实桌面验收，`acceptance` 如实区分（沿用 `build-receipt.json` 字段语义）。
- 卡片 / 插件交付：按 `templates/system-card-submission/submission.json` 结构填写，lifecycle 须写明缓存边界（`cacheBound`）与轮询理由（`polling`）。
- 构建产物：`versions/<版本>/` 只新建不覆盖；目录已存在即提升版本号重新构建。

## 8. 文档与维护

- 新子系统设计写入 `docs/<主题>.md` 或所在集成目录的 README：结论先行，必须含「已验证 / 未验收」小节（范本：`integrations/interconnect-topdrop/README.md`）；发行说明放 `docs/releases/`。
- 对外行为变化同步更新 `README.md`（根目录旧 `使用说明.md` 与启动 cmd 已移除，安装文档在 `tools/distribution/`）；发现版本漂移以 `MagicCommunity.csproj` 为准并顺手修正。
- 本文件第 5、6 节及各子目录 AGENTS.md 的红线修改需人明确确认，Agent 不得自行放宽。
