#pragma once
// Shared PopupRow rectangles are the paint, input and accessibility bounds.
inline void NativeMusicLine(NativePaint &p,std::wstring const &text,D2D1_RECT_F bounds,float size,D2D1_COLOR_F ink,int weight=400){
    p.Label(text,bounds,size,ink,weight);
}
inline D2D1_RECT_F NativeMusicExpandBounds(D2D1_RECT_F pencil){
    float edge=pencil.left-8,w=pencil.right-pencil.left;return {edge-w,pencil.top,edge,pencil.bottom};
}
inline float NativePopup::MusicWidth()const{
    float result=440.f;
    for(auto const &value:Data().GetNamedArray(L"rows",JsonArray{})){
        auto row=value.GetObject();if(Str(row,L"control")!=L"music-source"&&Str(row,L"control")!=L"music-app-source")continue;
        auto text=Str(row,L"title");if(text.empty())text=Str(row,L"label");
        com_ptr<IDWriteTextLayout> layout;
        check_hresult(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),
            app.graphics.Format(13,false,500),640,40,layout.put()));
        DWRITE_TEXT_METRICS metrics{};check_hresult(layout->GetMetrics(&metrics));
        result=std::max(result,metrics.widthIncludingTrailingWhitespace+192+2*NativePanelLayout::TextPadding);
    }
    return std::min(640.f,std::ceil(result));
}
inline void NativePopup::LayoutMusicPanel(){
    functionalFrames.clear();functionalSections.clear();functionalPinned.clear();
    functionalTop=58;functionalBottom=height-18;float y=functionalTop;
    for(auto &row:rows){row.offscreen=true;row.rect={};}
    for(size_t i=0;i<rows.size();++i){auto &r=rows[i];
        if(r.id==L"music-edit"||r.id==L"music-application-audio-expand"){
            r.rect=NativePanelLayout::HeaderAction(MaterialBounds());
            if(r.id==L"music-application-audio-expand")r.rect=NativeMusicExpandBounds(r.rect);
            r.offscreen=false;functionalPinned.insert(r.id);
        }
        if(r.control==L"music-source"||r.control==L"music-app-source"){
            float left=24,right=width-24;D2D1_RECT_F body{left,y,right,y+56};
            functionalFrames.push_back({body,r.id});r.rect={left+(r.control==L"music-app-source"?40.f:104.f),y,right-38,y+56};r.offscreen=false;
            for(size_t j=i+1;j<rows.size();++j){auto &button=rows[j];
                if(button.control!=L"music-play"&&button.control!=L"music-previous"&&button.control!=L"music-next"&&button.control!=L"music-pin")break;
                int slot=button.control==L"music-play"?0:button.control==L"music-previous"?1:2;
                float x=button.control==L"music-pin"?right-34:left+slot*34;
                button.rect={x,y+11,x+32,y+45};button.offscreen=false;
            }
            y+=64;
        }else if(r.id==L"music-empty"){r.rect={24,y,width-24,y+72};r.offscreen=false;y+=80;}
    }
    if(musicEditing){
        y+=14;
        auto place=[&](std::wstring_view id,D2D1_RECT_F rect){
            auto row=std::find_if(rows.begin(),rows.end(),[&](auto const &r){return r.id==id;});
            if(row!=rows.end()){row->rect=rect;row->offscreen=false;}
        };
        functionalFrames.push_back({{24,y,width-24,y+154},L"music-editor-text"});
        place(L"music-custom-text",{36,y+8,width-36,y+68});
        place(L"music-custom-fallback",{36,y+70,width-36,y+106});
        place(L"music-custom-always",{36,y+108,width-36,y+144});y+=166;
        functionalFrames.push_back({{24,y,width-24,y+148},L"music-editor-width"});
        place(L"music-custom-auto-width",{36,y+30,width-36,y+66});
        place(L"music-custom-text-limit",{36,y+70,width-36,y+104});
        place(L"music-custom-preview",{36,y+112,width-36,y+140});y+=160;
        functionalFrames.push_back({{24,y,width-24,y+68},L"music-editor-audio"});
        place(L"music-show-application-audio",{36,y+4,width-36,y+64});y+=76;
        for(auto &row:rows){
            if(row.id==L"music-custom-auto-width")row.value=musicAutoWidth?1:0;
            if(row.id==L"music-custom-text-limit")row.value=NativeMusicLayout::TextIndex(musicTextLimit)/7.0;
        }
    }
    functionalExtent=y-8;functionalOverflow=std::max(0.f,functionalExtent-functionalBottom);
    scroll=std::clamp(scroll,0,static_cast<int>(std::ceil(functionalOverflow/56)));
    float offset=std::min(scroll*56.f,functionalOverflow);
    for(auto &r:rows){if(r.offscreen||functionalPinned.contains(r.id))continue;r.rect.top-=offset;r.rect.bottom-=offset;r.offscreen=r.rect.bottom<=functionalTop||r.rect.top>=functionalBottom;}
    for(auto &f:functionalFrames){f.rect.top-=offset;f.rect.bottom-=offset;}
}
inline void NativeMusicPin(NativePaint &p,D2D1_RECT_F box,bool pinned){
    p.Icon(L"pin",NativePanelIcons::Bounds(box),pinned?p.theme.Accent():p.theme.Ink());
}
inline void NativePopup::PaintMusicPanel(ID2D1DeviceContext *c){
    NativePaint p(c,app.graphics,dark);auto &t=p.theme;
    PaintPanelSurface(c);
    auto pencil=NativePanelLayout::HeaderAction(MaterialBounds());float headingRight=pencil.left-8;
    if(std::any_of(rows.begin(),rows.end(),[](auto const &r){return r.id==L"music-application-audio-expand";}))headingRight=NativeMusicExpandBounds(pencil).left-8;
    p.PanelHeading(Ui(L"音乐",L"Music"),{24,20,std::max(24.f,headingRight),48});
    for(size_t i=0;i<rows.size();++i)if(auto const &row=rows[i];row.id==L"music-edit"){
        if(musicEditing)p.RegionFill(InteractionRegion(static_cast<int>(i)),t.Raised());
        p.Icon(L"edit",NativePanelIcons::Bounds(row.rect),musicEditing?t.Accent():t.Ink());
    }
    for(size_t i=0;i<rows.size();++i)if(auto const &row=rows[i];row.id==L"music-application-audio-expand"){
        if(row.active)p.RegionFill(InteractionRegion(static_cast<int>(i)),t.Raised());
        p.Icon(row.active?L"chevron-up":L"chevron-down",NativePanelIcons::Bounds(row.rect),row.active?t.Accent():t.Ink());
    }
    c->PushAxisAlignedClip({18,functionalTop,width-18,functionalBottom},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for(auto const &frame:functionalFrames){
        if(frame.rect.bottom<=functionalTop||frame.rect.top>=functionalBottom)continue;
        if(frame.label.starts_with(L"music-editor-")){
            p.Fill(frame.rect,t.SectionFilm(),NativeMetrics::PanelRadius);
            if(frame.label==L"music-editor-width"){
                p.Text(L"文本宽度",{frame.rect.left+12,frame.rect.top+4,frame.rect.right-100,frame.rect.top+26},12,t.Muted(),600);
                p.Text(L"上限 "+std::to_wstring(musicTextLimit)+L" 字",{frame.rect.right-100,frame.rect.top+4,frame.rect.right-12,frame.rect.top+26},12,t.Muted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        }
        auto r=std::find_if(rows.begin(),rows.end(),[&](auto const &v){return v.id==frame.label;});
        if(r!=rows.end()&&r->active){auto region=InteractionRegion(static_cast<int>(r-rows.begin()));region.bounds=frame.rect;p.RegionFill(region,t.Raised());}
        if(musicDragging&&frame.label==musicDropTarget){
            auto source=std::find_if(rows.begin(),rows.end(),[&](auto const &v){return v.id==musicPress;});
            float y=source<r?frame.rect.bottom+4:frame.rect.top-4;
            auto ink=t.Ink();ink.a=.45f;p.Line(frame.rect.left+8,y,frame.rect.right-8,y,ink,2);
        }
    }
    for(size_t i=0;i<rows.size();++i){auto const &r=rows[i];if(r.offscreen)continue;auto rect=r.rect;
        auto ink=r.enabled?t.Ink():t.Muted();if(!r.enabled)ink.a=.4f;
        if(r.id==L"music-edit"||r.id==L"music-application-audio-expand")continue;
        if(r.id==L"music-custom-text"){
            p.Text(r.label,{rect.left,rect.top,rect.right,rect.top+20},12,t.Muted());
            PaintEdit(p,r,NativeMetrics::ControlRadius);
            auto field=edits.find(r.id);
            if(resizePainting||field==edits.end()||!IsWindowVisible(field->second)){
                std::wstring text=Str(Data(),L"musicCustomText");
                if(field!=edits.end()){
                    text.resize(GetWindowTextLengthW(field->second)+1);
                    text.resize(GetWindowTextW(field->second,text.data(),static_cast<int>(text.size())));
                }
                auto slot=EditSlot(r);slot.left+=8;slot.right-=8;
                p.Text(text,slot,13,t.Ink());
            }
        }else if(r.id==L"music-show-application-audio"){
            PaintLabelToggle(p,r,rect,true,400);
        }else if(r.id==L"music-custom-auto-width"){
            auto control=r;control.value=musicAutoWidth?1:0;
            PaintLabelToggle(p,control,rect,false,400);
        }else if(r.id==L"music-custom-text-limit"){
            auto control=r;control.value=NativeMusicLayout::TextIndex(musicTextLimit)/7.0;
            // Reuse the retained rail/thumb and the settings slider's step spring.
            rangeVisuals[r.id].stepped=true;rangeVisuals[r.id].stepInk=t.Muted();PaintRange(p,control);
            auto track=RangeTrack(r);float cy=(track.top+track.bottom)/2;
            for(int step=0;step<8;++step){float x=NativeSlider::Position(track,step/7.f);if(std::abs(step-control.value*7)>0.1f)p.Fill({x-1.4f,cy-1.4f,x+1.4f,cy+1.4f},t.Muted(),1.4f);}
        }else if(r.id==L"music-custom-preview"){
            p.Text(L"预览",{rect.left,rect.top,rect.left+34,rect.bottom},12,t.Muted());
            auto parts=Data().GetNamedArray(L"musicPreviewParts",JsonArray{});std::wstring text;
            for(uint32_t part=0;part<std::min<uint32_t>(parts.Size(),musicTextLimit);++part)text+=parts.GetAt(part).GetString();
            if(parts.Size()>static_cast<uint32_t>(musicTextLimit))text+=L"…";
            if(parts.Size()==0){text=Str(Data(),L"musicPreviewText");if(text.empty())text=L"暂无播放源";}
            JsonObject item;Put(item,L"musicDisplayText",text);Put(item,L"musicTextLimit",double(musicTextLimit));
            item.Insert(L"musicAutoWidth",JsonValue::CreateBooleanValue(musicAutoWidth));item.Insert(L"musicWidthConfigured",JsonValue::CreateBooleanValue(musicWidthConfigured));
            auto measure=[&](auto const &s,float size){return NativeCardTextWidth(p,s,size,500);};
            float preview=std::min(rect.right-rect.left-40,NativeMusicLayout::Width(item,13,measure));
            D2D1_RECT_F box{rect.left+40,rect.top,rect.left+40+std::max(1.f,preview),rect.bottom};
            p.Fill(box,t.Raised(),NativeMetrics::ControlRadius);
            auto bounds=NativePanelLayout::Content(box);
            auto layout=p.CardTextLayout(text,bounds,13,500,DWRITE_TEXT_ALIGNMENT_LEADING,0,false,1);
            c->DrawTextLayout(p.CardTextOrigin(layout.get(),bounds),layout.get(),p.Color(t.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }else if(r.control==L"music-setting"){
            bool option=r.id==L"music-custom-fallback"||r.id==L"music-custom-always";
            bool selected=option&&(musicAlways==(r.id==L"music-custom-always"));
            if(selected)p.RegionFill(InteractionRegion(static_cast<int>(i)),t.Raised());
            auto color=t.Ink();
            float left=rect.left;
            if(option){
                p.Icon(selected?L"check":L"circle",{left+10,rect.top+10,left+26,rect.top+26},selected?t.Accent():t.Muted());left+=36;
            }
            p.Text(r.label,{left,rect.top,rect.right-NativePanelLayout::TextPadding,rect.bottom},13,color,400,option?DWRITE_TEXT_ALIGNMENT_LEADING:DWRITE_TEXT_ALIGNMENT_CENTER);
        }else if(r.control==L"music-source"||r.control==L"music-app-source"){
            if(r.control==L"music-app-source")p.Icon(L"volume-2",{rect.left-30,rect.top+19,rect.left-12,rect.top+37},t.Muted());
            auto content=NativePanelLayout::Content(rect);
            auto format=app.graphics.Format(NativePanelType::Body,false,500);com_ptr<IDWriteTextLayout> text;
            check_hresult(app.graphics.text->CreateTextLayout(r.label.c_str(),static_cast<UINT32>(r.label.size()),format,std::max(1.f,content.right-content.left),26,text.put()));
            text->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);text->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};com_ptr<IDWriteInlineObject> ellipsis;app.graphics.text->CreateEllipsisTrimmingSign(format,ellipsis.put());text->SetTrimming(&trim,ellipsis.get());
            c->DrawTextLayout({content.left,content.top},text.get(),p.Color(t.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            p.Text(r.detail,{content.left,content.top+24,content.right,content.bottom},NativePanelType::Caption,t.Muted());
        }else if(r.control==L"music-pin")NativeMusicPin(p,rect,r.active);
        else if(r.control.starts_with(L"music-")){
            auto item=Data().GetNamedArray(L"rows").GetAt(static_cast<uint32_t>(i)).GetObject();
            auto icon=r.control==L"music-play"?(Bool(item,L"playing")?L"pause":L"play"):r.control==L"music-previous"?L"track-previous":L"track-next";
            float cx=(rect.left+rect.right)/2,cy=(rect.top+rect.bottom)/2;p.Icon(icon,{cx-8,cy-8,cx+8,cy+8},ink);
        }else{p.Text(r.label,{rect.left,rect.top,rect.right,rect.top+32},NativePanelType::Title,t.Ink());p.Text(r.detail,{rect.left,rect.top+34,rect.right,rect.bottom},NativePanelType::Body,t.Muted());}
    }
    c->PopAxisAlignedClip();
    if(functionalOverflow>0){float vh=functionalBottom-functionalTop,h=std::max(24.f,vh*vh/(vh+functionalOverflow));float y=functionalTop+(vh-h)*std::min(scroll*56.f,functionalOverflow)/functionalOverflow;auto ink=t.Muted();ink.a=.35f;p.Fill({width-16,y,width-13,y+h},ink,2);}
}
inline std::wstring NativePopup::MusicText()const{
    auto input=edits.find(L"music-custom-text");if(input==edits.end())return Str(Data(),L"musicCustomText");
    std::wstring text(std::min(1024,GetWindowTextLengthW(input->second))+1,L'\0');
    text.resize(GetWindowTextW(input->second,text.data(),static_cast<int>(text.size())));return text;
}
inline void NativePopup::ScheduleMusicSave(bool immediate){
    if(!MusicView()||!musicEditing||app.stopping)return;
    auto input=edits.find(L"music-custom-text");
    if(input!=edits.end()&&composingInputs.contains(input->second))return;
    musicDirty=MusicText()!=musicSubmittedText||musicAlways!=musicSubmittedAlways||musicTextLimit!=musicSubmittedLimit||musicAutoWidth!=musicSubmittedAuto||musicWidthConfigured!=musicSubmittedWidth;
    if(hwnd)KillTimer(hwnd,MusicSaveTimer);
    if(musicDirty&&(immediate||!hwnd||!SetTimer(hwnd,MusicSaveTimer,280,nullptr)))FlushMusicSave();
}
inline void NativePopup::FlushMusicSave(){
    if(hwnd)KillTimer(hwnd,MusicSaveTimer);
    if(!MusicView()||!musicDirty||app.stopping)return;
    auto input=edits.find(L"music-custom-text");if(input!=edits.end()&&composingInputs.contains(input->second))return;
    auto row=std::find_if(rows.begin(),rows.end(),[](auto const &r){return r.id==L"music-custom-text";});
    if(row==rows.end())return;
    musicSubmittedText=MusicText();musicSubmittedAlways=musicAlways;musicSubmittedLimit=musicTextLimit;musicSubmittedAuto=musicAutoWidth;musicSubmittedWidth=musicWidthConfigured;musicDirty=false;Command(*row);
}
inline bool NativePopup::MusicAction(PopupRow const &row){
    if(row.id==L"music-application-audio-expand"){
        FlushMusicSave();Command(row,row.active?0:1);return true;
    }
    if(row.id==L"music-edit"){
        FlushMusicSave();musicEditing=!musicEditing;focus=hover=-1;
        RelayoutDisclosure();return true;
    }
    if(!musicEditing||!row.id.starts_with(L"music-custom-"))return false;
    if(row.id==L"music-custom-text"){
        if(auto input=edits.find(row.id);input!=edits.end())SetFocus(input->second);
    }else if(row.id==L"music-custom-auto-width"){
        musicAutoWidth=!musicAutoWidth;musicWidthConfigured=true;ScheduleMusicSave(true);
    }else if(row.id==L"music-custom-fallback"||row.id==L"music-custom-always"){
        musicAlways=row.id==L"music-custom-always";ScheduleMusicSave(true);
    }
    Draw();return true;
}
inline void NativePopup::MusicReorder(std::wstring const &from,std::wstring const &to){
    if(from.empty()||to.empty()||from==to)return;
    auto source=std::find_if(rows.begin(),rows.end(),[&](auto const &row){return row.id==from;});
    if(source==rows.end()||source->active)return;
    JsonObject result,request;Put(result,L"action",std::wstring(L"native-command"));Put(result,L"id",from);Put(result,L"destination",to);
    Put(request,L"op",std::wstring(L"popup-command"));Put(request,L"token",token);request.Insert(L"result",result);app.Request(request);
}
inline bool NativePopup::MusicPointer(UINT message,WPARAM w,LPARAM l){
    if(!MusicView())return false;
    if(MusicWidthPointer(message,w,l))return true;
    if(message==WM_CAPTURECHANGED){
        bool marked=!musicDropTarget.empty();
        musicPress.clear();musicDropTarget.clear();musicDragging=false;
        if(marked)Draw();
        return false;
    }
    if(message==WM_KEYDOWN&&w==VK_ESCAPE&&!musicPress.empty()){
        musicPress.clear();musicDropTarget.clear();musicDragging=false;
        if(GetCapture()==hwnd)ReleaseCapture();
        Draw();return true;
    }
    float x=GET_X_LPARAM(l)*96/dpi,y=GET_Y_LPARAM(l)*96/dpi;
    if(message==WM_LBUTTONDOWN){
        int index=Hit(x,y);
        if(index<0||rows[index].control!=L"music-source")return false;
        musicPress=rows[index].id;musicPressPoint={x,y};musicDragging=false;focus=index;
        SetCapture(hwnd);return true;
    }
    if(message==WM_MOUSEMOVE&&!musicPress.empty()){
        musicDragging|=std::hypot(x-musicPressPoint.x,y-musicPressPoint.y)>5;
        if(musicDragging){
            auto source=std::find_if(rows.begin(),rows.end(),[&](auto const &row){return row.id==musicPress;});
            float closest=FLT_MAX;std::wstring next;
            if(source!=rows.end()&&!source->active)for(auto const &r:rows)if(r.control==L"music-source"&&!r.offscreen){
                float distance=std::abs((r.rect.top+r.rect.bottom)/2-(y-contentY));
                if(distance<closest){closest=distance;next=r.id;}
            }
            if(next!=musicDropTarget){musicDropTarget=next;Draw();}
        }
        return true;
    }
    if(message==WM_LBUTTONUP){
        int index=Hit(x,y);
        bool title=index>=0&&rows[index].control==L"music-source";
        if(musicPress.empty())return title;
        auto from=std::exchange(musicPress,L""),to=std::exchange(musicDropTarget,L"");
        bool dragged=std::exchange(musicDragging,false)||std::hypot(x-musicPressPoint.x,y-musicPressPoint.y)>5;
        if(GetCapture()==hwnd)ReleaseCapture();
        if(dragged){
            if(x>=contentX&&x<=contentX+width&&y>=contentY+functionalTop&&y<=contentY+functionalBottom)MusicReorder(from,to);
        }else if(title&&rows[index].id==from)Activate(index);
        Draw();return true;
    }
    return false;
}

inline void NativePopup::SetMusicLimit(int index){
    int count=NativeMusicLayout::TextStops[std::clamp(index,0,7)];if(count==musicTextLimit)return;
    musicTextLimit=count;musicWidthConfigured=true;
    for(auto &row:rows)if(row.id==L"music-custom-text-limit")row.value=NativeMusicLayout::TextIndex(count)/7.0;
    ScheduleMusicSave();Draw();
}
inline bool NativePopup::MusicWidthPointer(UINT message,WPARAM w,LPARAM l){
    if(!musicEditing)return false;
    auto row=std::find_if(rows.begin(),rows.end(),[](auto const &r){return r.id==L"music-custom-text-limit";});
    if(row==rows.end())return false;
    if(musicWidthHeld&&(message==WM_CANCELMODE||message==WM_CAPTURECHANGED||message==WM_DPICHANGED||message==WM_KILLFOCUS||message==WM_KEYDOWN&&w==VK_ESCAPE)){
        bool escape=message==WM_KEYDOWN;musicWidthHeld=false;
        if(escape)SetMusicLimit(NativeMusicLayout::TextIndex(musicWidthStart));
        if(hwnd&&GetCapture()==hwnd)ReleaseCapture();ScheduleMusicSave(true);Draw();return escape;
    }
    int at=static_cast<int>(row-rows.begin());
    if(message==WM_KEYDOWN&&focus==at&&(w==VK_LEFT||w==VK_RIGHT||w==VK_HOME||w==VK_END)){
        SetMusicLimit(w==VK_HOME?0:w==VK_END?7:NativeMusicLayout::TextIndex(musicTextLimit)+(w==VK_RIGHT?1:-1));ScheduleMusicSave(true);return true;
    }
    if(message!=WM_LBUTTONDOWN&&message!=WM_MOUSEMOVE&&message!=WM_LBUTTONUP&&message!=WM_MOUSEWHEEL)return false;
    POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};if(message==WM_MOUSEWHEEL&&hwnd)ScreenToClient(hwnd,&point);
    float x=point.x*96/dpi,y=point.y*96/dpi;bool hit=Hit(x,y)==at;
    if(message==WM_MOUSEWHEEL){
        if(!hit)return false;musicWheel+=GET_WHEEL_DELTA_WPARAM(w);int steps=musicWheel/WHEEL_DELTA;musicWheel%=WHEEL_DELTA;
        if(steps){SetMusicLimit(NativeMusicLayout::TextIndex(musicTextLimit)+steps);ScheduleMusicSave(true);}return true;
    }
    if(message==WM_LBUTTONDOWN){if(!hit)return false;musicWidthHeld=true;musicWidthStart=musicTextLimit;focus=at;if(hwnd)SetCapture(hwnd);}
    else if(!musicWidthHeld)return false;
    auto track=RangeTrack(*row);SetMusicLimit(static_cast<int>(std::round(NativeSlider::Fraction(track,x-contentX)*7)));
    if(message==WM_LBUTTONUP){musicWidthHeld=false;if(hwnd&&GetCapture()==hwnd)ReleaseCapture();ScheduleMusicSave(true);}
    UpdateRangeVisual(*row);if(message!=WM_MOUSEMOVE)Draw();return true;
}
