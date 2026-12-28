#pragma once
#include "native-center-panels.h"
#include "native-music-panel.h"
// preview70 functional organization on the current native rows/commands. Every
// live action retains its authenticated id; rectangles are shared by UIA/input.
inline void NativePopup::LayoutFunctionalPanel()
{
    if(MusicView()){LayoutMusicPanel();return;}
    if(CenterPanel()){LayoutCenterPanel();return;}
    functionalFrames.clear();functionalSections.clear();functionalPinned.clear();
    bool power=PowerView(),bluetooth=kind==L"@magic/bluetooth-popup",network=kind==L"@magic/network-popup",audioTargets=Bool(Data(),L"nativeApplicationAudioTargets"),media=kind==L"@magic/media-popup"&&!audioTargets;
    float inset=power||media||network?24.f:22.f,left=inset,right=width-inset,y=58;functionalTop=58;functionalBottom=height-66;
    auto place=[&](PopupRow &r,D2D1_RECT_F rect,bool pin=false){r.rect=rect;r.offscreen=false;if(pin)functionalPinned.insert(r.id);};
    auto section=[&](std::wstring label){functionalSections.push_back({{left,y,right,y+24},label});y+=28;};
    auto footer=[&](PopupRow &r){place(r,{left,height-52,right,height-18},true);};
    auto flow=[&](PopupRow &r,float h){place(r,{left+8,y,right-8,y+h});y+=h+8;};
    // Radio controls belong to their own panel, not a duplicated Wi-Fi/BT pair.
    for(auto &r:rows)if(NativeConnectionRow(r)){
        bool bt=r.id.find(L"Bluetooth")!=r.id.npos||r.id==L"bluetooth"||r.label.find(L"蓝牙")!=r.label.npos;
        if((bluetooth&&!bt)||(network&&bt)){r.offscreen=true;r.enabled=false;place(r,{-100,-100,-90,-90},true);r.offscreen=true;continue;}
        if(bluetooth||network){place(r,{right-40,22,right,45},true);}
    }
    if(DisplayView()||audioTargets){
        if(audioTargets)functionalBottom=height-18;
        for(auto &r:rows){
            if(r.id==L"display-back"){footer(r);continue;}
            float rowHeight=r.control==L"range"?78.f:r.control==L"toggle"?56.f:40.f;
            if(audioTargets)rowHeight=std::max(rowHeight,34+NativeNoticeHeight(app.graphics,r.detail,std::max(1.f,right-left-16-(r.control==L"toggle"?56.f:0.f)),NativePanelType::Caption)+8);
            flow(r,rowHeight);
        }
    }else if(power){
        // Group only existing rows; no new power actions or duplicate state.
        functionalBottom=height-18;float modeTop=-1;
        auto closeModes=[&](){if(modeTop>=0){functionalFrames.push_back({{left,modeTop,right,y+7},L""});y+=15;modeTop=-1;}};
        for(auto &r:rows){
            if(r.id==L"power-refresh"){place(r,{right-28,21,right,49},true);continue;}
            if(r.id==L"quick-back"||r.id==L"system-power"){place(r,{-100,-100,-90,-90},true);r.offscreen=true;r.enabled=false;continue;}
            bool mode=r.id==L"power-mode"||r.id==L"saver"||r.id==L"honor-mode";
            if(mode){if(modeTop<0){modeTop=y;functionalSections.push_back({{left,y+5,right,y+29},Ui(L"电源模式",L"Power modes")});y+=30;}place(r,{left,y,right,y+32});y+=32;continue;}
            closeModes();
            if(r.id==L"power-status"){place(r,{left,y+8,right,y+82});functionalFrames.push_back({{left,y,right,y+92},L""});y+=100;continue;}
            if(r.id.rfind(L"battery:",0)==0){place(r,{left,y+4,right,y+62});functionalFrames.push_back({{left,y,right,y+66},L""});y+=74;continue;}
            if(r.id==L"honor-manager"){place(r,{left,y,right,y+32});functionalFrames.push_back({r.rect,L""});y+=40;continue;}
            flow(r,38);
        }closeModes();
    }else if(bluetooth){
        // The approved list design keeps actions behind a device disclosure.
        // Move complete blocks: never detach an authenticated action from its device.
        std::vector<std::vector<PopupRow>> groups[3];std::vector<PopupRow> other;
        for(size_t i=0;i<rows.size();){
            if(rows[i].id.rfind(L"device:",0)!=0){other.push_back(rows[i++]);continue;}
            int group=rows[i].detail==L"已连接"?0:rows[i].detail==L"已配对"?1:2;
            std::vector<PopupRow> block;block.push_back(rows[i++]);
            while(i<rows.size()&&(rows[i].id.rfind(L"connect:",0)==0||rows[i].id.rfind(L"disconnect:",0)==0||rows[i].id.rfind(L"pair:",0)==0||rows[i].id.rfind(L"forget:",0)==0))block.push_back(rows[i++]);
            groups[group].push_back(std::move(block));
        }
        rows=std::move(other);
        for(auto &group:groups)for(auto &block:group)for(auto &r:block)rows.push_back(std::move(r));
        for(auto &r:rows)if(r.id==L"bt-settings"){r.label=Ui(L"蓝牙偏好设置",L"Bluetooth preferences");footer(r);}
        functionalTop=94;functionalBottom=height-NativePanelLayout::BluetoothFooter;y=94;
        for(auto &r:rows){
            if(r.id==L"bt-find"){r.label=Ui(L"查找新设备",L"Find new devices");place(r,{left,height-88,right,height-58},true);}
            else if(r.id==L"bt-discover"){r.label=Ui(L"刷新设备",L"Refresh devices");place(r,{right-24,65,right,89},true);}
        }
        bool expanded=false;int action=0;
        for(auto &r:rows){
            if(NativeConnectionRow(r)||r.id==L"bt-settings"||r.id==L"bt-discover"||r.id==L"bt-find"||r.action==L"bt-refresh")continue;
            if(r.id.starts_with(L"device:")){
                expanded=r.id==bluetoothExpanded;action=0;r.enabled=true;r.control=L"button";r.active=expanded;
                place(r,{left,y,right,y+38.5f});y+=40;continue;
            }
            bool button=r.id.starts_with(L"connect:")||r.id.starts_with(L"disconnect:")||r.id.starts_with(L"pair:")||r.id.starts_with(L"forget:");
            if(button){
                if(!expanded){place(r,{-100,-100,-90,-90});r.offscreen=true;r.enabled=false;continue;}
                float bw=(right-left-6)/2;if(action&&action%2==0)y+=36;
                float x=left+(action%2)*(bw+6);place(r,{x,y,x+bw,y+28});++action;
                auto i=static_cast<size_t>(&r-rows.data());bool next=i+1<rows.size()&&(rows[i+1].id.starts_with(L"connect:")||rows[i+1].id.starts_with(L"disconnect:")||rows[i+1].id.starts_with(L"pair:")||rows[i+1].id.starts_with(L"forget:"));
                if(!next)y+=36;continue;
            }
            flow(r,r.control==L"text"||r.control==L"password"?64:34);
        }
    }else if(network){
        functionalTop=94;functionalBottom=height-NativePanelLayout::NetworkFooter;y=94;
        std::map<std::wstring,JsonObject> metadata;for(auto const &value:Data().GetNamedArray(L"rows",JsonArray{})){auto row=value.GetObject();metadata.try_emplace(Str(row,L"id"),row);}
        auto metaFor=[&](std::wstring const &id){auto found=metadata.find(id);return found==metadata.end()?JsonObject{}:found->second;};
        std::vector<PopupRow> ordered;
        for(auto const &r:rows)if(!Str(metaFor(r.id),L"networkGroup").empty()&&r.id.starts_with(L"wifi-group:")){
            auto valid=[&](std::wstring const &target){return std::any_of(rows.begin(),rows.end(),[&](auto const &action){auto meta=metaFor(action.id);return Str(meta,L"networkGroup")==r.id&&Str(meta,L"networkTarget")==target;});};
            if(!networkTargets.contains(r.id)||!valid(networkTargets[r.id]))networkTargets[r.id]=Str(metaFor(r.id),L"networkPreferred");
            ordered.push_back(r);for(auto const &action:rows)if(action.id!=r.id&&Str(metaFor(action.id),L"networkGroup")==r.id&&Bool(metaFor(action.id),L"networkChoice"))ordered.push_back(action);
            for(auto const &action:rows)if(action.id!=r.id&&Str(metaFor(action.id),L"networkGroup")==r.id&&!Bool(metaFor(action.id),L"networkChoice"))ordered.push_back(action);
        }
        for(auto const &r:rows)if(Str(metaFor(r.id),L"networkGroup").empty())ordered.push_back(r);
        rows=std::move(ordered);std::map<std::wstring,int> actionCounts;
        for(auto const &r:rows){auto meta=metaFor(r.id);auto group=Str(meta,L"networkGroup");if(!group.empty()&&!r.id.starts_with(L"wifi-group:")&&!Bool(meta,L"networkChoice")&&Str(meta,L"networkTarget")==networkTargets[group])++actionCounts[group];}
        bool radio=false,scan=false,groupSeen=false;int actionIndex=0;float blockBottom=y;
        for(auto &r:rows){
            if(r.control==L"password-reveal")continue;
            if(NativeConnectionRow(r)){if(!radio){place(r,{right-40,22,right,45},true);radio=true;}else{place(r,{-100,-100,-90,-90},true);r.offscreen=true;}continue;}
            if(r.id.starts_with(L"adapter:")){place(r,{-100,-100,-90,-90},true);r.offscreen=true;continue;}
            if(r.id==L"network-settings"){footer(r);continue;}
            if(r.id.starts_with(L"scan:")){if(!scan){place(r,{right-24,65,right,89},true);scan=true;}else{place(r,{-100,-100,-90,-90},true);r.offscreen=true;}continue;}
            if(r.id.starts_with(L"wifi-group:")){
                if(groupSeen){float next=std::max(y,blockBottom+14);float line=(blockBottom+next)/2;functionalSections.push_back({{left,line,right,line+1},L""});y=next;}
                groupSeen=true;r.enabled=true;r.active=r.id==networkExpanded;actionIndex=0;place(r,{left,y,right,y+38.5f});blockBottom=r.rect.bottom;y+=r.active?38.5f+NativePanelLayout::ActionGap:40.f;continue;
            }
            auto group=Str(metaFor(r.id),L"networkGroup");
            if(!group.empty()&&group!=networkExpanded){place(r,{-100,-100,-90,-90});r.offscreen=true;continue;}
            if(!group.empty()){
                auto meta=metaFor(r.id);
                if(Bool(meta,L"networkChoice")){r.enabled=true;r.active=Str(meta,L"networkTarget")==networkTargets[group];place(r,{left+8,y,right-8,y+28});blockBottom=r.rect.bottom;y+=32;continue;}
                if(Str(meta,L"networkTarget")!=networkTargets[group]){place(r,{-100,-100,-90,-90});r.offscreen=true;continue;}
                int count=std::max(1,actionCounts[group]);float gap=NativePanelLayout::ActionGap,w=(right-left-gap*(count-1))/count,x=left+actionIndex*(w+gap);
                place(r,{x,y,x+w,y+30});blockBottom=r.rect.bottom;if(++actionIndex==count)y+=30+NativePanelLayout::ActionGap;continue;
            }
            flow(r,r.control==L"text"||r.control==L"password"?72:30);
        }
    }else if(media){
        auto divider=[&](){functionalSections.push_back({{left,y,right,y+1},L""});y+=12;};
        // Every offered command survives; secondary volume controls are disclosed
        // as one local group instead of filling the initial view with cards.
        for(auto &r:rows){r.offscreen=true;r.rect={-100,-100,-90,-90};}
        PopupRow *master=nullptr;
        for(auto &r:rows)if(r.id.starts_with(L"volume:")&&r.id!=L"volume:microphone"){place(r,{left,y,right,y+40});master=&r;y+=48;break;}
        if(master)for(auto &r:rows)if(r.id==L"mute:"+master->id.substr(7))place(r,{left,y-42,left+28,y-14});
        divider();
        section(Ui(L"输出",L"Output"));
        for(auto &r:rows)if(r.id.starts_with(L"default:")){
            float h=std::clamp(NativeNoticeHeight(app.graphics,r.label,right-left-50,NativePanelType::Body)+10,36.f,54.f);place(r,{left,y,right,y+h});y+=h+4;
        }
        divider();
        bool advanced=std::any_of(rows.begin(),rows.end(),[](auto const&r){return r.id==L"volume:microphone"||r.id.starts_with(L"session:");});
        if(advanced){
            PopupRow disclosure;disclosure.key=disclosure.id=L"@layout:audio-advanced";disclosure.action=L"audio-advanced";disclosure.label=Ui(L"系统声音",L"System sound");disclosure.active=audioAdvanced;place(disclosure,{left,y,right,y+36});rows.push_back(disclosure);y+=44;
            if(audioAdvanced){
                for(auto &r:rows)if(r.id==L"volume:microphone"||r.id.starts_with(L"session:")){
                    place(r,{left,y,right,y+66});y+=72;
                    auto mute=r.id.starts_with(L"session:")?L"mute:"+r.id:L"mute:microphone";
                    for(auto &m:rows)if(m.id==mute)place(m,{left+2,r.rect.bottom-32,left+32,r.rect.bottom-4});
                }
            }
            if(std::none_of(rows.begin(),rows.end(),[](auto const&r){return r.id.starts_with(L"track:");}))divider();
        }
        int transport=0;bool playing=false;
        for(auto &r:rows){
            if(r.id.find(L"settings")!=r.id.npos){r.label=Ui(L"声音偏好设置",L"Sound preferences");footer(r);continue;}
            if(r.id.starts_with(L"track:")){if(!playing){divider();section(Ui(L"正在播放",L"Now playing"));playing=true;}flow(r,50);transport=0;continue;}
            if(r.id.starts_with(L"player:")){float bw=(right-left-16)/3,x=left+(transport%3)*(bw+8);place(r,{x,y,x+bw,y+30});if(++transport%3==0)y+=38;continue;}
            if(!r.offscreen||r.id.starts_with(L"default:")||r.id.starts_with(L"volume:")||r.id.starts_with(L"mute:")||r.id.starts_with(L"session:"))continue;
            flow(r,38);
        }
        // Preferences own the pinned footer separator. Remove an otherwise
        // empty trailing section so a plain sound list cannot show two rules.
        if(!functionalSections.empty()&&functionalSections.back().label.empty()&&std::abs(y-functionalSections.back().rect.top-12)<.01f){y=functionalSections.back().rect.top;functionalSections.pop_back();}
    }else{
        // Notifications: mode header, grouped notification/action cards, clear footer.
        float cardTop=-1;int action=0;auto close=[&](){if(cardTop>=0){functionalFrames.push_back({{left,cardTop,right,y-4},L""});y+=8;cardTop=-1;}};
        D2D1_RECT_F notification{};
        for(auto &r:rows){
            if(r.id==L"focus"){place(r,{left,58,right,92},true);functionalTop=104;y=104;continue;}
            if(r.id==L"clear"){close();footer(r);continue;}
            if(r.id.rfind(L"notification:",0)==0){close();cardTop=y;flow(r,92);notification=r.rect;action=0;continue;}
            if(r.id.rfind(L"dismiss:",0)==0&&notification.right){place(r,{notification.right-26,notification.top+4,notification.right-2,notification.top+28});continue;}
            if(r.id.rfind(L"action:",0)==0){flow(r,30);++action;continue;}
            flow(r,r.control==L"text"||r.control==L"password"?64:38);
        }close();
    }
    functionalExtent=std::max(functionalTop,y-8);
    if(media)for(auto const &r:rows)if(!r.offscreen&&!functionalPinned.contains(r.id))functionalExtent=std::max(functionalExtent,r.rect.bottom);
    if(bluetooth){for(auto const&r:rows)if(!r.offscreen&&!functionalPinned.contains(r.id))functionalExtent=std::max(functionalExtent,r.rect.bottom);functionalExtent+=NativePanelLayout::ActionGap;}
    if(network){for(auto const&r:rows)if(!r.offscreen&&!functionalPinned.contains(r.id))functionalExtent=std::max(functionalExtent,r.rect.bottom);functionalExtent+=4;}
    functionalOverflow=std::max(0.f,functionalExtent-functionalBottom);int maximum=static_cast<int>(std::ceil(functionalOverflow/56));scroll=std::clamp(scroll,0,maximum);float offset=std::min(scroll*56.f,functionalOverflow);
    for(auto &r:rows)if(!functionalPinned.contains(r.id)){r.rect.top-=offset;r.rect.bottom-=offset;r.offscreen=r.rect.bottom<=functionalTop||r.rect.top>=functionalBottom;}
    for(auto &v:functionalFrames){v.rect.top-=offset;v.rect.bottom-=offset;}
    for(auto &v:functionalSections){v.rect.top-=offset;v.rect.bottom-=offset;}
    for(auto &r:rows)if(r.control==L"password-reveal")for(auto const &field:rows)if(field.id==r.handle){
        r.rect={field.rect.right-34,field.rect.top+25,field.rect.right-4,field.rect.top+53};r.offscreen=field.offscreen;r.active=revealedInputs.contains(field.id);
        r.label=Ui(r.active?L"隐藏密码":L"显示密码",r.active?L"Hide password":L"Show password");break;
    }
}
inline void NativePopup::PaintFunctionalPanel(ID2D1DeviceContext *c)
{
    if(MusicView()){PaintMusicPanel(c);return;}
    if(CenterPanel()){PaintCenterPanel(c);return;}
    NativePaint p(c,app.graphics,dark);auto &t=p.theme;
    PaintPanelSurface(c);
    bool power=PowerView(),bt=kind==L"@magic/bluetooth-popup",wifi=kind==L"@magic/network-popup",audioTargets=Bool(Data(),L"nativeApplicationAudioTargets"),media=kind==L"@magic/media-popup"&&!audioTargets;
    p.PanelHeading(power?Ui(L"电量与性能",L"Battery & performance"):media?Ui(L"声音",L"Sound"):audioTargets?Str(Data(),L"title"):caption,{power||media||wifi?24.f:22.f,20,std::max(power||media||wifi?24.f:22.f,width-(power?84:72)),48});
    auto icon=[&](std::wstring const &name,D2D1_RECT_F rect,D2D1_COLOR_F ink){p.Icon(NativePanelIcons::Key(name),NativePanelIcons::Bounds(rect),ink);};
    auto paint=[&](int index){auto const &r=rows[index];if(r.offscreen)return;auto rect=r.rect;
        if(NativeConnectionRow(r)){PaintToggle(p,r,rect,true);return;}
        if(DividerPanel())PaintDividerFeedback(p,index);
        auto ink=r.enabled||r.control==L"label"?t.Ink():t.MaterialMuted();
        if(audioTargets){
            if(r.control==L"toggle")PaintLabelToggle(p,r,rect);
            else{auto content=NativePanelLayout::Content(rect);float mid=std::min(content.bottom,content.top+26);p.Label(r.label,{content.left,content.top,content.right,mid},NativePanelType::Body,ink,500);p.Label(r.detail,{content.left,mid,content.right,content.bottom},NativePanelType::Caption,t.MaterialMuted(),400,true);}return;
        }
        if(DisplayView()&&r.control==L"toggle"){PaintLabelToggle(p,r,rect);return;}
        if(r.id==L"focus"){
            auto label=r.label;if(label.find(L"PriorityOnly")!=label.npos)label=Ui(L"勿扰模式 · 仅优先通知",L"Do not disturb · Priority only");
            else if(label.find(L"AlarmsOnly")!=label.npos)label=Ui(L"勿扰模式 · 仅闹钟",L"Do not disturb · Alarms only");
            else if(label.find(L"All")!=label.npos)label=Ui(L"勿扰模式 · 已关闭",L"Do not disturb · Off");p.Fill(rect,t.SectionFilm(),6);p.Text(label,rect,NativePanelType::Body,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);return;
        }
        if(r.id==L"power-refresh"){p.Icon(L"refresh",{rect.left+6,rect.top+6,rect.right-6,rect.bottom-6},t.MaterialMuted());return;}
        if(r.id==L"system-power"){p.Icon(L"power",{rect.left+8,rect.top+8,rect.right-8,rect.bottom-8},ink);return;}
        if(r.id==L"power-status"){
            auto meta=NativeCenterMetadata(*this,r.id);double percent=Num(meta,L"batteryPercent",r.label.find(L'%')==r.label.npos?-1:_wtof(r.label.c_str()));
            bool charging=Bool(meta,L"acConnected",r.detail.find(L"电源")!=r.detail.npos);float cy=rect.top+26;
            p.Icon(L"battery",{rect.left+6,cy-8,rect.left+22,cy+8},t.Ink());
            p.Text(percent<0?L"—":std::to_wstring(static_cast<int>(percent))+L"%",{rect.left+36,rect.top,rect.right-76,rect.top+50},NativePanelType::Hero,t.Ink(),700);
            p.Text(r.detail,{rect.right-94,rect.top+4,rect.right,rect.top+36},NativePanelType::Caption,t.Ink(),600,DWRITE_TEXT_ALIGNMENT_TRAILING);
            if(charging&&percent>=100)p.Text(Ui(L"电池已充满",L"Fully charged"),{rect.right-94,rect.top+30,rect.right,rect.top+49},NativePanelType::Caption,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
            D2D1_RECT_F bar{rect.left,rect.bottom-12,rect.right,rect.bottom-7};p.Fill(bar,t.Gray(900,.12f),2.5f);
            if(percent>0){bar.right=bar.left+(bar.right-bar.left)*static_cast<float>(std::clamp(percent,0.,100.)/100);p.Fill(bar,t.Accent(),2.5f);}return;
        }
        if(power&&(r.id==L"power-mode"||r.id==L"saver"||r.id==L"honor-mode")){
            p.Icon(r.id==L"power-mode"?L"gauge":r.id==L"saver"?L"battery-low":L"gauge",{rect.left+2,rect.top+8,rect.left+18,rect.top+24},ink);
            p.Text(r.label,{rect.left+24,rect.top,rect.right-76,rect.bottom},NativePanelType::Body,t.Ink());
            D2D1_RECT_F badge{rect.right-70,rect.top+6,rect.right,rect.bottom-6};
            p.Text(r.detail,badge,NativePanelType::Caption,r.enabled?t.Ink():t.MaterialMuted(),500,DWRITE_TEXT_ALIGNMENT_TRAILING);return;
        }
        if(power&&r.id.starts_with(L"battery:")){
            auto meta=NativeCenterMetadata(*this,r.id);double health=Num(meta,L"healthPercent",-1),cycles=Num(meta,L"cycleCount",-1);float middle=(rect.left+rect.right)/2;
            p.Text(Ui(L"电池健康",L"Battery health"),{rect.left,rect.top,rect.right-82,rect.top+22},NativePanelType::Body,t.Ink(),600);
            p.Text(r.label,{rect.right-84,rect.top,rect.right,rect.top+22},NativePanelType::Caption,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
            p.Line(middle,rect.top+28,middle,rect.bottom-3,t.Edge(),.5f);
            p.Text(health<0?L"—":std::to_wstring(static_cast<int>(health))+L"%",{rect.left,rect.top+24,middle-66,rect.bottom},NativePanelType::Metric,t.Ink(),700);
            p.Text(Ui(L"当前健康度",L"Health"),{middle-62,rect.top+27,middle-5,rect.bottom},NativePanelType::Caption,t.MaterialMuted());
            p.Text(cycles<0?L"—":std::to_wstring(static_cast<int>(cycles)),{middle+10,rect.top+24,rect.right-56,rect.bottom},NativePanelType::Metric,t.Ink(),700);
            p.Text(Ui(L"循环次数",L"Cycles"),{rect.right-52,rect.top+27,rect.right,rect.bottom},NativePanelType::Caption,t.MaterialMuted());return;
        }
        if(r.id.rfind(L"dismiss:",0)==0){p.Icon(L"close",{rect.left+5,rect.top+5,rect.right-5,rect.bottom-5},t.MaterialMuted());return;}
        if(r.id.rfind(L"player:",0)==0){auto suffix=r.id.substr(r.id.find_last_of(L':')+1);float x=(rect.left+rect.right)/2;icon(suffix==L"prev"?L"previous":suffix==L"next"?L"next":r.active?L"pause":L"play",{x-9,rect.top+8,x+9,rect.bottom-8},ink);return;}
        if(media&&r.action==L"audio-advanced"){
            icon(L"Speaker",{rect.left+4,rect.top+8,rect.left+24,rect.top+28},ink);p.Text(r.label,{rect.left+36,rect.top,rect.right-28,rect.bottom},NativePanelType::Body,ink);
            float x=rect.right-14,cy=(rect.top+rect.bottom)/2,dy=r.active?-3.f:3.f;
            p.Line(x-4,cy-dy/2,x,cy+dy/2,ink,1.5f);p.Line(x,cy+dy/2,x+4,cy-dy/2,ink,1.5f);return;
        }
        if(media&&r.id.starts_with(L"default:")){
            float cy=(rect.top+rect.bottom)/2;c->FillEllipse({{rect.left+16,cy},13,13},p.Color(r.active?t.Accent():t.SectionFilm()));
            auto glyph=r.label.find(L"耳机")!=r.label.npos||r.label.find(L"Headphone")!=r.label.npos||r.label.find(L"Headset")!=r.label.npos?L"headphones":r.label.find(L"Display")!=r.label.npos?L"monitor":L"speaker";icon(glyph,{rect.left+8,cy-8,rect.left+24,cy+8},r.active?D2D1::ColorF(0xffffff):ink);
            p.Text(r.label,{rect.left+36,rect.top,rect.right-6,rect.bottom},NativePanelType::Body,ink,400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true);return;
        }
        if(wifi&&!r.id.starts_with(L"wifi-group:")&&!Str(NativeCenterMetadata(*this,r.id),L"networkGroup").empty()){
            if(Bool(NativeCenterMetadata(*this,r.id),L"networkChoice")){
                p.Text(r.label,{rect.left+6,rect.top,rect.right-24,rect.bottom},NativePanelType::Caption,ink);
                if(r.active)p.Icon(L"check",{rect.right-20,rect.top+6,rect.right-4,rect.bottom-6},t.Accent());return;
            }
            bool confirming=armed==r.id&&ConfirmationSeconds();
            if(confirming)p.Fill(rect,t.Danger(),0);p.Text(confirming?Ui(L"确认",L"Confirm"):r.label,rect,NativePanelType::Body,confirming?t.OnAccent():ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);return;
        }
        if(bt&&(r.action==L"bt-refresh"||r.id==L"bt-discover")||wifi&&r.id.starts_with(L"scan:")){if(!refreshVisual||refreshId!=r.id)p.Icon(L"refresh",{rect.left+4,rect.top+4,rect.right-4,rect.bottom-4},t.MaterialMuted());return;}
        if(wifi&&r.id==L"network-settings"){p.Text(r.label,rect,NativePanelType::Body,ink,500);return;}
        if(bt&&r.id==L"bt-settings"){p.Fill(rect,t.Film(),10);NativeContour::Draw(c,rect,10,NativeContour::Kind::Inner,.5f,p.theme.dark);p.Text(r.label,rect,NativePanelType::Body,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);return;}
        if(bt&&r.id==L"bt-find"){p.Fill(rect,t.Film(),10);NativeContour::Draw(c,rect,10,NativeContour::Kind::Inner,.5f,p.theme.dark);float center=(rect.left+rect.right)/2;icon(L"search",{center-60,rect.top+7,center-44,rect.top+23},ink);p.Text(r.label,{center-38,rect.top,center+70,rect.bottom},NativePanelType::Body,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);return;}
        if(power&&r.id==L"honor-manager"){icon(L"app-window",{rect.left+2,rect.top+8,rect.left+18,rect.top+24},ink);p.Text(r.label,{rect.left+26,rect.top,rect.right-28,rect.bottom},NativePanelType::Body,ink,600);icon(L"right",{rect.right-16,rect.top+8,rect.right,rect.top+24},t.MaterialMuted());return;}
        if(media&&r.control==L"range"&&r.id.starts_with(L"volume:")&&r.id!=L"volume:microphone"){PaintRange(p,r);return;}
        if(r.control==L"range"){
            auto title=r.label;auto split=title.rfind(L" · ");if(split!=title.npos)title.resize(split);
            p.Text(title,{rect.left+4,rect.top,rect.right-48,rect.top+30},NativePanelType::Body,ink,500);p.Text(std::to_wstring(static_cast<int>(std::round(r.value*100)))+L"%",{rect.right-46,rect.top,rect.right,rect.top+30},NativePanelType::Body,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);PaintRange(p,r);return;
        }
        if(r.id.rfind(L"mute:",0)==0){bool mic=false;for(auto const &v:rows)if(v.id==L"volume:"+r.id.substr(5))mic=v.label.find(L"麦克风")!=v.label.npos||v.label.find(L"Microphone")!=v.label.npos;
            icon(mic?L"Microphone":r.active?L"SpeakerMute":L"volume",rect,t.Ink());return;}
        if(r.control==L"password-reveal"){p.Icon(r.active?L"eye-off":L"eye",{rect.left+7,rect.top+6,rect.right-7,rect.bottom-6},t.Ink());return;}
        if(r.control==L"text"||r.control==L"password"){
            p.Text(r.label,{rect.left+6,rect.top,rect.right-6,rect.top+24},NativePanelType::Body,t.MaterialMuted());
            PaintEdit(p,r);
            return;
        }
        bool device=r.id.rfind(L"device:",0)==0,network=r.id.rfind(L"network:",0)==0||r.id==L"network",notification=r.id.rfind(L"notification:",0)==0,track=r.id.rfind(L"track:",0)==0;
        if(wifi&&r.id.starts_with(L"wifi-group:")){
            auto meta=NativeCenterMetadata(*this,r.id);bool connected=Bool(meta,L"connected");float cy=(rect.top+rect.bottom)/2;
            c->FillEllipse({{rect.left+16,cy},13,13},p.Color(connected?t.Accent():t.SectionFilm()));
            icon(L"WiFi4",{rect.left+8,cy-8,rect.left+24,cy+8},connected?D2D1::ColorF(0xffffff):ink);
            p.Text(r.label,{rect.left+36,rect.top,rect.right-24,rect.bottom},NativePanelType::Body,ink);
            icon(r.active?L"chevron-up":L"chevron-down",{rect.right-16,cy-8,rect.right,cy+8},t.MaterialMuted());return;
        }
        if(bt&&device){
            float cy=(rect.top+rect.bottom)/2;bool connected=r.detail==L"已连接";
            c->FillEllipse({{rect.left+16,cy},13,13},p.Color(connected?t.Accent():t.SectionFilm()));
            auto meta=NativeCenterMetadata(*this,r.id);auto glyph=Str(meta,L"deviceIcon");if(glyph.empty())glyph=L"TbBluetooth";
            icon(glyph,{rect.left+8,cy-8,rect.left+24,cy+8},connected?D2D1::ColorF(0xffffff):t.Ink());
            double battery=Num(meta,L"batteryPercent",-1);
            p.Text(r.label,{rect.left+36,rect.top,rect.right-(battery>=0?70:24),rect.bottom},NativePanelType::Body,t.Ink());
            if(battery>=0)p.Text(std::to_wstring(static_cast<int>(battery))+L"%",{rect.right-68,rect.top,rect.right-24,rect.bottom},NativePanelType::Body,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
            icon(r.active?L"chevron-up":L"chevron-down",{rect.right-16,cy-8,rect.right,cy+8},t.MaterialMuted());return;
        }
        if(device||network||notification||track){
            float size=notification?20.f:24.f;icon(device?L"Bluetooth":network?L"WiFi4":track?L"Speaker":L"havenotify",{rect.left+2,rect.top+12,rect.left+2+size,rect.top+12+size},t.Ink());
            auto label=r.label;bool connected=network&&label.rfind(L"✓ ",0)==0;if(connected){label=label.substr(2);icon(L"checkmark2",{rect.right-22,rect.top+12,rect.right-2,rect.top+32},t.Accent());}
            if(!track||resizePainting||!textMarquees.contains(r.id))p.Text(label,{rect.left+36,rect.top+3,rect.right-(notification||connected?28:6),rect.top+30},NativePanelType::Body,t.Ink(),500);
            if(!track||resizePainting||!textMarquees.contains(r.id+L":artist"))p.Text(r.detail,{rect.left+36,rect.top+30,rect.right-6,rect.bottom-4},NativePanelType::Body,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_LEADING,0,!track);return;
        }
        if(power||media||wifi)p.Text(r.label,rect,NativePanelType::Body,ink,500);
        else{p.Fill(rect,t.Film(),10);NativeContour::Draw(c,rect,10,NativeContour::Kind::Inner,.5f,p.theme.dark);p.Text(r.label,rect,NativePanelType::Body,ink,500,DWRITE_TEXT_ALIGNMENT_CENTER);}
    };
    if(bt){p.Line(22,55,width-22,55,t.Edge(),.5f);p.Text(Ui(L"设备",L"Devices"),{22,65,width-52,89},NativePanelType::Body,t.MaterialMuted());p.Line(22,functionalBottom+2,width-22,functionalBottom+2,t.Edge(),.5f);}
    if(wifi){p.Line(24,55,width-24,55,t.Edge(),.5f);p.Text(Ui(L"网络",L"Networks"),{24,65,width-52,89},NativePanelType::Body,t.MaterialMuted());
        for(auto const &r:rows)if(r.id==L"network-settings"&&!r.offscreen)p.Line(24,r.rect.top-7,width-24,r.rect.top-7,t.Edge(),.5f);}
    if(media)for(auto const &r:rows)if(functionalPinned.contains(r.id)&&r.id.find(L"settings")!=r.id.npos)p.Line(24,r.rect.top-7,width-24,r.rect.top-7,t.Edge(),.5f);
    // Pinned radio/refresh/mode/footer controls stay outside the scroll clip.
    for(int i=0;i<static_cast<int>(rows.size());++i)if(functionalPinned.contains(rows[i].id))paint(i);
    c->PushAxisAlignedClip({14,functionalTop,width-14,functionalBottom},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if(power){for(size_t i=1;i<functionalFrames.size();++i){auto const &r=functionalFrames[i].rect;p.Line(r.left,r.top-4,r.right,r.top-4,t.Edge(),.5f);}}
    else for(auto const &v:functionalFrames){p.Fill(v.rect,t.SectionFilm(),10);NativeContour::Draw(c,v.rect,10,NativeContour::Kind::Inner,.5f,p.theme.dark);}
    for(auto const &v:functionalSections)if(v.label.empty())p.Line(v.rect.left,v.rect.top,v.rect.right,v.rect.top,t.Edge(),.5f);else p.Text(v.label,v.rect,NativePanelType::Body,t.MaterialMuted(),600);
    for(int i=0;i<static_cast<int>(rows.size());++i)if(!functionalPinned.contains(rows[i].id))paint(i);
    if(functionalOverflow>0){float view=functionalBottom-functionalTop,thumb=std::max(24.f,view*view/(view+functionalOverflow)),offset=std::min(scroll*56.f,functionalOverflow);float top=functionalTop+(view-thumb)*offset/functionalOverflow;p.Fill({width-16,top,width-13,top+thumb},t.Gray(900,.25f),1.5f);}
    c->PopAxisAlignedClip();
    if(rows.empty())p.Text(Ui(L"暂无内容",L"Nothing here yet"),{22,80,width-22,height-40},NativePanelType::Body,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);
}
