#pragma once

namespace NativeFolderAppearance {
inline D2D1_COLOR_F Tint(Preview70Theme const &theme,bool glass){
    if(!glass||theme.liquid||theme.translucency!=NativeTranslucency::Medium)return theme.Material(NativeMaterial::Card,glass);
    return theme.dark?D2D1::ColorF(0x1e2530,.52f):D2D1::ColorF(0xffffff,.46f);
}
inline float BorderWidth(bool selected){return selected?3.25f:1.5f;}
inline D2D1_COLOR_F Border(bool dark,bool selected){
    if(selected)return D2D1::ColorF(dark?0x8aa8c3:0xffffff,.97f);
    return NativeContour::Band(NativeContour::Kind::Surface,dark);
}
inline void DrawBorder(NativePaint &p,D2D1_RECT_F bounds,float radius,bool selected){
    NativeContour::InsetBand(p.c,bounds,radius,BorderWidth(selected),p.Color(Border(p.theme.dark,selected)));
}
inline void DrawerLabel(NativePaint &p,std::wstring const &name,D2D1_RECT_F rect,float font){
    if(name.empty()||rect.right<=rect.left||rect.bottom<=rect.top)return;
    auto format=p.graphics.Format(font,false,500);
    com_ptr<IDWriteTextLayout> text;
    check_hresult(p.graphics.text->CreateTextLayout(name.c_str(),static_cast<UINT32>(name.size()),format,
        rect.right-rect.left,rect.bottom-rect.top,text.put()));
    text->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    text->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    text->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
    com_ptr<IDWriteInlineObject> ellipsis;
    check_hresult(p.graphics.text->CreateEllipsisTrimmingSign(format,ellipsis.put()));
    text->SetTrimming(&trim,ellipsis.get());
    p.c->DrawTextLayout({rect.left,rect.top},text.get(),p.Color(p.theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
inline void DrawerTracks(NativePaint &p,NativeFolderCover::Layout<D2D1_RECT_F> const &cover,int grabbedLane=-1){
    for(int lane=0;lane<cover.lanes;++lane){
        auto sc=cover.Slider(lane);
        if(!sc.maximum)continue;
        bool grabbed=lane==grabbedLane;
        float x=(sc.track.left+sc.track.right)/2,half=grabbed?2.f:1.5f;
        p.Fill({x-1,sc.track.top,x+1,sc.track.bottom},p.theme.Gray(600,.15f),1);
        p.Fill({x-half,sc.thumb.top,x+half,sc.thumb.bottom},grabbed?p.theme.Accent():p.theme.Gray(600,.49f),half);
    }
    for(int lane=0;lane+1<cover.lanes;++lane){
        auto clip=cover.Viewport(lane);float middle=cover.LaneEdge(lane);
        p.Line(middle,clip.top,middle,clip.bottom,p.theme.Edge(),.75f);
    }
}
inline void OpenButton(NativePaint &paint,D2D1_RECT_F box,bool drawer){
    float side=box.right-box.left;
    paint.Fill(box,paint.theme.Raised(),side*.24f);
    float inset=side*(drawer?.18f:.29f);
    paint.Icon(drawer?L"folder-open-expanded":L"add",
        {box.left+inset,box.top+inset,box.right-inset,box.bottom-inset},paint.theme.Ink());
}
}
