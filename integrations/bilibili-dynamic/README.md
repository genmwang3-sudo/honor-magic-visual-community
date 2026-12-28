# B 站关注动态服务与原生卡片适配

来源：用户交付的「B站动态卡片服务」1.0.0。`UPSTREAM.json` 保存导入时各源码、契约和外观原型的摘要。该文件夹不携带个人配置、登录态、数据库、虚拟环境或缓存；不为用户提供的代码擅自补充开源授权。

## 原生接入

- `Magic.BilibiliDynamic.Card/1`；动态契约 `card.bilibili.dynamic/v1`，关注契约 `card.bilibili.following/v1`，结构见 `schemas/`。
- 卡片标识使用用户指定的透明 PNG 原图 `assets/community/bilibili-card.png`，构建时复制到 `card-assets/bilibili.png`，原生只缓存一份缩小纹理；卡片库预览与实际卡片使用同一绘制路径。
- 原生目录项 `system.bilibili`，4 列 × 2 行。动态/关注切换、四行摘要、未读数、更多入口、扫码登录、退出登录、手动刷新与失联提示由原生卡片绘制；不运行 WebView。
- 所有可见实例共用 `NativeBilibili`。无可见实例时取消读取并关闭自有服务；后台服务的父管道断开也会退出。常规本机快照间隔 30 秒，扫码最多 180 秒、间隔 2 秒；首次登录最多 45 秒、手动刷新进行期间短期读取本机状态。远端同步继续使用原服务的 10 分钟间隔、至少 3 秒请求间隔、最多 3 页及风控冷却。
- 安装包中的服务位于 `companions/bilibili/BiliDynamicCardService.exe`。运行时只监听随机回环端口，使用随机会话令牌，原生客户端通过 `X-Card-Token` 传入；令牌不写入布局和日志。账号 Cookie 仍只由服务通过当前 Windows 用户的 DPAPI 保存。
- 动态、主页链接限定 Bilibili HTTPS 域名；头像额外允许 hdslb.com 的 HTTPS 子域。客户端禁止重定向，限制 JSON/图片字节数，头像缩放后缓存；没有连接时不展示示例数据。

## 与原交付的差异

1. 增加 `desktop_entry.py`，父进程标准输入关闭时退出；固定 asyncio/h11，关闭不需要的 WebSocket 支持。
2. 增加 `GET /api/v1/native-state`，合并动态、关注和刷新状态；增加合并请求的 `POST /api/v1/native-refresh`，不让长时间联网同步阻塞界面。
3. 为健康接口补充认证，令牌比较采用常量时间比较；原生模式不允许网页任意跨域。原服务的可选查询参数令牌兼容性保留，原生宿主只使用请求头。
4. SQLite 连接的跨线程操作串行化；保留原有 DPAPI 和远端节流，不读取其它 B 站项目或浏览器的 Cookie。
5. 新增运行与构建依赖锁文件、原生配套组件构建脚本、契约/生命周期检查。`web/card.html` 为原交付的外观参考；它的样例回退没有接入产品卡片。

## 构建

开发者在自己的独立 Python 环境中准备 `requirements.lock` 与 `build-requirements.lock`，然后运行 `tools/dev/build-bilibili-card-service.ps1`，输出必须是工作树内全新的 artifacts 目录。脚本检查版本、收集依赖许可、封装运行时并记录输入和产物摘要，不自动安装依赖。

发布 .NET 宿主时用 MSBuild 属性 `BilibiliServiceDirectory` 指定上述 `BiliDynamicCardService` 目录。该目录被完整复制到 `companions/bilibili/`。默认路径为 `artifacts/bilibili-card-service/BiliDynamicCardService`；指定新的构建目录时必须同步传入该属性。正式分发封包会核对服务是否存在、产物是否完整、服务源码是否变化；缺失或过期即停止，不生成缺服务的完整安装包。

本轮仅完成源码和隔离验证，没有更换运行中的社区版，没有把本机账号当作测试账号，也没有发布安装包。真实扫码、远端动态、头像及风控表现仍需用户在集成版本验收。
