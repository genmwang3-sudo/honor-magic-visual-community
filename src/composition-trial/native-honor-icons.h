#pragma once
#include <filesystem>
#include "native-honor-assets.h"
// Ordinary local resources only. No user supplied path reaches a decoder.
inline std::wstring HonorScheme(JsonObject const &preferences){
    return Str(preferences,L"iconScheme")==L"honor-translucent"?L"honor-translucent":L"honor-white";
}
inline D2D1_COLOR_F HonorFallbackPlate(std::wstring_view scheme){
    return scheme==L"honor-translucent"?D2D1::ColorF(0x808080,46/255.f):D2D1::ColorF(1,1,1,.97f);
}
// The same optical frame and glyph bounds apply in the Dock, Start grid and folders.
inline D2D1_RECT_F HonorIconFrame(D2D1_RECT_F slot){
    auto square=NativeIconFit(slot,1,1);
    float margin=(square.right-square.left)*.03f;
    return {square.left+margin,square.top+margin,square.right-margin,square.bottom-margin};
}
inline D2D1_RECT_F HonorIconGlyph(D2D1_RECT_F frame){
    float margin=(frame.right-frame.left)*.10f;
    return {frame.left+margin,frame.top+margin,frame.right-margin,frame.bottom-margin};
}
inline constexpr wchar_t HonorTranslucentPlate[]=L"library/底板/file_bkg_trans.png";
// Used only if the bundled plate is unavailable (and for the white scheme).
inline void HonorPaintIconPlate(ID2D1DeviceContext *c,D2D1_RECT_F frame,std::wstring_view scheme,float opacity=1){
    com_ptr<ID2D1SolidColorBrush> brush;
    auto tint=HonorFallbackPlate(scheme);tint.a*=opacity;
    check_hresult(c->CreateSolidColorBrush(tint,brush.put()));
    float radius=(frame.right-frame.left)*.25f;
    NativeCornerGeometry::FillRounded(c,D2D1::RoundedRect(frame,radius,radius),brush.get());
}
inline std::wstring HonorStem(std::wstring value){
    auto slash=value.find_last_of(L"/\\");if(slash!=value.npos)value=value.substr(slash+1);
    std::transform(value.begin(),value.end(),value.begin(),::towlower);
    if(value.ends_with(L".exe"))value.resize(value.size()-4);
    return value;
}
inline bool HonorCustomIcon(JsonObject const &item){
    if(Bool(item,L"customIcon"))return true;
    auto source=Str(item,L"icon");auto dot=source.find_last_of(L'.');
    if(dot==source.npos)return false;auto ext=source.substr(dot);std::transform(ext.begin(),ext.end(),ext.begin(),::towlower);
    return ext==L".png"||ext==L".ico"||ext==L".jpg"||ext==L".jpeg"||ext==L".bmp";
}
inline HonorAppAsset const *HonorApplicationPath(std::wstring const &path){
    // Match actual executable identity, never a shortcut's editable caption.
    std::wstring actual=path;std::transform(actual.begin(),actual.end(),actual.begin(),::towlower);
    static constexpr HonorAppAsset computer{L"",
        L"library/系统图标/MyComputer/MyComputer_White.png",
        L"library/系统图标/MyComputer/MyComputer_Transparent.png"};
    constexpr std::wstring_view thisPc=L"::{20d04fe0-3aea-1069-a2d8-08002b30309d}";
    if(actual==thisPc||(actual.starts_with(L"aumid:")&&std::wstring_view(actual).substr(6)==thisPc))return &computer;
    if(actual==L"steam:730")actual=L"cs2.exe";
    else if(actual==L"steam:431960")actual=L"wallpaper_engine.exe";
    else if(actual==L"aumid:windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel")actual=L"systemsettings.exe";
    else if(actual==L"aumid:microsoft.windows.explorer")actual=L"explorer.exe";
    else if(actual==L"aumid:openai.codex_2p2nqsd0c76g0!app")actual=L"chatgpt.exe";
    else if(actual==L"aumid:microsoft.office.excel.exe.15")actual=L"excel.exe";
    else if(actual==L"aumid:microsoft.office.winword.exe.15")actual=L"winword.exe";
    else if(actual==L"aumid:microsoft.office.powerpnt.exe.15")actual=L"powerpnt.exe";
    else if(actual.starts_with(L"aumid:"))return nullptr;
    if(!std::wstring_view(actual).ends_with(L".exe"))return nullptr;
    static auto aliases=[](){std::map<std::wstring,HonorAppAsset const*> result;for(auto const &asset:HonorAppAssets)result.emplace(HonorStem(asset.alias),&asset);return result;}();
    auto stem=HonorStem(actual);
    // Only Google Chrome's own folder owns the chrome alias; third-party Chromium browsers keep their real icons.
    if(stem==L"chrome"&&actual.find_first_of(L"\\/")!=actual.npos){std::replace(actual.begin(),actual.end(),L'/',L'\\');if(actual.find(L"\\google\\chrome")==actual.npos)return nullptr;}
    auto found=aliases.find(stem);return found==aliases.end()?nullptr:found->second;
}
inline HonorAppAsset const *HonorApplication(JsonObject const &item){
    if(Str(item,L"type")!=L"AppOrFile"||HonorCustomIcon(item))return nullptr;
    // Explicit projection wins over executable fallbacks from a shared host.
    if(item.HasKey(L"iconIdentity")){
        if(auto asset=HonorApplicationPath(Str(item,L"iconIdentity")))return asset;
        // The icon worker can later resolve a Steam URI from a local shortcut.
        auto resolved=Str(item,L"iconExecutable");
        return resolved.starts_with(L"steam:")?HonorApplicationPath(resolved):nullptr;
    }
    // Retain legacy drawable models and offline fixtures.
    auto identity=Str(item,L"umid");if(!identity.empty())if(auto asset=HonorApplicationPath(L"aumid:"+identity))return asset;
    auto path=Str(item,L"iconExecutable");if(path.empty())path=Str(item,L"path");
    auto found=HonorApplicationPath(path);return found?found:HonorApplicationPath(Str(item,L"path"));
}
// Approved white plates with a known safe conversion to the translucent scheme.
inline bool HonorWhitePlateFallback(std::wstring_view file){
    return file==L"library/DockIcon-白底/ChatGPT.png"||file==L"library/DockIcon-白底/资源管理器.png";
}
inline std::wstring HonorSelectedAppFile(HonorAppAsset const *asset,std::wstring_view scheme){
    if(!asset)return L"";
    bool translucent=scheme==L"honor-translucent";
    std::wstring_view file=translucent?asset->translucent:asset->white;
    // A genuine counterpart is kept in the catalog as provenance. Draw the
    // Windows icon in the selected frame when the requested plate is missing.
    if(translucent&&file.starts_with(L"library/DockIcon-白底/")&&!HonorWhitePlateFallback(file))return L"";
    if(!translucent&&file.starts_with(L"library/DockIcon-通透/"))return L"";
    return std::wstring(file);
}
inline std::wstring HonorDesktopFile(Tile const &item,std::wstring const &scheme,bool recycleFull){
    if(item.isFolder||item.card||!item.folder.empty())return L"";
    bool white=scheme!=L"honor-translucent";
    if(item.isVirtual){
        if(item.target==L"::{645FF040-5081-101B-9F08-00AA002F954E}"){
            if(recycleFull)return L"library/系统图标/RecycleBin/RecycleBin_NotEmpty.png";
            return white?L"library/DockIcon-白底/RecycleBin_ Empty.png":L"library/DockIcon-通透/RecycleBin_ Empty.png";
        }
        if(!std::wstring_view(item.target).starts_with(L"::{"))return L"";
    }
    return HonorSelectedAppFile(HonorApplicationPath(item.iconExecutable.empty()?item.target:item.iconExecutable),scheme);
}
inline std::wstring HonorAppFile(JsonObject const &item,std::wstring const &scheme){
    return HonorSelectedAppFile(HonorApplication(item),scheme);
}
inline std::wstring HonorReferenceGlyph(std::wstring const &name){
    // The extracted recycle SVG embeds a PNG pattern unsupported by D2D SVG.
    // Menu glyphs use the bundled native outline instead of silently drawing nothing.
    if(name==L"PiTrashDuotone")return L"FaRegTrashAlt";
    static const std::map<std::wstring,std::wstring> names={
        {L"FaRegCircleUser",L"Account"},{L"FaWifi",L"WiFi4"},{L"TbWorldCancel",L"WiFiOff"},
        {L"FaComputer",L"matebook"},{L"IoDesktopOutline",L"matebook"},{L"BsKeyboard",L"keyboard"},
        {L"TbBluetooth",L"Bluetooth"},{L"TbBluetoothConnected",L"Bluetooth"},
        {L"IoVolumeHighOutline",L"Speaker3"},{L"IoVolumeMediumOutline",L"Speaker2"},
        {L"IoVolumeLowOutline",L"Speaker1"},{L"IoVolumeOffOutline",L"Speaker0"},{L"IoVolumeMuteOutline",L"SpeakerMute"},
        {L"IoChevronDownCircleOutline",L"tray"},{L"IoIosArrowDropdown",L"tray"},
        {L"LuSettings2",L"controlCenter"},{L"RiSettings4Fill",L"setting"},
        {L"TbZzz",L"sleep"},{L"MdNotificationsActive",L"havenotify"},{L"MdOutlineNotifications",L"nonotify"},
        {L"IoNotificationsOutline",L"notification"},{L"IoPower",L"shutdown"},{L"BsWindows",L"start-menu"},
        {L"IoTimeOutline",L"clock1"},{L"PiMusicNotesPlusFill",L"music1"},
        {L"TbPlugConnected",L"BatteryCharge"},
        {L"TbRefresh",L"rotate"},{L"IoClose",L"close"},{L"VscLock",L"lock"},
        {L"MagicDock_start_menu",L"start-menu"},{L"MagicDock_start_menu_dark",L"start-menu"},
        {L"MagicDock_desktop_light",L"matebook"},{L"MagicDock_desktop_dark",L"matebook"},
        {L"MagicDock_missing",L"APP"},{L"MagicDock_music_thumbnail",L"music1"}
    };
    if(name.starts_with(L"Honor:"))return name;
    if(name.starts_with(L"MagicBatteryNormal"))return L"Honor:Battery"+(name.substr(18)==L"0"?L"1":name.substr(18));
    if(name.starts_with(L"MagicBatteryCharge"))return L"Honor:BatteryAC"+(name.substr(18)==L"0"?L"1":name.substr(18));
    auto found=names.find(name);return found==names.end()?name:L"Honor:"+found->second;
}
inline std::wstring HonorModuleGlyph(JsonObject const &item){
    auto module=Str(item,L"nativeModule"),plugin=CanonicalNativeBarPlugin(Str(item,L"plugin"));
    if(module==L"magic.power-menu")return L"Honor:shutdown";
    if(module==L"magic.battery"||plugin==L"@default/weg-power"){
        if(!Bool(item,L"dataAvailable",true))return L"Honor:battery";
        int level=std::clamp(static_cast<int>(std::ceil(Num(item,L"batteryPercent",100)/10)),1,10);
        return std::wstring(Num(item,L"acLineStatus")==1?L"Honor:BatteryAC":L"Honor:Battery")+std::to_wstring(level);
    }
    if(module==L"magic.audio"||plugin==L"@magic/dock-media-popup"){
        if(Bool(item,L"dockMuted"))return L"Honor:SpeakerMute";
        int level=std::clamp(static_cast<int>(std::ceil(Num(item,L"dockVolume")*3)),0,3);
        return L"Honor:Speaker"+std::to_wstring(level);
    }
    if(module==L"magic.bluetooth"||plugin==L"@magic/dock-bluetooth-popup")return Bool(item,L"bluetoothOn")?L"Honor:Bluetooth":L"Honor:BluetoothOff";
    if(module==L"magic.network"||plugin==L"@magic/dock-network-popup"){
        if(!Bool(item,L"networkStateKnown",true))return L"circle-help";
        if(!Bool(item,L"dockOnline"))return Bool(item,L"dockWifi")?L"Honor:WiFiOff":L"unplug";
        if(Str(item,L"networkMedium")==L"ethernet")return L"network.ethernet";
        if(Str(item,L"networkMedium")==L"other"||Str(item,L"networkMedium")==L"none"||Str(item,L"networkMedium")==L"unknown")return L"network";

        if(!Bool(item,L"dockWifi"))return L"Honor:NetShare";
        int level=std::clamp(static_cast<int>(std::ceil(Num(item,L"wifiSignal",100)/25)),1,4);
        return L"Honor:WiFi"+std::to_wstring(level);
    }
    if(module==L"magic.quick-settings")return L"Honor:controlCenter";
    if(module==L"magic.user")return L"Honor:Account";
    if(module==L"magic.notifications"||plugin==L"@magic/dock-notifications")return Bool(item,L"hasNotifications")?L"Honor:havenotify":L"Honor:nonotify";
    if(module==L"magic.keyboard"||plugin==L"@magic/dock-keyboard-selector")return L"Honor:keyboard";
    if(module==L"magic.clock"||plugin==L"@magic/dock-calendar-popup")return L"Honor:clock1";
    if(module==L"magic.desktop"||plugin==L"@default/weg-show-desktop")return L"Honor:matebook";
    if(module==L"magic.tray"||plugin==L"@magic/dock-system-tray")return L"Honor:tray";
    if(module==L"magic.start"||plugin==L"@default/weg-start-menu")return L"Honor:start-menu";
    return L"";
}
inline std::wstring HonorDockFile(JsonObject const &item,std::wstring const &scheme){
    auto app=HonorAppFile(item,scheme);if(!app.empty())return app;
    if(HonorCustomIcon(item))return L"";
    auto plugin=CanonicalNativeBarPlugin(Str(item,L"plugin"));bool white=scheme!=L"honor-translucent";
    if(plugin==L"@default/weg-start-menu")return white?L"library/TopBar/start-menu.png":L"library/TopBar/start-menu-transparent.png";
    if(plugin==L"@default/weg-trash-bin"){
        if(Num(item,L"trashCount")>0)return L"library/系统图标/RecycleBin/RecycleBin_NotEmpty.png";
        return white?L"library/DockIcon-白底/RecycleBin_ Empty.png":L"library/DockIcon-通透/RecycleBin_ Empty.png";
    }
    if(plugin==L"@default/weg-show-desktop")return white?L"library/系统图标/MyComputer/MyComputer_White.png":L"library/系统图标/MyComputer/MyComputer_Transparent.png";
    return L"";
}
// Arbitrary/custom artwork is never keyed by color or modified on disk.
inline void HonorTransparentPixels(std::vector<BYTE> &pixels,bool monochrome,UINT width=0){
    for(size_t i=0;i+3<pixels.size();i+=4){float a=pixels[i+3]/255.f;if(a<=0)continue;
        float lo=255,hi=0;for(int j=0;j<3;++j){float v=std::min(255.f,pixels[i+j]/a);lo=std::min(lo,v);hi=std::max(hi,v);}
        if(monochrome&&width){auto x=(i/4)%width,y=(i/4)/width;auto height=pixels.size()/4/width;if(x<width*.12f||x>width*.88f||y<height*.12f||y>height*.88f){pixels[i]=pixels[i+1]=pixels[i+2]=pixels[i+3]=0;continue;}}
        if(monochrome){float next=a*std::clamp((238.f-lo)/238.f,0.f,1.f);pixels[i]=pixels[i+1]=pixels[i+2]=0;pixels[i+3]=static_cast<BYTE>(std::round(next*255));}
        else if(hi-lo<12){float k=0;for(int j=0;j<4;++j)pixels[i+j]=static_cast<BYTE>(std::round(pixels[i+j]*k));}
    }
}
// Remove an approved white plate at source resolution before interpolation.
// Otherwise cubic downsampling mixes its neutral edge with the colored glyph;
// a few colored fringe pixels can change the crop and visual center per DPI.
inline com_ptr<IWICBitmapSource> HonorConvertedAppContent(IWICImagingFactory *factory,
    IWICBitmapSource *source,bool monochrome,UINT &width,UINT &height){
    com_ptr<IWICFormatConverter> converter;check_hresult(factory->CreateFormatConverter(converter.put()));
    check_hresult(converter->Initialize(source,GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    UINT stride=width*4;
    std::vector<BYTE> pixels(static_cast<size_t>(stride)*height);
    check_hresult(converter->CopyPixels(nullptr,stride,static_cast<UINT>(pixels.size()),pixels.data()));
    HonorTransparentPixels(pixels,monochrome,width);
    auto bounds=NativeIconAlphaBounds(pixels,width,height,16);
    if(!bounds.Valid())return nullptr;
    width=bounds.right-bounds.left;height=bounds.bottom-bounds.top;
    UINT croppedStride=width*4;
    for(UINT y=0;y<height;++y)
        std::memmove(pixels.data()+static_cast<size_t>(y)*croppedStride,
            pixels.data()+static_cast<size_t>(bounds.top+y)*stride+bounds.left*4,croppedStride);
    com_ptr<IWICBitmap> cropped;
    check_hresult(factory->CreateBitmapFromMemory(width,height,GUID_WICPixelFormat32bppPBGRA,croppedStride,
        croppedStride*height,pixels.data(),cropped.put()));
    return cropped.as<IWICBitmapSource>();
}
// One cache shared by all bars, <= 48 decoded textures / 4 MiB, max 256px.
// SVG and bitmap objects are released on scheme switch/device reset/session exit.
struct NativeHonorBitmapCache{
    struct Entry{com_ptr<ID2D1Bitmap1> bitmap;size_t bytes;unsigned long long age;D2D1_RECT_F source{};};
    std::map<std::wstring,Entry> entries;std::set<std::wstring> failed;
    size_t bytes=0;unsigned long long clock=0,decodes=0;std::wstring scheme;
    void Clear(){entries.clear();failed.clear();bytes=0;}
    void Scheme(std::wstring const &value){if(scheme!=value){Clear();scheme=value;}}
    // The original HONOR plate contains both its film and diagonal edge lights.
    // Reuse it once, without adding a procedural fill/rim underneath. Existing
    // application PNGs already contain their plate and never enter this branch.
    void DrawPlate(Graphics &g,ID2D1DeviceContext *c,D2D1_RECT_F frame,std::wstring const &value,float opacity=1){
        Scheme(value);
        if(value==L"honor-translucent"&&Draw(g,c,HonorTranslucentPlate,frame,false,false,opacity,true))return;
        HonorPaintIconPlate(c,frame,value,opacity);
    }
    bool Draw(Graphics &g,ID2D1DeviceContext *c,std::wstring const &file,D2D1_RECT_F rect,bool lightGlyph=false,bool appTile=false,float opacity=1,bool plateOnly=false){
        if(file.empty()||!file.starts_with(L"library/")||file.find(L"..")!=file.npos)return false;
        bool converted=scheme==L"honor-translucent"&&HonorWhitePlateFallback(file);
        if(appTile)rect=HonorIconFrame(rect);
        rect=NativeRasterIconBounds(c,rect);
        float dx=96,dy=96;c->GetDpi(&dx,&dy);UINT pixels=static_cast<UINT>(std::clamp(std::ceil(std::max((rect.right-rect.left)*dx,(rect.bottom-rect.top)*dy)/96),16.f,256.f));
        bool monochrome=scheme==L"honor-translucent"&&file.ends_with(L"/ChatGPT.png");
        auto key=file+L":"+std::to_wstring(pixels)+(monochrome&&lightGlyph?L":light":L"")+(appTile?L":app":plateOnly?L":plate":L"");if(failed.contains(key))return false;auto found=entries.find(key);
        if(found==entries.end()){
            try{
                wchar_t module[32768]{};if(!GetModuleFileNameW(nullptr,module,32768))return false;
                auto path=std::filesystem::path(module).parent_path()/L"honor-icons"/std::filesystem::path(file);
                std::error_code error;auto length=std::filesystem::file_size(path,error);if(error||length>2*1024*1024)return false;
                com_ptr<IWICBitmapDecoder> decoder;check_hresult(g.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.put()));
                com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));UINT w=0,h=0;check_hresult(frame->GetSize(&w,&h));if(!w||!h||w>2048||h>2048)return false;
                com_ptr<IWICBitmapSource> source;source.copy_from(frame.get());
                if(converted&&appTile){
                    source=HonorConvertedAppContent(g.wic.get(),source.get(),monochrome,w,h);
                    if(!source)return false;
                }
                float scale=std::min(1.f,static_cast<float>(pixels)/std::max(w,h));UINT pw=std::max(1u,static_cast<UINT>(std::round(w*scale))),ph=std::max(1u,static_cast<UINT>(std::round(h*scale)));
                com_ptr<IWICBitmapScaler> scaler;check_hresult(g.wic->CreateBitmapScaler(scaler.put()));check_hresult(scaler->Initialize(source.get(),pw,ph,WICBitmapInterpolationModeHighQualityCubic));
                com_ptr<IWICFormatConverter> converter;check_hresult(g.wic->CreateFormatConverter(converter.put()));check_hresult(converter->Initialize(scaler.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
                Entry entry;entry.bytes=static_cast<size_t>(pw)*ph*4;entry.age=++clock;
                if(converted||appTile||plateOnly){
                    std::vector<BYTE> pixels(entry.bytes);
                    check_hresult(converter->CopyPixels(nullptr,pw*4,static_cast<UINT>(pixels.size()),pixels.data()));
                    if(converted&&!appTile){
                        HonorTransparentPixels(pixels,monochrome,pw);
                        if(monochrome&&lightGlyph)for(size_t i=0;i<pixels.size();i+=4)pixels[i]=pixels[i+1]=pixels[i+2]=pixels[i+3];
                    }
                    if(appTile||plateOnly){
                        if(converted)entry.source={0,0,float(pw),float(ph)};
                        else{
                            auto bounds=NativeIconAlphaBounds(pixels,pw,ph,16);
                            if(!bounds.Valid())return false;
                            entry.source={float(bounds.left),float(bounds.top),float(bounds.right),float(bounds.bottom)};
                        }
                    }
                    if(monochrome&&lightGlyph&&appTile)
                        for(size_t i=0;i<pixels.size();i+=4)pixels[i]=pixels[i+1]=pixels[i+2]=pixels[i+3];
                    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
                    check_hresult(c->CreateBitmap({pw,ph},pixels.data(),pw*4,&props,entry.bitmap.put()));
                }else check_hresult(c->CreateBitmapFromWicBitmap(converter.get(),nullptr,entry.bitmap.put()));
                while(!entries.empty()&&(entries.size()>=48||bytes+entry.bytes>4*1024*1024)){auto oldest=std::min_element(entries.begin(),entries.end(),[](auto const &a,auto const &b){return a.second.age<b.second.age;});bytes-=oldest->second.bytes;entries.erase(oldest);}
                bytes+=entry.bytes;found=entries.emplace(key,std::move(entry)).first;++decodes;
            }catch(hresult_error const &){if(failed.size()<64)failed.insert(key);return false;}
        }
        found->second.age=++clock;
        bool grouped=appTile&&converted&&opacity<1;
        struct OpacityLayer {ID2D1DeviceContext *context;~OpacityLayer(){if(context)context->PopLayer();}} layer{grouped?c:nullptr};
        if(grouped)c->PushLayer(D2D1::LayerParameters(rect,nullptr,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::IdentityMatrix(),opacity),nullptr);
        // DrawPlate can insert into this bounded cache. Retain the current
        // texture/source independently before any insertion/eviction.
        auto bitmap=found->second.bitmap;auto source=found->second.source;
        if(appTile){
            if(converted){
                DrawPlate(g,c,rect,scheme);
                rect=HonorIconGlyph(rect);
            }
            auto target=NativeIconFit(rect,source.right-source.left,source.bottom-source.top);
            c->DrawBitmap(bitmap.get(),NativeRasterIconBounds(c,target),grouped?1:opacity,
                D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,source);
        }else if(plateOnly){
            c->DrawBitmap(bitmap.get(),rect,opacity,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,source);
        }else NativeContainedRasterIcon(c,bitmap.get(),rect,opacity);
        return true;
    }
};
