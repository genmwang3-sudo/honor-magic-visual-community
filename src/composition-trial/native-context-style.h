#pragma once
#include "native-context-layout.h"
namespace NativeContextStyle {
inline std::wstring ShortcutKey(UINT key,bool control,bool shift=false,bool alt=false){
    if(shift||alt)return L"";
    if(control)return key=='X'?L"cut":key=='C'?L"copy":L"";
    return key==VK_DELETE?L"delete":key==VK_F2?L"rename":key==VK_F5?L"refresh":L"";
}
inline std::wstring ShortcutLabel(std::wstring const &key){return key==L"cut"?L"Ctrl+X":key==L"copy"?L"Ctrl+C":key==L"rename"?L"F2":key==L"delete"?L"Delete":key==L"refresh"?L"F5":L"";}
inline std::pair<std::wstring,wchar_t> ShellLabel(std::wstring_view raw){
    std::wstring label;
    wchar_t mnemonic=0;
    for(size_t i=0;i<raw.size();++i){
        wchar_t ch=raw[i];
        if(ch==L'\t'){label.append(raw.substr(i));break;}
        if(ch==L'&'&&i+1<raw.size()&&raw[i+1]!=L'\t'){
            ch=raw[++i];
            if(ch!=L'&'&&!mnemonic)mnemonic=static_cast<wchar_t>(towlower(ch));
        }
        label.push_back(ch);
    }
    return {std::move(label),mnemonic};
}
inline std::wstring ActionLabel(std::wstring text){
    // Shell access-key suffixes, such as 剪切(T), are not Ctrl shortcuts.
    size_t n=text.size();if(n>=3&&(text[n-3]==L'('&&text[n-1]==L')'||text[n-3]==L'（'&&text[n-1]==L'）')&&iswalpha(text[n-2])){text.resize(n-3);while(!text.empty()&&iswspace(text.back()))text.pop_back();}return text;
}
// Classic Shell menus may insert Create shortcut/separators between file
// actions. Group their existing authenticated rows before layout, keeping
// command IDs, enabled state and the order of all other commands unchanged.
inline JsonArray GroupFileActions(JsonArray const &rows){
    std::vector<uint32_t> actions;std::set<std::wstring> keys;
    for(uint32_t i=0;i<rows.Size();++i){auto row=rows.GetAt(i).GetObject();auto key=Str(row,L"detail");
        if(Str(row,L"id").starts_with(L"shell:")&&Str(row,L"control").empty()&&NativeContextLayout::QuickKey(key)&&keys.insert(key).second)actions.push_back(i);
    }
    if(actions.size()<2)return rows;
    JsonArray result;
    for(uint32_t i=0;i<rows.Size();++i){
        if(i==actions.front())for(auto action:actions)result.Append(rows.GetAt(action));
        if(std::find(actions.begin(),actions.end(),i)==actions.end())result.Append(rows.GetAt(i));
    }return result;
}
inline float TextWidth(Graphics &g,std::wstring const &text,float size,int weight=400){
    com_ptr<IDWriteTextLayout> layout;check_hresult(g.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),g.Format(size,false,weight),4096,100,layout.put()));DWRITE_TEXT_METRICS m{};check_hresult(layout->GetMetrics(&m));return m.widthIncludingTrailingWhitespace;
}
inline D2D1_COLOR_F Hover(bool dark){
    auto accent=Preview70Theme::systemAccent;
    if(!dark){accent.a=.12f;return accent;}
    // Bound the luminance of the film itself. A pale wallpaper under
    // dark glass can otherwise make unchanged light text hard to read.
    float peak=std::max({accent.r,accent.g,accent.b,.001f});
    auto channel=[&](float value){return std::lerp(.13f,.30f*value/peak,.43f);};
    return D2D1::ColorF(channel(accent.r),channel(accent.g),channel(accent.b),.58f);
}
inline std::vector<NativeContextLayout::Item> Items(JsonArray const &rows){
    std::vector<NativeContextLayout::Item> result;result.reserve(std::min(256u,rows.Size()));
    for(auto const &v:rows){if(result.size()==256)break;auto row=v.GetObject();auto control=Str(row,L"control");result.push_back({Str(row,L"detail"),control==L"separator",control==L"header",control==L"submenu",control==L"folder-style"});}return result;
}
inline std::wstring Icon(std::wstring const &id,std::wstring const &detail){
    if(detail.empty()){if(id==L"11")return L"pin";if(id==L"12")return L"shield-check";if(id==L"13")return L"folder-open";if(id==L"14")return L"package-minus";if(id==L"15")return L"pencil-line";}
    if(detail==L"FaComputer")return L"monitor";
    auto key=detail.empty()?id:detail;
    if(key==L"pages"||key.starts_with(L"page:")||key==L"page-before"||key==L"page-after")return L"layers";
    if(key==L"screens"||key.starts_with(L"screen:"))return L"monitor";
    if(key==L"folders"||key==L"unplaced"||key.starts_with(L"pending-page:"))return L"folder-input";
    if(key==L"new"||key==L"new-folder"||key==L"page-new")return L"folder-plus";
    if(key==L"new-card")return L"plus";
    if(key==L"sort"||key==L"desktop-sort")return L"list-ordered";
    if(key==L"display")return L"monitor";
    if(key==L"personalize")return L"palette";
    if(key==L"feedback")return L"message-square-text";
    if(key==L"compress")return L"archive";
    if(key==L"pintohome"||key==L"pintostartscreen")return L"pin";
    if(key==L"sendto")return L"folder-input";
    if(key==L"link"||key==L"createlink")return L"link";
    if(key==L"properties")return L"info";
    if(key==L"runas")return L"shield-check";
    if(key==L"openas"||key==L"opennewwindow")return L"app-window";
    if(key==L"module"||key==L"modules")return L"blocks";
    if(key==L"winbridge")return L"panel-bottom-open";
    if(key==L"task-manager")return L"square-activity";
    auto mapped=NativeLucide::Key(key);return NativeLucideAssets::Svg.contains(mapped)?mapped:L"";
}
}
