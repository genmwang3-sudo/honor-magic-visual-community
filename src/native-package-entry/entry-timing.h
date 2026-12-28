#pragma once
#include "../shared/trusted-win32-install.h"
#include <array>

struct EntryTiming {
    using Clock=std::chrono::steady_clock;
    using Duration=Clock::duration;
    enum Phase { dispatch, optIn, tree, launchConfig, confirmProfile, waitingReceipt,
        shellProbe, readyReceipt, msix, prepareProcess, createProcess, count };
    Clock::time_point last=Clock::now();
    std::array<Duration,count> phases{};
    size_t complete=0;
    magic::installed::LogonTreeTiming checks{};
    bool started=false;
    ULONGLONG launchMs=0,launchTime=0;

    void Mark(Phase phase) noexcept {
        auto now=Clock::now();
        phases[phase]=now-last;last=now;complete=phase+1;
    }
    void Started(ULONGLONG elapsed,ULONGLONG stamp) noexcept {
        started=true;launchMs=elapsed;launchTime=stamp;
    }
    std::string Fields(ULONGLONG elapsed) const {
        static constexpr char const* names[count]={"dispatch","optIn","tree","launchConfig","confirmProfile",
            "waitingReceipt","shellProbe","readyReceipt","msix","prepareProcess","createProcess"};
        auto us=[](Duration value){return std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(value).count());};
        std::string out=",\"entryElapsedMs\":"+std::to_string(started?launchMs:elapsed);
        if(started)out+=",\"startedAtFileTime\":\""+std::to_string(launchTime)+"\",\"lifetimeMs\":"+std::to_string(elapsed);
        out+=",\"phaseUs\":{";
        for(size_t i=0;i<complete;++i){
            if(i)out+=',';
            out+='\"';out+=names[i];out+="\":";out+=us(phases[i]);
        }
        auto rest=checks.total-checks.root-checks.parents-checks.attributes-checks.security-checks.policy;
        out+="},\"treeItems\":"+std::to_string(checks.count)+",\"openedAhead\":"+std::to_string(checks.openedAhead)+
            ",\"batchOpenUs\":"+us(checks.batchOpen)+",\"treeUs\":{\"total\":"+us(checks.total)+
            ",\"root\":"+us(checks.root)+",\"ancestors\":"+us(checks.parents)+",\"openAttributes\":"+us(checks.attributes)+
            ",\"security\":"+us(checks.security)+",\"policy\":"+us(checks.policy)+",\"enumerationAndOther\":"+us(rest)+
            ",\"slowestItem\":"+us(checks.slowest)+"}";
        return out;
    }
};
