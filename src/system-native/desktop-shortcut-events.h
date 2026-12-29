#pragma once
#define MAGIC_WIN_D_EVENT_RECEIPT 1
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace magic::system {
// The keyboard hook never enters this channel. One parking STA, at most one
// in-flight transfer. Only the authenticated event reader can claim the move.
// Losing a reply after dispatch is ambiguous, never a reason to move twice.
class DesktopShortcutEvents {
public:
    enum class Outcome {Declined,Submitted,Uncertain};
    struct Note {ULONGLONG tick; DWORD pid; const wchar_t* stage; DWORD elapsed;};
    struct Transfer {
        ULONGLONG request=0, queued=0, created=0, receipt=0;
        HWND window=nullptr;
        DWORD pid=0, thread=0, input=0;
        GUID origin{},reserved{};
        std::wstring image,windowClass;
        bool back=false;
        std::shared_ptr<std::atomic_bool> alive;
    };
    struct Batch {std::deque<Note> notes;std::optional<Transfer> transfer;unsigned lost=0;};
    std::function<void()> notify;
    std::atomic_bool enabled=false;
    std::atomic_bool ready=false;
    static constexpr unsigned capacity=48;
    static constexpr unsigned topic=1u<<20;
private:
    std::mutex gate;
    std::condition_variable signaled;
    std::deque<Note> notes;
    unsigned lost=0;
    ULONGLONG serial=0;
    std::optional<Transfer> pending;
    bool claimed=false;
    // Lives only while Submit holds the caller's slot alive. Never copied to
    // the returned envelope. Cleared under gate before Submit returns.
    std::function<DWORD()> currentInput;
    std::optional<Outcome> response;
public:
    void Record(const wchar_t* stage,DWORD pid=0,ULONGLONG since=0) {
        if(!enabled)return;
        auto now=GetTickCount64();
        bool wake;
        {
            std::scoped_lock lock(gate);
            wake=notes.empty();
            if(notes.size()==capacity){notes.pop_front();++lost;}
            notes.push_back({now,pid,stage,since&&now>=since?DWORD(now-since):0});
            ready.store(true);
        }
        if(wake&&notify)notify();
    }
    Batch Drain() {
        Batch batch;
        std::scoped_lock lock(gate);
        ready.store(false);
        notes.swap(batch.notes); batch.lost=std::exchange(lost,0u);
        if(pending&&!claimed&&!response&&pending->alive->load()&&GetTickCount64()-pending->queued<250){
            if(currentInput){
                pending->input=currentInput();
                if(!pending->input){
                    response=Outcome::Declined;signaled.notify_one();return batch;
                }
            }
            batch.transfer=pending;
            claimed=true;
        }
        return batch;
    }
    bool Reply(ULONGLONG id,Outcome status){
        std::scoped_lock lock(gate);
        if(!pending||pending->request!=id||!claimed||response)return false;
        response=status;signaled.notify_one();return true;
    }
    Outcome Submit(Transfer transfer,std::function<DWORD()> refresh={},
                   std::atomic<ULONGLONG>* lateOutbound=nullptr,bool* wasClaimed=nullptr) {
        if(wasClaimed)*wasClaimed=false;
        const auto queued=transfer.queued;
        if(!enabled||!transfer.alive||!transfer.alive->load()||GetTickCount64()-queued>=250)return Outcome::Declined;
        {
            std::scoped_lock lock(gate);
            if(pending)return Outcome::Declined;
            currentInput=std::move(refresh);
            transfer.request=++serial;pending.emplace(std::move(transfer));claimed=false;response.reset();ready.store(true);
        }
        if(notify)notify();
        std::unique_lock lock(gate);
        const auto age=GetTickCount64()-queued;
        if(age<250)signaled.wait_for(lock,std::chrono::milliseconds(250-age),[this]{return response.has_value();});
        if(wasClaimed)*wasClaimed=claimed;
        const auto result=response.value_or(claimed?Outcome::Uncertain:Outcome::Declined);
        // Publish only a claimed outbound timeout, while still holding the
        // same gate used by Reply. An explicit uncertain result is final.
        if(lateOutbound&&claimed&&!response&&!pending->back)*lateOutbound=pending->request;
        currentInput={};pending.reset();response.reset();
        return result;
    }
};
}
