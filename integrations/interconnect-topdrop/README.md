# 社区版互联组件

完整 v0.7.9r5 沿原社区版 r3、r4 继续迭代，使用 `tools/dev/build-v079r5-acceptance.ps1` 构建完整升级安装器，用户引导在 `docs/distribution/v0.7.9r5`。正式安装布局将接收端及其运行环境放在 `companions/interconnect`，服务数据位于用户数据目录的 `data/interconnect`。下面保留的独立工具只用于互联专项验收，不能替代完整社区版升级包。

源码基线：社区版 `v0.7.9r3`，`350c85dd5c2344da967a3142afdb133d0b145480`，含 r3 冻结的 13 文件授权覆盖，摘要 `C330B87EF5C9C1C1AE5AC31F9F8C5A69A532CD18F9D238A247F5E7829493E4E8`。
独立候选分支：`codex/interconnect-v079r4-20261206`；产品 0.7.9-r4 / 文件版本 0.7.9.4。

**2026-12-06：用户已授权独立 r4 构建、配套 APK/接收端及临时顶部层。只在独立树整合；未合入或替换正式主程序。实际产物、SHA 与检查结果以包内回执为准，手机与鼠标实机验收仍由用户完成。**

## 阶段 A 的离线运行与回退

本线从 `e679b3f` 起迁移接收端的启动宿主。桌面沿用「设置 → 互联 → 开启互联」。安装目录中的 `dotnet/dotnet.exe` 按需运行 `companions/interconnect/host/Magic.Interconnect.Host.dll`，后者启动同一组件内的 Node。桌面读取经过 DPAPI 保护的本机端点，认证状态成功后通过私有管道接管。短时宿主随即退出。等候网卡、自启、手动暂停和已有服务的接管沿用原桌面流程。

已有配对继续使用原会话目录、CurrentUser 凭据与证书私钥。仍有效的证书保留原字节，续期保留公钥身份。只认旧证书指纹的手机在证书实际续期后可能需要重新扫码。v0.8.0 随附同包名、同签名的 Android 版本码 23。v22 在原配对已允许顶部接收且未暂停时，覆盖安装后由系统的包替换广播恢复接收；若发生在首次解锁前，则在解锁后的启动广播处理。新包不修改原配对文件，电脑与手机重新认证后才会显示就绪。

发行准备使用 `tools/dev/build-independent-package.ps1` 的 `-Distribution -InterconnectLockedComponent <原 r5 离线组件目录> -InterconnectAndroidApk <已签名的 v23 APK>`。r5 提供锁定的 Node、许可证和投屏窗口文件，v23 APK 单独按 `stage-a.lock.json` 的摘要核验。已完整装配的同版组件也可以直接作为输入。装配器从本线源码构建宿主，复制电脑面板和接收模块，并把本次宿主文件摘要写入包目录的 `interconnect-host-build.json`。最终检查同时核对该回执、框架、全部组件和许可。旧暂存目录中的私有 PowerShell 会被排除，已暂存的待验包如果仍含它则拒绝通过。Windows 安装维护沿用系统 PowerShell 对本产品接收端发出的认证停止请求。

局部验收入口为 `integrations/interconnect-topdrop/tools/check-managed-host.ps1 -OutputDirectory <本线新产物目录> -LockedComponent <原 r5 离线组件目录> -InterconnectAndroidApk <已签名的 v23 APK>`。桌面设置中的“从本机下载 APK”可打开下载页，网页“我的设备”也有同一入口。手机扫描下载码后取得同一文件，配对仍使用独立二维码。局部检查实际解码下载二维码、读回两个下载入口并比对 SHA-256。`tools/check-android-upgrade.ps1` 接受 `-CandidateDirectory`、`-RebuildDirectory`、`-LockedComponent`、`-DeliveryDirectory` 和新的 `-OutputDirectory`，独立验证两次 Android 构建、原签名及误用旧 APK 的拒绝路径。宿主检查使用锁定工具链、空 NuGet 源、自建配对和回环端点。生产调用根据授权网卡绑定，夹具仅在网卡枚举和套接字绑定处提供测试地址。交接取消会撤回本次生成的状态和端点。接管期间已完成的新配对保留其配置和密钥。

需要退回时，先通过设置或安装维护认证停止当前服务并确认退出，再恢复此前完整的离线版本和原会话。旧启动器会按旧版安装位置重建自身运行时路径。现有回退检查验证旧接收服务能重新读取配对、私钥和日程。真实 Windows 覆盖升级、卸载、手机体验及最终 EXE 的 130,000,000 字节上限须在发行验收时单列。

## 实现位置

