#pragma once
#include "native-label-background.h"

// The option belongs to one system.clock instance. Never persist sampled colors.
namespace NativeClockContrast {
inline bool Enabled(JsonObject const &settings){
    auto v=settings?settings.TryLookup(L"adaptiveInk"):nullptr;
    return !v||v.ValueType()!=JsonValueType::Boolean||v.GetBoolean();
}
inline JsonObject Toggle(JsonObject const &settings){
    auto next=JsonObject::Parse(settings.Stringify());
    next.Insert(L"adaptiveInk",JsonValue::CreateBooleanValue(!Enabled(settings)));
    return next;
}
// Sample the central text area of each line independently. The cached wallpaper
// uses physical screen coordinates while the text layout uses card-local DIPs.
inline unsigned Ink(NativeLabelBackground const &background,POINT origin,float dpi,
                    D2D1_RECT_F card,float scale,float top,float bottom){
    float inset=(card.right-card.left)*.2f;
    D2D1_RECT_F sample{card.left+inset,card.top+top*scale,card.right-inset,card.top+bottom*scale};
    return background.LightInkAt(sample,dpi,origin)?0xffffffu:0x121212u;
}
}
