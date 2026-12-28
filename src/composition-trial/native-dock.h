#pragma once
// Native equivalent of weg.scss and the built-in item components. Item and
// indicator visuals are cached separately so status transitions use Composition.
inline D2D1_COLOR_F NativeDockBadgeColor(bool dark,std::wstring const &name){
    float l=dark?.63f:.54f,h=name==L"green"?150.f:name==L"orange"?50.f:30.f,c=name==L"green"?(dark?.193f:.166f):name==L"orange"?(dark?.151f:.129f):(dark?.225f:.193f);
    float a=c*std::cos(h*.0174532925f),b=c*std::sin(h*.0174532925f),x=l+.3963377774f*a+.2158037573f*b,y=l-.1055613458f*a-.0638541728f*b,z=l-.0894841775f*a-1.291485548f*b;x=x*x*x;y=y*y*y;z=z*z*z;
    auto channel=[](float value){return std::clamp(value<=.0031308f?12.92f*value:1.055f*std::pow(value,1/2.4f)-.055f,0.f,1.f);};return D2D1::ColorF(channel(4.0767416621f*x-3.3077115913f*y+.2309699292f*z),channel(-1.2684380046f*x+2.6097574011f*y-.3413193965f*z),channel(-.0041960863f*x-.7034186147f*y+1.707614701f*z));
}
inline void NativeDockPath(NativePaint &p,std::vector<D2D1_POINT_2F> const &points,D2D1_COLOR_F color,float stroke=0) {
    if(points.empty())return;com_ptr<ID2D1Factory> factory;p.c->GetFactory(factory.put());com_ptr<ID2D1PathGeometry> path;check_hresult(factory->CreatePathGeometry(path.put()));com_ptr<ID2D1GeometrySink> sink;check_hresult(path->Open(sink.put()));sink->BeginFigure(points.front(),stroke?D2D1_FIGURE_BEGIN_HOLLOW:D2D1_FIGURE_BEGIN_FILLED);for(size_t i=1;i<points.size();++i)sink->AddLine(points[i]);sink->EndFigure(stroke?D2D1_FIGURE_END_OPEN:D2D1_FIGURE_END_CLOSED);check_hresult(sink->Close());
    if(stroke){com_ptr<ID2D1StrokeStyle> style;auto props=D2D1::StrokeStyleProperties();props.startCap=props.endCap=D2D1_CAP_STYLE_ROUND;props.lineJoin=D2D1_LINE_JOIN_ROUND;check_hresult(factory->CreateStrokeStyle(props,nullptr,0,style.put()));p.c->DrawGeometry(path.get(),p.Color(color),stroke,style.get());}else p.c->FillGeometry(path.get(),p.Color(color));
}
inline void NativeDockCanvas(NativePaint &p,std::wstring const &rawPlugin,JsonObject const &item,D2D1_RECT_F r,std::wstring const &side) {
    NativeCornerPolicy::AssetScope originalIcon;
    auto plugin=CanonicalNativeBarPlugin(rawPlugin);
    D2D1_MATRIX_3X2_F old;p.c->GetTransform(&old);float w=r.right-r.left,h=r.bottom-r.top;p.c->SetTransform(D2D1::Matrix3x2F::Translation(r.left,r.top)*old);auto ink=p.theme.Ink();
    if(plugin==L"@magic/dock-system-tray"){
        float cx=w/2,cy=h/2,s=w*.22f;std::vector<D2D1_POINT_2F> points;
        if(side==L"Top")points={{cx-s,cy-s/2},{cx,cy+s/2},{cx+s,cy-s/2}};else if(side==L"Left")points={{cx-s/2,cy-s},{cx+s/2,cy},{cx-s/2,cy+s}};else if(side==L"Right")points={{cx+s/2,cy-s},{cx-s/2,cy},{cx+s/2,cy+s}};else points={{cx-s,cy+s/2},{cx,cy-s/2},{cx+s,cy+s/2}};NativeDockPath(p,points,ink,w*.085f);
    }else if(plugin==L"@magic/dock-calendar-popup"){
        SYSTEMTIME now{};GetLocalTime(&now);float cx=w/2,cy=h/2,line=w*.06f,radius=std::min(w,h)/2-line/2;
        p.c->DrawEllipse(D2D1::Ellipse({cx,cy},radius,radius),p.Color(ink),line);
        auto hand=[&](float angle,float length,float stroke){NativeDockPath(p,{{cx,cy},{cx+std::cos(angle)*length,cy+std::sin(angle)*length}},ink,stroke);};
        float minute=now.wMinute+now.wSecond/60.f;
        hand(((now.wHour%12)+minute/60)*.5235987756f-1.570796327f,radius*.5f,line/1.5f);
        hand(minute*.1047197551f-1.570796327f,radius*.75f,line/2);
        p.c->FillEllipse(D2D1::Ellipse({cx,cy},line,line),p.Color(ink));
    }else if(plugin==L"@magic/dock-media-popup"){
        float cy=h/2,line=w*.06f,body=w*.2f,x=w*.06f;bool muted=Bool(item,L"dockMuted");float volume=muted?0:static_cast<float>(Num(item,L"dockVolume"));
        NativeDockPath(p,{{x,cy-h*.17f},{x+body,cy-h*.17f},{w*.5f,cy-h*.31f},{w*.5f,cy+h*.31f},{x+body,cy+h*.17f},{x,cy+h*.17f}},ink);
        for(int n=0;n<3;n++){float radius=w*.14f+n*(w*.52f-line/2-w*.14f)/2;std::vector<D2D1_POINT_2F> points;
            for(int j=0;j<=20;j++){float angle=(-.24f+.48f*j/20)*3.141592654f;points.push_back({w*.48f+std::cos(angle)*radius,cy+std::sin(angle)*radius});}
            NativeDockPath(p,points,volume>=(n+1)/4.f?ink:p.theme.Muted(),line);}
        if(muted)NativeDockPath(p,{{w*.95f,h*.05f},{w*.05f,h*.95f}},p.theme.Muted(),line);
    }else if(plugin==L"@magic/dock-bluetooth-popup"){
        float cx=w/2,top=h*.1f,bottom=h*.9f,quarter=(bottom-top)/4;
        NativeDockPath(p,{{cx-w*.25f,top+quarter},{cx+w*.25f,bottom-quarter},{cx,bottom},{cx,top},{cx+w*.25f,top+quarter},{cx-w*.25f,bottom-quarter}},ink,w*.07f);
        if(Bool(item,L"dockConnected"))for(float direction:{-1.f,1.f})p.c->FillEllipse(D2D1::Ellipse({cx+direction*w*.4f,h/2},w*.0385f,w*.0385f),p.Color(ink));
    }else if(plugin==L"@magic/dock-keyboard-selector"){
        auto language=Str(item,L"dockLanguage");if(language.empty())language=L"?";auto keyboard=Str(item,L"dockKeyboard");
        if(keyboard.empty())p.Text(language,{0,0,w,h},h*.4f,ink,700,DWRITE_TEXT_ALIGNMENT_CENTER);
        else {p.Text(language,{0,h*.15f,w,h*.65f},h*.4f,ink,700,DWRITE_TEXT_ALIGNMENT_CENTER);p.Text(keyboard,{0,h*.57f,w,h*.95f},h*.25f,p.theme.Muted(),600,DWRITE_TEXT_ALIGNMENT_CENTER);}
    }else if(plugin==L"@magic/dock-notifications"){
        float cx=w/2,line=w*.07f,knob=h*.056f,top=knob+line*.4f+h*.3f,bottom=h-line*2.1f;
        std::vector<D2D1_POINT_2F> points;
        for(int j=0;j<=24;j++){float angle=3.141592654f+j*3.141592654f/24;points.push_back({cx+std::cos(angle)*w*.3f,top+std::sin(angle)*h*.3f});}
        points.push_back({cx+w*.3f,top+(bottom-top)*.6f});points.push_back({cx+w*.39f,bottom});points.push_back({cx-w*.39f,bottom});points.push_back({cx-w*.3f,top+(bottom-top)*.6f});points.push_back(points.front());NativeDockPath(p,points,ink,line);
        p.c->FillEllipse(D2D1::Ellipse({cx,knob},line*.5f,line*.5f),p.Color(ink));p.c->FillEllipse(D2D1::Ellipse({cx,h-line*.55f},line*.55f,line*.55f),p.Color(ink));
        if(Bool(item,L"dockDnd"))p.Text(L"zZ",{w*.2f,h*.3f,w*.8f,h*.8f},h*.3f,ink,700,DWRITE_TEXT_ALIGNMENT_CENTER);
    }else if(plugin==L"@magic/dock-network-popup"){
        bool online=Bool(item,L"dockOnline");auto color=online?ink:p.theme.Muted();float line=w*.08f,cx=w/2;
        if(!online||Bool(item,L"dockWifi")){
            float base=h*.78f;p.c->FillEllipse(D2D1::Ellipse({cx,base},line*.6f,line*.6f),p.Color(color));
            for(int n=1;n<=3;n++){float radius=h*.62f*n/3;std::vector<D2D1_POINT_2F> points;for(int j=0;j<=20;j++){float angle=(1.25f+.5f*j/20)*3.141592654f;points.push_back({cx+std::cos(angle)*radius,base+std::sin(angle)*radius});}NativeDockPath(p,points,color,line);}
            if(!online)NativeDockPath(p,{{w*.18f,h*.18f},{w*.82f,h*.82f}},color,line*1.1f);
        }else{
            NativeDockPath(p,{{cx,h*.18f},{cx,h*.55f}},color,line);p.c->DrawRectangle({cx-w*.16f,h*.55f,cx+w*.16f,h*.83f},p.Color(color),line);
            for(int n=1;n<=3;n++){float x=cx-w*.16f+w*.32f*n/4;NativeDockPath(p,{{x,h*.83f},{x,h*.83f+line*.8f}},color,line);}
        }
    }else{
        auto batteries=item.GetNamedArray(L"batteries",JsonArray{});bool has=batteries.Size()>0,charging=Num(item,L"acLineStatus")==1;float percent=0;for(auto const &v:batteries){auto b=v.GetObject();percent+=static_cast<float>(Num(b,L"percentage"));charging|=Str(b,L"state")==L"charging";}if(has)percent/=batteries.Size();
        float cy=h/2,line=w*.06f,bh=h*.62f,capW=w*.08f,capH=bh*.6f,bx=capW*1.1f,by=cy-bh/2,bw=w-bx-line/2,cx=bx+bw/2,br=bh*.3f;
        p.Fill({0,cy-capH/2,capW,cy+capH/2},ink,capH*.35f);NativeCornerGeometry::StrokeRounded(p.c,D2D1::RoundedRect({bx,by,bx+bw,by+bh},br,br),p.Color(ink),line);
        float inset=line*1.7f,ix=bx+inset,iy=by+inset,iw=bw-2*inset,ih=bh-2*inset,ir=std::max(ih*.25f,1.f);
        if(has){float fill=std::max(iw*std::clamp(percent,0.f,100.f)/100,ih);p.Fill({ix,iy,ix+fill,iy+ih},p.theme.Accent(),std::min(ir,fill/2));}
        if(has&&charging){float boltW=ih*.5f,boltH=ih*1.05f;NativeDockPath(p,{{cx+boltW*.18f,cy-boltH/2},{cx-boltW*.42f,cy+boltH*.05f},{cx,cy+boltH*.05f},{cx-boltW*.18f,cy+boltH/2},{cx+boltW*.42f,cy-boltH*.05f},{cx,cy-boltH*.05f}},ink);}
        else if(!has){float size=ih*.95f,half=size*.58f,top=cy-size*.55f,bottom=cy+size*.45f;NativeDockPath(p,{{cx,top},{cx+half,bottom},{cx-half,bottom}},D2D1::ColorF(0xe5484d));float bar=size*.12f;p.Fill({cx-bar/2,top+size*.3f,cx+bar/2,top+size*.6f},p.theme.Surface(),0);p.Fill({cx-bar/2,top+size*.72f,cx+bar/2,top+size*.72f+bar},p.theme.Surface(),0);}
    }
    p.c->SetTransform(old);
}
inline int NativeBar::MediaButtonAt(int index,float x,float y)const {
    if(!dock&&index>=0&&index<static_cast<int>(entries.size())&&Str(entries[index],L"type")==L"Music"){
        auto r=rows[index].rect;return NativeMusicLayout::Hit(entries[index],r.right-r.left,r.bottom-r.top,x-contentX-r.left,y-contentY-r.top);
    }
    if(index<0||index>=static_cast<int>(entries.size())||Str(entries[index],L"type")!=L"Media"||!Bool(entries[index],L"hasPlayer"))return -1;
    auto r=rows[index].rect;auto pose=PresentedDockPose(index,NativeInteractionMotion::DockHoverNow());x-=contentX;y-=contentY;float w=r.right-r.left,h=r.bottom-r.top;x=r.left+pose.origin.x+(x-r.left-pose.origin.x-pose.offset.x)/pose.scale;y=r.top+pose.origin.y+(y-r.top-pose.origin.y-pose.offset.y)/pose.scale;x-=r.left;y-=r.top;
    for(int i=0;i<3;i++){float cx=Vertical()?w/2:w/2+(i-1)*22,cy=Vertical()?h/2+10+(i-1)*28:h/2+8.28f;if(std::abs(x-cx)<=10&&std::abs(y-cy)<=8)return i;}return -1;
}
inline bool NativeDockStatusModule(std::wstring_view module){
    return module==L"magic.cpu"||module==L"magic.gpu"||module==L"magic.memory"||
        module==L"magic.storage"||module==L"magic.focused-title"||module==L"magic.focused-app";
}
struct NativeDockStatusLayout {
    D2D1_RECT_F glyph{},text{};
    float font=0;
    void CenterValue(float measuredWidth){
        float offset=std::max(0.f,(text.right-text.left-measuredWidth)/2);
        glyph.left+=offset;glyph.right+=offset;text.left+=offset;
    }
    static NativeDockStatusLayout Fit(float width,float height,bool vertical){
        float side=std::min(width,height),padding=side*.14f,icon=side*.42f;
        float font=std::clamp(side*.36f,8.f,16.f);
        if(vertical){
            float center=width/2,top=(height-icon-font*1.5f-padding)/2;
            float textInset=side*.08f;
            return {{center-icon/2,top,center+icon/2,top+icon},
                {textInset,top+icon+padding,width-textInset,top+icon+padding+font*1.5f},font};
        }
        float center=height/2;
        return {{padding,center-icon/2,padding+icon,center+icon/2},
            {padding*2+icon,0,width-padding,height},font};
    }
};
inline void NativeBar::PaintDockItem(ID2D1DeviceContext *c,int index,bool retainedMedia) {
    auto row=rows[index];auto item=entries[index];NativePaint p(c,app.graphics,dark);auto &t=p.theme;
    float w=row.rect.right-row.rect.left,h=row.rect.bottom-row.rect.top;
    D2D1_RECT_F body{0,0,w,h};float radius=iconSize*.25f;
    if(Str(item,L"type")==L"Recovery"){
        auto ink=t.Ink();float s=iconSize/48;if(HonorScheme(app.model.preferences)!=L"honor-translucent")p.Fill(body,t.Raised(),radius);
        p.Line(7*s,13*s,26*s,13*s,ink,1.7f*s);p.Line(7*s,13*s,7*s,30*s,ink,1.7f*s);p.Line(7*s,30*s,26*s,30*s,ink,1.7f*s);p.Line(26*s,13*s,26*s,30*s,ink,1.7f*s);p.Line(16*s,30*s,16*s,35*s,ink,1.7f*s);p.Line(11*s,35*s,21*s,35*s,ink,1.7f*s);
        for(int n=0;n<3;++n){float a=(25+n*6.f)*s;p.Line(a,19*s,a+3*s,19*s,ink,1.5f*s);p.Line(a,37*s,a+3*s,37*s,ink,1.5f*s);float b=(21+n*6.f)*s;p.Line(25*s,b,25*s,b+3*s,ink,1.5f*s);p.Line(43*s,b,43*s,b+3*s,ink,1.5f*s);}
        auto text=std::to_wstring(static_cast<int>(Num(item,L"recoveryCount")));p.Fill({iconSize-20,0,iconSize,17},p.theme.Accent(),8);p.Text(text,{iconSize-20,0,iconSize,17},9,p.theme.OnAccent(),600,DWRITE_TEXT_ALIGNMENT_CENTER);return;
    }
    if(Str(item,L"type")==L"Separator") {if(!row.id.starts_with(L"@boundary:")&&Bool(item,L"separatorVisible",true)){if(Vertical())p.Line(0,h/2,w,h/2,t.Muted());else p.Line(w/2,0,w/2,h,t.Muted());}return;}
    auto scheme=HonorScheme(app.model.preferences);
    auto module=Str(item,L"nativeModule");
    if(NativeDockStatusModule(module)){
        auto ink=scheme==L"honor-white"?Preview70Theme{false}.Ink():t.Ink();
        p.Shadow(body,radius);p.Fill(body,HonorFallbackPlate(scheme),radius);
        auto layout=NativeDockStatusLayout::Fit(w,h,Vertical());
        std::wstring glyph,value=L"—";
        for(auto const &span:ToolbarContent(item)){
            auto field=span.GetObject();auto kind=Str(field,L"kind");
            if(kind==L"icon")glyph=Str(field,L"value");
            if(kind==L"text"&&!Str(field,L"value").empty())value=Str(field,L"value");
        }
        for(auto &ch:value)if(ch==L'\r'||ch==L'\n'||ch==L'\t')ch=L' ';
        bool numeric=module!=L"magic.focused-title"&&module!=L"magic.focused-app";
        auto align=Vertical()?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING;
        auto text=p.CardTextLayout(value,layout.text,layout.font,500,align,0,false,1,false,numeric);
        if(text&&!Vertical()){
            DWRITE_TEXT_METRICS metrics{};
            check_hresult(text->GetMetrics(&metrics));
            layout.CenterValue(metrics.width);
        }
        if(!glyph.empty())toolbarSvg.Draw(c,glyph,layout.glyph,ink);
        if(text)c->DrawTextLayout(NativePaint::CardTextOrigin(text.get(),layout.text),text.get(),p.Color(ink),
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
        return;
    }
    app.honor.Scheme(scheme);
    auto officialFile=HonorDockFile(item,scheme);bool officialPainted=false;
    bool application=Str(item,L"type")==L"AppOrFile",squareIcon=Bool(item,L"squareIcon");
    D2D1_RECT_F slot{0,0,iconSize,iconSize};
    auto frame=HonorIconFrame(slot);
    // Official application PNGs include their own white/translucent plate.
    if(!officialFile.empty()){
        float inset=Str(item,L"plugin")==L"@default/weg-start-menu"&&HonorScheme(app.model.preferences)==L"honor-translucent"?iconSize*.15f:0;
        officialPainted=app.honor.Draw(app.graphics,c,officialFile,{inset,inset,iconSize-inset,iconSize-inset},dark,application);
    }
    if(!officialPainted){
        bool iconFrame=application&&!squareIcon&&std::abs(w-iconSize)<.5f&&std::abs(h-iconSize)<.5f;
        auto plate=iconFrame?frame:body;
        p.Shadow(plate,radius);
        if(Str(item,L"type")==L"Media"){if(!retainedMedia)p.Fill(body,t.Film(true),radius);}
        else if(iconFrame)app.honor.DrawPlate(app.graphics,c,plate,scheme);
        else p.Fill(plate,HonorFallbackPlate(scheme),radius);
    }
    float inner=iconSize*.15f,size=iconSize-2*inner;
    if(Str(item,L"type")==L"Media") {
        auto ink=t.Ink();
        // The cached title visual scrolls separately; no cover image or fallback plate.
        if(!Bool(item,L"hasPlayer"))toolbarSvg.Draw(c,L"MagicMediaVideo",{inner,inner,inner+size,inner+size},ink);
        if(Bool(item,L"hasPlayer"))for(int n=0;n<3;++n){float x=Vertical()?w/2:w/2+(n-1)*22,y=Vertical()?h/2+10+(n-1)*28:h/2+8.28f;
            // Hover geometry is handled by Composition; no selection-colored overlay.
            toolbarSvg.Draw(c,n==0?L"IoPlaySkipBack":n==2?L"IoPlaySkipForward":Bool(item,L"playing")?L"IoPause":L"IoPlay",{x-6,y-6,x+6,y+6},ink);}
        return;
    }
    D2D1_RECT_F icon{inner,inner,inner+size,inner+size};
    auto found=shell.icons.find(Str(item,L"key"));
    if(squareIcon)icon=body;
    else if(application)icon=HonorIconGlyph(frame);
    if(Str(item,L"type")==L"Uac"){
        toolbarSvg.Draw(c,Bool(item,L"reviewOnly")?L"panel-bottom-open":L"shield",icon,t.Accent());
    }
    else if(officialPainted){}
    else if(found!=shell.icons.end()){
        com_ptr<ID2D1PathGeometry> mask;if(squareIcon){mask=NativeCornerGeometry::Path(c,icon,radius);c->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),mask.get()),nullptr);}
        if(application&&!squareIcon)NativeContainedRasterIcon(c,found->second.bitmap.get(),icon);
        else NativeRasterIcon(c,found->second.bitmap.get(),icon);
        if(mask)c->PopLayer();
    }
    else if(Str(item,L"type")==L"AppOrFile")toolbarSvg.Draw(c,L"MagicDock_missing",icon,t.Ink());
    else {auto plugin=CanonicalNativeBarPlugin(Str(item,L"plugin"));std::wstring asset;
        auto official=HonorModuleGlyph(item);
        if(!official.empty()&&toolbarSvg.Draw(c,official,icon,HonorScheme(app.model.preferences)==L"honor-white"?Preview70Theme{false}.Ink():t.Ink())){}
        else if(module==L"center.screenshot")toolbarSvg.Draw(c,L"scissors",icon,t.Ink());
        else if(module==L"magic.ai-web")toolbarSvg.Draw(c,L"message-square-text",icon,t.Ink());
        else if(IsPageModule(item))toolbarSvg.Draw(c,L"layers",icon,t.Ink());
        else if(IsDockPin(item))toolbarSvg.Draw(c,L"pin",icon,PresentedDockPin(index)?t.Accent():t.Ink());
        else if(module==L"magic.stage-manager")toolbarSvg.Draw(c,L"panels-top-left",icon,Bool(item,L"stageManagerEnabled")?t.Accent():t.Ink());
        else if(plugin==L"@default/weg-power"||plugin.starts_with(L"@magic/dock-")){NativeDockCanvas(p,plugin,item,icon,Str(settings,L"position"));}
        else {if(plugin==L"@default/weg-start-menu")asset=dark?L"MagicDock_start_menu_dark":L"MagicDock_start_menu";
        else if(plugin==L"@default/weg-show-desktop")asset=dark?L"MagicDock_desktop_dark":L"MagicDock_desktop_light";
        else if(plugin==L"@default/weg-trash-bin")asset=Num(item,L"trashCount")>0?(dark?L"MagicDock_trash_bin_full_dark":L"MagicDock_trash_bin_full_light"):(dark?L"MagicDock_trash_bin_empty_dark":L"MagicDock_trash_bin_empty_light");
        else if(plugin==L"@magic/dock-system-tray")asset=L"IoIosArrowDropdown";
        else asset=L"VscLock";
        toolbarSvg.Draw(c,asset,icon,t.Ink());}
    }
    auto windows=item.GetNamedArray(L"windows",JsonArray{});
    if(!Vertical()&&Bool(settings,L"showWindowTitle")&&windows.Size()) {
        auto title=Str(windows.GetAt(0).GetObject(),L"title");float start=inner+size+inner;
        p.Text(title,{start,0,w-inner,h},std::max(iconSize/3,12.f),t.Ink(),600);
    }
    if(application&&Bool(item,L"applicationAudioActive")&&!item.HasKey(L"dockMedia")){
        float badgeSize=std::clamp(iconSize*.30f,14.f,22.f),x=iconSize-badgeSize,y=iconSize-badgeSize;
        p.Fill({x,y,x+badgeSize,y+badgeSize},t.Accent(),badgeSize/2);
        p.Icon(L"volume-2",{x+3,y+3,x+badgeSize-3,y+badgeSize-3},t.OnAccent());
    }
    auto badge=ShellObject(item,L"badge");auto value=Str(badge,L"value"),type=Str(badge,L"kind");
    if(!type.empty()) {
        float bw=type==L"count"?std::max(16.f,MeasureToolbarText(value,10)+4):16.f;D2D1_RECT_F r{w-bw*.75f,-4,w+bw*.25f,12};
        if(type!=L"image")p.Fill(r,t.Accent(),8);
        if(type==L"count")p.Text(value,r,10,t.OnAccent(),600,DWRITE_TEXT_ALIGNMENT_CENTER);
        else if(type==L"icon")toolbarSvg.Draw(c,value,{r.left+2,r.top+2,r.right-2,r.bottom-2},t.OnAccent());
        else if(type==L"image") {if(auto image=shell.icons.find(Str(item,L"key")+L":badge");image!=shell.icons.end())c->DrawBitmap(image->second.bitmap.get(),r,1,D2D1_INTERPOLATION_MODE_LINEAR);}
        else if(type==L"color")p.Fill(r,NativeDockBadgeColor(dark,value),0);
    }
    if(windows.Size()>1&&Bool(settings,L"showInstanceCounter",true)) {
        D2D1_RECT_F r{w-12,h-20,w+4,h-4};p.Fill(r,t.Gray(400),8);p.Text(std::to_wstring(windows.Size()),r,10,t.Gray(100),600,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
inline std::optional<NativeDockMarkers::ProgressValue> DockProgressValue(JsonObject const &item,JsonArray const &windows){
    using namespace NativeDockMarkers;
    auto operation=item.GetNamedObject(L"dockProgress",JsonObject{});
    if(operation.Size()){
        auto windowId=Str(operation,L"windowId");
        if(windowId.empty()||std::any_of(windows.begin(),windows.end(),
            [&](auto const &entry){return Str(entry.GetObject(),L"nativeWindowId")==windowId;})){
            auto state=Str(operation,L"state");
            const auto phase=state==L"paused"?ProgressState::Paused:state==L"error"?ProgressState::Error:
                state==L"indeterminate"?ProgressState::Indeterminate:ProgressState::Normal;
            double fraction=Num(operation,L"fraction",-1);
            if(std::isfinite(fraction)&&fraction>=0&&fraction<=1)return ProgressValue{fraction,1,0,0,phase};
        }
    }
    auto media=item.GetNamedObject(L"dockMedia",JsonObject{}).GetNamedObject(L"progress",JsonObject{});
    double duration=Num(media,L"durationMs"),position=Num(media,L"positionMs");
    double updated=Num(media,L"updatedUnixMs"),rate=Num(media,L"rate");
    if(!std::isfinite(duration)||duration<=0||!std::isfinite(position)||!std::isfinite(updated)||!std::isfinite(rate))
        return std::nullopt;
    return ProgressValue{std::clamp(position,0.,duration),duration,updated,std::clamp(rate,0.,8.)};
}

inline void NativeBar::SyncDockState(NativeToolbarVisual &v, int index, float extra,
                                     float3 target, bool ghost, NativeDockMarkers::Frame &markers) {
    auto const &row = rows[index];
    auto windows = entries[index].GetNamedArray(L"windows", JsonArray{});
    auto const &compositor = app.graphics.compositor;
    bool focused = false;
    std::wstring attention = L"None";
    for (auto const &window : windows) {
        auto win = window.GetObject();
        focused |= markers.foregroundHwnd != 0 && Num(win, L"hwnd") == markers.foregroundHwnd;
        auto state = Str(win, L"attention");
        if (state == L"Flashing" || (state == L"Highlighted" && attention != L"Flashing"))
            attention = state;
    }

    const float w = row.rect.right - row.rect.left;
    const float h = row.rect.bottom - row.rect.top;
    const float scale = dpi / 96;
    const bool vertical = Vertical();
    const auto side = Str(settings, L"position");
    float3 point{(extra + w / 2) * scale, (extra + h + padding / 2) * scale, 0};
    if (side == L"Top") point.y = (extra - padding / 2) * scale;
    if (vertical) {
        point.x = (side == L"Left" ? extra - padding / 2 : extra + w + padding / 2) * scale;
        point.y = (extra + h / 2) * scale;
    }

    const bool running = windows.Size() > 0;
    auto progress=ghost?std::optional<NativeDockMarkers::ProgressValue>{}:DockProgressValue(entries[index],windows);
    const bool chosen = markers.show && !progress && !ghost && focused && !markers.active;
    auto theme = Preview70Theme{dark};
    auto priorInk = attention != L"None" ? theme.Accent() : theme.Gray(600);
    auto sampled=toolbarInk.find(row.id);auto ink=attention!=L"None"?priorInk:Preview70Theme{sampled==toolbarInk.end()?dark:sampled->second}.Ink();
    Windows::UI::Color color{static_cast<BYTE>(ink.a * 255), static_cast<BYTE>(ink.r * 255),
                            static_cast<BYTE>(ink.g * 255), static_cast<BYTE>(ink.b * 255)};
    NativeDockMarkers::Anchor anchor{row.id, {target.x + point.x, target.y + point.y, 0}, color, running&&!progress, v.modelOpacity};
    if (chosen) markers.active = anchor;
    if (!ghost && row.id == dockForeground.owner) markers.previous = anchor;

    // Background dots stay with their own applications and remain independent
    // of the one blue mark travelling between foreground windows.
    if ((markers.show && running) || progress || v.runningDot.visual) {
        v.runningDot.Attach(compositor, v.group,true);
        v.runningDot.visual.Offset(point);
        v.runningDot.SetStyle(compositor, {NativeDockMarkers::Size(vertical, running ? 3.f : 0.f, scale),
                                           color, markers.show && running && !progress && !chosen ? 1.f : 0.f},
                              markers.motion && markers.show && !ghost);
    }
    if(progress||v.dockProgress.visual){
        Windows::UI::Color progressColor{static_cast<BYTE>(priorInk.a*255),static_cast<BYTE>(priorInk.r*255),static_cast<BYTE>(priorInk.g*255),static_cast<BYTE>(priorInk.b*255)};
        if(progress&&progress->state==NativeDockMarkers::ProgressState::Paused)progressColor={255,180,109,24};
        if(progress&&progress->state==NativeDockMarkers::ProgressState::Error)progressColor={255,200,64,72};
        v.dockProgress.Sync(compositor,v.runningDot.hoverLayer,point,.78f*iconSize*scale,
            std::max(2.f,std::round(2.6f*scale)),vertical,progressColor,progress);
    }
    bool motion=NativeMotion(app.model);
    bool pressed=downId==row.id&&!ghost&&!barDrag&&Str(entries[index],L"type")!=L"Media";
    bool animatePress=motion&&!edge&&(!barDrag||ghost);
    float press=pressed?NativeInteractionMotion::DockPressTravel*scale:0.f;
    if(press!=v.pressOffset||(!animatePress&&v.pressAnimated)){
        v.pressOffset=press;
        v.pressAnimated=animatePress;
        if(animatePress)
            NativeInteractionMotion::Vector(compositor,v.pressLayer,L"Offset",{0,press,0},
                pressed?NativeInteractionMotion::DockPressMs:NativeInteractionMotion::DockReleaseMs);
        else{v.pressLayer.StopAnimation(L"Offset");v.pressLayer.Offset({0,press,0});}
    }

    if(!v.attention){v.attention=compositor.CreateShapeVisual();auto geometry=compositor.CreateRoundedRectangleGeometry();geometry.Size({w*scale,h*scale});geometry.CornerRadius({iconSize*.25f*scale,iconSize*.25f*scale});v.attentionGeometry=geometry;
        auto shape=compositor.CreateSpriteShape(geometry);v.attentionBrush=compositor.CreateColorBrush();shape.FillBrush(v.attentionBrush);v.attention.Shapes().Append(shape);v.pressLayer.Children().InsertAtTop(v.attention);}
    auto accent=Preview70Theme::systemAccent;v.attentionBrush.Color({51,static_cast<BYTE>(accent.r*255),static_cast<BYTE>(accent.g*255),static_cast<BYTE>(accent.b*255)});v.attentionGeometry.CornerRadius({iconSize*.25f*scale,iconSize*.25f*scale});
    v.attentionGeometry.Size({w*scale,h*scale});v.attention.Size({w*scale,h*scale});v.attention.Offset({extra*scale,extra*scale,0});
    if(attention!=v.attentionState||motion!=v.attentionMotion){v.attentionMotion=motion;v.attention.StopAnimation(L"Opacity");v.attention.Opacity(attention==L"None"?0.f:1.f);
        if(attention==L"Flashing"&&NativeMotion(app.model)){auto animation=compositor.CreateScalarKeyFrameAnimation();animation.InsertKeyFrame(0,0);animation.InsertKeyFrame(1,1,compositor.CreateCubicBezierEasingFunction({.42f,0},{.58f,1}));animation.Duration(std::chrono::milliseconds(500));animation.Direction(AnimationDirection::Alternate);animation.IterationBehavior(AnimationIterationBehavior::Forever);v.attention.StartAnimation(L"Opacity",animation);}v.attentionState=attention;
    }

}

inline void NativeBar::SyncDockForeground(NativeDockMarkers::Frame const &markers) {
    auto &state = dockForeground;
    auto const &c = app.graphics.compositor;
    const auto side = Str(settings, L"position");
    const auto scale = dpi / 96;
    const bool vertical = Vertical();
    const bool sameGeometry = state.dpi == dpi && state.side == side;
    const bool animate = markers.motion && markers.show && sameGeometry;
    state.side = side;
    state.dpi = dpi;
    if (!markers.active && !state.line.visual) return;
    state.line.Attach(c, toolbarLayer);
    auto visual = state.line.visual;

    auto place = [&](float3 point, bool travel) {
        if (!animate || (state.owner.empty() && !travel)) {
            if (state.sliding) visual.StopAnimation(L"Offset");
            visual.Offset(point);
            state.sliding = false;
        } else if (state.point != point) {
            if (travel) {
                auto movement = c.CreateVector3KeyFrameAnimation();
                movement.InsertExpressionKeyFrame(0, L"this.StartingValue");
                movement.InsertKeyFrame(1, point, NativeDockMarkers::Ease(c));
                movement.Duration(NativeDockMarkers::Duration);
                movement.StopBehavior(AnimationStopBehavior::SetToFinalValue);
                visual.StartAnimation(L"Offset", movement);
            } else {
                // Keep the mark and destination slot on the same Dock reflow curve.
                AnimateToolbarOffset(visual, point);
            }
            state.sliding = true;
        }
        state.point = point;
    };

    if (markers.active) {
        auto const &active = *markers.active;
        if (state.owner.empty() && animate) {
            // Enter at this slot's gray dot, including when returning from a
            // foreground window outside the Dock.
            state.line.SetStyle(c, {NativeDockMarkers::Size(vertical, 3, scale), active.dotColor, 1}, false);
        }
        place(active.point, !state.owner.empty() && state.owner != active.id);
        auto ink = Preview70Theme{dark}.Accent();
        Windows::UI::Color accent{static_cast<BYTE>(ink.a * 255), static_cast<BYTE>(ink.r * 255),
                                 static_cast<BYTE>(ink.g * 255), static_cast<BYTE>(ink.b * 255)};
        state.line.SetStyle(c, {NativeDockMarkers::Size(vertical, iconSize * .5f, scale), accent, active.opacity}, animate);
        state.owner = active.id;
    } else if (!state.owner.empty()) {
        auto const &previous = markers.previous;
        if (previous) place(previous->point, true);
        state.line.SetStyle(c, {NativeDockMarkers::Size(vertical, previous && previous->running ? 3.f : 0.f, scale),
                                previous ? previous->dotColor : state.line.style.color, 0}, animate);
        state.owner.clear();
    } else if (!animate) {
        if (state.sliding) {
            visual.StopAnimation(L"Offset");
            visual.Offset(state.point);
            state.sliding = false;
        }
        state.line.SetStyle(c, state.line.style, false);
    }
}

inline void NativeBar::SyncMediaTitle(NativeToolbarVisual &v,int index,float extra){
 auto item=entries[index];bool show=dock&&Str(item,L"type")==L"Media"&&Bool(item,L"hasPlayer");
 auto clear=[&]{if(v.mediaClip)v.hoverLayer.Children().Remove(v.mediaClip);v.mediaTitle=nullptr;v.mediaClip=nullptr;v.mediaSurface=nullptr;v.mediaBytes=0;v.mediaKey.clear();};
 if(!show){if(v.mediaClip)clear();return;}
 float width=rows[index].rect.right-rows[index].rect.left;
 float height=rows[index].rect.bottom-rows[index].rect.top,viewport=std::max(8.f,width-16),ratio=dpi/96;
 bool animate=NativeMotion(app.model)&&!NativeLowPower(app.model)&&!Vertical();
 std::wstring title=rows[index].label;if(title.size()>512)title.resize(512);
 auto key=title+L":"+std::to_wstring(viewport)+L":"+std::to_wstring(dpi)+L":"+std::to_wstring(dark)+L":"+std::to_wstring(animate);
 if(key==v.mediaKey)return;
 float textWidth=std::min(MeasureToolbarText(title,11.2f)+3,1024.f),gap=NativeMediaMarquee::Gap;bool scroll=animate&&textWidth>viewport;
 float period=textWidth+gap,renderWidth=scroll?period*2:viewport;
 // Cap raster resolution; Composition handles display scaling for unusually large DPI.
 float raster=std::min(ratio,std::sqrt(262144.f/std::max(1.f,renderWidth*20*4)));
 float pw=std::ceil(renderWidth*raster),ph=std::ceil(20*raster);size_t size=static_cast<size_t>(pw)*static_cast<size_t>(ph)*4;
 size_t used=0;for(auto const &[_,other]:toolbarVisuals)used+=other.bytes+other.mediaBytes;
 if(size>270336||used-v.mediaBytes+size>8*1024*1024){clear();return;}
 if(!v.mediaClip){v.mediaClip=app.graphics.compositor.CreateContainerVisual();v.mediaTitle=app.graphics.compositor.CreateSpriteVisual();v.mediaClip.Children().InsertAtTop(v.mediaTitle);v.hoverLayer.Children().InsertAtTop(v.mediaClip);}
 v.mediaClip.Offset({(extra+8)*ratio,(extra+(Vertical()?4:height/2-18))*ratio,0});v.mediaClip.Size({viewport*ratio,20*ratio});v.mediaClip.Clip(app.graphics.compositor.CreateInsetClip());v.mediaClip.Comment(L"");
 v.mediaSurface=app.graphics.composition.CreateDrawingSurface({pw,ph},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
 auto interop=v.mediaSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT origin{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),c.put_void(),&origin));
 try{c->SetDpi(96*raster,96*raster);c->SetTransform(D2D1::Matrix3x2F::Translation(origin.x/raster,origin.y/raster));c->Clear(D2D1::ColorF(0,0));NativePaint p(c.get(),app.graphics,dark);p.Text(title,{0,0,scroll?textWidth:viewport,20},11.2f,p.theme.Ink(),600);if(scroll)p.Text(title,{period,0,period+textWidth,20},11.2f,p.theme.Ink(),600);check_hresult(interop->EndDraw());}catch(...){interop->EndDraw();throw;}
 v.mediaTitle.Brush(app.graphics.compositor.CreateSurfaceBrush(v.mediaSurface));v.mediaTitle.Size({renderWidth*ratio,20*ratio});v.mediaTitle.StopAnimation(L"Offset");v.mediaTitle.Offset({0,0,0});
 if(scroll){auto motion=app.graphics.compositor.CreateVector3KeyFrameAnimation();motion.InsertKeyFrame(0,{0,0,0});motion.InsertKeyFrame(1,{-period*ratio,0,0},app.graphics.compositor.CreateLinearEasingFunction());motion.Duration(std::chrono::milliseconds(static_cast<int>(period/NativeMediaMarquee::Speed*1000)));motion.IterationBehavior(AnimationIterationBehavior::Forever);v.mediaTitle.StartAnimation(L"Offset",motion);}
 v.mediaBytes=size;v.mediaKey=key;
}

// Resize the media plate as geometry, not as a freshly swapped bitmap. Text and
// controls keep their pixel size; the compositor follows the plate's centre and
// clips the title to its current width. No frame callback or extra raster copy.
inline void NativeBar::SyncMediaSize(NativeToolbarVisual &v,int index,float extra,bool fresh){
    if(!dock||Str(entries[index],L"type")!=L"Media")return;
    auto &c=app.graphics.compositor;float s=dpi/96;auto r=rows[index].rect;
    float2 next{(r.right-r.left)*s,(r.bottom-r.top)*s};bool created=!v.mediaGeometry;
    if(created){
        v.mediaBody=c.CreateShapeVisual();v.mediaGeometry=c.CreateRoundedRectangleGeometry();v.mediaBrush=c.CreateColorBrush();
        auto plate=c.CreateSpriteShape(v.mediaGeometry);plate.FillBrush(v.mediaBrush);v.mediaBody.Shapes().Append(plate);v.hoverLayer.Children().InsertAtBottom(v.mediaBody);
    }
    auto color=Preview70Theme{dark}.Film(true);v.mediaBrush.Color({static_cast<BYTE>(std::lround(color.a*255)),255,255,255});
    bool changed=created||next.x!=v.mediaSize.x||next.y!=v.mediaSize.y;
    if(changed){
        bool animate=!created&&!fresh&&!barDrag&&NativeMotion(app.model);
        // Reserve overshoot once; normal frames only animate geometry.Size.
        v.mediaBody.Size({std::max(next.x,v.mediaSize.x)+std::abs(next.x-v.mediaSize.x)*.13f+2*extra*s,std::max(next.y,v.mediaSize.y)+std::abs(next.y-v.mediaSize.y)*.13f+2*extra*s});
        v.mediaGeometry.Offset({extra*s,extra*s});v.mediaGeometry.CornerRadius({iconSize*.25f*s,iconSize*.25f*s});
        if(animate){
            auto a=c.CreateVector2KeyFrameAnimation();a.InsertExpressionKeyFrame(0,L"this.StartingValue");a.SetVector2Parameter(L"destination",next);
            for(int i=1;i<=40;++i){float p=i/40.f,k=NativeInteractionMotion::DockSpring(p);a.InsertExpressionKeyFrame(p,L"this.StartingValue * (1 - "+std::to_wstring(k)+L") + destination * "+std::to_wstring(k),c.CreateLinearEasingFunction());}
            a.Duration(std::chrono::milliseconds(NativeInteractionMotion::DockBodyMs));v.mediaGeometry.StartAnimation(L"Size",a);
            if(!v.mediaResizeAt)v.visual.Opacity(0);
            NativeInteractionMotion::Opacity(c,v.visual,1,NativeInteractionMotion::DockMs);
            if(v.mediaClip){if(!v.mediaResizeAt)v.mediaClip.Opacity(0);NativeInteractionMotion::Opacity(c,v.mediaClip,1,NativeInteractionMotion::DockMs);}
            v.mediaResizeAt=GetTickCount64();
            if(!SetTimer(hwnd,DockBodyTimer,NativeInteractionMotion::DockBodyMs+16,nullptr)){v.mediaGeometry.StopAnimation(L"Size");v.mediaGeometry.Size(next);v.mediaResizeAt=0;v.visual.StopAnimation(L"Opacity");v.visual.Opacity(1);if(v.mediaClip){v.mediaClip.StopAnimation(L"Opacity");v.mediaClip.Opacity(1);}}
        }else {v.mediaGeometry.StopAnimation(L"Size");v.mediaGeometry.Size(next);v.mediaResizeAt=0;v.visual.StopAnimation(L"Opacity");v.visual.Opacity(1);if(v.mediaClip){v.mediaClip.StopAnimation(L"Opacity");v.mediaClip.Opacity(1);}}
        v.mediaSize=next;
        v.visual.AnchorPoint({.5f,.5f});auto centre=c.CreateExpressionAnimation(L"Vector3(plate.Size.X * .5 + pad, plate.Size.Y * .5 + pad, 0)");centre.SetReferenceParameter(L"plate",v.mediaGeometry);centre.SetScalarParameter(L"pad",extra*s);v.visual.StartAnimation(L"Offset",centre);
        auto clip=c.CreateInsetClip();auto horizontal=c.CreateExpressionAnimation(L"Max(0, (pixels - plate.Size.X) * .5)");horizontal.SetReferenceParameter(L"plate",v.mediaGeometry);horizontal.SetScalarParameter(L"pixels",v.visual.Size().x);clip.StartAnimation(L"LeftInset",horizontal);clip.StartAnimation(L"RightInset",horizontal);
        auto vertical=c.CreateExpressionAnimation(L"Max(0, (pixels - plate.Size.Y) * .5)");vertical.SetReferenceParameter(L"plate",v.mediaGeometry);vertical.SetScalarParameter(L"pixels",v.visual.Size().y);clip.StartAnimation(L"TopInset",vertical);clip.StartAnimation(L"BottomInset",vertical);v.visual.Clip(clip);
    }
    auto side=Str(settings,L"position");if(changed||v.mediaBody.Comment()!=side){
        auto pivot=c.CreateExpressionAnimation(side==L"Left"?L"Vector3(pad, plate.Size.Y * .5 + pad, 0)":side==L"Right"?L"Vector3(plate.Size.X + pad, plate.Size.Y * .5 + pad, 0)":side==L"Top"?L"Vector3(plate.Size.X * .5 + pad, pad, 0)":L"Vector3(plate.Size.X * .5 + pad, plate.Size.Y + pad, 0)");
        pivot.SetReferenceParameter(L"plate",v.mediaGeometry);pivot.SetScalarParameter(L"pad",extra*s);v.hoverLayer.StartAnimation(L"CenterPoint",pivot);v.mediaBody.Comment(side);
    }
    if(v.mediaClip&&(changed||v.mediaClip.Comment()!=L"media-size-bound")){
        auto viewport=c.CreateExpressionAnimation(L"Vector2(Max(minimum, plate.Size.X - padding), line)");viewport.SetReferenceParameter(L"plate",v.mediaGeometry);viewport.SetScalarParameter(L"minimum",8*s);viewport.SetScalarParameter(L"padding",16*s);viewport.SetScalarParameter(L"line",20*s);v.mediaClip.StartAnimation(L"Size",viewport);v.mediaClip.Comment(L"media-size-bound");
    }
}
