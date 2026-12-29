#pragma once
#include <algorithm>
namespace magic::startup {
// HKLM Run entries may execute before Explorer creates the desktop/taskbar.
// This bounded wait exists only in the opted-in logon launcher, never idle.
template<class Ready,class Clock,class Wait>
bool WaitForShell(Ready ready,Clock clock,Wait wait,unsigned timeoutMs=45000){
    auto started=clock();
    for(;;){if(ready())return true;auto elapsed=clock()-started;if(elapsed>=timeoutMs)return false;wait(static_cast<unsigned>(std::min<unsigned long long>(200,timeoutMs-elapsed)));}
}
}