- `src/composition-trial/native-shell.h`：实际社区版顶部栏的 OLE 文件拖拽入口。
- `src/MagicCommunity/InterconnectTopDrop.cs`：意图判定、原生透明顶部承接动画、两阶段传输协调器；没有把动画加入网页。
- `receiver/topdrop.mjs`：配对手机接收通道、预传、提交、撤销、SHA-256 校验与完成记录。
- `phone/android/TopReceiveService.java`：与 r4 接收端配对后自动建立的“顶部接收”，可手动暂停；保留原有液态玻璃组件和既有功能。

接收端是既有 `lan-companion-v0.4.8` 的独立源码快照，手机端是 `lan-companion-v0.4.11` 的独立源码快照。原实验目录和正在验收的接收端未修改。Android 测试版标记 0.7.9-r4-test / versionCode 22，沿用原签名以支持覆盖安装并保留勾选及历史记录。

`receiver/viewer` 同时保留原实验的独立投屏窗口源码，窗口程序对齐本次 .NET 10 运行时并保留 WebView2；顶部承接动画使用原生 WPF 绘制，与投屏窗口的网页渲染无关。

## 交互和判定

1. 电脑在设置“互联”中显式开启服务，默认不打开浏览器。手机与本版接收端扫码配对后自动建立顶部接收通道；只接收当前配对电脑。手机“传输设置”及常驻通知可暂停，手动暂停后不自动重开，不注册系统开机自启。
2. 社区版通过原生 OLE 取得实际文件路径。只有文件复制拖拽、手机接收通道在线、指针进入顶部意图区时才开始判断。
3. 意图区为屏幕顶部 48 DIP，左右两端各留 48 DIP 防误触；停留 120 ms 后开始预传。投放区是顶部 18 DIP，220 ms 后展开承接动画；超过 28 DIP 回收视觉效果，退出意图区撤销预传。快速经过不会直接完成传输。
4. 预传仅进入手机私有缓存，**整个批次最多 8 MiB**，不出现在下载目录、不产生完成记录。
5. 仅在投放区松手且文件列表仍与进入时相同，才提交复制。手机继续流式接收、校验 SHA-256，再通过 MediaStore 发布到系统“下载/互联”。不依赖本机绝对路径。
6. 移出、Esc、未确认前断线、配对撤销或准备阶段错误，均使预传失效并清理私有缓存。旧拖拽的迟到消息不能影响新拖拽。OLE 在成功 Drop 后补发 DragLeave 不会取消已提交复制。
7. 动画吸收表示已接受传输，只有手机完成保存并回执后才显示完成。校验失败不能发布文件。

跨进程退出或丢包时，未提交租约最多保留 30 秒，手机等待确认最多 35 秒；服务重新开启会清理本服务留下的私有分片及未发布 MediaStore 项。已保存的用户文件不被清理。

首次范围为普通本地文件、最多 16 个、整批不超过 10 GiB；不支持目录、UNC 路径和虚拟拖拽附件。原文件始终保留，仅反馈 COPY。手机自动保存需要 Android 10+，原有手动互传仍保留原兼容范围。新顶部传输遇到中途网络/保存失败须重新拖入，暂不把取消的预传恢复为后台发送。

## 运行边界

默认不启动监听：进入设置页面只读状态，必须点击“开启互联”才启动服务。使用“打开网页面板”按钮才跳转浏览器。正常 r4 桌面的顶部栏保留按需 OLE 入口；没有配对/接收通道时不会读取文件内容或启动预传。

六项开关均接到接收端的真实许可和控制通道：文件、日程、通知、电话/短信提醒、键鼠共享和投屏。通知、无障碍、MediaProjection 权限仍由手机确认，后台请求通过可点击通知继续，不能由电脑静默授予。开关保存的是电脑的启用请求，等待授权时单独显示原因；电话只提供现有来电/短信提醒，不接管音频。键鼠共享自动开启投屏前提，关闭投屏会关闭键鼠共享。连接、断开和手机状态回执触发设置页刷新，网页可见时沿用原有状态刷新。

“右键菜单”仅控制社区版自绘菜单中的互联入口；“服务自启”随社区版启动。两者都只保存于当前社区版根目录的 `data/interconnect-integration.json`，不注册 Windows Shell、计划任务或独立开机项。

独立验收使用同一个协调器的“仅顶部承接层”入口，并显示实际互联设置页，不启动第二套完整桌面：

```powershell
# 构建完成后使用独立包的开启互联.ps1；下面是源码入口。
.\integrations\interconnect-topdrop\tools\start-topdrop-trial.ps1 `
  -Executable '<本工作树 artifacts 中将来构建的 MagicCommunity.exe>' `
  -SessionDirectory '<配套 receiver/live-private/topdrop-isolated>'
```

