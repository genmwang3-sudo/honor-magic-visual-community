#pragma once
#include <cstdint>
namespace NativeTopDropPolicy {
// The transport may lose the first enter under IPC backpressure. Coalesce
// movement and retry only untracked enters; late replies cannot undo new state.
struct Transport {
    std::uint64_t sent=0,nextEnter=0,sequence=0,lastReply=0;
    bool tracked=false,ready=false;
    bool MoveDue(std::uint64_t now){if(sent&&now-sent<24)return false;sent=now;return true;}
    bool NeedsEnter(std::uint64_t now)const{return !tracked&&now>=nextEnter;}
    std::uint64_t Begin(std::uint64_t now,bool enter){if(enter)nextEnter=now+500;return ++sequence;}
    void Reply(std::uint64_t serial,bool ok,bool held,bool available,std::uint64_t now){
        if(serial<=lastReply)return;lastReply=serial;tracked=ok&&held;ready=tracked&&available;
        if(!tracked&&nextEnter<now+250)nextEnter=now+250;
    }
};
struct Bounds{long left,top,right,bottom;};
inline Bounds Expand(Bounds window,Bounds monitor){
    // Only the active file gesture owns this transparent gap. Physical pixels;
    // the bar visual is offset by exactly the added pixels / render scale.
    if(window.top>monitor.top&&window.top<monitor.bottom&&window.bottom>window.top)window.top=monitor.top;
    return window;
}
struct Viewport{Bounds host;double offsetY;bool clip;};
inline Viewport Plan(Bounds body,Bounds monitor,bool active,double renderScale){
    auto host=active?Expand(body,monitor):body;
    return {host,renderScale>0?(body.top-host.top)/renderScale:0,active};
}

inline bool NotifyUncertain(bool sent,bool done,bool sameGesture,bool liveOwner){return sent&&!done&&sameGesture&&liveOwner;}
enum class AckResult{Complete,TimedOut,Disconnected};
struct Acknowledgment{
    bool active=true,done=false,accepted=false;
    void Reply(bool value){if(active){accepted=value;done=true;}}
    void Stop(){active=false;}
};
// Used by the actual OLE Drop and fake-clock checks. A flood of messages cannot
// extend the absolute deadline; Wait/Pump also observe parent/transport closure.
template<class Now,class Done,class Alive,class Wait,class Pump>
AckResult AwaitAck(Now now,Done done,Alive alive,Wait wait,Pump pump,std::uint64_t limit=18000){
    auto started=now();
    while(!done()){
        if(!alive())return AckResult::Disconnected;
        auto elapsed=now()-started;if(elapsed>=limit)return AckResult::TimedOut;
        auto remaining=limit-elapsed;
        if(!wait(remaining<100?remaining:100)||!pump())return AckResult::Disconnected;
    }
    return AckResult::Complete;
}

}
