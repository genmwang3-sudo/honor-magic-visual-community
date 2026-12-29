#pragma once
#include <cmath>
#include <string>

namespace NativeCpuTemperature {
struct Text {std::wstring value,detail;};
inline Text Describe(double value,std::wstring const &source,std::wstring const &status){
    if(std::isfinite(value)&&value>0&&value<=150&&(status.empty()||status==L"ready")){
        auto detail=source==L"Windows CPU thermal zone"?L"系统 CPU 温区":source;
        return {std::to_wstring(std::lround(value))+L" °C",detail};
    }
    if(status==L"pending")return {L"读取中",L"正在读取温度源"};
    if(status==L"stale")return {L"已过期",L"等待新的温度读数"};
    if(source==L"AIDA64"){
        if(status==L"not-running")return {L"未提供",L"AIDA64 未运行"};
        if(status==L"no-package")return {L"未提供",L"AIDA64 未共享封装温度"};
        return {L"未提供",L"AIDA64 数据暂不可用"};
    }
    if(status==L"unreadable")return {L"未提供",L"温度来源暂不可读"};
    return {L"未提供",L"未发现可用温度源"};
}
}
