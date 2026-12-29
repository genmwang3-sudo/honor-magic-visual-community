#pragma once
inline int CheckOct28Materials(App &app){
    int count=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++count;};
    auto preferences=app.model.preferences;bool known=app.model.saverKnown,active=app.model.saverActive;
    app.model.saverKnown=true;
    for(bool dark:{false,true})for(bool saver:{false,true})for(bool reduce:{false,true}){
        app.model.preferences=JsonObject{};app.model.preferences.Insert(L"reduceOnBatterySaver",JsonValue::CreateBooleanValue(reduce));app.model.saverActive=saver;
        expect(NativeLowPower(app.model)==saver,"Legacy preference changed the Windows rendering policy");
        auto dock=Preview70Theme{dark}.Material(NativeMaterial::Dock,false),card=Preview70Theme{dark}.Material(NativeMaterial::Card,false);
        expect(dock.r==card.r&&dock.g==card.g&&dock.b==card.b&&dock.a==1,"Opaque Dock does not follow component theme");
        expect(dark?dock.r<.15f:dock.r>.95f,"Opaque Dock is neither dark black nor light white");
        for(auto tier:{NativeMaterial::Dock,NativeMaterial::Menu,NativeMaterial::Panel,NativeMaterial::Card,NativeMaterial::Bar}){
            auto color=Preview70Theme{dark}.Material(tier,!NativeLowPower(app.model));
            expect(saver?color.a==1.f:color.a<1.f,"Component tint did not follow the shared render state");
            expect(!saver||(dark?color.r<.15f:color.r>.95f),"Reduced component retained a colored/transparent fallback");
        }
    }
    app.model.saverActive=false;
    for(double selected:{-1.,0.,1.,2.,3.,1.5}){
        app.model.preferences=JsonObject{};
        if(selected>=0)Put(app.model.preferences,L"translucency",selected);
        auto expected=selected==0?NativeTranslucency::Low:selected==2?NativeTranslucency::High:NativeTranslucency::Medium;
        expect(NativeTranslucencyFor(app.model)==expected,"Default, stored or invalid translucency resolved incorrectly");
        app.model.saverActive=true;
        expect(NativeTranslucencyFor(app.model)==NativeTranslucency::Low,"Energy Saver did not force solid material");
        app.model.saverActive=false;
        expect(NativeTranslucencyFor(app.model)==expected,"Leaving Energy Saver lost the selected material");
    }
    app.model.preferences=preferences;app.model.saverKnown=known;app.model.saverActive=active;
    for(bool dark:{false,true}){
        using T=NativeMaterial;
        std::array tiers{T::Bar,T::Menu,T::Panel,T::Dock};
        std::array expectedOpacity=dark?std::array{.56f,.56f,.52f,.48f}:std::array{.62f,.68f,.56f,.12f};
        std::array expectedBlur{dark?22.f:24.f,dark?22.f:24.f,26.f,18.f};
        for(size_t i=0;i<tiers.size();++i){
            auto recipe=NativeGlassMaterial::For(tiers[i],dark);
            auto tint=Preview70Theme{dark}.Material(tiers[i],true);
            expect(tint.a==expectedOpacity[i]&&recipe.blur==expectedBlur[i]&&recipe.tint==(dark?0x2c2c30u:0xf6f6fau),
                "Surface tint or blur diverged from the approved preview");
            expect(recipe.brightness==(dark?1.18f:1.06f)&&recipe.saturation==(dark?1.90f:1.85f)&&recipe.grain==(dark?.032f:.022f),
                "Surface color adjustment diverged from the approved preview");
            for(float scale:{1.f,1.25f,2.f,3.f})
                expect(Preview70Glass(app.graphics,scale,tiers[i],0,dark)!=nullptr,"Platform could not create the themed glass effect");
        }
    }
    for(bool dark:{false,true})for(float scale:{1.f,1.5f,2.f,3.f})for(float width:{200.f,300.f,420.f}){
        auto height=NativeGlassHeightLimit(width,scale,NativeMaterial::Menu,dark);
        float halo=6*NativeGlassMaterial::For(NativeMaterial::Menu,dark).blur*scale;
        expect(height>96,"Menu glass viewport cannot fit visible rows");
        expect((width*scale+halo)*(height*scale+halo)*4<=8*1024*1024,"Menu blur halo exceeds the surface budget");
    }
    for(bool dark:{false,true})for(auto tier:{NativeMaterial::Dock,NativeMaterial::Bar,NativeMaterial::Menu,NativeMaterial::Panel,NativeMaterial::Card}){
        using T=NativeTranslucency;
        auto low=NativeGlassMaterial::For(tier,dark,T::Low),medium=NativeGlassMaterial::For(tier,dark,T::Medium),high=NativeGlassMaterial::For(tier,dark,T::High);
        expect(low.opacity==1.f&&low.blur==0.f&&low.grain==0.f,"Solid preset creates a translucent layer or grain");
        expect(high.blur==4.f&&high.opacity<medium.opacity,"High material no longer matches the 4 DIP translucent preset");
        app.graphics.translucency=T::High;
        expect(NativeGlassMaterial::Blur(app.graphics,tier,dark,26.f)==4.f,"A legacy override changed High blur");
        for(float scale:{1.f,1.5f,2.f,3.f})
            expect(Preview70Glass(app.graphics,scale,tier,0,dark)!=nullptr,"High material graph failed to compile");
        app.graphics.translucency=T::Low;
        expect(!Preview70Glass(app.graphics,1,tier,26.f,dark),"Low allocated a backdrop graph");
        app.graphics.translucency=T::Medium;
    }
    // Real self-owned offscreen HWND; no desktop, focus, theme or power changes.
    if(NativeGlassAvailable()){
        HWND hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Magic glass lifecycle fixture",WS_POPUP,-30000,-30000,80,60,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!hwnd)throw_last_error();
        auto root=app.graphics.compositor.CreateContainerVisual();SpriteVisual glass{nullptr};auto foreground=GetForegroundWindow();
        try{
            expect(SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true),"Hidden backdrop binding failed");
            auto hidden=glass.Brush();expect(NativeGlassStates()[hwnd].error==S_OK&&NativeGlassStates()[hwnd].reason==L"host-backdrop","Host backdrop preparation failed");
            ShowWindow(hwnd,SW_SHOWNOACTIVATE);
            expect(SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true),"Visible backdrop binding failed");
            auto shown=glass.Brush();expect(shown!=hidden,"Hidden-created backdrop was not rebound after show");
            SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true);expect(glass.Brush()==shown,"Stable drawing recreated the backdrop");
            expect(SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true,nullptr,0,true)&&
                glass.Brush()!=shown,"Changing themes retained the previous backdrop color graph");
            expect(!SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,false)&&!glass,"Reduced rendering retained live glass");
            expect(SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true),"Glass did not recover after opt-out");
            ReleaseNativeGlass(root,glass);auto content=app.graphics.compositor.CreateSpriteVisual();root.Children().InsertAtTop(content);NativeGlassSheet large;
            expect(large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024),"Large sheet glass failed");
            auto first=large.sheet.Brush();large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024);expect(large.sheet.Brush()==first,"Large sheet recreated stable backdrop");
            ShowWindow(hwnd,SW_HIDE);large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024);auto hiddenSheet=large.sheet.Brush();
            ShowWindow(hwnd,SW_SHOWNOACTIVATE);large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024);expect(large.sheet.Brush()!=hiddenSheet,"Large sheet did not rebind after show");
            auto mediumSheet=large.sheet.Brush();
            auto mediumBytes=large.bytes;
            app.graphics.translucency=NativeTranslucency::High;
            expect(large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024)&&
                large.sheet.Brush()!=mediumSheet&&large.bytes==NativeGlassMaterial::BackdropBytes(80,60,1,4)&&large.bytes<mediumBytes,
                "Changing material did not rebind the live sheet at the High radius");
            expect(SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true)&&
                NativeGlassStates()[hwnd].bytes==NativeGlassMaterial::BackdropBytes(80,60,1,4),
                "A single surface did not allocate the High blur halo");
            app.graphics.translucency=NativeTranslucency::Low;
            expect(!large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024)&&!large.root,
                "Low preset retained the live sheet");
            expect(!SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,80,60},1,10,NativeMaterial::Menu,true)&&!glass,
                "Low preset retained a single live backdrop");
            app.graphics.translucency=NativeTranslucency::Medium;
            expect(large.Sync(app.graphics,hwnd,root,{0,0,80,60},1,10,NativeMaterial::Panel,true,content,32*1024*1024)&&large.bytes==mediumBytes,
                "Returning to Medium did not restore its halo");
            large.Release(root);
            expect(GetForegroundWindow()==foreground,"Glass fixture stole foreground");
        }catch(...){ReleaseNativeGlass(root,glass);NativeGlassStates().erase(hwnd);DestroyWindow(hwnd);throw;}
        ReleaseNativeGlass(root,glass);NativeGlassStates().erase(hwnd);DestroyWindow(hwnd);
    }
    return count;
}
