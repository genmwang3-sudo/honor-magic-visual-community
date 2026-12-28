#pragma once
#include <array>
#include <cstdint>
#include <cstddef>

namespace magic::system
{
// The broker already owns a physical Win key. Shift can precede or
// follow Win. Never take over a repeating S that started as another chord.
inline constexpr bool AcceptShortcutPress(unsigned mode,bool combo,bool shift,bool ctrlOrAlt,bool sHeld)
{
    if(ctrlOrAlt)return false;
    if(mode==8)return shift&&!sHeld;
    return (mode==2||mode==4)&&!combo&&!shift;
}

// Only explicit request tokens acknowledge physical requests. Anonymous mask
// hotkeys cannot consume a later mode. No timer or heap work is used in the hook.
struct StartShortcutQueue
{
    struct Entry { unsigned mode=0;std::uintptr_t token=0;bool ready=false; };
    std::array<Entry,8> values{};
    size_t count=0;
    std::uintptr_t sequence=0;
    bool empty()const{return count==0;}
    size_t size()const{return count;}
    void clear(){count=0;}
    std::uintptr_t Push(unsigned mode){
        if(count==values.size())return 0;
        if(++sequence==0)++sequence;
        values[count++]={mode,sequence,false};return sequence;
    }
    bool Acknowledge(std::uintptr_t token){
        for(size_t i=0;i<count;++i)if(values[i].token==token){values[i].ready=true;return true;}
        return false;
    }
    unsigned TakeReady(){
        if(!count||!values[0].ready)return 0;
        auto mode=values[0].mode;
        for(size_t i=1;i<count;++i)values[i-1]=values[i];
        --count;return mode;
    }
    void Cancel(std::uintptr_t token){
        for(size_t at=0;at<count;++at)if(values[at].token==token){
            for(size_t i=at+1;i<count;++i)values[i-1]=values[i];
            --count;return;
        }
    }
};
// Sample only on a new physical Win DOWN. On UP, GetAsyncKeyState still reflects
// the old state and must not erase the press being released (Win32 hook contract).
inline unsigned ReconcileStartWinKeys(unsigned held,unsigned asynchronous){return held&asynchronous&3u;}
}
