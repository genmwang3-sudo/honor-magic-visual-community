#pragma once
inline float NativePopup::AiWebHeight()const
{
    auto data=Data();
    bool editing=Bool(data,L"aiWebEditing");
    float panelHeight=editing?314.f:72.f;
    if(Bool(data,L"aiWebCustom"))panelHeight+=54;
    if(std::any_of(rows.begin(),rows.end(),[](auto const &row){return row.id==L"ai-error";}))panelHeight+=32;
    return panelHeight;
}

inline void NativePopup::LayoutAiWeb()
{
    constexpr float inset=20,button=32,gap=5,scrollStep=56;
    bool editing=Bool(Data(),L"aiWebEditing");
    functionalFrames.clear();functionalSections.clear();functionalPinned.clear();
    functionalTop=58;functionalBottom=std::max(functionalTop,height-(editing?58.f:14.f));
    float right=width-inset;
    auto set=[](PopupRow &row,D2D1_RECT_F rect){row.rect=rect;row.offscreen=false;};
    auto pin=[&](PopupRow &row,D2D1_RECT_F rect){set(row,rect);functionalPinned.insert(row.id);};
    for(auto id:{L"ai-launch",L"ai-pin",L"ai-edit"}){
        auto row=std::find_if(rows.begin(),rows.end(),[&](auto const &item){return item.id==id;});
        if(row==rows.end())continue;
        pin(*row,{right-button,20,right,52});
        right-=button+gap;
    }
    float y=61;
    for(auto &row:rows){
        if(row.id==L"ai-address")pin(row,{inset,20,right,52});
        else if(row.id==L"ai-title"){set(row,{inset,y,width-inset,y+30});y+=30;}
        else if(row.id.starts_with(L"ai-site:")){set(row,{inset,y,width-inset,y+39});y+=41;}
        else if(row.id==L"ai-custom-address"){set(row,{inset,y,width-inset,y+52});y+=54;}
        else if(row.id==L"ai-error"){
            if(editing){set(row,{inset,y+1,width-inset,y+31});y+=32;}
            else pin(row,{inset,57,width-inset,89});
        }
        else if(row.id==L"ai-cancel"||row.id==L"ai-save"){
            float x=width-inset-(row.id==L"ai-save"?92:170);
            float top=height-52;
            pin(row,{x,top,x+(row.id==L"ai-save"?92:70),top+32});
        }
    }
    functionalExtent=editing?y-functionalTop:0;
    functionalOverflow=editing?std::max(0.f,y-functionalBottom):0;
    scroll=std::clamp(scroll,0,static_cast<int>(std::ceil(functionalOverflow/scrollStep)));
    float dy=std::min(functionalOverflow,scroll*scrollStep);
    for(auto &row:rows)if(!functionalPinned.contains(row.id)){
        row.rect.top-=dy;row.rect.bottom-=dy;
        row.offscreen=row.rect.bottom<=functionalTop||row.rect.top>=functionalBottom||
            (row.control==L"text"&&(row.rect.top<functionalTop||row.rect.bottom>functionalBottom));
    }
}

inline void NativePopup::PaintAiWeb(ID2D1DeviceContext *canvas)
{
    NativePaint p(canvas,app.graphics,dark);
    auto &t=p.theme;
    PaintPanelSurface(canvas);
    for(int index=0;index<static_cast<int>(rows.size());++index){
        auto const &row=rows[index];
        if(row.offscreen)continue;
        auto b=row.rect;
        bool clip=!functionalPinned.contains(row.id);
        if(clip)canvas->PushAxisAlignedClip({0,functionalTop,width,functionalBottom},D2D1_ANTIALIAS_MODE_ALIASED);
        if(materialPreview&&row.enabled&&index==hover&&row.id!=L"ai-custom-address")
            p.Fill(b,NativeContextStyle::Hover(dark),NativeMetrics::ControlRadius);
        if(row.id==L"ai-address"){
            p.Fill(b,t.SectionFilm(),NativeMetrics::ControlRadius);
            p.Icon(L"link",{b.left+9,b.top+8,b.left+25,b.top+24},t.MaterialMuted());
            p.Text(row.label,{b.left+31,b.top,b.right-8,b.bottom},NativePanelType::Body,t.Ink());
        }else if(row.id==L"ai-edit"||row.id==L"ai-pin"||row.id==L"ai-launch"){
            if(row.active)p.Fill(b,t.SectionFilm(),NativeMetrics::ControlRadius);
            p.Icon(row.detail,{b.left+7,b.top+7,b.right-7,b.bottom-7},t.Ink());
        }else if(row.id.starts_with(L"ai-site:")){
            if(row.active)p.Fill(b,t.SectionFilm(),NativeMetrics::ControlRadius);
            auto metadata=Data().GetNamedArray(L"rows").GetAt(index).GetObject();
            p.Icon(Str(metadata,L"glyph"),{b.left+8,b.top+10,b.left+28,b.top+30},t.Ink());
            p.Text(row.label,{b.left+36,b.top,b.right-32,b.top+21},NativePanelType::Body,t.Ink(),600);
            p.Text(row.detail,{b.left+36,b.top+19,b.right-32,b.bottom},NativePanelType::Caption,t.MaterialMuted());
            if(row.active)p.Icon(L"check",{b.right-24,b.top+11,b.right-8,b.top+27},t.Accent());
        }else if(row.id==L"ai-title"){
            p.Text(row.label,b,NativePanelType::Title,t.Ink(),600);
        }else if(row.id==L"ai-custom-address"){
            p.Text(row.label,{b.left,b.top,b.right,b.top+24},NativePanelType::Caption,t.MaterialMuted());
            PaintEdit(p,row);
        }else{
            if(row.id==L"ai-save"&&row.enabled)p.Fill(b,t.SectionFilm(),NativeMetrics::ControlRadius);
            p.Text(row.label,b,NativePanelType::Body,row.enabled||row.id==L"ai-error"?t.Ink():t.MaterialMuted(),500,
                row.id==L"ai-error"?DWRITE_TEXT_ALIGNMENT_LEADING:DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if(clip)canvas->PopAxisAlignedClip();
    }
}
