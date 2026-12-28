#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
#include <utility>

namespace magic::system {
// A Win+D release is still the same input only if there was no intervening
// input. The STA may be in a shell call; the keyboard thread never waits on it.
class DesktopIsolationInput {
    using Tick=std::uint32_t;
    static constexpr std::uint64_t chord=1ULL<<32;
    std::atomic<std::uint64_t> stamp{0};
public:
    void Begin(Tick time,bool keyboard){
        stamp.store(time ? std::uint64_t(time)|(keyboard?chord:0) : 0);
    }
    void Release(Tick previous,Tick current){
        std::uint64_t before=chord|previous;
        // Skip locked writes for idle slots on the keyboard callback.
        if(previous&&stamp.load(std::memory_order_relaxed)==before)
            stamp.compare_exchange_strong(before,current?chord|current:0);
    }
    // A physical chord release can update the stamp during GetLastInputInfo.
    // Repeat only that read, only on a tracked change. Never adopt the OS
    // sample as the new authority or extend the transaction deadline.
    template<class Read> Tick Current(Read read)const{
        auto before=stamp.load();
        Tick sample=read();
        auto after=stamp.load();
        if(before!=after&&(after&chord)){
            if(!sample||(sample!=Tick(before)&&sample!=Tick(after)))return 0;
            sample=read();
            if(after!=stamp.load())return 0;
        }
        return sample&&Tick(after)==sample?sample:0;
    }
    bool Matches(Tick time)const{return time&&Tick(stamp.load())==time;}
};

// Read-only retry on a cold shell. The caller must revalidate the original
// input on both sides of the pause. Never use this around a move or a write.
template<class Probe,class Fresh,class Pause>
bool ProbeDesktopOnceMore(Probe probe, Fresh fresh, Pause pause){
    if(!fresh())return false;
    auto first=probe(); // nullopt means transient, false means ineligible
    if(first.has_value())return *first;
    if(!fresh())return false;
    pause();
    return fresh()&&probe().value_or(false);
}

// Shell.Open has its own cold-start check. The subsequent Current/At
// reads may still be unavailable. Share one retry across all preflight
// reads for this ticket, never around a journal write or a move.
struct DesktopPreflight {
    bool used=false;
    template<class Read,class Fresh,class Pause>
    bool Check(Read read,Fresh fresh,Pause pause){
        bool unavailable=false;
        if(read(&unavailable))return true;
        if(!unavailable||used||!fresh())return false;
        used=true;
        pause();
        return fresh()&&read(&unavailable)&&fresh();
    }
};

// Prepare never switches desktops. The Windows adapter borrows a designated
// desktop. A window property records its origin and destination for as long
// as the window lives. A crashed broker must not auto-replay untrusted HWNDs.
template<class Bridge> class DesktopIsolationCandidate {
public:
    using Identity=typename Bridge::Identity;
    using Ticket=typename Bridge::Ticket;
    enum class Phase {Idle,Parking,Parked,Returning,RecoveryRequired};
    enum class ReturnReason {Dock,WinD,Exit};
    Bridge bridge;
    Phase phase=Phase::Idle;
    std::optional<Ticket> ticket;
    std::uint64_t until=0;
    bool parkingRemoved=false,outstanding=false;
    std::optional<ReturnReason> reverse;
    std::uint64_t Time(std::uint64_t supplied)const{
        // Read again after blocking calls: never confirm using the enqueue time.
        if constexpr(requires{bridge.Now();})return (std::max)(supplied,bridge.Now());
        return supplied;
    }
    static constexpr std::uint64_t operationBudget=250;
    // Only a fresh explicit return may follow an unconfirmed one. The caller
    // must still prove the same live window remains at the reserved desktop.
    static bool ReturnWindowOpen(bool pending,std::uint64_t prior,std::uint64_t next){
        return !pending||(next>=prior&&next-prior>=operationBudget);
    }
    bool NeedsTimer()const{return phase==Phase::Parking||phase==Phase::Returning;}
    bool Begin(Identity const &identity,std::uint64_t now){
        auto deny=[&](const wchar_t* reason){
            if constexpr(requires{identity.Trace(reason,now);})identity.Trace(reason,now);
            return false;
        };
        if(ticket||!bridge.Validated())return deny(L"flow_invalid");
        auto prepared=bridge.Prepare(identity);
        if(!prepared)return deny(L"prepare_failed");
        if(!bridge.Live(*prepared))return deny(L"identity_lost");
        if(!bridge.Context(*prepared)||!bridge.AtOrigin(*prepared))return false;
        ticket=std::move(prepared);
        if(!bridge.RetainDock(*ticket)){ticket.reset();return deny(L"dock_retain_failed");}
        // Persist BEFORE any foreign-window operation. A failed write never moves.
        if(!bridge.WriteJournal(*ticket,Phase::Parking)){
            bridge.ReleaseDock(*ticket);ticket.reset();return deny(L"journal_failed");
        }
        phase=Phase::Parking;until=now+operationBudget;
        if(Time(now)>=until){Fail();return deny(L"preflight_expired");}
        if(!bridge.Live(*ticket)){Fail();return deny(L"identity_lost");}
        if(!bridge.Context(*ticket)||!bridge.AtOrigin(*ticket)){Fail();return false;}
        outstanding=true;
        if(!bridge.MoveToParking(*ticket)){
            // A failed API return is not proof that no late action is pending.
            Fail();
            return false;
        }
        Observe(now);return phase==Phase::Parking||phase==Phase::Parked;
    }
    void Observe(std::uint64_t now){
        if(!NeedsTimer()||!ticket)return;
        if(Time(now)>=until||!bridge.Validated()||!bridge.Live(*ticket)||!bridge.Context(*ticket)){Fail();return;}
        if(phase==Phase::Parking&&bridge.AtParking(*ticket)&&bridge.Suppressed(*ticket)){
            // GUID membership AND cloak/hit visibility must agree. No IsIconic shortcut.
            if(Time(now)>=until){Fail();return;}
            outstanding=false;phase=Phase::Parked;until=0;
            if(!bridge.WriteJournal(*ticket,phase)){Fail();return;}
            if(reverse){
                auto reason=*reverse;reverse.reset();
                if(!Return(reason,Time(now)))Fail();
            }
            return;
        }
        if(phase==Phase::Returning&&bridge.AtOrigin(*ticket)&&bridge.Restored(*ticket)){
            if(Time(now)>=until){Fail();return;}
            Finish();return;
        }
        if(Time(now)>=until)Fail(); // Retain journal/lease; no repeat move or background polling.
    }
    bool Return(ReturnReason reason,std::uint64_t now){
        if(ticket&&phase==Phase::Parking){
            if(!bridge.Validated()||!bridge.Live(*ticket)||!bridge.BindReturnIntent(*ticket,reason)||!bridge.Context(*ticket))return false;
            reverse=reason;return true;
        }
        if(ticket&&phase==Phase::Returning)return true;
        if(!ticket||(phase!=Phase::Parked&&phase!=Phase::RecoveryRequired)||!bridge.Validated()||!bridge.Live(*ticket))return false;
        // An explicit new Dock/Win+D action may bind a NEW input generation.
        // Exit may only unwind in the original still-current context. In every
        // case a manually selected desktop/foreign target location wins.
        if(!bridge.BindReturnIntent(*ticket,reason)||!bridge.Context(*ticket))return false;
        if(bridge.AtOrigin(*ticket)){
            // An outbound move may complete late. Origin membership alone
            // cannot close this transaction until that ambiguity is gone.
            if(!outstanding&&bridge.Restored(*ticket)){Finish();return !ticket;}
            return false;
        }
        if(!bridge.AtParking(*ticket)||!bridge.Suppressed(*ticket))return false;
        outstanding=false;
        if(!bridge.WriteJournal(*ticket,Phase::Returning)){Fail();return false;}
        phase=Phase::Returning;until=now+operationBudget;
        if(Time(now)>=until||!bridge.Context(*ticket)||!bridge.Live(*ticket)||!bridge.AtParking(*ticket)){Fail();return false;}
        if(!bridge.MoveToOrigin(*ticket)){Fail();return false;}
        Observe(now);return phase==Phase::Returning||phase==Phase::Idle;
    }
    void RequireRecovery(){if(ticket)Fail();}
    void ReconcileManual(){
        if(!ticket||outstanding||(phase!=Phase::Parked&&phase!=Phase::RecoveryRequired))return;
        if(bridge.Validated()&&bridge.Live(*ticket)&&bridge.Context(*ticket)&&
           bridge.AtOrigin(*ticket)&&bridge.Restored(*ticket))Finish();
    }
    bool Close(std::uint64_t now){
        if(!ticket)return true;
        if(phase==Phase::Parked||phase==Phase::RecoveryRequired)
            (void)Return(ReturnReason::Exit,now);
        // An async return cannot be claimed complete during shutdown.
        // The user can still move a surviving window back in Task View.
        return !ticket;
    }
private:
    void Fail(){phase=Phase::RecoveryRequired;until=0;reverse.reset();}
    void Finish(){
        // Cleanup is only legal for our empty, noncurrent parking desktop. The
        // bridge must recheck ownership/occupancy and journal identity atomically.
        if(!parkingRemoved&&bridge.OwnsParking(*ticket)){
            if(!bridge.ParkingSafeToRemove(*ticket)||!bridge.RemoveParking(*ticket)){Fail();return;}
            parkingRemoved=true;
        }
        if(!bridge.EraseJournal(*ticket)){Fail();return;}
        bridge.ReleaseDock(*ticket);ticket.reset();phase=Phase::Idle;until=0;parkingRemoved=false;outstanding=false;reverse.reset();
    }
};
}
