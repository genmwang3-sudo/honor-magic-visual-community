#pragma once
// Windows delivers the initial setting and subsequent changes to the existing
// message-only relay. No timer, extra window, or repeated status polling.
namespace NativePowerPolicy {
inline constexpr GUID Legacy{0xe00958c0,0xc213,0x4ace,{0xac,0x77,0xfe,0xcc,0xed,0x2e,0xee,0xa5}};
inline constexpr GUID Energy{0x550e8400,0xe29b,0x41d4,{0xa7,0x16,0x44,0x66,0x55,0x44,0x00,0x00}};
inline bool AcceptStatus(Model &model,bool active){
    if(model.saverModern)return false;
    bool changed=!model.saverKnown||model.saverActive!=active;
    model.saverKnown=true;model.saverActive=active;
    return changed;
}
inline bool Accept(Model &model,POWERBROADCAST_SETTING const &setting){
    bool modern=IsEqualGUID(setting.PowerSetting,Energy);if(!modern&&(!IsEqualGUID(setting.PowerSetting,Legacy)||model.saverModern))return false;
    if(setting.DataLength!=sizeof(DWORD))return false;DWORD value=0;memcpy(&value,setting.Data,sizeof(value));if(value>(modern?2u:1u))return false;
    bool changed=!model.saverKnown||model.saverActive!=(value!=0);model.saverKnown=true;model.saverActive=value!=0;model.saverModern|=modern;return changed;
}
}
inline void App::SubscribePower(){
    for(auto id:{NativePowerPolicy::Legacy,NativePowerPolicy::Energy})if(auto token=RegisterPowerSettingNotification(relay,&id,DEVICE_NOTIFY_WINDOW_HANDLE))powerNotifications.push_back(token);
}
// The relay is message-only. Top-level windows also handle legacy status
// broadcasts, but an AC/battery level change alone never invalidates pixels.
inline bool App::CheckPowerStatus(){
    if(model.saverModern)return true;
    SYSTEM_POWER_STATUS power{};
    if(!relay||!GetSystemPowerStatus(&power))return false;
    if(NativePowerPolicy::AcceptStatus(model,power.SystemStatusFlag==1))QueuePowerPolicy();
    return true;
}
inline void App::RefreshRenderPolicy(){
    powerPolicyPending=false;
    auto cornerValue=model.preferences?model.preferences.TryLookup(L"cornerSmoothing"):nullptr;
    double smoothing=cornerValue&&cornerValue.ValueType()==JsonValueType::Number?cornerValue.GetNumber():NativeContinuousCorners::DefaultSmoothing;
    if(NativeCornerPolicy::Configure(smoothing)){
        NativeCornerGeometry::Clear();
        graphics.cornerMasks.clear();graphics.cornerMaskBytes=0;
        graphics.panelShadowMasks.clear();graphics.panelShadowMaskBytes=0;
    }
    if(NativeLowPower(model))ResetNativeMusicOptics(*this);
    else if(!mediaOpticsPrepared)PrepareNativeMusicOptics(*this);
    auto nextMaterial=NativeTranslucencyFor(model);
    bool materialChanged=std::exchange(graphics.translucency,nextMaterial)!=nextMaterial;
    auto options=NativeLiquidOptions::Read(model.preferences);
    if(graphics.liquid!=options){
        if(graphics.liquid.enabled!=options.enabled){graphics.liquidFailed=false;graphics.liquidError=S_OK;}
        materialChanged|=options.enabled||graphics.liquid.enabled;
        graphics.liquid=options;
    }
    bool permitted=!options.enabled||NativeGlassAvailable();
    materialChanged|=std::exchange(graphics.liquidPermitted,permitted)!=permitted;
    if(materialChanged)graphics.ClearLiquidResources();
    if(materialChanged&&shell)for(auto const &[_,bar]:shell->bars)bar->StopToolbarSampling();
    ClearRetiringPopups();
    if(shell&&shell->captionClose)shell->captionClose->Reset();
    for(auto const &window:windows)if(window->hwnd){
        if(window->batch)window->AnimationDone(window->animationGeneration);
        // Preferences arrive with the save reply. Keep the real bars hidden
        // while their geometry is refreshed and the editor finishes closing.
        window->ReleaseSurfaces(false,window->GridEditing());
        window->Draw();
    }
    auto refresh=[&](NativePopup &p){if(!p.visible)return;if(p.dismissing){p.FinishHide();return;}p.FinishResize();p.FinishFlyoutResize();p.interactionVisual.Release(p.popupRoot);p.ResetPanelMotion();if(p.visual){p.visual.StopAnimation(L"Opacity");p.visual.Opacity(1);}p.Draw();};
    if(popup)refresh(*popup);
    if(materialChanged){
        if(aiWebPopup)refresh(*aiWebPopup);
        if(recovery&&recovery->hwnd)recovery->Draw();
        for(auto const &window:windows){
            if(window->fileDropHint)refresh(*window->fileDropHint);
            if(window->fileTooltip)refresh(*window->fileTooltip);
        }
        if(shell)for(auto const &[_,bar]:shell->bars)if(bar->nativeTooltip)refresh(*bar->nativeTooltip);
    }
    if(shell&&shell->toast)refresh(*shell->toast);
    if(menus)for(auto &level:menus->levels)refresh(*level.popup);
    if(shell){shell->iconDensityDirty=true;shell->RefreshGeometry();}
    if(shell)for(auto const &[id,bar]:shell->bars){bar->barInteraction.Release(bar->toolbarRoot);if(bar->hidingToolbar)bar->FinishToolbarHide();bar->ResetDockBodyMotion();if(bar->dock){if(!bar->edge)bar->PositionBar(SWP_NOACTIVATE);bar->ClearDockHover();}bar->toolbarBackgroundKey.clear();bar->Draw();}
}
