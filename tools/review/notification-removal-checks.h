#pragma once
#include "../../src/system-native/notification-removal.h"
template<class Expect> void CheckNotificationRemoval(Expect expect){
    using namespace magic::system;
    NotificationIdentity a{1,10,L"a"},b{2,20,L"b"},newA{1,30,L"a"},arrival{3,40,L"c"};
    for(int scenario=0;scenario<7;++scenario){
        std::vector<NotificationIdentity> live{a,b};int calls=0;
        if(scenario==1)live.erase(live.begin());
        if(scenario==2)live[0]=newA;
        auto result=RemoveNotificationSnapshot(std::vector{a,b},[&](uint32_t id)->NotificationLookup{
            if(scenario==4&&id==1)return {{},-2147023728};
            auto item=std::find_if(live.begin(),live.end(),[&](auto const &v){return v.id==id;});
            return {item==live.end()?std::optional<NotificationIdentity>{}:*item};
        },[&](uint32_t id){
            ++calls;if(scenario!=5||id!=1)std::erase_if(live,[&](auto const &v){return v.id==id;});
            return scenario==3?-2147023728:0;
        },[&](){live.push_back(arrival);return live;});
        expect(result.remaining==(scenario==4||scenario==5?1u:0u),"Notification result did not match final Windows snapshot");
        expect(std::find(live.begin(),live.end(),arrival)!=live.end(),"New arrival was cleared");
        if(scenario==1||scenario==2||scenario==4)expect(calls==1,"Absent, recycled or unreadable notification was removed");
        if(scenario==2)expect(std::find(live.begin(),live.end(),newA)!=live.end(),"Recycled notification ID was removed");
        if(scenario==3)expect(result.error==0,"Raced successful dismissal still reported not found");
        if(scenario==4)expect(result.error!=0,"Real notification failure was hidden");
    }
    bool propagated=false;
    try{RemoveNotificationSnapshot(std::vector{a},[&](uint32_t)->NotificationLookup{return {a};},[](uint32_t){return 0;},[]()->std::vector<NotificationIdentity>{throw std::runtime_error("read failed");});}
    catch(std::runtime_error const&){propagated=true;}
    expect(propagated,"Failed verification manufactured an empty notification center");
}
