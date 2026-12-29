#pragma once
// Only the visible board owns GPU images. No path, encoded copy or timer in the renderer.
namespace NativeCountdownArt {
inline std::wstring Asset(Tile const &tile){
    if(!tile.card||Str(tile.card,L"type")!=NativeActivity::Countdown)return {};
    auto settings=tile.card.GetNamedObject(L"settings",nullptr);
    auto key=settings?Str(settings,L"background"):L"";
    if(key.size()!=64||key.find_first_not_of(L"0123456789ABCDEF")!=key.npos)return {};
    return key;
}
inline UINT Side(size_t count){
    // Up to 512 px, at most 16 MiB of retained BGRA per board even at the 64-card limit.
    return std::min(512u,UINT(std::sqrt(2097152./std::max<size_t>(1,count))));
}
inline void Prepare(Graphics &g,Window::CountdownImage &item,unsigned preset,bool low){
    item.preset=preset;item.low=low;
    item.bitmap=item.source;
    if(!item.bitmap||item.low)return;
    com_ptr<ID2D1DeviceContext> dc;
    if(FAILED(g.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.put())))return;
    try{item.bitmap=NativeMusicFiltered(dc.get(),item.bitmap.get(),NativeMusicPresets[item.preset]);}
    catch(hresult_error const &){/* Use the unfiltered bitmap under the same contrast wash. */}
}
inline void Decode(Graphics &g,Window::CountdownImage &item,std::wstring const &image){
    size_t bytes=0;
    item.source=DecodeNativeMediaArtwork(g,image,bytes,item.side,&item.luma);
    Prepare(g,item,item.preset,item.low);
}
}
inline void Window::SyncCountdownImages(std::vector<Tile> const &tiles){
    using namespace NativeCountdownArt;
    size_t count=0;
    for(auto const &tile:tiles)if(!Asset(tile).empty())++count;
    if(!count){countdownImages.clear();return;}
    const UINT side=Side(count);
    bool low=NativeLowPower(app.model);
    for(auto i=countdownImages.begin();i!=countdownImages.end();){
        auto const &slot=*i->second;
        auto tile=std::find_if(tiles.begin(),tiles.end(),[&](auto const &t){return t.key==i->first;});
        if(tile==tiles.end()||slot.asset!=Asset(*tile)||slot.side!=side)
            i=countdownImages.erase(i);
        else ++i;
    }
    // Load one at a time. A replaced entry invalidates any outstanding callback.
    for(auto const &entry:countdownImages)if(entry.second->pending)return;
    for(auto const &tile:tiles){
        if(countdownImages.contains(tile.key))continue;
        auto asset=Asset(tile);if(asset.empty())continue;
        auto slot=std::make_shared<CountdownImage>();
        slot->asset=asset;slot->preset=NativeMusicPreset(tile);slot->side=side;slot->low=low;
        countdownImages[tile.key]=slot;
        JsonObject request;
        Put(request,L"op",std::wstring(L"icons"));Put(request,L"board",boardId);
        Put(request,L"countdownCard",Str(tile.card,L"id"));request.Insert(L"keys",JsonArray{});
        app.Request(request,[state=providerState,key=tile.key,weak=std::weak_ptr<CountdownImage>(slot)](JsonObject const &reply){
            auto self=Live(state);auto current=weak.lock();
            if(!self||!current||self->folderHostRetiring)return;
            current->pending=false;
            auto tile=self->Find(key);
            auto result=reply.TryLookup(L"result");
            auto data=result&&result.ValueType()==JsonValueType::Object?result.GetObject():JsonObject{nullptr};
            if(Bool(reply,L"ok")&&data&&Str(data,L"asset")==current->asset&&tile&&
                current->asset==Asset(*tile)){
                current->preset=NativeMusicPreset(*tile);
                current->low=NativeLowPower(self->app.model);
                Decode(self->app.graphics,*current,Str(data,L"image"));
                if(current->bitmap)self->DrawCards(true,key);
            }
            if(self->desktopSurface&&self->folderId.empty()&&!self->GridEditing()&&!self->sessionPaused)
                self->SyncCountdownImages(self->Tiles());
        });
        return;
    }
}

inline bool PaintCountdownArtwork(Window &window,NativePaint &p,Tile const &tile,float w,float h){
    auto it=window.countdownImages.find(tile.key);
    if(it==window.countdownImages.end())return false;
    auto &slot=*it->second;
    if(!slot.source||slot.asset!=NativeCountdownArt::Asset(tile))return false;
    unsigned preset=NativeMusicPreset(tile);
    bool low=NativeLowPower(window.app.model);
    if(slot.preset!=preset||slot.low!=low)NativeCountdownArt::Prepare(p.graphics,slot,preset,low);
    p.theme.dark=slot.luma<142;
    auto optics=NativeMusicPresets[slot.preset];
    PaintNativeCoverBitmap(p,slot.bitmap.get(),w,h,optics,p.theme.dark);
    // Maintain contrast even where a local patch is the opposite of the image mean.
    p.c->FillRectangle({0,0,w,h},p.Color(D2D1::ColorF(p.theme.dark?0x070c14:0xffffff,p.theme.dark?.53f:.54f)));
    return true;
}
