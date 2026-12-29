"""B 站关注动态卡片服务 —— 完全独立的组件包。

不依赖任何外部业务项目：登录态、WBI 签名、HTTP 客户端、风控处理、
增量采集、卡片模型、SQLite 存储与 HTTP 卡片服务全部自带。

协议：Magic.BilibiliDynamic.Card/1（自定义版本化业务接口）
"""

__version__ = "1.0.0"
PROTOCOL = "Magic.BilibiliDynamic.Card/1"
SERVICE_ID = "bili-dynamic-card"
SERVICE_NAME = "B 站关注动态卡片服务"

__all__ = ["__version__", "PROTOCOL", "SERVICE_ID", "SERVICE_NAME"]
