#pragma once
#include <windows.h>
#include <stddef.h>
#include <string.h>

/* Some legitimate tray owners deny PROCESS_QUERY_LIMITED_INFORMATION.
   Windows 11 26100.4770+ exposes a unique process sequence through
   SystemBasicProcessInformation. Use it only on demand after access denial;
   never substitute a PID alone for a process-instance identity.
   https://learn.microsoft.com/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation
   Values are local identities, not timestamps on the wire. The high bit tags
   a sequence; FILETIME creation values use the existing untagged path. */
#define MAGIC_TRAY_SEQUENCE_TAG (1ull << 63)
typedef struct MagicTrayBasicProcess {
    ULONG next;
    HANDLE pid, parent;
    ULONGLONG sequence;
    USHORT nameLength, nameMaximum;
    PWSTR name;
} MagicTrayBasicProcess;

static ULONGLONG MagicTraySequenceInBuffer(void const *buffer, ULONG bytes, DWORD pid) {
    ULONG offset=0;
    if(!buffer||!pid)return 0;
    while(offset<=bytes&&bytes-offset>=sizeof(MagicTrayBasicProcess)) {
        MagicTrayBasicProcess item;
        memcpy(&item,(BYTE const *)buffer+offset,sizeof(item));
        if((ULONG_PTR)item.pid==pid) {
            if(!item.sequence||(item.sequence&MAGIC_TRAY_SEQUENCE_TAG))return 0;
            return item.sequence|MAGIC_TRAY_SEQUENCE_TAG;
        }
        if(!item.next||item.next<sizeof(item)||item.next%sizeof(void *)||item.next>bytes-offset)return 0;
        offset+=item.next;
    }
    return 0;
}

static ULONGLONG MagicTrayProcessSequence(DWORD pid) {
    typedef LONG (NTAPI *Query)(ULONG,PVOID,ULONG,PULONG);
    HMODULE module=GetModuleHandleW(L"ntdll.dll");
    Query query=module?(Query)GetProcAddress(module,"NtQuerySystemInformation"):NULL;
    ULONG capacity=65536,required=0;ULONGLONG identity=0;
    if(!query)return 0;
    for(int attempt=0;attempt<3;attempt++) {
        BYTE *buffer=(BYTE *)HeapAlloc(GetProcessHeap(),0,capacity);
        if(!buffer)return 0;
        /* 252 is SystemBasicProcessInformation; runtime probing keeps the
           existing query-only path usable on older Windows versions. */
        LONG status=query(252,buffer,capacity,&required);
        if(status>=0&&required<=capacity)identity=MagicTraySequenceInBuffer(buffer,required,pid);
        HeapFree(GetProcessHeap(),0,buffer);
        if(status>=0)return identity;
        if((ULONG)status!=0xc0000004u&&(ULONG)status!=0xc0000023u)return 0;
        if(required<=capacity||required>4*1024*1024)return 0;
        capacity=required;
    }
    return 0;
}

static ULONGLONG MagicTrayProcessIdentity(DWORD pid,ULONGLONG expected) {
    if(expected&MAGIC_TRAY_SEQUENCE_TAG) {
        ULONGLONG sequence=MagicTrayProcessSequence(pid);
        if(!sequence)SetLastError(ERROR_ACCESS_DENIED);
        return sequence;
    }
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    DWORD error=process?ERROR_SUCCESS:GetLastError();ULONGLONG identity=0;
    if(process) {
        FILETIME created,ended,kernel,user;DWORD exitCode=0;
        if(GetProcessTimes(process,&created,&ended,&kernel,&user)&&GetExitCodeProcess(process,&exitCode)) {
            if(exitCode==STILL_ACTIVE)identity=((ULONGLONG)created.dwHighDateTime<<32)|created.dwLowDateTime;
            else error=ERROR_INVALID_WINDOW_HANDLE;
        }else error=GetLastError();
        CloseHandle(process);
    }
    /* Once an identity has been captured, its representation cannot change. */
    if(!identity&&!expected&&error==ERROR_ACCESS_DENIED)identity=MagicTrayProcessSequence(pid);
    if(!identity)SetLastError(error?error:ERROR_INVALID_DATA);
    return identity;
}
