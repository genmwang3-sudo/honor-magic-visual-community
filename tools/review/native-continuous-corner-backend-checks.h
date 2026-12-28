#pragma once
#include "native-audio-corner-checks.h"
#include "native-panel-spacing-checks.h"
inline int CheckContinuousCornerBackend(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0;std::string failure;bool completed=false;UINT32 topology=0;
    auto desktop=CreateDesktopW((L"MagicCornerBackend-"+std::to_wstring(GetCurrentProcessId())).c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)throw_last_error();
    std::thread worker([&]{try{
        check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));
        struct Apartment{~Apartment(){NativeCornerGeometry::Clear();NativeCornerGeometry::compositionFactory=nullptr;winrt::clear_factory_cache();OleUninitialize();}}apartment;
        auto checkpoint=[&](char const *stage){std::ofstream(std::filesystem::path(output)/L"progress.txt",std::ios::app)<<checks<<" "<<stage<<"\n";};
        auto expect=[&](bool value,char const *why){++checks;if(!value)throw std::runtime_error(why);};
        checkpoint("start");
        App app;auto &graphics=app.graphics;graphics.Start();com_ptr<ID2D1DeviceContext> dc;check_hresult(graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.put()));
        checks+=CheckAudioContinuousCorners(app,output+L"/audio");checkpoint("audio painters and material masks complete");
        auto spacing=CheckPanelSpacing(app,output+L"/spacing");checks+=spacing.checks;expect(spacing.failures==0,"Panel spacing visual/geometry checks failed");checkpoint("panel spacing complete");
        com_ptr<ID2D1Factory> factory;dc->GetFactory(factory.put());
        for(float smoothing:{0.f,.25f,.6f,1.f})for(auto extent:{float2{1,1},float2{40,40},float2{320,40},float2{400,300},float2{7680,4320}})for(float radius:{0.f,6.f,14.f,300.f}){
            NativeCornerPolicy::Configure(smoothing);auto path=NativeCornerGeometry::Path(dc.get(),{0,0,extent.x,extent.y},radius);
            UINT32 segments=0;check_hresult(path->GetSegmentCount(&segments));if(!topology)topology=segments;
            expect(segments>0&&segments==topology,"D2D changed command count between straight/capsule/smoothed paths");
            auto m=NativeContinuousCorners::Measure(extent.x,extent.y,radius,smoothing);
            for(auto point:{float2{extent.x*.5f,extent.y*.5f},float2{-1,0},float2{float(m.radius*.1),float(m.radius*.1)},float2{float(m.reach+.25),.25f}}){
                BOOL inside=FALSE;check_hresult(path->FillContainsPoint({point.x,point.y},nullptr,.001f,&inside));
                expect(bool(inside)==NativeContinuousCorners::Contains(m,extent.x,extent.y,point.x,point.y),"D2D fill and analytic input contour disagree");
            }
        }
        NativeCornerPolicy::Configure(.6);auto a=NativeCornerGeometry::Path(dc.get(),{0,0,200,120},14),b=NativeCornerGeometry::Path(dc.get(),{0,0,200,120},14);
        expect(a==b,"Same immutable D2D path was reallocated");expect(NativeCornerGeometry::Path(factory.get(),{0,0,200,120},14,0)!=a,"Smoothing was omitted from cache key");
        for(int i=0;i<300;i++)NativeCornerGeometry::Path(dc.get(),{0,0,float(i+80),100},14);
        expect(NativeCornerGeometry::paths.size()==NativeCornerGeometry::EntryLimit,"Command cache exceeded its entry bound");NativeCornerGeometry::Clear();expect(NativeCornerGeometry::paths.empty(),"Command cache failed explicit release");
        auto compositor=graphics.compositor;auto root=compositor.CreateContainerVisual();root.Size({600,400});
        NativeCornerGeometry::Shape shape{compositor};shape.Set({200,120},14);shape.Offset({10,10});
        auto film=compositor.CreateSpriteVisual();film.Size({600,400});film.Brush(compositor.CreateColorBrush({255,30,140,220}));film.Clip(compositor.CreateGeometricClip(shape));root.Children().InsertAtTop(film);
        auto outline=compositor.CreateShapeVisual();outline.Size({600,400});auto stroke=compositor.CreateSpriteShape(shape);stroke.StrokeBrush(compositor.CreateColorBrush({255,255,255,255}));stroke.StrokeThickness(1);outline.Shapes().Append(stroke);root.Children().InsertAtTop(outline);
        expect(shape.Size()==float2{200,120}&&shape.Offset()==float2{10,10},"Composition path changed size/origin semantics");
        auto recovered=NativeCornerGeometry::Shape::From(shape.Geometry());
        expect(recovered.Size()==shape.Size()&&recovered.CornerRadius()==shape.CornerRadius()&&recovered.Offset()==shape.Offset(),"Mounted geometry adapter did not recover its actual logical descriptor");
        if(NativeCornerGeometry::CanMorph()){
            auto source=shape.path.Path().as<Windows::Graphics::IGeometrySource2D>().as<ABI::Windows::Graphics::IGeometrySource2DInterop>();
            com_ptr<ID2D1Geometry> geometry;check_hresult(source->GetGeometry(geometry.put()));expect(bool(geometry),"Composition source lost actual D2D geometry");expect(shape.path.Path()!=nullptr,"Win11 did not mount CompositionPathGeometry");
            D2D1_RECT_F bounds{};check_hresult(geometry->GetBounds(nullptr,&bounds));
            expect(std::abs(bounds.left-recovered.Offset().x)<.001f&&std::abs(bounds.top-recovered.Offset().y)<.001f&&std::abs(bounds.right-bounds.left-recovered.Size().x)<.001f&&std::abs(bounds.bottom-bounds.top-recovered.Size().y)<.001f,"Adapter descriptor differs from actual mounted path bounds");
            auto originalPath=shape.path.Path();recovered.Set(recovered.Size(),recovered.requestedRadius);expect(shape.path.Path()==originalPath,"Unchanged guide geometry rebounded a path on every pointer update");
        }
        checkpoint("D2D and mounted descriptor complete");
        HWND window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned corner backend",WS_POPUP,0,0,600,400,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);check_bool(window!=nullptr);
        struct OwnedWindow{HWND value;~OwnedWindow(){DestroyWindow(value);}}owned{window};
        {
            NativePopup panel(app);panel.hwnd=window;panel.visible=true;panel.kind=L"@magic/media-popup";panel.generic=true;panel.width=200;panel.height=120;panel.dpi=float(GetDpiForWindow(window));panel.packet=JsonObject{};
            panel.packet.Insert(L"data",JsonObject{});panel.packet.Insert(L"payload",JsonObject{});
            panel.life=std::make_shared<PopupLife>();panel.life->owner=&panel;
            panel.functionalTop=14;panel.functionalBottom=104;
            PopupRow row;row.id=L"search";row.key=L"owned";row.control=L"button";row.enabled=true;row.rect={14,14,186,104};panel.rows.push_back(row);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&panel));
            com_ptr<IRawElementProviderSimple> simple;simple.attach(PopupProvider(panel.life));auto provider=simple.as<IRawElementProviderFragmentRoot>();
            auto material=panel.MaterialBounds();POINT outside{LONG((material.left+.1f)*panel.dpi/96),LONG((material.top+.1f)*panel.dpi/96)},inside{LONG(100*panel.dpi/96),LONG(60*panel.dpi/96)};ClientToScreen(window,&outside);ClientToScreen(window,&inside);
            checkpoint("popup provider created");
            for(double smoothing:{0.,.6,1.}){
                NativeCornerPolicy::Configure(smoothing);
                expect(panel.Hit(material.left+.1f,material.top+.1f)<0&&panel.Hit(100,60)==0,"Popup logical hit escaped its actual material contour");
                expect(NativePopup::Proc(window,WM_NCHITTEST,0,MAKELPARAM(outside.x,outside.y))==HTTRANSPARENT,"Transparent corner still intercepts foreign-window input");
                com_ptr<IRawElementProviderFragment> node;check_hresult(provider->ElementProviderFromPoint(outside.x,outside.y,node.put()));expect(!node,"UIA point provider exposed a control outside the parent contour");
                check_hresult(provider->ElementProviderFromPoint(inside.x,inside.y,node.put()));expect(bool(node),"UIA point provider lost visible centre content");
            }
            SetWindowLongPtrW(window,GWLP_USERDATA,0);panel.hwnd=nullptr;panel.visible=false;NativeCornerPolicy::Configure(.6);checkpoint("popup hit and UIA complete");
        }
        checkpoint("popup released");
        Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(window,FALSE,reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(put_abi(target))));target.Root(root);ShowWindow(window,SW_SHOWNOACTIVATE);
        auto batch=compositor.CreateScopedBatch(CompositionBatchTypes::Animation);auto token=batch.Completed([&](auto const&,auto const&){completed=true;});auto ease=compositor.CreateCubicBezierEasingFunction({.2f,.8f},{.2f,1});
        shape.Animate({380,240},24,80,ease);batch.End();
        auto until=GetTickCount64()+1500;while(!completed&&GetTickCount64()<until){MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}MsgWaitForMultipleObjectsEx(0,nullptr,8,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}
        batch.Completed(token);expect(completed,"Actual compositor path animation did not complete on private desktop");expect(shape.Size()==float2{380,240},"Path resize lost target geometry");
        shape.Animate({40,40},20,80,ease);shape.Animate({1,1},0,80,ease);shape.Stop();shape.Set({320,40},20);expect(shape.CornerRadius()==float2{20,20},"Interrupted narrow capsule or zero-radius transition failed");
        auto finish=[&](float2 size,float radius,double smooth){
            NativeCornerPolicy::Configure(smooth);bool done=false;auto group=compositor.CreateScopedBatch(CompositionBatchTypes::Animation);auto subscribed=group.Completed([&](auto const&,auto const&){done=true;});shape.Animate(size,radius,48,ease);group.End();auto deadline=GetTickCount64()+1500;
            while(!done&&GetTickCount64()<deadline){MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}MsgWaitForMultipleObjectsEx(0,nullptr,8,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}
            group.Completed(subscribed);expect(done,"Actual capsule/zero-radius/full-smoothing path transition did not complete");
        };
        finish({40,40},20,.6);finish({1,1},0,.6);finish({200,120},14,1);finish({200,120},14,0);NativeCornerPolicy::Configure(.6);
        checkpoint("path transitions complete");
        target.Root(nullptr);root.Children().RemoveAll();film.Clip(nullptr);outline.Shapes().Clear();shape=nullptr;recovered=nullptr;stroke=nullptr;target=nullptr;film=nullptr;outline=nullptr;root=nullptr;batch=nullptr;
        NativeCornerGeometry::Clear();expect(NativeCornerGeometry::paths.empty(),"Released scene retained geometry cache entries");
        auto originalCapability=NativeCornerPolicy::PathsSupported();NativeCornerPolicy::Configure(.6);NativeCornerPolicy::ConfigureCapability(false);
        expect(!NativeCornerGeometry::CanMorph()&&NativeCornerPolicy::RequestedSmoothing()==.6&&NativeCornerPolicy::Smoothing()==0,"Legacy capability did not retain preference while using one effective circular profile");
        NativeCornerGeometry::Shape legacy{compositor};legacy.Set({200,120},14);expect(legacy.legacy&&!legacy.path,"Forced legacy capability still built a path mask");
        auto curved=NativeContinuousCorners::Corner(14,.6);auto inner=curved.Shoulder().At(.5);double length=std::hypot(inner.x-14,inner.y-14);
        NativeContinuousCorners::Point circle{14+(inner.x-14)*14/length,14+(inner.y-14)*14/length};auto probe=(inner+circle)*.5;
        auto circularPath=NativeCornerGeometry::Path(dc.get(),{0,0,200,120},14);BOOL hit=FALSE;check_hresult(circularPath->FillContainsPoint({float(probe.x),float(probe.y)},nullptr,.00001f,&hit));
        expect(hit&&NativeContour::RoundedContains({0,0,200,120},14,float(probe.x),float(probe.y))&&legacy.CornerRadius()==float2{14,14},"Legacy D2D fill, input contour and actual circular Composition mask disagree");
        legacy.Animate({220,140},16,80,ease);expect(legacy.TryGetAnimationController(L"Size")&&legacy.TryGetAnimationController(L"CornerRadius"),"Legacy branch lost its original geometry animation");legacy.Stop();legacy=nullptr;
        NativeCornerPolicy::ConfigureCapability(originalCapability);expect(NativeCornerPolicy::RequestedSmoothing()==.6&&NativeCornerPolicy::Smoothing()==(originalCapability?.6:0),"Legacy simulation lost the saved smoothing preference");
        checkpoint("legacy consistency complete");
        NativeCornerGeometry::Clear();compositor.Close();
        until=GetTickCount64()+500;
        while(NativeCornerGeometry::Source::live.load()&&GetTickCount64()<until){MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}MsgWaitForMultipleObjectsEx(0,nullptr,8,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}
        expect(NativeCornerGeometry::Source::live.load()==0,"Closed compositor retained its geometry interop sources");checkpoint("released all geometry sources");
    }catch(winrt::hresult_error const&e){failure=to_string(e.message())+" HRESULT="+std::to_string(e.code().value);}catch(std::exception const&e){failure=e.what();}});
    worker.join();CloseDesktop(desktop);
    if(!failure.empty())std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<failure;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":"<<(failure.empty()?"true":"false")<<",\"checks\":"<<checks<<",\"d2dSegmentsIncludingClose\":"<<topology<<",\"animationCompleted\":"<<(completed?"true":"false")<<",\"privateDesktop\":true,\"desktopSwitched\":false,\"realSettingsWritten\":false}";
    return failure.empty()?0:1;
}
