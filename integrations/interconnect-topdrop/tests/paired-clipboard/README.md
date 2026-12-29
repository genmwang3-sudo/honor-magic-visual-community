# 配对剪贴板的隔离验证

电脑入口在设置的「互联 → 已配对设备」。手机入口在「互联 → 剪贴板」。双方分别选择同一配对后，系统才开始处理新复制的纯文本。已标记的敏感内容、非纯文本和大于 4096 个 UTF-8 字节的内容会跳过。未标记的密码、验证码也可能同步，两个首次确认框均有提示。

手机退到后台或锁屏会移除剪贴板监听。回到前台后可以发送刚在其他应用复制的内容，或手动接收电脑刚发送的文本。接收端只在内存保留最新一条，最长 60 秒。断线、撤销和配对变化会使旧会话失效。HiShare 设备没有剪贴板入口。旧 v23 手机配对和收文件走原路径。

## 复跑

在互联工作树运行，使用本线新的测试输出目录和已锁定的 JDK、.NET。全部用例使用自有数据。

- Node 用例使用项目现有的 `MAGIC_TEST_ARTIFACTS` 约定。目录内提供只用于回环的 `localhost-key.pem` 和 `localhost-cert.pem`，证书的 IP SAN 为 `127.0.0.1`。运行 `node --test integrations/interconnect-topdrop/receiver/paired-clipboard.test.mjs integrations/interconnect-topdrop/tests/paired-clipboard/previous-receiver.test.mjs`。后者直接读取本地 Git 对象中的正式 r4 接收代码。
- 手机使用 `python integrations/interconnect-topdrop/tests/paired-clipboard/check.py --java-home <JDK路径> --output <新的测试目录>`。它运行产品的剪贴板会话、前台适配和格式过滤代码。原 `phone-receive-lifecycle/check.py`、`saved-ack/check.py` 复核后台收文件。
- 桌面替身项目为 `tools/review/paired-clipboard/Checks.csproj`。使用 `src/MagicCommunity/NuGet.Config` 在独立输出目录编译并运行 `Checks.dll`。设置交互沿用 `tools/review/interconnect-settings` 的私有桌面夹具。

系统剪贴板真实回调、厂商系统锁屏行为与第三方应用是否设置敏感标记，留给双端安装后的实机验收。
