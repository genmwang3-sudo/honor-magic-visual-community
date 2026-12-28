#pragma once
#include "native-handoff-title-checks.h"
namespace NativeR3NotificationChecks {
struct Receipt{int checks=0,failures=0,scenes=0,images=0;};
inline Receipt Run(App &app,std::wstring const &output,std::function<void()> const &resetTransport){
    using namespace NativeHandoffTitleChecks;std::filesystem::create_directories(output);Receipt receipt;JsonArray assertions,cases;std::wstring scene;
    auto expect=[&](bool pass,wchar_t const *name){++receipt.checks;receipt.failures+=!pass;JsonObject row;Put(row,L"scene",scene);Put(row,L"name",std::wstring(name));row.Insert(L"pass",JsonValue::CreateBooleanValue(pass));assertions.Append(row);};
    auto priorShell=std::move(app.shell);auto priorCallbacks=std::move(app.callbacks);auto prefs=app.model.preferences;
    struct Restore{App &app;std::unique_ptr<NativeShell> shell;std::map<long long,std::function<void(JsonObject const&)>> callbacks;JsonObject prefs;~Restore(){app.callbacks.clear();app.shell.reset();app.shell=std::move(shell);app.callbacks=std::move(callbacks);app.model.preferences=prefs;}}restore{app,std::move(priorShell),std::move(priorCallbacks),prefs};
    app.model.preferences=JsonObject{};app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(false));app.shell=std::make_unique<NativeShell>(app,false);auto &shell=*app.shell;
    auto bar=std::make_unique<NativeBar>(app,shell,L"owned-notice-bar",false);bar->monitor=L"owned";bar->primary=true;bar->visible=false;bar->width=320;bar->height=32;
    bar->data=JsonObject::Parse(LR"({"toolbar":{"left":[],"center":[],"right":[]},"focused":{},"hostPid":0})");bar->settings=JsonObject{};
    bar->hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned notification metadata",WS_POPUP,-30000,-30000,320,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);if(!bar->hwnd)throw_last_error();
    Put(bar->data,L"hostPid",double(GetCurrentProcessId()));shell.bars[L"owned"]=std::move(bar);
    com_ptr<ID2D1DeviceContext> resource;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,resource.put()));
    std::vector<BYTE> bytes(64*64*4);for(size_t p=0;p<bytes.size();p+=4){bytes[p]=197;bytes[p+1]=20;bytes[p+2]=247;bytes[p+3]=255;}
    Icon logo;auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);check_hresult(resource->CreateBitmap({64,64},bytes.data(),64*4,&props,logo.bitmap.put()));logo.bytes=bytes.size();
    auto foreground=GetForegroundWindow();
    auto snapshot=[&](std::wstring const &key,std::wstring const &appId,std::wstring const &icon){JsonObject data,notice;Put(notice,L"key",key);Put(notice,L"appId",appId);Put(notice,L"iconKey",icon);Put(notice,L"time",L"21:50");data.Insert(L"notification",notice);return data;};
    auto pixels=[&](NativePopup &p){return Raster(app.graphics,p.width,p.height,p.dpi,[&](auto dc){p.PaintFlyout(dc);});};
    auto colored=[&](Pixels const &p){int n=0;for(size_t i=0;i<p.bytes.size();i+=4)n+=p.bytes[i+2]>230&&p.bytes[i+1]<50&&p.bytes[i]>170&&p.bytes[i+3]>200;return n;};
    auto columns=[&](NativePopup &p,bool hasIcon){
        auto index=[&](wchar_t const *id){auto it=std::find_if(p.rows.begin(),p.rows.end(),[&](auto const &r){return r.id==id;});return it==p.rows.end()?-1:int(it-p.rows.begin());};
        int title=index(L"flyout-source-title"),body=index(L"flyout-source-body"),icon=index(L"flyout-source-icon");
        expect(title>=0&&body>=0,L"source header and body remain independent semantic regions");if(title<0||body<0)return;
        auto const &t=p.rows[title];auto const &b=p.rows[body];auto tc=NativePanelLayout::Content(t.rect),bc=NativePanelLayout::Content(b.rect);
        expect(std::abs(tc.left-p.flyoutBody.left)<.01f&&std::abs(bc.left-p.flyoutBody.left)<.01f,L"header and body draw from their actual region inner padding");
        if(hasIcon){
            auto r=p.flyoutIconBounds;float x=(r.left+r.right)/2,y=(r.top+r.bottom)/2;
            expect(t.rect.left>=r.right+NativePanelLayout::NestedGap-.01f&&b.rect.left>=r.right+NativePanelLayout::NestedGap-.01f,L"neither header nor body panel includes the leading icon column");
            expect(icon>=0&&p.Hit(x,y)==icon,L"application icon retains its own source hit target");
            expect(!p.InteractionRegion(title).Contains(x,y)&&!p.InteractionRegion(body).Contains(x,y),L"rounded hover and press masks exclude the icon");
            if(icon>=0)expect(p.rows[icon].control==L"notification-body"&&p.rows[icon].enabled,L"icon uses the same existing notification source activation");
        }else expect(icon<0,L"text-only notification has no stale icon target");
        auto region=p.InteractionRegion(body);float x=(b.rect.left+b.rect.right)/2,y=(b.rect.top+b.rect.bottom)/2;
        expect(p.Hit(x,y)==body&&region.Contains(x,y),L"body center uses the same layout and rounded hit region");
        p.interactionPoint={x,y};p.SyncInteraction(body);
        auto shown=p.interactionVisual.last,expected=region.Visible();
        expect(p.interactionVisual.active&&std::abs(shown.left-expected.left)<.01f&&std::abs(shown.right-expected.right)<.01f,L"actual retained hover visual consumes the body hit bounds");
        p.interactionVisual.Release(p.popupRoot);
    };
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(float width:{260.f,364.f,480.f})for(bool longBody:{false,true})for(bool cached:{true,false}){
        scene=(dark?L"dark-":L"light-")+std::to_wstring(int(dpi))+L"-w"+std::to_wstring(int(width))+(longBody?L"-long":L"-short")+(cached?L"-cached":L"-unknown");app.callbacks.clear();resetTransport();shell.pending.clear();shell.icons.clear();shell.iconSources.clear();shell.iconBytes=0;
        std::wstring key=L"notification-app:Owned.App!App";shell.iconSources[key]=L"notification:Owned.App!App";if(cached){shell.icons[key]=logo;shell.iconBytes=logo.bytes;shell.iconRasterEdges[key]=96;}
        auto data=snapshot(L"owned-"+scene,L"Owned.App!App",key);data.Insert(L"dark",JsonValue::CreateBooleanValue(dark));auto body=longBody?std::wstring(400,L'文')+L" English body":L"这是一条预览通知。";
        shell.Toast(data,L"应用通知",-1,body,L"@magic/notifications",L"",L"owned-"+scene,L"Owned.App!App");
        expect(shell.toast&&shell.toast->visible,L"actual NativeShell Toast shows its owned private flyout");if(!shell.toast)continue;auto &p=*shell.toast;p.materialPreview=true;p.dpi=dpi;p.width=width;p.BuildFlyout();columns(p,cached);
        auto frame=NativePanelLayout::Content(p.MaterialBounds(),NativePanelLayout::NestedGutter,NativePanelLayout::NestedGutter);float plainLeft=frame.left+NativePanelLayout::TextPadding;
        expect(cached?p.flyoutBody.left>=plainLeft+50:std::abs(p.flyoutBody.left-plainLeft)<.01f,cached?L"known application icon reserves an independent left column":L"unknown icon retains the readable text-only layout");
        expect(p.flyoutBody.right>p.flyoutBody.left&&p.height<500&&p.flyoutFullHeight>=p.flyoutBody.bottom-p.flyoutBody.top,L"long content remains in a bounded measured body");
        auto image=pixels(p);int color=colored(image);expect(cached?color>200:color==0,cached?L"actual flyout raster contains the detected sender icon":L"unknown sender never retains the prior sender icon");
        auto action=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &r){return r.id==L"flyout-source-title";});expect(action!=p.rows.end()&&p.passiveClick&&p.passiveCaptureCopy,L"source action and independent copy affordance survive icon layout");
        auto close=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &r){return r.id==L"flyout-close";});expect(close!=p.rows.end()&&p.Hit((close->rect.left+close->rect.right)/2,(close->rect.top+close->rect.bottom)/2)==int(close-p.rows.begin()),L"close remains an independent hit target");
        if(longBody){p.flyoutExpanded=true;p.BuildFlyout();columns(p,cached);p.flyoutScroll=std::max(0.f,p.flyoutFullHeight-60.f);p.BuildFlyout();columns(p,cached);p.flyoutExpanded=false;p.BuildFlyout();}
        if(dpi==192&&!longBody){Png(app.graphics,image,std::filesystem::path(output)/(scene+L".png"));++receipt.images;}
        ++receipt.scenes;JsonObject row;Put(row,L"scene",scene);Put(row,L"iconPixels",color);Put(row,L"textLeft",p.flyoutBody.left);Put(row,L"plainTextLeft",plainLeft);cases.Append(row);
        p.FinishHide(false,false);
    }
    // The real shell-icons callback and App::Packet path, with a synthetic PNG.
    auto pngPath=std::filesystem::path(output)/L"owned-logo.png";auto logoPixels=Raster(app.graphics,64,64,96,[&](auto dc){dc->DrawBitmap(logo.bitmap.get(),{0,0,64,64},1,D2D1_INTERPOLATION_MODE_LINEAR);});Png(app.graphics,logoPixels,pngPath);std::ifstream file(pngPath,std::ios::binary);std::vector<BYTE> encoded((std::istreambuf_iterator<char>(file)),{});DWORD chars=0;CryptBinaryToStringW(encoded.data(),DWORD(encoded.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&chars);std::wstring png(chars,L'\0');CryptBinaryToStringW(encoded.data(),DWORD(encoded.size()),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,png.data(),&chars);png.resize(chars);
    while(!png.empty()&&!png.back())png.pop_back();
    {
        scene=L"saved-snip";
        auto saved=JsonObject::Parse(LR"({"type":"notification-capture","saved":true,"id":"capture:owned","appId":"MagicCommunity.Snip","title":"截图工具","text":"截图已保存为 PNG\n点击缩略图复制原图。","time":"15:40","capture":{"path":"C:\\owned.png","video":false}})");
        Put(saved.GetNamedObject(L"capture"),L"png",png);
        shell.authoritative=JsonObject{};
        shell.authoritative.Insert(L"magicNotificationQuiet",JsonValue::CreateBooleanValue(true));
        app.Packet(to_string(saved.Stringify()));
        expect(!shell.toast||!shell.toast->visible,L"quiet suppresses saved banner");
        shell.authoritative=JsonObject{};
        app.Packet(to_string(saved.Stringify()));
        expect(shell.toast&&shell.toast->visible,L"local save uses the notification flyout");
        if(shell.toast&&shell.toast->visible){
            auto &p=*shell.toast;
            auto image=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &r){return r.control==L"capture-preview";});
            expect(image!=p.rows.end()&&p.passiveCaptureCopy&&p.passiveClick,L"saved capture has both actions");
            if(image!=p.rows.end()){
                auto b=image->rect;
                expect(p.Hit((b.left+b.right)/2,(b.top+b.bottom)/2)==int(image-p.rows.begin()),L"thumbnail hits copy action");
                expect(p.flyoutIconBounds.right>p.flyoutIconBounds.left&&p.flyoutBody.left>p.flyoutIconBounds.right&&p.flyoutBody.right<b.left,L"left icon and right thumbnail exclude text");
                expect(colored(pixels(p))>100,L"saved PNG appears on the first paint");
            }
            p.FinishHide(false,false);
        }
        shell.authoritative=nullptr;
    }
    auto deliver=[&](long long id,std::wstring const &key){JsonObject reply,result,row;JsonArray icons;Put(reply,L"id",double(id));reply.Insert(L"ok",JsonValue::CreateBooleanValue(true));Put(row,L"key",key);Put(row,L"png",png);icons.Append(row);result.Insert(L"icons",icons);reply.Insert(L"result",result);app.Packet(to_string(reply.Stringify()));};
    scene=L"async-current";app.callbacks.clear();resetTransport();shell.pending.clear();shell.icons.clear();shell.iconBytes=0;shell.iconSources.clear();std::wstring first=L"notification-app:First.App!App";shell.iconSources[first]=L"notification:First.App!App";auto data=snapshot(L"async-one",L"First.App!App",first);shell.Toast(data,L"异步通知",-1,L"图标稍后到达",L"@magic/notifications",L"",L"async-one",L"First.App!App");
    long long pending=app.callbacks.empty()?0:app.callbacks.rbegin()->first;expect(pending>0,L"missing icon uses the existing single shell-icons request");float before=shell.toast->flyoutBody.left;
    shell.toast->interactionPoint={before+20,shell.toast->flyoutBody.top+2};shell.toast->hover=shell.toast->Hit(shell.toast->interactionPoint.x,shell.toast->interactionPoint.y);
    expect(shell.toast->hover>=0&&shell.toast->rows[shell.toast->hover].id==L"flyout-source-body",L"stationary pointer starts inside the text-only body");
    if(pending)deliver(pending,first);expect(shell.toast->flyoutBody.left>=before+50&&colored(pixels(*shell.toast))>200,L"matching icon reply updates the actual visible flyout");
    expect(shell.toast->hover>=0&&shell.toast->rows[shell.toast->hover].id==L"flyout-source-icon"&&shell.toast->hover==shell.toast->Hit(shell.toast->interactionPoint.x,shell.toast->interactionPoint.y),L"late icon recomputes the actual target without a new pointer move");
    scene=L"async-stale";shell.toast->FinishHide(false,false);app.callbacks.clear();resetTransport();shell.pending.clear();shell.icons.clear();shell.iconBytes=0;shell.iconSources.clear();shell.iconSources[first]=L"notification:First.App!App";shell.Toast(data,L"旧通知",-1,L"旧来源",L"@magic/notifications",L"",L"async-one",L"First.App!App");pending=app.callbacks.empty()?0:app.callbacks.rbegin()->first;
    std::wstring second=L"notification-app:Second.App!App";shell.iconSources[second]=L"notification:Second.App!App";auto newer=snapshot(L"async-two",L"Second.App!App",second);shell.Toast(newer,L"新通知",-1,L"新来源",L"@magic/notifications",L"",L"async-two",L"Second.App!App");before=shell.toast->flyoutBody.left;if(pending)deliver(pending,first);expect(Str(shell.toast->Data(),L"notificationId")==L"async-two"&&shell.toast->flyoutBody.left==before&&colored(pixels(*shell.toast))==0,L"late prior sender icon cannot replace the current sender");
    expect(GetForegroundWindow()==foreground,L"passive notification checks never activate another window");shell.toast->FinishHide(false,false);app.callbacks.clear();resetTransport();
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(receipt.failures==0));Put(report,L"checks",receipt.checks);Put(report,L"failures",receipt.failures);Put(report,L"scenes",receipt.scenes);Put(report,L"images",receipt.images);report.Insert(L"assertions",assertions);report.Insert(L"cases",cases);report.Insert(L"realNotificationsRead",JsonValue::CreateBooleanValue(false));Put(report,L"scope",std::wstring(L"Actual NativeShell::Toast, shared icon cache, shell-icons reply/App::Packet, bounded private flyout and D2D pixels. No real notification permissions, applications or clipboard actions."));std::ofstream(std::filesystem::path(output)/L"notification-icons.json")<<to_string(report.Stringify());return receipt;
}
}
