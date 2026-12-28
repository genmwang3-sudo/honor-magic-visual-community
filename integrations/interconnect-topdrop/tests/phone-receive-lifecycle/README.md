# Android 顶部接收生命周期局部验证

本项源码从互联工作树 8bc4ead 继续；不构建 APK、产品运行包或安装器。TopReceiveService 的实际 Service 入口与网络回调使用内存 Android 平台替身验证，另外以既有 Android SDK 对完整手机源码做 parse/analyze。

## 改动及边界

- v23 配对或启用时保存 `requested` 和 `requestedBinding`。同签覆盖 v22 后，首次收到应用替换广播或解锁后的启动广播时，接收器从原加密配对中校验顶部接收能力、固定证书、地址和绑定。仅旧格式且该绑定从未暂停时补记接收意图，再按正常通道连接。新的配对记录、手动暂停、明确停用或缺少权限均不会通过此迁移开启。
- 已启用的 connectedDevice 前台服务返回 START_STICKY；空 Intent 仅恢复此前有效启用意图，初始 SyncEngine.busy 不等于解绑。Service 与恢复 Receiver 在首次解锁前均不初始化凭据恢复。
- 服务自己监听配对，显式 forgetPair 停服并清除接收意图；绑定变化取消旧代任务并重连。旧授权错误的迟到 UI 回调不能停掉新绑定。
- 取消原10秒静默节流，保留启动在途合并。权限页/文件选择返回补一次检查。快速手动暂停再开启只在旧实例销毁后发起一次新启动。
- 网络回调仅在服务启用期间注册，使用 Wi-Fi / Ethernet 的出现、消失和地址/路由变化唤醒有限退避；不引入轮询。无已提交文件时可唤醒陈旧控制连接；已有提交不会因无关网卡出现而被打断。
- BOOT_COMPLETED / MY_PACKAGE_REPLACED 为一次恢复尝试，非 Direct Boot，不注册 LOCKED_BOOT_COMPLETED / USER_PRESENT，不安排周期任务。先核对解锁、requested/paused，再解密并校验已有配对和绑定；无授权/新陌生绑定不启动。系统拒绝启动时保留意图，后续正常打开 App 可重试。
- 新增 ACCESS_NETWORK_STATE、RECEIVE_BOOT_COMPLETED，沿用 connectedDevice 和既有 CHANGE_WIFI_STATE / FOREGROUND_SERVICE_CONNECTED_DEVICE。没有添加无障碍、忽略电池优化、闹钟或悬浮窗权限。
- feature-state 使用一个在途worker加一个dirty位合并事件，不把旧快照排进无界队列。发送前校验绑定代次/实际控制连接及最新nonce；同代失败等下一ping或真实事件，不内部重试。旧代失败不丢弃已排入的新代ready。
- link 请求附 heartbeat:1，ready/ping 的可选 linkId/nonce 通过 feature-state 的 linkId/heartbeat 回执，断开清掉旧代。旧 r5 允许额外字段，仍支持旧 ready/ping 无这些字段。
- 每次新建控制连接前使用父任务的 TrustedPeerDiscovery.resolve，取消条件绑定服务代次；已认证 ready 调用 learnConnected 学习稳定信任，学习失败仍保留旧 r5 连接。保存、verify、feature-state 等 target() 保持 CompanionClient.currentTarget，不逐数据块或10秒心跳做发现。有效网络事件调用 networkChanged 重置有界发现冷却；不在 Receiver 中联网发现或创建信任。本提交依赖父任务的 PeerTrust/TrustedPeerDiscovery 与旧配对迁移接口。
- 手机必须更新 APK 才能获得新生命周期，旧 v22 不能仅由 PC 升级得到这些能力。本轮不生成 APK，版本号不在本子任务变更。

## 可复跑命令

从 . 执行，输出使用新的本线目录：

    python integrations\interconnect-topdrop\tests\phone-receive-lifecycle\check.py --output artifacts\interconnect\<new-owned-run> --java-home "D:\Program Files\Android\Android Studio\jbr"

脚本仅编译生产 ReceiveLifecycle.java、TopReceiveService.java、ReceiveRestoreReceiver.java 和自有替身/检查为局部 JVM 组件。不会调用 Android 框架进程、ADB、网络套接字、签名或打包工具。facade.json 是明确的内存平台替身，不是 Android 运行时仿真器；Service 方法和核心逻辑使用生产源码。

回执动态记录检查计数所在 checks.log、退出状态和生产源码 SHA256，不硬编码“通过”的断言数量。全量 Android 源码类型分析使用 tools/CheckAndroidSource.java，只 parse/analyze，不调用 generate。

HomeActivity 原文件为 CRLF，其余本项文件沿用/使用 LF；指定差异可用 git --no-optional-locks -c core.whitespace=cr-at-eol diff --check 检查，不修改全局 Git 配置。

## 已覆盖与真实验收

确定性检查覆盖：旧暂停迁移、持久启用、空 Intent、异步配对加载、真实服务 reader/心跳、旧 r5 消息、绑定切换、旧 terminal 回调、新代继续连接、手动暂停、快速恢复、forgetPair、权限缺失及返回、网络事件唤醒30秒退避/阻塞读、心跳代次回执、401与503区分、正常 onDestroy 保留意图、未解锁入口不读凭据、首次开启前开机不启动、开机/更新恢复、拒绝和重复启动合并、发现取消/每次控制连接才发现、学习失败兼容旧 r5、心跳不做发现、已有提交时网络回调不替换控制连接、2000个慢响应状态事件的单次合并、失败不重放dirty、新绑定/同绑定换control不发送旧准备快照。

尚未实机验收：OEM 电池管理、真正进程回收/系统重建、真实重启后首次解锁、系统强停后的广播抑制、通知可见性、真实网络切换与后台文件保存、可信地址发现整合。START_STICKY 是请求系统重建，并不保证任何厂商始终保活；系统强停/用户明确停止不能由本组件强行绕过。

## 官方规则核对（2026-12-09）

- https://developer.android.com/develop/background-work/services/fgs/restrictions-bg-start
  BOOT_COMPLETED / MY_PACKAGE_REPLACED 属于后台启动前台服务的例外，但仍需满足服务类型和权限前提。
- https://developer.android.com/develop/background-work/services/fgs/service-types#connected-device
  connectedDevice 用于网络等外设连接；既有 CHANGE_WIFI_STATE 满足其列出的前提之一。
- https://developer.android.com/about/versions/15/behavior-changes-15#fgs-boot-completed
  启动受限类型包括 dataSync、camera、mediaPlayback、phoneCall、mediaProjection、microphone；当前列表不含 connectedDevice。仍捕获系统拒绝并不重放。
- https://developer.android.com/privacy-and-security/direct-boot
  默认凭据加密存储在首次解锁后可用；本项不迁移或暴露配对凭据到设备加密存储。
