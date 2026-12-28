#pragma once
// Exact previous production method, SHA256 of full header F385A70BC66D00459A099E325BD4D1BD7899BE02E135B37A5DEFE62CD471C31A.
// Narrow old-source control only; it is not a whole-old-application run.
struct LegacyMusicWidthBar : NativeBar {
    using NativeBar::NativeBar;
float LegacyWidth(JsonObject const &item) {
    if(Str(item,L"nativeModule")==L"magic.music")return NativeMusicLayout::ContentWidth;
    if(Str(item,L"type")==L"Extension")return ExtensionNaturalWidth(item);
    if(Str(item,L"type")==L"Tray")return iconSize;
    if(Bool(item,L"clock")){
        auto text=ToolbarClock(data);auto digits=NativeClockLocale(Str(data,L"language")).GetNamedArray(L"digits");std::wstring widest=L"0";float maximum=0;
        for(auto const &v:digits){auto digit=std::wstring(v.GetString());float width=MeasureToolbarText(digit,iconSize*.8f);if(width>maximum){maximum=width;widest=digit;}}
        std::wstring sample;for(size_t i=0;i<text.size();){bool number=false;for(auto const &v:digits){auto digit=std::wstring(v.GetString());if(!digit.empty()&&text.compare(i,digit.size(),digit)==0){sample+=widest;i+=digit.size();number=true;break;}}if(!number)sample+=text[i++];}
        return MeasureToolbarText(sample,iconSize*.8f)+1;
    }
    float width=0;for(auto const &v:ToolbarContent(item)){auto s=v.GetObject();width+=Str(s,L"kind")==L"text"?MeasureToolbarText(Str(s,L"value"),iconSize*.8f):iconSize;}return width;
}
};
