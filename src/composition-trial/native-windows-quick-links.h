#pragma once
struct NativeWindowsQuickLink { wchar_t const *label,*destination,*icon; };
inline constexpr NativeWindowsQuickLink NativeWindowsQuickLinkRows[]={
    {L"安装的应用",L"installed-apps",L"grid-2x2"},
    {L"移动中心",L"mobility",L"laptop"},
    {L"电源选项",L"power-options",L"battery-charging"},
    {L"事件查看器",L"event-viewer",L"layout-list"},
    {L"系统",L"system",L"monitor"},
    {L"设备管理器",L"device-manager",L"cpu"},
    {L"网络连接",L"network",L"network"},
    {L"磁盘管理",L"disk-management",L"hard-drive"},
    {L"计算机管理",L"computer-management",L"monitor"},
    {L"Windows PowerShell",L"powershell",L"app-window"},
    {L"Windows PowerShell（管理员）",L"powershell-admin",L"shield"},
    {L"",L"",L""},
    {L"任务管理器",L"task-manager",L"square-activity"},
    {L"设置",L"settings",L"settings"},
    {L"文件资源管理器",L"explorer",L"folder"},
    {L"搜索",L"search",L"search"},
    {L"运行",L"run",L"app-window"},
    {L"",L"",L""},
    {L"关机或注销",L"power-menu",L"power"},
    {L"桌面",L"desktop",L"monitor"}
};
inline constexpr NativeWindowsQuickLink NativeWindowsQuickLinkPowerRows[]={
    {L"注销",L"sign-out",L"log-out"},{L"睡眠",L"sleep",L"moon"},
    {L"关机",L"shutdown",L"power"},{L"重新启动",L"restart",L"rotate-cw"}
};
