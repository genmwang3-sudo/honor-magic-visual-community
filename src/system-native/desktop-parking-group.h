#pragma once
#include "desktop-isolation-candidate.h"
#include <array>
#include <mutex>
#include <string>
#include <vector>

namespace magic::system {
// Only the STA owns the flows and their COM references. Other threads can
// reserve a slot, post an intent or read a small, immutable Dock projection.
// They never wait on a shell call. Slots have stable input stamps for key-up.
template<class Bridge> class DesktopParkingGroup {
    using Flow=DesktopIsolationCandidate<Bridge>;
    using Identity=typename Bridge::Identity;
    using Reason=typename Flow::ReturnReason;
    using Phase=typename Flow::Phase;
    using Tick=std::uint64_t;
public:
    static constexpr std::size_t capacity=8;
    enum class Admission {Queued,Duplicate,Rejected,Closed};
    enum class Wait {Idle,Confirm,Done};
    struct Row {std::wstring token,image;std::size_t slot;bool recovery,confirmed;};
private:
    struct Job {
        Identity id;
        std::wstring token;
        Tick at;
        bool visible=false,changed=false,recovery=false,returning=false,confirmed=false;
        std::optional<Reason> reverse;
        Tick requested=0;
    };
    struct Slot {
        std::optional<Job> job;
        DesktopIsolationInput outbound,inbound;
        std::optional<Flow> flow;  // STA only, including destruction
        // A request belongs to this stable slot only until its job ends.
        std::atomic<Tick> lateOutbound{0};
        bool exiting=false,declined=false;
    };
    std::array<Slot,capacity> slots;
    std::mutex gate;
    std::optional<std::size_t> latest;
    bool closed=false;
    Tick stopped=0;
    DesktopIsolationInput exitInput;
public:
    Admission Begin(Identity const&id,std::wstring token,Tick now,std::uint32_t input){
        std::scoped_lock lock(gate);
        if(closed)return Admission::Closed;
        std::size_t free=capacity;
        for(std::size_t i=0;i<capacity;++i){
            auto const&job=slots[i].job;
            if(!job){if(free==capacity)free=i;continue;}
            if(job->token==token)return Admission::Duplicate;
            // Another capture has a new cookie, even for the same live HWND.
            // Never replace its old receipt, including during handle reuse.
            if(job->id.hwnd==id.hwnd){latest.reset();return Admission::Rejected;}
        }
        latest.reset();
        if(!input||token.empty()||free==capacity)return Admission::Rejected;
        auto&slot=slots[free];
        slot.outbound.Begin(input,true);
        slot.job.emplace(Job{id,std::move(token),now});
        latest=free;
        return Admission::Queued;
    }
    bool LateReply(Tick request,bool declined){
        if(!request)return false;
        std::scoped_lock lock(gate);
        for(auto&slot:slots){
            if(!slot.job||slot.lateOutbound.load()!=request)continue;
            // Consume success/uncertainty too, so a duplicate refusal cannot
            // discard a possibly moved window. Only the STA releases the job.
            slot.lateOutbound=0;
            if(declined){slot.declined=true;slot.job->changed=true;}
            return true;
        }
        return false;
    }
    bool CloseIfIdle(){
        std::scoped_lock lock(gate);
        for(auto const&slot:slots)if(slot.job)return false;
        closed=true;
        return true;
    }
    void Disarm(){std::scoped_lock lock(gate);latest.reset();}
    void KeyReleased(std::uint32_t previous,std::uint32_t current){
        for(auto&slot:slots){
            slot.outbound.Release(previous,current);
            slot.inbound.Release(previous,current);
        }
    }
    bool Return(Reason reason,std::wstring const&token,Tick now,std::uint32_t input){
        std::scoped_lock lock(gate);
        if(closed||!input)return false;
        // Consume only the exact latest chord. Never walk back to an older
        // receipt after a timeout, cancellation, destroy, or stale Dock click.
        auto target=reason==Reason::WinD?std::exchange(latest,std::nullopt):std::nullopt;
        if(reason==Reason::Dock){
            for(std::size_t i=0;i<capacity;++i){
                auto const&job=slots[i].job;
                if(job&&job->visible&&job->token==token){target=i;break;}
            }
        }
        if(!target)return false;
        auto&slot=slots[*target];auto&job=*slot.job;
        if(reason==Reason::WinD&&job.recovery)return false;
        latest.reset();
        slot.inbound.Begin(input,reason==Reason::WinD);
        if(!job.returning){
            job.reverse=reason;job.requested=now;job.returning=true;
        }
        return true;
    }
    template<class Window> bool WindowChanged(Window hwnd,bool replaced=false){
        std::scoped_lock lock(gate);
        for(auto&slot:slots)if(slot.job&&slot.job->id.hwnd==hwnd){
            if constexpr(requires{slot.job->id.delegated;}){
                if(replaced&&slot.job->id.delegated)slot.job->id.delegated->store(false);
            }
            return !std::exchange(slot.job->changed,true);
        }
        return false;
    }
    std::vector<Row> Snapshot(){
        std::scoped_lock lock(gate);
        std::vector<Row> rows;
        for(std::size_t i=0;i<capacity;++i){
            auto const&job=slots[i].job;
            if(job&&job->visible)rows.push_back({job->token,job->id.image,i+1,job->recovery,job->confirmed&&!job->returning});
        }
        return rows;
    }
    void Stop(Tick now,std::uint32_t input){
        std::scoped_lock lock(gate);
        closed=true;latest.reset();stopped=now;exitInput.Begin(input,false);
    }
    // One bounded sweep per wake, skipping stable windows. Only an outstanding
    // confirmation can request a timer. Shutdown shares ONE confirmation budget.
    Wait Advance(typename Bridge::Destination const&destination,bool&notify){
        bool timer=false;
        for(std::size_t i=0;i<capacity;++i){
            auto&slot=slots[i];
            bool exiting,changed,declined;Tick requested,stopTime;
            std::optional<Reason> reverse;
            {
                std::scoped_lock lock(gate);
                if(!slot.job)continue;
                auto&job=*slot.job;
                exiting=closed;stopTime=stopped;
                changed=std::exchange(job.changed,false);
                declined=std::exchange(slot.declined,false);
                reverse=std::exchange(job.reverse,std::nullopt);requested=job.requested;
                if(!exiting&&slot.flow&&!reverse&&!changed&&!slot.flow->NeedsTimer())continue;
            }
            auto prior=slot.flow?slot.flow->phase:Phase::Idle;
            bool retain=false;
            const wchar_t* stoppedAt=nullptr;
            try{
                if(declined&&slot.flow&&slot.flow->outstanding&&slot.flow->phase==Phase::RecoveryRequired){
                    // Exact negative acknowledgement: the helper did not
                    // submit a move and owns no remote window property.
                    slot.flow->bridge.submitted=false;
                    stoppedAt=L"late_decline";
                }else retain=Process(slot,destination,exiting,stopTime,changed,reverse,requested,stoppedAt);
            }catch(...){
                stoppedAt=L"parking_exception";
                // Never discard a possibly submitted move on a service failure.
                if(!exiting&&slot.flow&&slot.flow->ticket&&slot.flow->bridge.submitted){
                    slot.flow->RequireRecovery();retain=true;
                }
            }
            if constexpr(requires{slot.job->id.Trace(L"",Tick{});}){
                auto const&job=*slot.job;
                if(!retain){
                    if(stoppedAt)job.id.Trace(stoppedAt,job.at);
                    if(!slot.flow||!slot.flow->bridge.submitted)job.id.Trace(L"not_submitted",job.at);
                    else if(!slot.flow->ticket)job.id.Trace(L"returned",requested?requested:job.at);
                    else job.id.Trace(exiting?L"exit_unconfirmed":L"target_lost",job.at);
                }else if(slot.flow->phase!=prior){
                    auto phase=slot.flow->phase;
                    job.id.Trace(phase==Phase::Parked?L"parked":phase==Phase::Parking?L"confirming":
                        phase==Phase::Returning?L"returning":L"recovery_required",requested?requested:job.at);
                }
            }
            if(!retain){
                slot.flow.reset();
                Bridge::Release(slot.job->id);
                std::scoped_lock lock(gate);
                if(latest==i)latest.reset();
                notify|=slot.job->visible;
                slot.job.reset();slot.exiting=false;slot.lateOutbound=0;slot.declined=false;
                continue;
            }
            auto const&flow=*slot.flow;
            timer|=exiting||flow.NeedsTimer();
            std::scoped_lock lock(gate);
            auto&job=*slot.job;
            bool recovery=flow.phase==Phase::RecoveryRequired;
            bool confirmed=flow.phase==Phase::Parked;
            notify|=!job.visible||recovery!=job.recovery||confirmed!=job.confirmed;
            job.confirmed=confirmed;
            job.visible=true;job.recovery=recovery;
            if(recovery&&latest==i)latest.reset();
            if(!job.reverse&&!flow.reverse&&flow.phase!=Phase::Returning)job.returning=false;
        }
        std::scoped_lock lock(gate);
        if(closed&&std::none_of(slots.begin(),slots.end(),[](auto const&slot){return slot.job.has_value();}))return Wait::Done;
        return timer?Wait::Confirm:Wait::Idle;
    }
private:
    bool Process(Slot&slot,typename Bridge::Destination const&destination,bool exiting,Tick stopTime,
                 bool changed,std::optional<Reason> reverse,Tick requested,const wchar_t*& stoppedAt){
        auto const&job=*slot.job;
        if(!slot.flow){
            if(exiting||reverse){stoppedAt=exiting?L"queue_stopped":L"queue_reversed";return false;}
            auto&flow=slot.flow.emplace();
            auto&bridge=flow.bridge;
            bridge.intent=&slot.outbound;bridge.queued=job.at;
            bridge.lateOutbound=&slot.lateOutbound;
            if(!bridge.Open(job.id,destination))return false;
            for(auto const&other:slots){
                if(&other!=&slot&&other.flow&&other.flow->ticket&&
                   !bridge.SameSource(job.id,other.flow->bridge,*other.flow->ticket)){
                    stoppedAt=L"parking_source_conflict";return false;
                }
            }
            {
                std::scoped_lock lock(gate);
                if(closed||job.reverse){stoppedAt=closed?L"queue_stopped":L"queue_reversed";return false;}
            }
            flow.Begin(job.id,job.at);
            if(!flow.ticket)return false;
            if(!bridge.submitted){bridge.EraseJournal(*flow.ticket);return false;}
            return true;
        }
        auto&flow=*slot.flow;auto&bridge=flow.bridge;
        if(!flow.ticket||!bridge.Live(*flow.ticket))return false;
        bool observed=false;
        if(exiting){
            flow.reverse.reset();
            if(bridge.Now()-stopTime>=Flow::operationBudget)return false;
            if(!slot.exiting&&flow.phase==Phase::Parked){
                slot.exiting=true;bridge.intent=&exitInput;bridge.queued=stopTime;
                observed=flow.Return(Reason::Exit,stopTime);
            }
        }else if(reverse){
            bridge.intent=&slot.inbound;bridge.queued=requested;
            if(!flow.Return(*reverse,requested))flow.RequireRecovery();
            else observed=flow.phase!=Phase::Parking;
        }
        // Return already probes a newly submitted move once.
        if(!observed)flow.Observe(bridge.Now());
        if(!flow.ticket)return false;
        if(exiting)return flow.NeedsTimer()||(!slot.exiting&&flow.phase==Phase::Parked);
        if(changed)flow.ReconcileManual();
        return flow.ticket.has_value();
    }
};
}
