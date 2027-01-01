#pragma once
// Logical slot geometry never changes with hover. The HWND gets bounded inward
// room while `full` remains the original Dock body used by anchoring/hide rules.
inline void NativeBar::PositionBar(UINT flags)
{
    if(gridSuppressed||taskbarSuppressed||fullscreenSuppressed||NativeExclusiveFullscreenActive())return;
    RECT host=full;if(dockResizeAt){host.left=std::min(host.left,dockEnvelope.left);host.top=std::min(host.top,dockEnvelope.top);host.right=std::max(host.right,dockEnvelope.right);host.bottom=std::max(host.bottom,dockEnvelope.bottom);}
    contentX=contentY=0;
    dockYieldRoom=0;
    if(dock){
        float s=dpi/96,gain=NativeInteractionMotion::MaxDockGain(DockHoverPercent());
        LONG lift=static_cast<LONG>(std::ceil((iconSize*gain+6)*s+DockHoverLiftPixels()));
        LONG axial=static_cast<LONG>(std::ceil((iconSize*gain/2+6)*s));
        if(DockHoverYields()&&Str(settings,L"mode")!=L"FullWidth"&&contentLength<=(Vertical()?height:width)+.5f){
            auto room=Vertical()?std::min(full.top-dockAvailableArea.top,dockAvailableArea.bottom-full.bottom):
                std::min(full.left-dockAvailableArea.left,dockAvailableArea.right-full.right);
            dockYieldRoom=NativeInteractionMotion::DockOutsetRoom(iconSize,DockHoverPercent(),(room-4)/s);
            if(dockYieldRoom>0)axial=std::max(axial,static_cast<LONG>(std::ceil(dockYieldRoom*s))+4);
        }
        if(NativeMotion(app.model)){
            // The entrance spring also stretches the hover halo. Reserve that
            // envelope before showing the window and keep it after the spring.
            constexpr float overshoot=NativeInteractionMotion::DockSpringPeak-1.f;
            float extent=Vertical()?height:width, depth=Vertical()?width:height;
            axial+=static_cast<LONG>(std::ceil((extent*s/2+axial)*overshoot))+3;
            lift+=static_cast<LONG>(std::ceil((depth*s+lift+10*s)*overshoot))+3;
        }
        auto side=Str(settings,L"position");
        if(Vertical()){host.top-=axial;host.bottom+=axial;if(side==L"Left")host.right+=lift;else host.left-=lift;}
        else{host.left-=axial;host.right+=axial;if(side==L"Top")host.bottom+=lift;else host.top-=lift;}
        MONITORINFO m{sizeof(m)};if(GetMonitorInfoW(MonitorFromRect(&full,MONITOR_DEFAULTTONEAREST),&m)){
            host.left=std::max(host.left,m.rcMonitor.left);host.top=std::max(host.top,m.rcMonitor.top);
            host.right=std::min(host.right,m.rcMonitor.right);host.bottom=std::min(host.bottom,m.rcMonitor.bottom);
        }
        auto room=Vertical()?std::min(full.top-host.top,host.bottom-full.bottom):std::min(full.left-host.left,host.right-full.right);
        dockYieldRoom=std::min(dockYieldRoom,std::max(0.f,(room-4)/s));
        contentX=(full.left-host.left)/s;contentY=(full.top-host.top)/s;
    }
    if(!dock){
        MONITORINFO monitor{sizeof(monitor)};RECT bounds=full;
        if(GetMonitorInfoW(MonitorFromRect(&full,MONITOR_DEFAULTTONEAREST),&monitor))bounds=monitor.rcMonitor;
        auto plan=NativeTopDropPolicy::Plan({full.left,full.top,full.right,full.bottom},
            {bounds.left,bounds.top,bounds.right,bounds.bottom},topFileDrag,dpi/96.0);
        host={plan.host.left,plan.host.top,plan.host.right,plan.host.bottom};contentY=static_cast<float>(plan.offsetY);
        // The expanded HWND receives OLE only during this file gesture. Keep the
        // original body clip so a normal Draw still paints the same visible bar.
        if(barHost&&plan.clip&&!topFileClip){topFileBaseClip=barHost.Clip();barHost.Clip(app.graphics.compositor.CreateInsetClip());topFileClip=true;}
        else if(barHost&&!plan.clip&&topFileClip){barHost.Clip(topFileBaseClip);topFileBaseClip=nullptr;topFileClip=false;}
    }
    if(barHost){barHost.Offset({contentX*dpi/96,contentY*dpi/96,0});barHost.Size({width*dpi/96,height*dpi/96});}
    NativeLayerPosition(hwnd,host.left,host.top,host.right-host.left,host.bottom-host.top,flags);
    UpdateDockRegion();
    SyncTopEdgeWindows();
}
inline bool NativeBar::DockHoverTracking()const{
    return !edge&&!barDrag&&!dockReorderHoverBlocked&&pointerKind==PT_MOUSE&&
        (!menuOpen||shell.HoverPreviewOpen(this))&&dockMotionEnabled&&dockHoverAxis!=-FLT_MAX;
}
inline void NativeBar::UpdateDockYield(bool presented){
    dockYieldPoses.clear();
    dockYieldOutset=0;
    if(!DockHoverYields()||(!presented&&!DockHoverTracking()))return;
    int percent=DockHoverPercent();
    if(percent==100&&!presented)return;
    if(!percent)percent=NativeInteractionMotion::LegacyDockHoverPercent;

    auto side=Str(settings,L"position");
    bool vertical=Vertical();
    float extent=vertical?height:width,leading=0,trailing=extent;
    dockYieldSlots.clear();
    for(size_t i=0;i<rows.size();++i){
        auto const &row=rows[i];if(row.offscreen||row.control==L"drag-ghost")continue;
        auto r=row.rect;
        float first=vertical?r.top:r.left,last=vertical?r.bottom:r.right;
        // Partially visible slots remain clipped at their original location.
        if(first<0){leading=std::max(leading,last);continue;}
        if(last>extent){trailing=std::min(trailing,first);continue;}
        auto pose=NativeInteractionMotion::Dock(r.right-r.left,r.bottom-r.top,dockHoverAxis,(first+last)/2,
            iconSize,side,row.control.empty(),percent,FLT_MAX,DockHoverLiftPixels()*96/dpi);
        if(presented){
            auto found=toolbarVisuals.find(row.id);
            if(found==toolbarVisuals.end())continue;
            auto const &item=found->second;
            auto maximum=DockPose(static_cast<int>(i),true);
            pose.scale=1+std::clamp(item.waveGain,0.f,maximum.scale-1);
            float lift=item.waveLift*iconSize;
            pose.offset=vertical?float3{lift,0,0}:float3{0,lift,0};
        }
        dockYieldSlots.push_back({first,last,pose,i});
    }
    if(leading>=trailing)return;
    if(leading>0||trailing<extent){
        std::erase_if(dockYieldSlots,[&](auto const &slot){return slot.first<leading||slot.last>trailing;});
        for(auto &slot:dockYieldSlots){slot.first-=leading;slot.last-=leading;}
    }
    float room=leading==0&&trailing==extent?dockYieldRoom:0;
    auto spread=NativeInteractionMotion::YieldDockSlots(dockYieldSlots,trailing-leading,vertical,room);
    if(!spread)return;
    dockYieldOutset=*spread;
    dockYieldPoses.resize(rows.size());
    for(auto const &slot:dockYieldSlots)dockYieldPoses[slot.row]=slot.pose;
}
inline NativeInteractionMotion::DockPose NativeBar::DockPose(int i,bool maximum,bool yield)const
{
    bool tracking=DockHoverTracking();bool yields=DockHoverYields();
    if(yield&&!maximum&&tracking&&yields&&static_cast<size_t>(i)<dockYieldPoses.size()&&dockYieldPoses[i])
        return *dockYieldPoses[i];
    auto r=rows[i].rect;
    bool vertical=Vertical();float center=vertical?(r.top+r.bottom)/2:(r.left+r.right)/2;
    bool ghost=rows[i].control==L"drag-ghost";
    bool eligible=dock&&(rows[i].control.empty()||(ghost&&maximum))&&!rows[i].offscreen;
    int percent=DockHoverPercent();
    if(yields&&!percent)percent=NativeInteractionMotion::LegacyDockHoverPercent;
    float edgeRoom=yields||ghost?FLT_MAX:std::min(center,(vertical?height:width)-center);
    float axis=maximum?center:yield?dockHoverAxis:dockWaveAxis;
    bool active=maximum||tracking||(!yield&&dockHoverWeight>0);
    return NativeInteractionMotion::Dock(r.right-r.left,r.bottom-r.top,axis,center,
        iconSize,Str(settings,L"position"),eligible&&active,percent,edgeRoom,DockHoverLiftPixels()*96/dpi);
}
inline NativeInteractionMotion::DockPose NativeBar::PresentedDockPose(int i,ULONGLONG now)const
{
    auto const &row=rows[i];
    auto found=toolbarVisuals.find(row.id);
    if(found==toolbarVisuals.end()||!found->second.hoverLayer)return DockPose(i);
    auto r=row.rect;
    NativeInteractionMotion::DockPose pose;
    pose.origin=NativeInteractionMotion::DockOrigin(r.right-r.left,r.bottom-r.top,Str(settings,L"position"));
    auto const &item=found->second;
    auto offset=item.hoverOffset.At(now);
    pose.scale=1+item.hoverGain.At(now);
    pose.offset={offset.x*96/dpi,offset.y*96/dpi,0};
    return pose;
}
inline D2D1_RECT_F NativeBar::VisualRowBounds(int i)const
{
    return dock?NativeInteractionMotion::Bounds(rows[i].rect,PresentedDockPose(i,NativeInteractionMotion::DockHoverNow())):rows[i].rect;
}
inline std::optional<float2> NativeBar::DockInputPoint(float x,float y)const
{
    x-=contentX;
    y-=contentY;
    if(!dockEnterAt)return float2{x,y};
    float t=(GetTickCount64()-dockEnterAt)/static_cast<float>(NativeInteractionMotion::DockBodyMs);
    float k=NativeInteractionMotion::DockSpring(t);
    if(k<.02f)return std::nullopt;
    auto side=Str(settings,L"position");
    bool vertical=Vertical();
    float ox=vertical?(side==L"Left"?0.f:width):width/2;
    float oy=vertical?height/2:(side==L"Top"?0.f:height);
    float dx=vertical?(side==L"Left"?-10.f:10.f)*(1-k):0;
    float dy=vertical?0:(side==L"Top"?-10.f:10.f)*(1-k);
    return float2{ox+(x-ox-dx)/k,oy+(y-oy-dy)/k};
}
inline int NativeBar::Hit(float x,float y)const
{
    auto point=DockInputPoint(x,y);
    if(!point)return -1;
    x=point->x;
    y=point->y;
    int best=-1;float distance=FLT_MAX;bool yields=dock&&DockHoverYields(),vertical=Vertical();
    auto now=NativeInteractionMotion::DockHoverNow();
    for(int i=static_cast<int>(rows.size())-1;i>=0;--i){auto const &r=rows[i];
        if(r.control==L"drag-ghost"||r.control==L"drag-gap"||r.offscreen)continue;
        auto displayed=dock?NativeInteractionMotion::Bounds(r.rect,PresentedDockPose(i,now)):r.rect;
        if(!Inside(displayed,x,y)&&(yields||!Inside(r.rect,x,y)))continue;
        if(!dock)return i;
        auto axisRect=yields?displayed:r.rect;
        float d=std::abs((vertical?y:x)-(vertical?(axisRect.top+axisRect.bottom)/2:(axisRect.left+axisRect.right)/2));
        if(d<distance){distance=d;best=i;}
    }return best;
}
inline void NativeBar::DockPointer(float x,float y)
{
    if(!dock||barDrag||menuOpen||dockReorderHoverBlocked||pointerKind!=PT_MOUSE)return;
    auto point=DockInputPoint(x,y);
    if(!point)return;
    bool alreadyTracking=dockHoverAxis!=-FLT_MAX;
    if(!alreadyTracking&&!app.model.synthetic){
        auto body=DockHoverBody();
        constexpr float entryInset=3;
        auto side=Str(settings,L"position");
        if(side==L"Top")body.bottom-=entryInset;
        else if(side==L"Left")body.right-=entryInset;
        else if(side==L"Right")body.left+=entryInset;
        else body.top+=entryInset;
        if(!NativeContour::RoundedContains(body,CornerRadius(),point->x+contentX,point->y+contentY))return;
    }
    dockHoverAxis=dockWaveAxis=Vertical()?point->y:point->x;
}
inline void NativeBar::QueueDockPointer(POINT point)
{
    ++dockPointerMoves;
    dockPointerPending=point;
    if(dockPointerFrames||dockPointerTimer)return;
    StartDockPointer();
    TickDockPointer();
}
inline void NativeBar::StartDockPointer()
{
    if(!hwnd||dockPointerFrames||dockPointerTimer)return;
    auto now=NativeInteractionMotion::DockHoverNow();
    if(now>=dockPointerClockRetryAt){
        dockPointerFrames=NativePreviewMotion::ResizeFrames::Start(hwnd,DockPointerMessage,
            NativePreviewMotion::ResizeClock::time_point::max());
        if(!dockPointerFrames)dockPointerClockRetryAt=now+2000;
    }
    if(!dockPointerFrames)dockPointerTimer=SetTimer(hwnd,DockPointerTimer,15,nullptr)!=0;
}
inline void NativeBar::TickDockPointer()
{
    if(!visible||edge||gridSuppressed||pointerKind!=PT_MOUSE){ClearDockHover();return;}
    if(NativeRenderScope::busy)return;
    if(auto point=std::exchange(dockPointerPending,{});point&&!barDrag){
        ++dockPointerUpdates;
        UpdatePointerFeedback(point->x*96/dpi,point->y*96/dpi);
    }
    auto now=NativePreviewMotion::ResizeClock::now();
    auto seconds=dockWaveFrame==NativePreviewMotion::ResizeClock::time_point{}?1.f/120:
        std::min(.25f,std::chrono::duration<float>(now-dockWaveFrame).count());
    dockWaveFrame=now;
    if(!AdvanceDockHover(seconds))StopDockPointer();
}
inline void NativeBar::StopDockPointer()
{
    if(auto frames=std::exchange(dockPointerFrames,{}))frames->stopped=true;
    if(dockPointerTimer&&hwnd)KillTimer(hwnd,DockPointerTimer);
    dockPointerTimer=false;
    dockWaveFrame={};
    dockPointerPending.reset();
}
inline void NativeBar::UpdatePointerFeedback(float x,float y)
{
    PointTrayHover(x,y);
    DockPointer(x,y);
    int next=Hit(x,y),media=MediaButtonAt(next,x,y);
    SyncBarInteraction(x,y,next);
    if(next==focus&&media==mediaHover)return;
    focus=next;
    mediaHover=media;
    if(tooltip)SendMessageW(tooltip,TTM_POP,0,0);
    HideBarTooltip();
    if(dock){
        KillTimer(hwnd,94);
        bool menuWasOpen=menuOpen;
        if(next>=0&&shell.HoverPreviewOpen(this)&&!shell.PreviewFor(*this,next)){
            POINT point{static_cast<LONG>(std::lround(x*dpi/96)),static_cast<LONG>(std::lround(y*dpi/96))};
            if(ClientToScreen(hwnd,&point)&&!shell.PreviewHasPoint(point))shell.HidePreview(this);
        }
        if(menuWasOpen&&!menuOpen)DockPointer(x,y);
        if(next>=0&&!menuOpen){
            SetTimer(hwnd,100,105,nullptr);
            if(next<static_cast<int>(entries.size())&&Str(entries[next],L"type")==L"AppOrFile"){
                SetTimer(hwnd,94,370,nullptr);
                if(shell.captionClose&&!barDrag&&!(GetAsyncKeyState(VK_LBUTTON)&0x8000)){
                    HWND active=GetForegroundWindow();
                    for(auto const &value:entries[next].GetNamedArray(L"windows",JsonArray{})){
                        if(static_cast<UINT_PTR>(Num(value.GetObject(),L"hwnd"))!=reinterpret_cast<UINT_PTR>(active))continue;
                        shell.captionClose->WarmDockTarget(active);
                        break;
                    }
                }
            }
        }
    }else{
        if(next>=0&&!menuOpen)SetTimer(hwnd,100,400,nullptr);
        Draw();
    }
}
inline void NativeBar::ClearDockHover()
{
    if(!dock)return;
    StopDockPointer();
    dockHoverAxis=dockWaveAxis=-FLT_MAX;
    dockHoverWeight=0;
    for(auto &[_,visual]:toolbarVisuals){
        visual.waveGain=visual.waveGainVelocity=visual.waveLift=visual.waveLiftVelocity=0;
        visual.reorderShift=visual.reorderShiftVelocity=0;
    }
    AdvanceDockHover(0);
}
inline void NativeBar::ReturnDockHover()
{
    dockPointerPending.reset();
    dockHoverAxis=-FLT_MAX;
    if(visible&&AdvanceDockHover(0))StartDockPointer();
    else ClearDockHover();
}
inline void NativeBar::LockDockReorderHover()
{
    if(!dock)return;
    dockReorderHoverBlocked=true;
    auto source=toolbarVisuals.find(downId);
    dockReorderPress=source!=toolbarVisuals.end()?source->second.pressOffset:0;
    ReturnDockHover();
}
inline void NativeBar::DockPointerLeft(bool outside)
{
    // Capture/region changes can emit WM_MOUSELEAVE while the pointer remains
    // over the Dock. Only a real departure after the grab can rearm magnifying.
    if(dock&&!barDrag&&outside)dockReorderHoverBlocked=false;
    if(!recoveryOpen&&!shell.HoverPreviewOpen(this))ReturnDockHover();
    else dockPointerPending.reset();
}
inline void NativeBar::SyncDockYieldBody()
{
    bool vertical=Vertical();
    float unit=dpi/96,extent=vertical?height:width;
    float scale=1+2*dockYieldOutset/std::max(1.f,extent);
    float3 target=vertical?float3{1,scale,1}:float3{scale,1,1};
    float3 center{width*unit/2,height*unit/2,0};
    for(auto const &v:{visual,materialVisual})if(v){
        if(v.CenterPoint()!=center)v.CenterPoint(center);
        if(v.Scale()!=target)v.Scale(target);
    }
    bool changed=dockYieldApplied!=dockYieldOutset;
    dockYieldApplied=dockYieldOutset;
    float inset=-dockYieldApplied*unit;
    if(dockReflowInsets){
        if(changed)dockReflowInsets.InsertScalar(L"Hover",inset);
    }else if(dockViewportClip){
        if(vertical){
            if(dockViewportClip.TopInset()!=inset)dockViewportClip.TopInset(inset);
            if(dockViewportClip.BottomInset()!=inset)dockViewportClip.BottomInset(inset);
        }else{
            if(dockViewportClip.LeftInset()!=inset)dockViewportClip.LeftInset(inset);
            if(dockViewportClip.RightInset()!=inset)dockViewportClip.RightInset(inset);
        }
    }
}

