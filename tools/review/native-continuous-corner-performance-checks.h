#pragma once
inline int CheckContinuousCornerPerformance(std::wstring const&output){
    std::filesystem::create_directories(output);std::string failure;int checks=0;JsonArray samples;
    auto desktop=CreateDesktopW((L"MagicCornerPerformance-"+std::to_wstring(GetCurrentProcessId())).c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);if(!desktop)throw_last_error();
    std::thread worker([&]{try{
        check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));
        struct Apartment{~Apartment(){winrt::clear_factory_cache();OleUninitialize();}}apartment;
        Graphics g;g.Start();com_ptr<ID2D1DeviceContext> dc;check_hresult(g.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.put()));
        auto expect=[&](bool value,char const*why){++checks;if(!value)throw std::runtime_error(why);};
        auto cpu=[]{FILETIME create,exit,kernel,user;check_bool(GetThreadTimes(GetCurrentThread(),&create,&exit,&kernel,&user));ULARGE_INTEGER a,b;a.LowPart=kernel.dwLowDateTime;a.HighPart=kernel.dwHighDateTime;b.LowPart=user.dwLowDateTime;b.HighPart=user.dwHighDateTime;return (a.QuadPart+b.QuadPart)/10000.;};
        for(float radius:{14.f,16.f,64.f})for(float scale:{1.f,2.f,3.f,4.f,8.f})for(double smoothing:{.6,1.}){
            NativeCornerPolicy::Configure(smoothing);g.panelShadowMasks.clear();g.panelShadowMaskBytes=0;
            NativePanelShadow::Atlas atlas{radius,scale};auto before=Clock();auto beforeCpu=cpu();auto mask=NativePanelShadow::Mask(g,dc.get(),atlas,false);double cold=Millis(before),coldCpu=cpu()-beforeCpu;
            expect(mask&&atlas.side<=512&&g.panelShadowMaskBytes<=NativePanelShadow::CacheLimit,"Cold shadow generation exceeded its size/budget limit");
            auto count=g.panelShadowMasks.size(),bytes=g.panelShadowMaskBytes;before=Clock();
            for(int i=0;i<100;i++)expect(NativePanelShadow::Mask(g,dc.get(),atlas,false)==mask,"Warm shadow lookup allocated another image");
            double warm=Millis(before)/100;
            expect(count==g.panelShadowMasks.size()&&bytes==g.panelShadowMaskBytes,"Warm shadow reuse changed retained resources");
            JsonObject sample;Put(sample,L"radiusDip",radius);Put(sample,L"requestedScale",scale);Put(sample,L"atlasScale",atlas.scale);Put(sample,L"smoothing",smoothing);Put(sample,L"sidePixels",atlas.side);Put(sample,L"bytes",double(atlas.Bytes()));Put(sample,L"coldWallMs",cold);Put(sample,L"coldThreadCpuMs",coldCpu);Put(sample,L"warmMeanWallMs",warm);samples.Append(sample);
        }
        g.Trim();expect(g.panelShadowMasks.empty()&&g.panelShadowMaskBytes==0&&NativeCornerGeometry::paths.empty(),"Trim retained mask/command resources");
    }catch(winrt::hresult_error const&e){failure=to_string(e.message());}catch(std::exception const&e){failure=e.what();}});
    worker.join();CloseDesktop(desktop);JsonObject report;report.Insert(L"samples",samples);report.Insert(L"allPass",JsonValue::CreateBooleanValue(failure.empty()));Put(report,L"checks",checks);Put(report,L"error",to_hstring(failure).c_str());
#if defined(MAGIC_CORNER_OPTIMIZED)
    Put(report,L"optimization",std::wstring(L"O2"));
#else
    Put(report,L"optimization",std::wstring(L"Od"));
#endif
    report.Insert(L"privateDesktop",JsonValue::CreateBooleanValue(true));report.Insert(L"desktopSwitched",JsonValue::CreateBooleanValue(false));
    std::ofstream(std::filesystem::path(output)/L"performance.json")<<to_string(report.Stringify());return failure.empty()?0:1;
}
