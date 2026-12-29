#pragma once
inline std::wstring NativeTraySingleLine(std::wstring_view label){
    auto space=[](wchar_t c){return c==L' '||c==L'\t'||c==L'\x00a0'||c==L'\x3000';};
    std::wstring result;
    while(!label.empty()){
        auto end=label.find_first_of(L"\r\n");
        auto part=label.substr(0,end);
        while(!part.empty()&&space(part.front()))part.remove_prefix(1);
        while(!part.empty()&&space(part.back()))part.remove_suffix(1);
        if(!part.empty()){
            if(!result.empty())result+=L" · ";
            result.append(part);
        }
        if(end==label.npos)break;
        label.remove_prefix(end+1);
    }
    return result;
}
inline void NativePopup::LayoutTrayPanel(){
    trayLayoutList=trayList;
    float left=24,right=width-24;int columns=NativePanelLayout::TrayColumns(width,trayList),count=0;
    for(auto const&r:rows)count+=r.control==L"tray";
    float band=trayList?NativePanelLayout::TrayListBand:NativePanelLayout::TrayGridBand,cell=(right-left-(columns-1)*4.5f)/columns;
    appearanceTop=NativePanelLayout::TrayTop;appearanceView=std::max(1.f,height-appearanceTop-NativePanelLayout::TrayBottom);appearanceOverflow=std::max(0.f,std::ceil(count/static_cast<float>(columns))*band-4-appearanceView);
    scroll=std::clamp(scroll,0,static_cast<int>(std::ceil(appearanceOverflow/band)));float offset=std::min(scroll*band,appearanceOverflow);int i=0;
    for(auto &r:rows){if(r.control!=L"tray")continue;
        if(trayList)r.label=NativeTraySingleLine(r.label);
        float x=left+(i%columns)*(cell+4.5f),y=appearanceTop+(i/columns)*band-offset;
        r.rect={x,y,x+cell,y+band-4};r.offscreen=r.rect.bottom<=appearanceTop||r.rect.top>=height-NativePanelLayout::TrayBottom;++i;}
    PopupRow mode;mode.id=mode.key=L"@layout:tray-anchor-edit";mode.action=L"tray-anchor-edit";
    mode.label=Ui(L"下方菜单",L"Lower menus");mode.active=trayAnchorEditing;mode.rect={right-127,18,right-57,44};rows.push_back(std::move(mode));
    for(bool list:{false,true}){PopupRow r;r.key=r.id=list?L"@layout:tray-list":L"@layout:tray-grid";r.action=list?L"tray-list":L"tray-grid";r.label=list?Ui(L"列表视图",L"List view"):Ui(L"网格视图",L"Grid view");r.active=trayList==list;r.rect={right-50+(list?25.f:0),19,right-26+(list?25.f:0),43};rows.push_back(std::move(r));}
}
inline void NativePopup::PaintTrayHeader(ID2D1DeviceContext *c){
    NativePaint p(c,app.graphics,dark);p.Text(Ui(L"系统托盘",L"System tray"),{24,20,width-158,42},NativePanelType::Body,p.theme.Ink(),700);
    auto mode=std::find_if(rows.begin(),rows.end(),[](auto const &row){return row.action==L"tray-anchor-edit";});
    if(mode!=rows.end()){
        p.Fill(mode->rect,p.theme.Film(),6);
        p.Text(mode->label,mode->rect,NativePanelType::Caption,trayAnchorEditing?p.theme.Accent():p.theme.Ink(),500,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    D2D1_RECT_F group{width-77,18,width-23,44};p.Fill(group,p.theme.Film(),6);NativeContour::Draw(c,group,6,NativeContour::Kind::Inner,.5f,p.theme.dark);
    for(int i=0;i<static_cast<int>(rows.size());++i){auto const &r=rows[i];if(r.action!=L"tray-grid"&&r.action!=L"tray-list")continue;
        auto ink=r.active?p.theme.Accent():i==hover||i==focus?p.theme.Ink():p.theme.MaterialMuted();
        p.Icon(r.action==L"tray-list"?L"list-ordered":L"layout-grid",{r.rect.left+4,r.rect.top+4,r.rect.right-4,r.rect.bottom-4},ink);
        if(i==focus)p.Fill({r.rect.left+8,r.rect.bottom-3,r.rect.right-8,r.rect.bottom-1},ink,1);}
}