inline void NativeBar::SyncDockHover(bool refreshMotionPolicy)
{
    if(!dock||!toolbarLayer)return;
    if(refreshMotionPolicy)dockMotionEnabled=NativeMotion(app.model);
    bool moving=AdvanceDockHover(0);
    if(moving&&visible&&!dockPointerFrames&&!dockPointerTimer)StartDockPointer();
}

inline bool NativeBar::AdvanceDockHover(float seconds)
{
    if(!dock||!toolbarLayer)return false;
    // A reorder locks out new hover, but a grab still uses the same return spring.
    bool animate=dockMotionEnabled&&!edge&&pointerKind==PT_MOUSE&&!gridSuppressed;
    float targetWeight=DockHoverTracking()?1.f:0.f;
    if(animate){
        dockHoverWeight+=(targetWeight-dockHoverWeight)*(1-std::exp(-15.f*seconds));
        if(std::abs(targetWeight-dockHoverWeight)<.002f)dockHoverWeight=targetWeight;
    }else dockHoverWeight=0;
    bool moving=animate&&dockHoverWeight!=targetWeight;
    bool vertical=Vertical();
    float unit=dpi/96;
    NativeInteractionMotion::DockWaveStep step(seconds);
    for(int i=0;i<static_cast<int>(rows.size());++i){
        auto const &row=rows[i];
        if(row.control==L"drag-ghost")continue;
        auto found=toolbarVisuals.find(row.id);
        if(found==toolbarVisuals.end()||!found->second.hoverLayer)continue;
        auto &v=found->second;
        auto target=DockPose(i,false,false);
        float lift=vertical?target.offset.x:target.offset.y;
        if(animate){
            moving|=step.Advance((target.scale-1)*dockHoverWeight,v.waveGain,v.waveGainVelocity);
            // Work in icon units so scale and lift share the same rest threshold.
            moving|=step.Advance(lift*dockHoverWeight/std::max(1.f,iconSize),v.waveLift,v.waveLiftVelocity);
        }else{
            v.waveGain=v.waveGainVelocity=v.waveLift=v.waveLiftVelocity=0;
        }
    }
    UpdateDockYield(true);
    SyncDockYieldBody();
    auto present=[&](NativeToolbarVisual &v,NativeInteractionMotion::DockPose const &pose){
        if(!v.mediaGeometry){
            float3 center{(8+pose.origin.x)*unit,(8+pose.origin.y)*unit,0};
            if(v.hoverCenter!=center){v.hoverLayer.CenterPoint(center);v.hoverCenter=center;}
        }
        float2 offset{pose.offset.x*unit,pose.offset.y*unit};
        if(v.hoverGain.Set(pose.scale-1,0,false))v.hoverLayer.Scale({pose.scale,pose.scale,1});
        if(v.hoverOffset.Set(offset,0,false))v.hoverLayer.Offset({offset.x,offset.y,0});
        float3 shift=vertical?float3{0,offset.y,0}:float3{offset.x,0,0};
        v.runningDot.Shift(nullptr,shift);
        return shift;
    };
    float3 markerOffset{};
    int nearest=-1;
    float distance=FLT_MAX;
    for(int i=0;i<static_cast<int>(rows.size());++i){
        auto const &row=rows[i];
        if(row.control==L"drag-ghost")continue;
        auto found=toolbarVisuals.find(row.id);
        if(found==toolbarVisuals.end()||!found->second.hoverLayer)continue;
        auto &v=found->second;
        auto pose=DockPose(i,true);
        pose.scale=1+std::clamp(v.waveGain,0.f,pose.scale-1);
        float lift=v.waveLift*iconSize;
        pose.offset=vertical?float3{lift,0,0}:float3{0,lift,0};
        if(static_cast<size_t>(i)<dockYieldPoses.size()&&dockYieldPoses[i])pose=*dockYieldPoses[i];
        auto shift=present(v,pose);
        if(row.id==dockForeground.owner)markerOffset=shift;
        if(pose.scale>1){
            auto const &r=row.rect;
            float d=std::abs(dockHoverAxis-(vertical?(r.top+r.bottom)/2:(r.left+r.right)/2));
            if(d<distance){distance=d;nearest=i;}
        }
    }
    // The grab can leave the row list before its landing visual is released.
    for(auto &[id,v]:toolbarVisuals){
        if(!id.starts_with(L"@drag:")||!v.hoverLayer)continue;
        if(animate){
            moving|=step.Advance(0,v.waveGain,v.waveGainVelocity);
            moving|=step.Advance(0,v.waveLift,v.waveLiftVelocity);
            moving|=step.Advance(0,v.reorderShift,v.reorderShiftVelocity);
        }else{
            v.waveGain=v.waveGainVelocity=v.waveLift=v.waveLiftVelocity=0;
            v.reorderShift=v.reorderShiftVelocity=0;
        }
        float lift=v.waveLift*iconSize,along=v.reorderShift*iconSize;
        auto const &rect=v.rect;
        NativeInteractionMotion::DockPose pose;
        pose.origin=NativeInteractionMotion::DockOrigin(rect.right-rect.left,rect.bottom-rect.top,Str(settings,L"position"));
        pose.scale=1+std::max(0.f,v.waveGain);
        pose.offset=vertical?float3{lift,along,0}:float3{along,lift,0};
        present(v,pose);
    }
    dockForeground.line.Shift(nullptr,markerOffset);
    if(nearest>=0){
        auto const &id=rows[nearest].id;
        if(dockHoverTop!=id){
            auto &v=toolbarVisuals.at(id);
            toolbarLayer.Children().Remove(v.group);
            toolbarLayer.Children().InsertAtTop(v.group);
            dockHoverTop=id;
        }
    }else dockHoverTop.clear();
    UpdateDockRegion();
    return moving;
}
inline void NativeBar::UpdateDockRegion(bool force)
{
    if(!dock||!hwnd||edge)return;
    auto now=NativeInteractionMotion::DockHoverNow();
    auto active=[now](NativeToolbarVisual const &v){
        return v.hoverGain.target>0||v.hoverOffset.target!=float2{}||
            std::max(v.hoverGain.RetireAt(),v.hoverOffset.RetireAt())>now;
    };
    size_t activeCount=0;
    bool sameItems=true,movingGrab=false;
    for(auto const &[id,v]:toolbarVisuals){
        if(!active(v))continue;
        ++activeCount;
        sameItems=sameItems&&dockRegionItems.contains(id);
        movingGrab|=id.starts_with(L"@drag:");
    }
    float s=dpi/96;int x=static_cast<int>(std::lround(contentX*s)),y=static_cast<int>(std::lround(contentY*s));
    int w=static_cast<int>(std::ceil(width*s)),h=static_cast<int>(std::ceil(height*s));
    // Reserve small, outward-rounded bands for the Win32 region. The visual
    // clip and hit test still use the exact presented width.
    constexpr int OutsetStep=8;
    int needed=static_cast<int>(std::ceil(dockYieldApplied*s));
    int reserved=static_cast<int>(std::ceil(dockYieldRoom*s));
    int outset=std::clamp((needed+OutsetStep-1)/OutsetStep*OutsetStep,needed,std::max(needed,reserved));
    int ax=Vertical()?0:outset,ay=Vertical()?outset:0;
    float regionOutset=outset/s;
    RECT body{x-ax,y-ay,x+w+ax+1,y+h+ay+1};
    float radius=CornerRadius();
    sameItems=sameItems&&activeCount==dockRegionItems.size();
    if(!force&&sameItems&&dockRegionDpi==dpi&&dockRegionRadius==radius&&memcmp(&body,&dockRegionBody,sizeof(body))==0)return;
    if(!sameItems){
        dockRegionItems.clear();
        for(auto const &[id,v]:toolbarVisuals)if(active(v))dockRegionItems.insert(id);
    }
    dockRegionBody=body;dockRegionDpi=dpi;dockRegionRadius=radius;
    // The lifted grab may travel along the entire Dock while returning to size.
    if(dockEnterAt||dockEnterPending||dockResizeAt||movingGrab){RECT host{};GetClientRect(hwnd,&host);auto envelope=CreateRectRgn(0,0,host.right,host.bottom);if(SetWindowRgn(hwnd,envelope,FALSE))++dockRegionUpdates;else DeleteObject(envelope);return;}
    // GDI clips pixels without antialiasing. Put its region outside the visual
    // perimeter by three physical pixels (AA, GDI rounding and a one-pixel
    // fractional translation on both axes, including its diagonal coverage).
    // Preserve the rounded input region: HTTRANSPARENT alone cannot forward
    // every corner click to a foreign process below this composition HWND.
    constexpr int guard=3;int diameter=static_cast<int>(std::ceil(2*radius*s))+2*guard;
    auto region=radius>0?CreateRoundRectRgn(body.left-guard,body.top-guard,body.right+guard,body.bottom+guard,diameter,diameter):
        CreateRectRgn(body.left,body.top,body.right,body.bottom);
    // Retain each affected icon's maximum halo until its finite return completes.
    // Rebuild the region only if the affected set or its physical bounds change.
    for(int i=0;i<static_cast<int>(rows.size());++i)if(dockRegionItems.contains(rows[i].id)){
        auto r=NativeInteractionMotion::Bounds(rows[i].rect,DockPose(i,true));
        if(DockHoverYields()){
            // The region includes the shifted icon's inward halo; Hit()
            // still uses the projected icon, and the drag slots stay fixed.
            float travel=2*iconSize;
            if(Vertical()){r.top=std::max(-regionOutset,r.top-travel);r.bottom=std::min(height+regionOutset,r.bottom+travel);}
            else{r.left=std::max(-regionOutset,r.left-travel);r.right=std::min(width+regionOutset,r.right+travel);}
        }
        auto extra=CreateRectRgn(x+static_cast<int>(std::floor((r.left-3)*s)),y+static_cast<int>(std::floor((r.top-3)*s)),x+static_cast<int>(std::ceil((r.right+3)*s)),y+static_cast<int>(std::ceil((r.bottom+3)*s)));
        CombineRgn(region,region,extra,RGN_OR);DeleteObject(extra);
    }
    if(SetWindowRgn(hwnd,region,FALSE))++dockRegionUpdates;else DeleteObject(region);
}
