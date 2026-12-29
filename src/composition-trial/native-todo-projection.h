#pragma once
#include "native-card-layout.h"
#include <string>
#include <vector>
struct NativeTodoItem{int index;std::wstring id,text;double order;bool done;std::wstring date,priority;};
// One frame-local projection. Week dots need the full set before filtering in place.
inline void NativeTodoFilter(std::vector<NativeTodoItem> &values,std::wstring const &date){
    std::erase_if(values,[&](auto const &item){return item.done||(!date.empty()&&!item.date.empty()&&item.date!=date);});
}
inline float NativeTodoScrollExtent(size_t count,D2D1_RECT_F body,float step){
    if(!NativeCardLayout::Present(body))return 0;
    return std::max(0.f,count*step-(body.bottom-body.top));
}
