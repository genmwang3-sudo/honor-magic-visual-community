# 桌面 Widget 的第三方依赖

当前固定 `@seelen-ui/lib` 2.8.4，npm 元数据与 LICENSE 为 AGPL-3.0-only。源码来自 https://github.com/eythaann/Seelen-UI ，本地完整许可副本为 `LICENSE-Seelen-SDK.txt`。历史宿主版本为 Seelen UI 2.8.9。当前社区版桌面使用独立的原生宿主。兼容 Widget 随包提供，构建时会导入上述 SDK 并复用上游圆角样式。安装目录中的 SDK 许可副本为 `third-party-licenses/widget-LICENSE-Seelen-SDK.txt`。

Widget 还使用现有锁定依赖中的 `@tauri-apps/api`（Apache-2.0 或 MIT）。许可和上游版权文件保留在依赖目录，源代码见 https://github.com/tauri-apps/tauri 。
