#pragma once
inline int CheckContinuousCornerPolicy(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0;std::string failure;
    auto desktop=CreateDesktopW((L"MagicCornerPolicy-"+std::to_wstring(GetCurrentProcessId())).c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)throw_last_error();
    std::thread worker([&]{try{
        check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));
        struct Apartment{~Apartment(){winrt::clear_factory_cache();OleUninitialize();}}apartment;
        auto expect=[&](bool value,char const *why){++checks;if(!value)throw std::runtime_error(why);};
        App app;app.graphics.Start();app.model.synthetic=true;app.model.saverKnown=true;app.model.saverActive=false;
        com_ptr<ID2D1DeviceContext> dc;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.put()));
        auto seed=[&]{
            dc->SetDpi(96,96);dc->SetTransform(D2D1::IdentityMatrix());
            expect(bool(NativeContour::CoverageBrush(app.graphics,dc.get(),{0,0,24,24},6)),"Could not seed an actual retained corner bitmap");
            NativePanelShadow::Atlas atlas{6,1};expect(NativePanelShadow::Mask(app.graphics,dc.get(),atlas,false)!=nullptr,"Could not seed an actual retained shadow bitmap");
            expect(app.graphics.cornerMaskBytes>0&&app.graphics.panelShadowMaskBytes>0,"Live geometry caches were not populated");
        };
        for(double requested:{0.,.25,.6,1.,-1.,2.}){
            auto expected=NativeContinuousCorners::Smoothing(requested);auto previous=NativeCornerPolicy::RequestedSmoothing();
            seed();app.model.preferences=JsonObject{};Put(app.model.preferences,L"cornerSmoothing",requested);auto version=NativeCornerPolicy::Generation();
            app.RefreshRenderPolicy();
            expect(NativeCornerPolicy::RequestedSmoothing()==expected&&NativeCornerPolicy::Smoothing()==(NativeCornerPolicy::PathsSupported()?expected:0),"Real render policy lost requested/effective platform smoothing");
            expect(NativeCornerPolicy::Generation()==version+(previous!=expected?1:0),"Runtime profile generation changed incorrectly");
            expect(previous==expected||app.graphics.cornerMasks.empty()&&app.graphics.panelShadowMasks.empty()&&app.graphics.cornerMaskBytes==0&&app.graphics.panelShadowMaskBytes==0,"Profile switch retained an old mask or shadow");
        }
        app.model.preferences=JsonObject{};app.model.preferences.Insert(L"cornerSmoothing",JsonValue::CreateStringValue(L"invalid"));app.RefreshRenderPolicy();
        expect(NativeCornerPolicy::RequestedSmoothing()==NativeContinuousCorners::DefaultSmoothing,"Invalid native property type did not recover its default");
        seed();auto version=NativeCornerPolicy::Generation();app.model.preferences=JsonObject{};app.RefreshRenderPolicy();
        expect(NativeCornerPolicy::Generation()==version&&!app.graphics.cornerMasks.empty()&&!app.graphics.panelShadowMasks.empty(),"Unchanged default invalidated retained geometry");
        expect(!app.relay&&app.windows.empty()&&!app.shell,"Preference check created a desktop shell or polling relay");
    }catch(winrt::hresult_error const&e){failure=to_string(e.message());}catch(std::exception const&e){failure=e.what();}});
    worker.join();CloseDesktop(desktop);
    if(!failure.empty())std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<failure;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":"<<(failure.empty()?"true":"false")<<",\"checks\":"<<checks<<",\"privateDesktop\":true,\"desktopSwitched\":false,\"realSettingsWritten\":false}";
    return failure.empty()?0:1;
}
