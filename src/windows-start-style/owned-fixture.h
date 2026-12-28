#pragma once
#include <windows.h>
#include <cstdint>
namespace MagicWindowsStartStyle {
struct OwnedSnapshot {
    std::uint32_t size=sizeof(OwnedSnapshot),version=1,stage=0,setSites=0,uiThread=0,workerThread=0;
    std::int32_t hresult=E_PENDING,setSiteResult=E_PENDING;
    std::uint32_t workers=0,windows=0,slots=0,subscribed=0,pending=0,cancelled=0,sendCaptured=0,dispatchCaptured=0,writeAttempts=0,applied=0,sampledHandles=0;std::uint64_t publications=0,takenPublication=0,rootGeneration=0,capturedRootGeneration=0,replyCompletedSeq=0,sentPublication=0,samplePublication=0;
    std::uint32_t initLength=0,initQuotes=0,initNulls=0;std::uint16_t initHead[32]{},initTail[16]{};
};
using ReadOwnedSnapshot=HRESULT(WINAPI*)(OwnedSnapshot*);
using OwnedAction=HRESULT(WINAPI*)(DWORD);
}