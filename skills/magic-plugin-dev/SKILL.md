---
name: magic-plugin-dev
description: 为 Magic 视界社区版开发、修改、校验与打包顶栏插件（Magic.ToolbarExtension/1，含静态 .magicplugin 与动态提供方）和卡片插件引用（Magic.CardPlugin/1）。适用于用户提到 Magic 视界插件、顶栏插件、卡片插件、.magicplugin、Magic.ToolbarExtension/1、Magic.CardPlugin/1、ToolbarProviderServer 或热插拔插件开发时。
---

# Magic 视界社区版插件开发指南

本 Skill 为外部 Agent 提供 Magic 视界社区版插件的完整协议规范、样例与校验脚本，无需在宿主内嵌 AI 窗口即可直接按规范开发、校验和交付插件。

## 1. 插件分类与选型

先按**显示位置与是否需要实时更新**选择唯一正确的协议类型，两类协议严禁混用标识或字段：

| 类型 | 协议 (`protocol`) | 适用场景 | 交付形式 |
| --- | --- | --- | --- |
| 静态顶栏插件 | `Magic.ToolbarExtension/1` | 固定文本、状态徽标、指示点 | 单个 `.magicplugin`（UTF-8 JSON） |
| 动态顶栏提供方 | `Magic.ToolbarExtension/1` | 实时监控、联网数据、倒计时、点击交互、临时通知条 (`overlay`) | 独立 Windows 进程，复用 `integrations/toolbar-extension-v1/` |
| 内置卡片引用 | `Magic.CardPlugin/1` | 仅用于恢复内置 `EncoDeck` 耳机卡片引用 | 严格四字段的 `.magicplugin` |

> 需要新卡片渲染器、新卡片类型或新数据源时，需要宿主侧适配，**严禁**伪造或改名冒充 `system.encodeck`。

---

## 2. 顶栏插件硬约束（`Magic.ToolbarExtension/1`）

### 2.1 静态 `.magicplugin` 约束
参考样例：`examples/status.magicplugin`。
- UTF-8 JSON 普通文件，大小 **1 ~ 65536 字节**；`content` 序列化后 **≤ 32768 字节**。
- 顶层字段：
  - `protocol`：固定 `"Magic.ToolbarExtension/1"`
  - `category`：可选，推荐 `"toolbar"`（兼容旧宿主时可省略）
  - `id`：必须以 `local.` 开头，整体匹配 `^[a-z][a-z0-9_.-]{0,95}$`
  - `displayName`：非空可读名称（建议 ≤ 64 字符）
  - `content`：合法的 `ToolbarContent` 对象
- `content` 字段约束（与 `integrations/toolbar-extension-v1/Contracts.cs` 严格一致）：
  - `segments`：**1 ~ 16 段**，每段 `id` 唯一且匹配 `^[a-z][a-z0-9_.-]{0,95}$`
  - `runs`：每段 **1 ~ 8 项**，每项含 `text`（非空字符串，长度 ≤ 256，**禁止控制字符**如 `\r`、`\n`、`\t`）和可选 `bold`（布尔）
  - `indicator`：可选，`semantic` 仅限 `"positive"`、`"busy"`、`"attention"`、`"inactive"`；`size` 范围 **3 ~ 12**（默认 6）
  - `maxWidth`：可选，**80 ~ 1200** DIP（默认 680）
  - `gap`：可选，**0 ~ 24**（默认 6.4）
  - `blinkPeriodMs`：可选，**350 ~ 2000**（默认 700）
- **静态文件严格禁止**：
  - 禁止 `overlay`（**包括 `"overlay": null`**！序列化前必须移除该键）
  - 禁止 `clickAction`、`contextAction`（**包括 `null`**）
  - 禁止任何可执行命令、脚本、程序路径、URL 跳转或凭据字段。

### 2.2 动态顶栏提供方（独立进程热插拔）
复用仓库既有的 `integrations/toolbar-extension-v1/Contracts.cs` 与 `ProviderServer.cs`。

