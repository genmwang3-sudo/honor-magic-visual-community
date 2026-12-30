#pragma once
#include "native-card-text.h"
#include "native-bilibili-layout.h"
inline void NativeBiliLoadLogo(App &app){
    if(app.bilibiliLogoTried)return;app.bilibiliLogoTried=true;
    try{
        wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))return;
        auto path=std::filesystem::path(executable).parent_path()/L"card-assets"/L"bilibili.png";
        com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));UINT w=0,h=0;frame->GetSize(&w,&h);if(!w||!h||w>4096||h>4096)return;
        com_ptr<IWICBitmapScaler> scaler;check_hresult(app.graphics.wic->CreateBitmapScaler(scaler.put()));check_hresult(scaler->Initialize(frame.get(),128,128,WICBitmapInterpolationModeFant));
        com_ptr<IWICFormatConverter> converter;check_hresult(app.graphics.wic->CreateFormatConverter(converter.put()));check_hresult(converter->Initialize(scaler.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        com_ptr<ID2D1DeviceContext> c;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,c.put()));check_hresult(c->CreateBitmapFromWicBitmap(converter.get(),nullptr,app.bilibiliLogo.bitmap.put()));app.bilibiliLogo.bytes=128*128*4;
    }catch(...){app.bilibiliLogo={};}
}
inline JsonObject NativeBiliData(Window &window){auto value=window.app.model.bilibiliData;return value?value:JsonObject{};}
inline JsonArray NativeBiliRows(Window &window,Tile const &tile){auto data=NativeBiliData(window);auto view=window.bilibiliViews[tile.key];return data.GetNamedArray(view==L"following"?L"following":L"dynamic",JsonArray{});}
// Header-only compatibility helper; production input uses NativeBiliTargetAt.
inline int NativeBiliHit(float x,float y,float w,float h,bool qr,bool logged,bool available,std::array<D2D1_RECT_F,2> const *tabs=nullptr){
    if(x<0||y<0||x>w||y>h)return -1;
    if(tabs)for(int i=0;i<2;++i)if(Inside((*tabs)[i],x,y))return 20+i;
    if(y>=6&&y<=32){if(x>=w-34)return available?(logged?14:11):22;if(x>=w-60)return logged?13:22;}
    if(qr)return -1;if(!available)return 22;if(!logged)return 11;return -1;
}
inline void NativeBiliLoadImages(App &app){
    auto data=app.model.bilibiliData;if(!data){app.bilibiliIcons.clear();app.bilibiliPng.clear();return;}
    auto images=data.GetNamedObject(L"images",JsonObject{});std::set<std::wstring> live;
    auto load=[&](std::wstring const &key,winrt::hstring const &png){
        if(png.empty()||png.size()>90000||live.size()>=10)return;
        live.insert(key);
        if(auto old=app.bilibiliPng.find(key);old!=app.bilibiliPng.end()&&old->second==png){
            old->second=png; // Keep only the current snapshot's HSTRING alive.
            return;
        }
        app.bilibiliIcons.erase(key);
        app.bilibiliPng[key]=png;
        try{
            for(auto const &[other,source]:app.bilibiliPng){
                if(other==key||source!=png)continue;
                if(auto i=app.bilibiliIcons.find(other);i!=app.bilibiliIcons.end()){
                    app.bilibiliIcons[key]=i->second;
                    return;
                }
            }
            Preview70Icons decode;
            decode.Load(app.graphics,key,png);
            if(auto i=decode.values.find(key);i!=decode.values.end())app.bilibiliIcons[key]=std::move(i->second);
        }catch(...){app.bilibiliPng.erase(key);}
    };
    for(auto const &item:images)
        if(auto value=item.Value();value.ValueType()==JsonValueType::String)load(std::wstring(item.Key()),value.GetString());
    if(auto qr=data.TryLookup(L"qrPng");qr&&qr.ValueType()==JsonValueType::String)load(L"qr",qr.GetString());
    // Load can reject a malformed image without inserting a bitmap. Expire both maps independently.
    auto stale=[&](auto const &item){return !live.contains(item.first);};
    std::erase_if(app.bilibiliIcons,stale);
    std::erase_if(app.bilibiliPng,stale);
}
inline void NativeBiliAvatar(Window &window,NativePaint &p,std::wstring const &url,std::wstring const &name,D2D1_RECT_F r){
    auto pink=D2D1::ColorF(0xfb7299);p.Fill(r,D2D1::ColorF(0xfb7299,.2f),(r.right-r.left)/2);
    if(auto found=window.app.bilibiliIcons.find(url);found!=window.app.bilibiliIcons.end()){
        com_ptr<ID2D1Factory> factory;p.c->GetFactory(factory.put());com_ptr<ID2D1EllipseGeometry> clip;factory->CreateEllipseGeometry({{(r.left+r.right)/2,(r.top+r.bottom)/2},(r.right-r.left)/2,(r.bottom-r.top)/2},clip.put());p.c->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),clip.get()),nullptr);p.c->DrawBitmap(found->second.bitmap.get(),r,1,D2D1_INTERPOLATION_MODE_LINEAR);p.c->PopLayer();
    }else p.Text(name.empty()?L"B":name.substr(0,1),r,9,pink,600,DWRITE_TEXT_ALIGNMENT_CENTER);
}
inline NativeBiliLayout NativeBiliPlan(NativePaint &p,float w,float h,bool following,std::wstring const&badge=L"",std::wstring const&account=L""){
    return NativeBiliMakeLayout(w,h,following,[&](auto const&text,float font,int weight){return NativeCardMeasure(p.graphics,text,p.FontSize(font),weight);},badge,account);
}
inline NativeBiliLayout NativeBiliInputPlan(Window &window,Tile const&tile,float w,float h,bool following,std::wstring const&badge=L"",std::wstring const&account=L""){
    auto bounds=window.CardBounds(tile.key);float scale=std::max(.01f,(bounds.right-bounds.left)/std::max(1.f,w)),floor=NativeCardType::ReadabilityFloor(window.RootUnit());
    return NativeBiliMakeLayout(w,h,following,[&](auto const&text,float font,int weight){return NativeCardMeasure(window.app.graphics,text,NativeCardType::Font(font,floor,scale),weight);},badge,account);
}
inline NativeBiliHeaderLayout NativeBiliHeader(NativePaint &p,float w,std::wstring const &badge){return NativeBiliPlan(p,w,184,false,badge).heading;}
inline D2D1_RECT_F NativeBiliTimeBounds(NativePaint &p,std::wstring const &when,float w,float y,float textLeft=154){
    float available=std::max(0.f,w-14-textLeft),width=when.empty()?0.f:std::min(NativeCardTextWidth(p,when,NativeCardType::Caption)+2,available*.33f);
    return {w-14-width,y,w-14,y+28};
}
struct NativeBiliTextBounds {D2D1_RECT_F author{},body{},time{};};
inline NativeBiliTextBounds NativeBiliListTextBounds(NativePaint &p,D2D1_RECT_F row,std::wstring const &author,std::wstring const &when){
    using namespace NativeCardLayout;NativeBiliTextBounds r;float left=std::min(row.right,row.left+25);
    r.time=NativeBiliTimeBounds(p,when,row.right+14,row.top,left);r.time=Clamp(r.time,row);
    float right=std::max(left,r.time.left-(when.empty()?0.f:6.f));
    if(Height(row)>=40){
        float mid=row.top+Height(row)*.48f;r.author=Clamp({left,row.top,right,mid},row);r.body=Clamp({left,mid,row.right,row.bottom},row);r.time.bottom=mid;
    }else{
        float available=std::max(0.f,right-left),name=std::min(NativeCardTextWidth(p,author,NativeCardType::Body,500)+2,available*.30f);
        r.author=Clamp({left,row.top+2,left+name,row.bottom-2},row);r.body=Clamp({std::min(right,left+name+8),row.top,right,row.bottom},row);
    }return r;
}
inline NativeBiliTextBounds NativeBiliDetailTextBounds(NativePaint &p,D2D1_RECT_F row,std::wstring const &author){
    using namespace NativeCardLayout;NativeBiliTextBounds r;float left=row.left+10,nameLeft=left+25;
    float nameRight=std::min(nameLeft+NativeCardTextWidth(p,author,NativeCardType::Body,500)+2,left+std::max(25.f,(row.right-left-8)*.32f));
    r.author=Clamp({nameLeft,row.top+8,nameRight,row.top+28},row);
    r.body=Clamp({nameRight+8,row.top+6,row.right-8,row.bottom-8},row);
    r.time=Clamp({left,row.bottom-21,nameRight,row.bottom-4},row);return r;
}
// Legacy geometry accessors retain their nominal 376-wide, 28-unit contract.
// Live rendering, navigation and hit testing all use the measured plan instead.
inline int NativeBiliCapacity(float h,bool following){return NativeCardLayout::VisibleRows(NativeCardLayout::Divide(376,h,28,20).body,28)*(following?2:1);}
inline D2D1_RECT_F NativeBiliCell(int index,float w,float h,bool following,bool detail){NativeBiliLayout r;r.bands=NativeCardLayout::Divide(w,h,28,20);r.columns=following?2:1;return r.Cell(index,following,detail);}
inline std::wstring NativeBiliBadge(JsonObject const &data,bool following){return !Bool(data,L"loggedIn")?L"":following?std::to_wstring(static_cast<int>(Num(data,L"followingTotal")))+L" 位关注":std::to_wstring(static_cast<int>(Num(data,L"unread")))+L" 条未读";}
inline int NativeBiliInterval(Tile const &tile) {
    auto settings=tile.card.GetNamedObject(L"settings",JsonObject{});
    int value=static_cast<int>(Num(settings,L"rotationMs",4500));
    return value==0||value==3000||value==4500||value==7000?value:4500;
}
inline void PaintNativeBilibili(Window &window,NativePaint &p,Tile const &tile,float w,float h){
    auto data=NativeBiliData(window);auto &state=window.bilibiliStates[tile.key];
    bool ready=Bool(data,L"available"),logged=Bool(data,L"loggedIn"),qr=Bool(data,L"qrActive"),following=window.bilibiliViews[tile.key]==L"following";
    auto ink=p.theme.Ink(),muted=p.theme.MaterialMuted(),accent=p.theme.Accent();
    auto plan=NativeBiliPlan(p,w,h,following,NativeBiliBadge(data,following),Str(data,L"accountName"));auto header=plan.heading;window.bilibiliTabs[tile.key]=header.tabs;
    NativeBiliLoadLogo(window.app);
    if(window.app.bilibiliLogo.bitmap&&NativeCardLayout::Present(plan.logo))p.c->DrawBitmap(window.app.bilibiliLogo.bitmap.get(),plan.logo,1,D2D1_INTERPOLATION_MODE_LINEAR);
    else if(NativeCardLayout::Present(plan.logo))NativeCardText(p,L"B",plan.logo,NativeCardType::Title,700,DWRITE_TEXT_ALIGNMENT_CENTER,&accent);
    NativeCardText(p,L"bilibili",header.brand,NativeCardType::Title,NativeCardType::TitleWeight);
    for(int i=0;i<2;i++){auto rect=header.tabs[i];bool selected=following==(i==1);if(selected)p.Fill(rect,p.theme.Raised(),6);auto color=selected?accent:muted;NativeCardText(p,i?L"关注":L"动态",rect,NativeCardType::Caption,500,DWRITE_TEXT_ALIGNMENT_CENTER,&color);}
    NativeCardText(p,NativeBiliBadge(data,following),header.badge,NativeCardType::Caption,500,DWRITE_TEXT_ALIGNMENT_LEADING,&muted);
    if(logged)NativeCardText(p,Str(data,L"accountName"),header.account,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_LEADING,&muted);
    auto icon=[&](std::wstring const&name,D2D1_RECT_F r,D2D1_COLOR_F color){if(NativeCardLayout::Present(r))p.Icon(name,NativeCardLayout::Inset(r,5,5),color);};
    icon(state.detail?L"list":L"grid",plan.detailButton,muted);icon(L"refresh",plan.refreshButton,muted);icon(L"user",plan.accountButton,state.account?accent:muted);
    if(qr){
        p.Fill(plan.qrImage,D2D1::ColorF(0xffffff),8);
        if(auto image=window.app.bilibiliIcons.find(L"qr");image!=window.app.bilibiliIcons.end())p.c->DrawBitmap(image->second.bitmap.get(),NativeCardLayout::Inset(plan.qrImage,4,4),1,D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        NativeCardText(p,L"扫码登录 B 站",plan.qrTitle,NativeCardType::Body,600);
        NativeCardTextLines(p,Str(data,L"qrMessage"),plan.qrMessage,NativeCardType::Caption,400,3);
        NativeCardText(p,NativeCardLayout::Width(plan.qrRefresh)<90?L"刷新":L"刷新二维码",plan.qrRefresh,NativeCardType::Caption,500,DWRITE_TEXT_ALIGNMENT_LEADING,&accent);
        NativeCardText(p,L"取消",plan.qrCancel,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_CENTER,&muted);
    }else if(state.account&&logged){
        NativeBiliAvatar(window,p,Str(data,L"accountAvatar"),Str(data,L"accountName"),plan.accountAvatar);
        NativeCardText(p,Str(data,L"accountName"),plan.accountName,NativeCardType::Title,600);
        NativeCardText(p,L"已登录",plan.accountStatus,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_LEADING,&muted);
        std::array<std::wstring,3> names{L"我的主页",L"扫码换号",L"退出登录"};
        for(int i=0;i<3;i++){auto r=plan.accountActions[i];p.Fill(r,p.theme.Raised(),8);auto color=i==2?D2D1::ColorF(0xdb4555):ink;NativeCardText(p,names[i],NativeCardLayout::Inset(r,4,2),NativeCardType::Body,400,DWRITE_TEXT_ALIGNMENT_CENTER,&color);}
    }else if(!ready||!logged){
        NativeCardTextLines(p,ready?L"登录后查看关注动态":Str(data,L"message"),plan.retryMessage,NativeCardType::Body,500,4);
        p.Fill(plan.retryButton,p.theme.Raised(),8);NativeCardText(p,ready?L"扫码登录":L"重试连接",plan.retryButton,NativeCardType::Body,500,DWRITE_TEXT_ALIGNMENT_CENTER,&accent);
    }else{
        auto rows=NativeBiliRows(window,tile);int count=static_cast<int>(rows.Size()),capacity=state.detail?plan.DetailCapacity(following):plan.Capacity(),pages=plan.DetailPages(following,count);
        state.page=std::clamp(state.page,0,pages-1);state.scroll=std::clamp(state.scroll,0,std::max(0,count-capacity));int start=state.detail?state.page*capacity:state.scroll;
        if(!count)NativeCardText(p,Bool(data,L"refreshing")?L"正在同步…":following?L"关注的 UP 主暂无新动态":L"暂无动态",plan.bands.body,NativeCardType::Body,400,DWRITE_TEXT_ALIGNMENT_CENTER,&muted);
        for(int i=0;i<capacity&&start+i<count;i++){
            auto row=rows.GetAt(start+i).GetObject();auto rect=plan.Cell(i,following,state.detail);if(!NativeCardLayout::Present(rect))continue;
            if(state.detail)p.Fill(rect,p.theme.Raised(),8);
            p.c->PushAxisAlignedClip(rect,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            struct RowClip{ID2D1DeviceContext*c;~RowClip(){c->PopAxisAlignedClip();}}rowClip{p.c};
            float left=rect.left+(state.detail?10.f:0),top=rect.top+(state.detail?8.f:4),side=state.detail&&following?28.f:18.f;
            auto avatar=NativeCardLayout::Clamp({left,top,left+side,top+side},rect);NativeBiliAvatar(window,p,Str(row,L"avatarUrl"),Str(row,L"author"),avatar);
            if(following){
                NativeCardText(p,Str(row,L"author"),NativeCardLayout::Clamp({left+side+7,top,rect.right-6,top+std::max(side,20.f)},rect),NativeCardType::Body,500);
                if(state.detail){
                    float label=NativeCardLayout::Height(rect)<110?29.f:36.f;
                    NativeCardText(p,Str(row,L"tagLabel"),NativeCardLayout::Clamp({left,top+label,rect.right-8,top+label+18},rect),NativeCardType::Caption);
                    NativeCardTextLines(p,Str(row,L"text"),NativeCardLayout::Clamp({left,top+label+19,rect.right-8,rect.bottom-6},rect),NativeCardType::Body,400,5);
                }
            }else if(state.detail){
                auto text=NativeBiliDetailTextBounds(p,rect,Str(row,L"author"));NativeCardText(p,Str(row,L"author"),text.author,NativeCardType::Body,500);
                NativeCardTextLines(p,Str(row,L"text"),text.body,NativeCardType::Body,400,5);NativeCardText(p,Str(row,L"when"),text.time,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_LEADING,&muted);
            }else{
                auto text=NativeBiliListTextBounds(p,rect,Str(row,L"author"),Str(row,L"when"));NativeCardText(p,Str(row,L"author"),text.author,NativeCardType::Body,500);
                NativeCardText(p,Str(row,L"text"),text.body,NativeCardType::Body);NativeCardText(p,Str(row,L"when"),text.time,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_TRAILING,&muted);
            }
        }
        if(state.detail){icon(L"left",plan.previous,muted);NativeCardText(p,std::to_wstring(state.page+1)+L" / "+std::to_wstring(pages),plan.page,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_CENTER,&muted);icon(L"right",plan.next,muted);}
    }
    if(!state.detail||state.account||qr){NativeCardText(p,logged?Str(data,L"updatedText"):L"账号仅保存在本机",plan.footerStatus,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_LEADING,&muted);NativeCardText(p,logged?L"查看全部 ›":L"B 站动态",plan.footerAction,NativeCardType::Caption,400,DWRITE_TEXT_ALIGNMENT_TRAILING,&accent);}
}
inline void Window::BilibiliClick(Tile const&tile,float x,float y,float w,float h){
    auto data=NativeBiliData(*this);auto &state=bilibiliStates[tile.key];bool logged=Bool(data,L"loggedIn"),qr=Bool(data,L"qrActive"),following=bilibiliViews[tile.key]==L"following";auto rows=NativeBiliRows(*this,tile);
    auto plan=NativeBiliInputPlan(*this,tile,w,h,following,NativeBiliBadge(data,following),Str(data,L"accountName"));int capacity=state.detail?plan.DetailCapacity(following):plan.Capacity();int start=state.detail?state.page*capacity:std::clamp(state.scroll,0,std::max(0,static_cast<int>(rows.Size())-capacity));
    auto hit=NativeBiliTargetAt(plan,x,y,following,state.detail,state.account,qr,logged,Bool(data,L"available"),static_cast<int>(rows.Size()),start);
    using K=NativeBiliTargetKind;
    switch(hit.kind){
    case K::Account:if(!logged&&!qr)CardAction(tile.key,Bool(data,L"available")?L"bili-qr":L"bili-retry");else ChangeBilibili(tile,[&]{state.account=!state.account;});break;
    case K::Refresh:CardAction(tile.key,L"bili-refresh");break;
    case K::Detail:ChangeBilibili(tile,[&]{state.detail=!state.detail;state.account=false;});break;
    case K::Tab:ChangeBilibili(tile,[&]{bilibiliViews[tile.key]=hit.index?L"following":L"dynamic";state.scroll=state.page=0;state.account=false;});break;
    case K::Retry:CardAction(tile.key,Bool(data,L"available")?L"bili-qr":L"bili-retry");break;
    case K::QrRefresh:case K::SwitchAccount:CardAction(tile.key,L"bili-qr");break;
    case K::QrCancel:CardAction(tile.key,L"bili-cancel");break;
    case K::Profile:CardAction(tile.key,L"bili-profile");break;
    case K::Logout:CardAction(tile.key,L"bili-logout");break;
    case K::Previous:case K::Next:ChangeBilibili(tile,[&]{int pages=plan.DetailPages(following,static_cast<int>(rows.Size()));state.page=(state.page+(hit.kind==K::Previous?-1:1)+pages)%pages;});break;
    case K::OpenAll:CardAction(tile.key,L"bili-open",-1);break;
    case K::Row:CardAction(tile.key,L"bili-open",hit.index);break;
    default:break;
    }
}
inline bool Window::BilibiliWheel(Tile const&tile,int delta){
    auto &state=bilibiliStates[tile.key];if(state.account||Bool(NativeBiliData(*this),L"qrActive"))return true;
    auto count=static_cast<int>(NativeBiliRows(*this,tile).Size());auto size=NativeCardGeometry::RenderContent(tile,CardBounds(tile.key));bool following=bilibiliViews[tile.key]==L"following";
    auto plan=NativeBiliInputPlan(*this,tile,size.x,size.y,following);
    if(state.detail)ChangeBilibili(tile,[&]{int pages=plan.DetailPages(following,count);state.page=std::clamp(state.page+(delta>0?-1:1),0,pages-1);});
    else{ResetCardContentMotion();state.scroll=std::clamp(state.scroll+(delta>0?-1:1)*plan.columns,0,std::max(0,count-plan.Capacity()));DrawCards(true,L"system.bilibili");}return true;
}
inline bool Window::BilibiliKey(UINT key) {
    auto tile=Find(focusKey);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.bilibili"||(GetKeyState(VK_CONTROL)&0x8000))return false;
    auto size=NativeCardGeometry::RenderContent(*tile,CardBounds(tile->key));auto &state=bilibiliStates[tile->key];
    if(key==VK_ESCAPE&&(state.account||state.detail)) {ChangeBilibili(*tile,[&]{state.account=state.detail=false;});return true;}
    if(key==VK_LEFT||key==VK_RIGHT) {
        if(state.detail)BilibiliWheel(*tile,key==VK_LEFT?120:-120);
        else ChangeBilibili(*tile,[&]{bilibiliViews[tile->key]=key==VK_RIGHT?L"following":L"dynamic";state.scroll=state.page=0;});
        return true;
    }
    if(key==VK_RETURN||key==VK_SPACE){
        auto data=NativeBiliData(*this);bool following=bilibiliViews[tile->key]==L"following";
        auto plan=NativeBiliInputPlan(*this,*tile,size.x,size.y,following,NativeBiliBadge(data,following),Str(data,L"accountName"));
        auto box=Bool(data,L"qrActive")?plan.qrRefresh:state.account?plan.accountActions[0]:!Bool(data,L"available")||!Bool(data,L"loggedIn")?plan.retryButton:plan.Cell(0,following,state.detail);
        if(NativeCardLayout::Present(box))BilibiliClick(*tile,(box.left+box.right)/2,(box.top+box.bottom)/2,size.x,size.y);return true;
    }
    return false;
}
inline void Window::ChangeBilibili(Tile const &tile,std::function<void()> change){
    ChangeCardContent(tile,std::move(change));bilibiliStates[tile.key].rotateAt=0;ScheduleBilibiliRotation();
}
inline int NativeBiliRotationPages(Window &window,Tile const &tile){
    auto size=NativeCardGeometry::RenderContent(tile,window.CardBounds(tile.key));
    bool following=window.bilibiliViews[tile.key]==L"following";
    auto plan=NativeBiliInputPlan(window,tile,size.x,size.y,following);
    return plan.DetailPages(following,static_cast<int>(NativeBiliRows(window,tile).Size()));
}
inline void Window::ScheduleBilibiliRotation() {
    if(hwnd)KillTimer(hwnd,BilibiliRotateTimer);
    std::erase_if(bilibiliStates,[&](auto const &entry){auto tile=Find(entry.first);return !tile||!tile->card||Str(tile->card,L"type")!=L"system.bilibili";});
    bool active=hwnd&&app.model.components&&!app.stopping&&!app.stageDesktopHidden&&!sessionPaused&&!(app.model.desktopRuntime&&desktopVisibility==false)&&!GridEditing()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&!dragging&&!pressed&&!outgoingPage&&!NativeLowPower(app.model);
    ULONGLONG now=GetTickCount64(),next=MAXULONGLONG;
    for(auto &[key,state]:bilibiliStates) {
        if(!active||!state.detail||state.account||!IsOnscreen(key)||DragSourceHidden(key)){
            state.rotateAt=0;state.interval=0;continue;
        }
        auto tile=Find(key);auto data=NativeBiliData(*this);
        int interval=tile?NativeBiliInterval(*tile):0;
        bool wanted=interval&&Bool(data,L"loggedIn")&&!Bool(data,L"qrActive")&&
            NativeBiliLayout::NeedsRotation(static_cast<int>(NativeBiliRows(*this,*tile).Size()),
                [&]{return NativeBiliRotationPages(*this,*tile);});
        if(!wanted){state.rotateAt=0;state.interval=0;continue;}
        if(!state.rotateAt||state.interval!=interval){state.rotateAt=now+interval;state.interval=interval;}
        next=std::min(next,state.rotateAt);
    }
    if(next!=MAXULONGLONG)SetTimer(hwnd,BilibiliRotateTimer,static_cast<UINT>(std::clamp<ULONGLONG>(next>now?next-now:1,1,7000)),nullptr);
}
inline void Window::TickBilibiliRotation() {
    if(app.model.desktopRuntime&&MonitorCoveredByFullscreen()){ScheduleBilibiliRotation();return;}
    auto now=GetTickCount64();
    for(auto &[key,state]:bilibiliStates)if(state.rotateAt&&state.rotateAt<=now) {
        auto tile=Find(key);if(!tile)continue;
        POINT cursor{};bool hovered=GetCursorPos(&cursor)&&ScreenToClient(hwnd,&cursor)&&Inside(RootBounds(key),cursor.x*96/dpi,cursor.y*96/dpi);
        state.rotateAt=now+NativeBiliInterval(*tile);
        if(!hovered&&IsWindowVisible(hwnd)&&!sessionPaused) {
            ChangeBilibili(*tile,[&]{int pages=NativeBiliRotationPages(*this,*tile);state.page=(state.page+1)%pages;});break;
        }
    }
    ScheduleBilibiliRotation();
}
