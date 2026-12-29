#pragma once

// Keep transport identifiers in one place. Each packet replaces one card
// projection. A later snapshot may intentionally clear a hidden card's data.
struct NativeActivityData {
    struct Entry { const wchar_t *type, *snapshot, *packet; };
    static constexpr Entry entries[]{
        {L"system.battery",L"batteryPower",L"battery-power"},
        {L"system.recorder",L"recorderData",L"recorder-data"},
        {L"system.screen-time",L"screenUsage",L"screen-usage"}
    };
    JsonObject values[3]{nullptr,nullptr,nullptr};
    void Read(JsonObject const &snapshot){
        for(size_t i=0;i<std::size(entries);++i){
            auto v=snapshot.TryLookup(entries[i].snapshot);
            values[i]=v&&v.ValueType()==JsonValueType::Object?v.GetObject():nullptr;
        }
    }
    const wchar_t *Update(std::wstring_view packet,JsonObject const &message){
        for(size_t i=0;i<std::size(entries);++i)if(packet==entries[i].packet){
            auto v=message.TryLookup(L"data");
            if(!v||v.ValueType()!=JsonValueType::Object)return nullptr;
            values[i]=v.GetObject();
            return entries[i].type;
        }
        return nullptr;
    }
    JsonObject Get(std::wstring_view type,JsonObject const &card)const{
        for(size_t i=0;i<std::size(entries);++i)if(type==entries[i].type)return values[i];
        auto v=card?card.TryLookup(L"settings"):nullptr;
        return v&&v.ValueType()==JsonValueType::Object?v.GetObject():nullptr;
    }
    static unsigned ResizeAxes(float x,float y,float w,float h){
        if(x<0||y<0||x>=w||y>=h)return 0;
        if(x>=w-26&&y>=h-26)return 3;
        if(x>=w-10&&y>=14)return 1;
        if(y>=h-10&&x>=14)return 2;
        return 0;
    }
    static LPCWSTR Cursor(unsigned axes){
        return axes==1?IDC_SIZEWE:axes==2?IDC_SIZENS:IDC_SIZENWSE;
    }
    static bool Supports(std::wstring_view type){
        for(auto const &e:entries)if(type==e.type)return true;
        return type==L"system.countdown";
    }
    static UINT Day(SYSTEMTIME const &time){return time.wYear*10000u+time.wMonth*100u+time.wDay;}
    static UINT UntilMidnight(SYSTEMTIME const &time){
        return 86400000u-(((time.wHour*60u+time.wMinute)*60u+time.wSecond)*1000u+time.wMilliseconds);
    }
    static std::wstring KeyAction(std::wstring_view type, JsonObject const &data,bool alternate){
        if(type==L"system.countdown")return alternate?L"":L"countdown-edit";
        if(type==L"system.recorder"){
            auto state=Str(data,L"state");
            if(state==L"recording"||state==L"paused")
                return !alternate?L"recorder-stop":state==L"paused"?L"recorder-resume":L"recorder-pause";
            if(alternate)return L"recorder-open";
            if(state==L"starting"||state==L"saving")return {};
            return Str(data,L"state")==L"error"&&Str(data,L"error")==L"denied"?
                L"recorder-mic-settings":L"recorder-toggle";
        }
        if(type==L"system.screen-time"&&data){
            if(!alternate&&(!Bool(data,L"enabled")||(!Bool(data,L"available")&&!Bool(data,L"loading"))))return L"usage-retry";
            if(alternate&&Bool(data,L"enabled"))return L"usage-disable";
        }
        return {};
    }
};