- **工程引用骨架**（`.csproj`）：
  ```xml
  <Project Sdk="Microsoft.NET.Sdk">
    <PropertyGroup>
      <OutputType>WinExe</OutputType>
      <TargetFramework>net10.0-windows</TargetFramework>
      <Nullable>enable</Nullable>
      <ImplicitUsings>enable</ImplicitUsings>
    </PropertyGroup>
    <ItemGroup>
      <Compile Include="..\..\integrations\toolbar-extension-v1\Contracts.cs" Link="ToolbarExtension\Contracts.cs" />
      <Compile Include="..\..\integrations\toolbar-extension-v1\ProviderServer.cs" Link="ToolbarExtension\ProviderServer.cs" />
    </ItemGroup>
  </Project>
  ```
- **注册与宿主身份校验**：
  - 注册根目录：`%LOCALAPPDATA%\MagicCommunity\Extensions\v1`
  - 宿主 exe 解析顺序：
    1. `%LOCALAPPDATA%\MagicCommunity\Deployment\installation.json` 中的 `codeDirectory\MagicCommunity.exe`
    2. 回退 `C:\Program Files\MagicCommunityDesktop\MagicCommunity.exe`
  - 在 `AllowPeer(peerPid)` 中校验同会话 (`SessionId`) 且 `MainModule.FileName` 规范化路径与宿主一致。
- **运行期规则**：
  - 只在内容实际变化时调用 `Publish(content)`；`revision` 严格递增。
  - 调用 `ToolbarProtocol.Validate(content)` 预校验。
  - 动作 ID 必须使用稳定小写白名单，拒绝未声明动作。
  - `onState` 回调中只在收到 `state.Mounted == true` 时认为已挂载；断连或卸载时恢复自身提示/退出策略。
  - **严禁**分发运行期生成的 `manifest.json`、会话令牌、私人路径或缓存。
- **调试与验收**：
  - 支持 `--validate` 无副作用自检模式（不注册真实 `manifest.json`）。
  - 在 `100%` 和 `200%` DPI 下分别检查短词、长中英文、尾部动作按钮与相邻时钟，避免用空格补宽度。

---

## 3. 卡片插件硬约束（`Magic.CardPlugin/1`）

参考样例：`examples/encodeck.magicplugin`。
- UTF-8 JSON 普通文件，大小 **1 ~ 65536 字节**。
- **只允许且必须包含以下 4 个字符串字段**（精确匹配大小写）：
  ```json
  {
    "protocol": "Magic.CardPlugin/1",
    "category": "card",
    "id": "system.encodeck",
    "displayName": "EncoDeck"
  }
  ```
- **严格禁止**重复键、多余字段、`content`（含 `null`）、脚本、命令、路径或运行期 `manifest.json`。
- 交付前需明确告知用户：导入启用后会恢复旧布局中的 EncoDeck 耳机卡片。

---

## 4. 开发、校验与交付流程

1. 按第 1 节确定协议类型与插件 ID。
2. 静态插件以 `examples/status.magicplugin` 或 `examples/encodeck.magicplugin` 为模板生成 `.magicplugin`；动态插件基于第 2.2 节骨架实现，并保留 `--validate` 自检。
3. **交付前必须运行校验脚本**（Windows PowerShell 7）：
   ```powershell
   pwsh -NoProfile -ExecutionPolicy Bypass -File "<skill目录>\scripts\validate-magicplugin.ps1" -Path "<插件文件路径>"
   ```
   - 通过标准：退出码 `0` 且输出 `VALIDATE_OK`。
   - 失败时按报错项修复后重跑，禁止跳过。
4. 若同时修改了动态提供方 C# 代码，使用项目自带 `tools\dotnet\dotnet.exe` 编译并运行 `--validate`。
5. 交付清单：
   - 生成/修改的文件路径
   - 协议版本（`Magic.ToolbarExtension/1` 或 `Magic.CardPlugin/1`）
   - 校验输出（`VALIDATE_OK` 及未执行的实机检查项）
   - 用户导入方式：**Magic 视界社区版设置 → 插件 → 导入插件**（动态插件需先启动提供方进程，再点 **刷新列表** 启用）。
6. 不要自动修改用户正在运行的宿主配置或覆盖已启用的插件。
