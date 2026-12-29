#pragma once
#include "notification-removal-checks.h"
// Own data, unattached composition trees and hidden HWNDs. No desktop or Shell actions.
inline int CheckContextMotion(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.cardData=JsonObject{};app.model.preferences=JsonObject{};int count=0;
    auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream failure{std::filesystem::path(output+L"/failure.txt")};failure<<count<<" "<<why;throw std::runtime_error(why);}++count;};
    CheckNotificationRemoval(expect);
    for(auto style:{L"desktop",L"toolbar"})for(float dpi:{96.f,144.f,192.f})for(int items:{12,38,80}){
        NativePopup menu(app);menu.kind=L"@magic/context-menu";menu.dpi=dpi;menu.packet=JsonObject{};JsonObject data;JsonArray rows;
        Put(data,L"menuStyle",std::wstring(style));
        for(int i=0;i<items;i++){JsonObject row;Put(row,L"id",L"item:"+std::to_wstring(i));Put(row,L"label",L"命令 "+std::to_wstring(i));rows.Append(row);}
        data.Insert(L"rows",rows);menu.packet.Insert(L"data",data);float unit=dpi/96;
        menu.LayoutContext(1920/unit-12,1080/unit-12,300);menu.BuildRows();
        expect(menu.rows.size()==items&&!menu.ContextOverflows(),"Long menu lost entries or enabled scrolling");
        expect(menu.width<=1920/unit-12&&menu.height<=1080/unit-12,"Menu columns escaped work area");
        if(menu.contextColumns>1)expect(menu.height==1080/unit-12,"Columns did not use full available height first");
        for(int i=0;i<items;i++){auto const&r=menu.rows[i];expect(!r.offscreen&&r.rect.left>=6&&r.rect.right<=menu.width-6&&r.rect.top>=6&&r.rect.bottom<=menu.height-6,"Menu item clipped in column");expect(menu.Hit((r.rect.left+r.rect.right)/2,(r.rect.top+r.rect.bottom)/2)==i,"Column command mouse hit mismatch");}
        menu.focus=-1;for(int i=0;i<items;i++){menu.Key(VK_DOWN);expect(menu.focus==i&&menu.contextScroll==0,"Column command unavailable to keyboard");}
        if(items==38&&dpi==192.f){
            menu.materialPreview=true;
            AppearancePng(app.graphics,output+L"/columns-"+std::wstring(style)+L".png",menu.width,menu.height,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(0xf3f3f6));menu.PaintContext(dc);});
        }
    }
    for(bool dark:{false,true}){
        NativeToolbarSvg svg;
        AppearancePng(app.graphics,output+(dark?L"/music-note-dark.png":L"/music-note-light.png"),120,60,192,[&](auto dc){
            dc->Clear(D2D1::ColorF(dark?0x202024:0xf3f3f6));
            expect(svg.Draw(dc,L"MagicMusicNote",{12,18,36,42},D2D1::ColorF(dark?0xffffff:0x202024)),"Music-note vector failed to render");
            NativePaint paint(dc,app.graphics,dark);paint.Text(L"歌词",{44,14,112,46},16,D2D1::ColorF(dark?0xffffff:0x202024));
        });
    }
    for(float scale:{1.f,1.5f,2.f})for(auto work:{RECT{0,0,1920,1080},RECT{-1920,-200,0,880}})for(bool right:{false,true})for(bool bottom:{false,true}){
        POINT anchor{right?work.right-30:work.left+30,bottom?work.bottom-30:work.top+30};int w=static_cast<int>(300*scale),h=static_cast<int>(450*scale);auto p=NativeContextMotion::Place(anchor,work,w,h,scale,false,false,anchor.y);
        expect(p.x>=work.left&&p.y>=work.top&&p.x+w<=work.right&&p.y+h<=work.bottom,"Root menu escaped work area");
        expect(std::abs(p.origin.x-(right?296.f:4.f))<.01f&&std::abs(p.origin.y-(bottom?446.f:4.f))<.01f,"Root menu did not expand from cursor corner");
        for(bool flip:{false,true}){auto sub=NativeContextMotion::Place({p.x,p.y},work,w,h,scale,true,flip,p.y+22*scale);expect(sub.origin.x==(flip?296.f:4.f)&&std::abs(sub.origin.y-22)<.01f,"Submenu origin lost parent-facing edge");}
    }
    for(float dpi:{96.f,144.f,192.f})for(bool flip:{false,true}){
        NativePopup child(app);
        child.kind=L"@magic/context-menu";child.dpi=dpi;
        child.packet=JsonObject::Parse(LR"fixture({"data":{"menuStyle":"desktop","rows":[{"id":"screen:0","label":"Secondary display"}]},"payload":{"contextDepth":1,"contextAvoidFolder":{"left":-1540,"top":500,"right":-930,"bottom":720}}})fixture");
        RECT work{-1920,-140,0,1050};
        LONG parentRight=flip?work.right-18:-1040,parentLeft=parentRight-380;
        LONG rowCenter=419;
        float scale=dpi/96;
        auto payload=child.packet.GetNamedObject(L"payload");
        Put(payload,L"contextParentLeft",parentLeft);Put(payload,L"contextParentRight",parentRight);
        Put(payload,L"contextAnchorY",rowCenter);
        auto area=child.FitContextWork(work);
        expect(area&&EqualRect(&*area,&work),"Move-to-screen submenu inherited the folder avoidance area");
        auto bounds=child.ContextBounds({parentRight-8,rowCenter-static_cast<LONG>(20*scale)},*area);
        float left=bounds.left+static_cast<LONG>(child.contentX*scale);
        float top=bounds.top+static_cast<LONG>(child.contentY*scale);
        expect((flip?left+child.width*scale<=parentLeft:left>=parentRight)&&
            top<=rowCenter&&rowCenter<top+child.height*scale,"Move-to-screen submenu detached from its parent row");
    }
    expect(!NativeContextMotion::Contains({5,5},{300,450},16)&&NativeContextMotion::Contains({20,20},{300,450},16),"Transparent rounded corner received input");
    expect(!NativeContextMotion::Contains({0,100},{300,450},16)&&NativeContextMotion::Contains({150,225},{300,450},16),"Overshoot gutter changed hit footprint");
    app.relay=CreateWindowExW(0,L"STATIC",L"Magic menu hidden relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    auto data=JsonObject::Parse(LR"fixture({"menuStyle":"desktop","rows":[{"id":"view","label":"查看(V)","control":"submenu"},{"id":"refresh","label":"刷新(E)"},{"id":"split","control":"separator"},{"id":"new-folder","label":"新建大文件夹"},{"id":"new-card","label":"新建卡片"},{"id":"pages","label":"桌面页面","control":"submenu"},{"id":"disabled","label":"不可用项","enabled":false},{"id":"settings","label":"社区版设置"},{"id":"feedback","label":"反馈问题"}]})fixture");
    auto original=std::wstring(data.GetNamedArray(L"rows").Stringify());
    for(auto style:{L"desktop",L"toolbar"})for(bool dark:{false,true})for(float dpi:{96.f,192.f})for(int type:{0,1,2}){
        Put(data,L"menuStyle",std::wstring(style));NativePopup menu(app);menu.kind=L"@magic/context-menu";menu.width=300;menu.height=285;menu.dpi=dpi;menu.dark=dark;menu.materialPreview=true;menu.packet=JsonObject{};menu.packet.Insert(L"data",data);JsonObject payload;Put(payload,L"contextDepth",type?1.:0.);menu.packet.Insert(L"payload",payload);menu.LayoutContext(300,1080/(dpi/96),300);menu.BuildRows();menu.contextChild=type>0;menu.contextFlipped=type==2;menu.contextOrigin={type==2?296.f:4.f,type?22.f:4.f};menu.contentX=NativeContextMotion::Gutter(menu.width);menu.contentY=NativeContextMotion::Gutter(menu.height);
        auto c=app.graphics.compositor;menu.popupRoot=c.CreateContainerVisual();menu.popupScene=menu.popupRoot;menu.visual=c.CreateSpriteVisual();menu.popupRoot.Children().InsertAtTop(menu.visual);
        menu.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden context check",WS_POPUP,100,100,static_cast<int>((menu.width+menu.contentX*2)*dpi/96),static_cast<int>((menu.height+menu.contentY*2)*dpi/96),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        SetWindowLongPtrW(menu.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&menu));expect(menu.hwnd&&!IsWindowVisible(menu.hwnd),"Visible menu created during test");
        expect(menu.AnimatedContext()&&menu.MotionPanel()&&menu.PanelCloseMs()==110,"Desktop menus did not select dedicated motion");
        menu.visible=true;menu.Draw();auto pixels=menu.surface;expect(menu.surfaceBytes==static_cast<size_t>(std::ceil(300*dpi/96))*static_cast<size_t>(std::ceil(menu.height*dpi/96))*4,"Overshoot gutter enlarged the raster allocation");
        menu.AnimatePanel(false);menu.Draw();expect(menu.surface==pixels,"Menu animation allocated a duplicate foreground");expect(menu.opening&&bool(menu.popupRoot.TryGetAnimationController(L"Scale"))&&bool(menu.popupRoot.TryGetAnimationController(L"Opacity")),"Menu spring/fade is missing");
        expect(menu.popupRoot.CenterPoint().x==(menu.contentX+menu.contextOrigin.x)*dpi/96&&menu.popupRoot.CenterPoint().y==(menu.contentY+menu.contextOrigin.y)*dpi/96,"Motion anchor ignored content offset or DPI");
        if(type)expect(bool(menu.popupRoot.TryGetAnimationController(L"Offset")),"Submenu horizontal motion is missing");
        NativePopup::Proc(menu.hwnd,WM_TIMER,89,0);expect(!menu.opening&&menu.popupRoot.Scale().x==1&&!menu.popupRoot.TryGetAnimationController(L"Scale"),"Opening cleanup retained animation");
        for(int i=0;i<static_cast<int>(menu.rows.size());i++){auto const &row=menu.rows[i];if(!row.enabled||row.offscreen)continue;float x=(row.rect.left+row.rect.right)/2+menu.contentX,y=(row.rect.top+row.rect.bottom)/2+menu.contentY;expect(menu.Hit(x,y)==i,"Animated viewport changed logical hit rows");}
        expect(menu.Hit(0,0)<0,"Transparent overshoot gutter is interactive");auto bounds=menu.ContentScreenRect();expect(bounds.right-bounds.left==static_cast<LONG>(300*dpi/96),"Submenu anchor includes invisible gutter");
        menu.AnimatePanel(false);menu.AnimatePanel(true);expect(!menu.opening&&bool(menu.popupRoot.TryGetAnimationController(L"Opacity")),"Close interrupted open without exit motion");menu.ResetPanelMotion();
        expect(std::wstring(menu.Data().GetNamedArray(L"rows").Stringify())==original,"Visual motion mutated community commands");
        for(int frame=0;frame<=4;frame++){
            float t=frame/4.f,k=NativeInteractionMotion::DockSpring(t),size=(type?.9f:.78f)+(type?.1f:.22f)*k,shift=type?(type==2?6.f:-6.f)*(1-k):0;
            auto name=output+L"/"+std::wstring(style)+L"-"+(type==0?L"root":type==1?L"sub-right":L"sub-left")+(dark?L"-dark":L"-light")+L"-"+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(frame)+L".png";
            AppearancePng(app.graphics,name,menu.width+2*menu.contentX,menu.height+2*menu.contentY,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(dark?0x303238:0xf3f3f6));auto originalTransform=D2D1::Matrix3x2F::Identity();dc->GetTransform(&originalTransform);dc->SetTransform(D2D1::Matrix3x2F::Scale(size,size,{menu.contextOrigin.x,menu.contextOrigin.y})*D2D1::Matrix3x2F::Translation(menu.contentX+shift,menu.contentY)*originalTransform);menu.PaintContext(dc);dc->SetTransform(originalTransform);});
        }
        menu.visible=true;int dismissed=0;menu.contextDismiss=[&]{++dismissed;};menu.Hide(false);if(menu.dismissing)NativePopup::Proc(menu.hwnd,WM_TIMER,88,0);expect(!menu.visible&&!menu.dismissing&&menu.surfaceBytes==0&&dismissed==1,"Closing cleanup or logical dismissal failed");
        // Real retained HWND after FinishHide: focus/capture messages still arrive
        // after the packet has been released. Previously this dereferenced null.
        expect(!menu.packet&&!menu.DesktopContext()&&!menu.MotionPanel(),"Closed menu still uses released packet");
        for(int repeat=0;repeat<4;repeat++)for(UINT message:{WM_ACTIVATE,WM_CAPTURECHANGED,WM_MOUSELEAVE,WM_NCHITTEST,WM_MOUSEMOVE,WM_LBUTTONDOWN,WM_LBUTTONUP}){
            NativePopup::Proc(menu.hwnd,message,message==WM_ACTIVATE?WA_INACTIVE:0,0);
            expect(!menu.visible&&!menu.packet&&!IsWindowVisible(menu.hwnd),"Late closed-menu input revived window or packet");
        }
        expect(menu.Data().Size()==0,"Released popup data is not empty");
        SetWindowLongPtrW(menu.hwnd,GWLP_USERDATA,0);DestroyWindow(menu.hwnd);menu.hwnd=nullptr;
    }
    {NativePopup plain(app);plain.kind=L"@magic/context-menu";plain.packet=JsonObject::Parse(LR"fixture({"data":{"menuStyle":"shell","rows":[]}})fixture");expect(!plain.DesktopContext()&&!plain.MotionPanel(),"Classic Shell menu behavior was changed");}
    {NativePopup saver(app);saver.kind=L"@magic/context-menu";saver.packet=JsonObject{};saver.packet.Insert(L"data",data);saver.popupRoot=app.graphics.compositor.CreateContainerVisual();saver.visual=app.graphics.compositor.CreateSpriteVisual();app.model.saverKnown=true;app.model.saverActive=true;saver.FadeIn();expect(!saver.opening&&!saver.popupRoot.TryGetAnimationController(L"Scale"),"Saver retained menu spring");app.model.saverKnown=false;app.model.saverActive=false;}
    for(auto style:{L"desktop",L"toolbar"}){NativeMenus menus(app);menus.style=style;NativeMenus::Level level;level.popup=std::make_unique<NativePopup>(app);level.values=data.GetNamedArray(L"rows");menus.levels.push_back(std::move(level));menus.visibleLevels=1;std::vector<std::wstring> commands;menus.choose=[&](size_t,std::wstring const &id){commands.push_back(id);};menus.Hover(0,L"view");expect(commands.empty(),"Motion enabled speculative Shell queries");menus.levels[0].opened=L"view";menus.levels[0].opening=true;menus.Dispatch(0,L"view");expect(commands.empty(),"Repeated click replayed submenu animation");menus.Dispatch(0,L"new-folder");menus.Dispatch(0,L"new-card");menus.Dispatch(0,L"settings");menus.Dispatch(0,L"feedback");menus.Dispatch(0,L"disabled");expect(commands==std::vector<std::wstring>{L"new-folder",L"new-card",L"settings",L"feedback"},"Community dispatch changed");}
    DestroyWindow(app.relay);app.relay=nullptr;std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<count<<",\"rootMs\":380,\"submenuMs\":300,\"closeMs\":110,\"visibleWindowsCreated\":false,\"formalDesktopLoaded\":false}";return 0;
}
