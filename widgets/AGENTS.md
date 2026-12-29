# AGENTS.md — widgets（桌面 Web 前端）

先读仓库根 `AGENTS.md`；本文件只补充本目录规则。

## 1. 范围与结构

- `widgets/desktop`：桌面网格前端（卡片渲染、文件夹、菜单、拖放）。构建入口 `grid-src.js`，经 `build.mjs` 用 esbuild 打包为 `dist/index.js`。
- `widgets/shared`：跨 widget 共享资源（滚动条样式与数学）。
- `widgets/toolbar-preferences`、`widgets/toolbar-recovery`：顶栏偏好模板与拖拽恢复。
- 前端不做任何系统操作：一切数据与动作经宿主通道（`@seelen-ui/lib` 的 invoke / subscribe 与既有 `menu-channel`、`card-client` 模块）。

## 2. 命名与模块

- 模块 kebab-case `.mjs`，CSS kebab-case；新模块必须接入既有依赖链（被 `grid-src.js` import 或进 `build.mjs` 的 CSS 拼接清单），不要创建平行入口。
- 新样式只追加到 `build.mjs` 的固定拼接清单（`grid-base.css`、`grid-layout.css`、`grid-live.css`、`accessory.css`、`unified.css`、`desktop-pages.css`、`system-cards.css`、`../shared/overlay-scrollbars.css`，上游 `radius.css` 由脚本自带），不新建散落样式文件。
- 版本号由构建注入 `__MAGIC_DESKTOP_VERSION__`，前端不得写死版本。
- `metadata.yml` 是 widget 对外元数据，改动需与宿主侧约定同步。

## 3. 声明式卡片

- 卡片类型注册进源文件 `widgets/desktop/card-catalog.json`：`type`（`system.*` 或反向域名）、`title`、`sizes`（columns / rows）、`responsive`（自适应行列范围）、`dataSources`；源文件不超过 64 KiB。
- `dist/card-catalog.json` 是生成物：由 `build-card-catalog.mjs` 结合基线锁（`catalog-baseline.lock.json` + `catalog-baselines/`）差分生成，勿手改；发行基线用 `tools/dev/update-card-catalog-baseline.mjs` 更新。
- 新卡片 = catalog 登记 + `system-cards.mjs` / `system-card-data.mjs` 的渲染与数据模块 + 示例（`examples/desktop-cards/<id>/card.json`，`schemaVersion: 1`）。
- 本地示例卡片 id 用 `com.magiccommunity.*` 反向域名。

## 4. 依赖与构建

- 唯一依赖源是 `experiments/p0/seelen-widget/node_modules`（锁定 `@seelen-ui/lib` 2.8.4 与 esbuild-wasm）；不新增 npm 依赖，不改 `package-lock.json`，除非人明确要求并记录理由。
- 构建：`node widgets/desktop/build.mjs`；集成验证走宿主 `--smoke`（evidence 回执含 `app-render.png`）。
- 上游 Seelen 源码（Svelte / React 组件）在 `experiments/` 隔离区，不得复制进 `widgets/`。

## 5. 性能

- 卡片 / 内容更新只在数据实际变化时发布，不要按固定节拍重发。
- 大列表复用既有分页 / 页面模块（`desktop-pages.mjs`），动效复用 `desktop-page-motion.mjs` 的合成器友好实现；不引入每帧分配。
- 图标与位图沿用宿主侧缓存与尺寸上限，前端不自建缓存层。