这个入口使用每块屏幕顶部 3 DIP 的原生 OLE 感应条，文件拖入后才扩展；实际社区版则使用已有顶部栏入口。独立感应条会占用这 3 DIP，关闭测试窗口即可退出。启动脚本拒绝正式安装目录、旧版无此入口的程序，不能拿现有正式运行包试启动。

配套接收端默认端口：手机 HTTPS `18451`、下载 `18088`、电脑面板 `18455`、仅本机控制 `18456`。2026-12-06 验收修正：旧独立接收端占用默认端口时，内置启动器自动选择可用端口，重启时优先保留已保存且可用的端口；显式指定的占用端口仍返回失败，不停止占用者。手机需要对新地址重新扫码。开启失败的具体原因保存在数据目录 `logs/interconnect-startup.jsonl`。Windows 首次以 Node.js 名称请求防火墙授权，对应社区版内置的 `companions/interconnect/runtime/node.exe`，用户无需另外安装 Node.js。原验收中的 `18453/18087/18452` 不被停止或替换。旧手机 APK 没有顶部接收服务，无法单靠网页开启。解压到较短的实际路径；启动器解析目录联接，避免将深层工作树路径传给 WPF 原生加载器。

同轮修正了完整桌面的原生顶部栏没有注册 OLE 拖放目标的问题；此前只给底部 Dock 注册，导致资源管理器拖拽无法进入承接协调器。现在启用互联入口的顶部栏与 Dock 都注册各自目标，顶部栏不回落到 Dock 固定文件逻辑。回归检查实际创建离屏顶部 HWND 并通过重复注册返回 `DRAGDROP_E_ALREADYREGISTERED` 验证，完整包互联检查另走一次真实显式开启、四端口分配和关闭流程，不只附着到预先启动的服务。

常驻资源：手机在用户开启期间保持一个阻塞式 NDJSON 连接，10 秒心跳，失败后退避重连；PC 在显式开启期间保持一个本机状态连接。没有全局鼠标钩子、常驻浏览器或空闲逐帧动画。原生动画只在拖入、吸收、收回时订阅渲染事件，收敛后解绑。手机服务类型为 `connectedDevice`，按 Android 对局域网外设连接的前台服务要求声明，不增加无障碍或 ADB 权限。参考 [Android 服务类型文档](https://developer.android.com/develop/background-work/services/fgs/service-types#connected-device)。

## 源码检查与后续验收

完整 C# 编译及标准六组通过 `tools/dev/check-worktree.ps1`；`tools/check-android-source.ps1` 只 parse/analyze，不生成 class、dex 或 APK。
`tests/topdrop.test.mjs` 使用合成文件和随机本机端口，覆盖预传、提交、撤销、消息乱序、校验失败、配对隔离及记录持久化。既有接收端测试继续覆盖日程、双向文件、下载目录和网页记录。

检查范围：Node 配对 HTTPS/顶部互传/六项设置门控/权限回执/连接身份/PNG 二维码；完整 C# 标准六组；设置页与真实接收端的自有窗口检查；原生 ui-batch、notification-corner、ole-feedback 在未切换输入桌面的私有桌面检查。Android APK 需编译并沿用旧证书签名。最终状态、动态计数与哈希以本包构建回执及测试报告为准。这些合成、回环和自有窗口检查未代替真实手机拖拽验收。

本次原生 C++、配套 APK 和投屏窗口均已构建，通知 UI 交付提交 `8b064cb395a0555d8ba097be1f6f8ca0bc6fdb9f` 只整合到独立候选。仍需用户验收：真实 Explorer 拖动/Esc/移出、手机后台接收与缓存回收、双屏混合 DPI、睡眠/网络中断、真实 10 GiB 文件、与实际社区版顶部栏的层级及手感验收。构建和回环测试不能替代这些验收。

依赖及签名：ZXing 3.5.4 的 jar 忽略进 Git，`tools/fetch-deps.ps1` 从 Maven Central 获取并校验锁定 SHA-256；现有 Apache-2.0、Lucide、Backdrop 许可证保留在 `phone/deps`。新增通知图标使用既有 Lucide `ic_down`，其来源为指定图标库的已转换资源。签名密钥通过 `phone/build-android.ps1 -SigningKey` 显式传入，不加入 Git。接收端额外采用固定 qrcode-generator 2.0.4（MIT，提交 83b7e8fe3fddd3b0368dbafd6ce56995bd25e3c8）及自有 PNG 编码，完整许可证/锁在 receiver/vendor；用户不必安装 Java。构建时使用 JDK，不安装或修改系统 SDK。
