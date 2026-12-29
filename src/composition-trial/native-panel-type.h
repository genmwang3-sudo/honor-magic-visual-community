#pragma once
// Fixed semantic sizes, in DIPs. Monitor DPI scales these once at rendering.
namespace NativePanelType {
inline constexpr float Title=16,Body=13,Caption=11,Metric=22,Hero=34;
// Notice emphasis: body -> status, heading -> measured value. Units stay at body size.
inline constexpr float NoticeStatus=Title,NoticeValue=Metric,NoticeUnit=Body;
inline constexpr int TitleWeight=600;
}
