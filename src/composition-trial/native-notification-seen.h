#pragma once
// One session, at most 512 identities. Refresh the ages of all notifications
// still in the source snapshot so deleting the newest cannot replay an older
// entry. Text equality is not identity: two real identical messages may exist.
struct NativeNotificationSeen {
    std::map<std::wstring,unsigned long long> seen;unsigned long long clock=0;bool ready=false;
    bool Consume(std::wstring const &key,std::vector<std::wstring> const &current,bool available){
        if(!available)return false;
        bool fresh=ready&&!key.empty()&&!seen.contains(key);ready=true;
        for(auto const &id:current)if(!id.empty())seen[id]=++clock;
        if(!key.empty())seen[key]=++clock;
        while(seen.size()>512){auto oldest=std::min_element(seen.begin(),seen.end(),[](auto const&a,auto const&b){return a.second<b.second;});seen.erase(oldest);}
        return fresh;
    }
};
