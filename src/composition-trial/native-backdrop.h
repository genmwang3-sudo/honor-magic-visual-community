#pragma once
#include "native-material.h"
inline bool Window::SyncCardBackdrops()
{
    if(!pageLayer||!app.model.desktopRuntime)return false;
    std::set<std::wstring> live;size_t budget=0;auto b=app.model.Find(boardId);float scale=dpi/96;
    auto &g=app.graphics;bool dark=Preview70Theme::systemDark;
    float preferred=NativeLiquidGlass::Preferred(g,NativeMaterial::Card,dark);
    std::set<std::wstring> previous;for(auto const &[key,_]:cardBackdrops)previous.insert(key);
    struct Candidate {Tile const *tile;D2D1_RECT_F bounds;};
    std::vector<Candidate> candidates;
    if(b&&!foregroundFolder&&preferred>0&&!sessionPaused&&!NativeLowPower(app.model)&&NativeGlassAvailable())for(auto const &tile:b->tiles){
        if(!tile.card&&tile.folder.empty()||!folderId.empty()&&tile.folder==folderId)continue;
        if(tile.card){
            // Text clocks intentionally have no plate. An actual clipboard
            // bitmap covers its entire plate and must retain the original colour.
            if(!NativeLiquidGlass::Active(g))continue;
            auto type=Str(tile.card,L"type");
            if(type==L"system.clock"||(type==L"system.clipboard-image"&&app.clipboardBitmap))continue;
        }
        auto r=RootSurfaceBounds(tile.key);
        if(r.right<=r.left||r.bottom<=r.top||r.right<=0||r.bottom<=0||r.left>=width||r.top>=height)continue;
        candidates.push_back({&tile,r});
    }
    cardBackdropBytes=0;cardBlurRadius=0;
    auto estimate=[&](D2D1_RECT_F r,float blur){
        return NativeLiquidGlass::Estimate(g,(r.right-r.left)*scale,(r.bottom-r.top)*scale,scale,blur);
    };
    const size_t capacity=NativeLiquidGlass::PageBudget(NativeLiquidGlass::Active(g),
        size_t(rootPixelWidth)*rootPixelHeight*4,estimatedSurfaceBytes+AdditionalSurfaceBytes());
    if(NativeLiquidGlass::Active(g)){
        // Never let a new large card displace existing folder covers. An
        // oversized tile keeps its native opaque plate, not a transparent hole.
        std::stable_partition(candidates.begin(),candidates.end(),[](auto const &item){return !item.tile->card;});
        size_t reserved=0;
        std::erase_if(candidates,[&](auto const &item){
            auto cost=estimate(item.bounds,std::min(preferred,6.f));
            if(cost>(8u<<20)||cost>capacity-reserved)return true;
            reserved+=cost;return false;
        });
    }
    float blur=NativeGlassMaterial::FitBlur(preferred,6.f,capacity,[&](float candidate){
        size_t total=0;
        for(auto const &item:candidates)total+=estimate(item.bounds,candidate);
        return total;
    });
    // A fractional preference can step past the exact reserved floor.
    if(!blur&&NativeLiquidGlass::Active(g))blur=std::min(preferred,6.f);
    if(!candidates.empty())cardBlurRadius=blur;
    if(blur>0)for(auto const &[tile,r]:candidates){
        if(tile->card&&!NativeLiquidGlass::Active(g))continue;
        auto &visual=cardBackdrops.try_emplace(tile->key,nullptr).first->second;
        auto radius=tile->card?NativeCardGeometry::Radius(r.right-r.left,static_cast<float>(Num(tile->card,L"columns",2))):
                               CoverLayout(*tile,RootBounds(tile->key)).radius;
        if(!SyncNativeGlass(g,hwnd,pageLayer,visual,r,scale,radius,NativeMaterial::Card,true,desktop,blur,dark)){cardBackdrops.erase(tile->key);continue;}
        budget+=estimate(r,blur);cardBackdropBytes=budget;live.insert(tile->key);
        visual.IsVisible(!DragSourceHidden(tile->key)&&!FolderResizeOwns(tile->key)&&!DropMotionOwns(tile->key));
    }
    const bool changed=previous!=live;
    if(changed)desktopStamp.valid=false;
    for(auto it=cardBackdrops.begin();it!=cardBackdrops.end();)if(!live.contains(it->first)){ReleaseNativeGlass(pageLayer,it->second);it=cardBackdrops.erase(it);}else ++it;
    return changed;
}
