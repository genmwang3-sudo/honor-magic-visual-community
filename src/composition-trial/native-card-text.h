#pragma once
struct NativeCardTextMeasure{float width=0,line=0,baseline=0;};
inline NativeCardTextMeasure NativeCardMeasure(Graphics &g,std::wstring const &text,float font,int weight=400,int face=0){
    auto format=g.Format(font,false,weight,face);com_ptr<IDWriteTextLayout> layout;
    auto sample=text.empty()?std::wstring(L"Mg国"):text;
    check_hresult(g.text->CreateTextLayout(sample.c_str(),static_cast<UINT32>(sample.size()),format,65536,256,layout.put()));
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);DWRITE_TEXT_METRICS metrics{};check_hresult(layout->GetMetrics(&metrics));
    DWRITE_LINE_METRICS line{};UINT32 count=0;layout->GetLineMetrics(&line,1,&count);
    return {text.empty()?0.f:metrics.widthIncludingTrailingWhitespace,line.height,line.baseline};
}
inline float NativeCardTextWidth(NativePaint &p,std::wstring const &text,float font,int weight=400,int face=0){
    auto format=p.graphics.Format(p.FontSize(font),false,weight,face);com_ptr<IDWriteTextLayout> layout;
    check_hresult(p.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),format,4096,256,layout.put()));layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TEXT_METRICS metrics{};check_hresult(layout->GetMetrics(&metrics));return metrics.widthIncludingTrailingWhitespace;
}
// A title owns its measured lane before optional counts/status. Measure after
// the same readability floor and line-height fitting as the actual painter.
// Measure the same face, floor and height used by NativeCardText.
inline float NativeCardRunWidth(NativePaint &p,std::wstring const &text,float height,float font,int weight=400,int face=0){
    auto layout=p.CardTextLayout(text,{0,0,4096,height},font,weight,DWRITE_TEXT_ALIGNMENT_LEADING,face);
    DWRITE_TEXT_METRICS metrics{};
    if(layout)check_hresult(layout->GetMetrics(&metrics));
    return std::ceil(metrics.widthIncludingTrailingWhitespace+1);
}
struct NativeCardHeaderRow{D2D1_RECT_F title{},detail{};};
inline NativeCardHeaderRow NativeCardHeader(NativePaint &p,std::wstring const &title,float width,float top,float height,float font,int weight=600,float left=14,float right=14,float gap=8){
    float end=std::max(left,width-right),titleEnd=std::min(end,left+NativeCardRunWidth(p,title,height,font,weight));
    return {{left,top,titleEnd,top+height},{std::min(end,titleEnd+gap),top,end,top+height}};
}
inline void NativeCardText(NativePaint &p,std::wstring const &text,D2D1_RECT_F bounds,float font,int weight=400,DWRITE_TEXT_ALIGNMENT alignment=DWRITE_TEXT_ALIGNMENT_LEADING,D2D1_COLOR_F const *color=nullptr,int face=0){
    auto layout=p.CardTextLayout(text,bounds,font,weight,alignment,face);if(layout)p.c->DrawTextLayout(p.CardTextOrigin(layout.get(),bounds),layout.get(),p.Color(color?*color:p.theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
inline void NativeCardSummary(NativePaint &p,std::wstring const &value,D2D1_RECT_F box,D2D1_COLOR_F ink,float size=16){
    auto layout=p.CardTextLayout(value,box,size,600,DWRITE_TEXT_ALIGNMENT_CENTER,0,false,0,false,true);
    if(layout)p.c->DrawTextLayout(p.CardTextOrigin(layout.get(),box),layout.get(),p.Color(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
inline void NativeCardTextLines(NativePaint &p,std::wstring const &text,D2D1_RECT_F bounds,float font,int weight,int lines){
    auto layout=p.CardTextLayout(text,bounds,font,weight,DWRITE_TEXT_ALIGNMENT_LEADING,0,true,std::max(1,lines),true);if(layout)p.c->DrawTextLayout({bounds.left,bounds.top},layout.get(),p.Color(p.theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
