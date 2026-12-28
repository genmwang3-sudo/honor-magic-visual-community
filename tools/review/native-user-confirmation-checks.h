#pragma once
inline int CheckUserConfirmation(App &app){
    int count=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++count;};
    NativePopup panel(app);panel.kind=L"@magic/user-menu";panel.width=370;panel.height=510;
    panel.packet=JsonObject::Parse(LR"({"data":{},"account":{"name":"Owned confirmation fixture"}})");panel.BuildRows();
    auto index=[&](wchar_t const *action){auto found=std::find_if(panel.rows.begin(),panel.rows.end(),[&](auto const &r){return r.action==action;});if(found==panel.rows.end())throw std::runtime_error("Missing confirmation fixture action");return static_cast<int>(found-panel.rows.begin());};
    auto restart=index(L"restart"),shutdown=index(L"shutdown"),exit=index(L"exit");auto original=panel.rows[restart].rect,exitRect=panel.rows[exit].rect;
    panel.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Magic hidden confirmation check",WS_POPUP,-30000,-30000,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    expect(panel.hwnd!=nullptr,"Could not create self-owned confirmation fixture");
    auto foreground=GetForegroundWindow();panel.Activate(restart);
    expect(panel.armed==L"restart"&&panel.status.empty(),"Confirmation is still painted as a footer status");
    auto end=panel.armedUntil;
    expect(panel.ConfirmationSeconds(end-3000)==3&&panel.ConfirmationSeconds(end-2000)==2&&panel.ConfirmationSeconds(end-1000)==1,"Confirmation countdown is not 3-2-1");
    expect(panel.ConfirmationSeconds(end)==0&&panel.ConfirmationSeconds(end+1)==0,"Expired confirmation remains armed");
    auto hint=panel.ConfirmationBounds(panel.rows[restart]);
    expect(hint.left>original.left+80&&hint.right<=original.right&&hint.top==original.top&&hint.bottom==original.bottom,"Hint is not inside the clicked row's right side");
    panel.BuildRows();auto next=panel.rows[restart].rect;auto afterExit=panel.rows[exit].rect;
    expect(next.left==original.left&&next.right==original.right&&next.top==original.top&&next.bottom==original.bottom,"Countdown changed the action row geometry");
    expect(afterExit.top==exitRect.top&&afterExit.bottom==exitRect.bottom&&panel.rows[exit].enabled,"Confirmation displaced or disabled Exit");
    panel.Activate(shutdown);expect(panel.armed==L"shutdown"&&panel.status.empty(),"Changing action retained the previous hint");
    panel.armedUntil=GetTickCount64()-1;panel.Activate(shutdown);
    expect(panel.ConfirmationSeconds()>0&&panel.status.empty(),"Expired click executed instead of starting a new confirmation");
    panel.visible=true;panel.FinishHide(false,false);expect(panel.armed.empty()&&panel.armedUntil==0,"Dismissed panel retained confirmation state");
    expect(GetForegroundWindow()==foreground,"Confirmation fixture stole foreground");
    return count;
}
