#pragma once
#pragma comment(lib,"oleaut32.lib")

// Only a named page in the foreground system Task Manager. The caller
// supplies no executable, window handle, control selector or input.
namespace task_performance {
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;
inline bool Page(const wchar_t* name) {
    return name && (!wcscmp(name,L"性能") || !wcscmp(name,L"效能") || !_wcsicmp(name,L"Performance"));
}
inline bool Foreground(HWND hwnd,DWORD pid) {
    DWORD current=0;
    return hwnd && GetForegroundWindow()==hwnd && GetWindowThreadProcessId(hwnd,&current) && current==pid;
}
inline bool Select(HWND hwnd,DWORD pid,IUIAutomation* ui,ULONGLONG until) {
    using namespace winrt;
    com_ptr<IUIAutomationElement> root;
    if(FAILED(ui->ElementFromHandle(hwnd,root.put()))||!root)return false;
    // Match navigation only, never a process row with a similar name.
    for(auto type:{UIA_ListItemControlTypeId,UIA_TabItemControlTypeId,UIA_TreeItemControlTypeId}){
        VARIANT value{};value.vt=VT_I4;value.lVal=type;
        com_ptr<IUIAutomationCondition> condition;
        check_hresult(ui->CreatePropertyCondition(UIA_ControlTypePropertyId,value,condition.put()));
        com_ptr<IUIAutomationElementArray> items;
        if(FAILED(root->FindAll(TreeScope_Descendants,condition.get(),items.put()))||!items)continue;
        int length=0;items->get_Length(&length);
        for(int i=0;i<length&&i<24;++i){
            if(GetTickCount64()>=until||!Foreground(hwnd,pid))return true;
            com_ptr<IUIAutomationElement> item;
            if(FAILED(items->GetElement(i,item.put()))||!item)continue;
            int owner=0;
            if(FAILED(item->get_CurrentProcessId(&owner))||DWORD(owner)!=pid)continue;
            BSTR name=nullptr;
            auto hr=item->get_CurrentName(&name);
            bool match=SUCCEEDED(hr)&&Page(name);
            SysFreeString(name);
            if(!match)continue;
            if(type!=UIA_TabItemControlTypeId){
                BSTR cls=nullptr;
                hr=item->get_CurrentClassName(&cls);
                bool navigation=SUCCEEDED(hr)&&cls&&wcsstr(cls,L"NavigationViewItem");
                SysFreeString(cls);
                if(!navigation)continue;
            }
            com_ptr<IUIAutomationSelectionItemPattern> selection;
            if(SUCCEEDED(item->GetCurrentPatternAs(UIA_SelectionItemPatternId,guid_of<IUIAutomationSelectionItemPattern>(),selection.put_void()))&&selection){
                BOOL selected=FALSE;
                if(SUCCEEDED(selection->get_CurrentIsSelected(&selected))&&selected)return true;
                if(!Foreground(hwnd,pid)||GetTickCount64()>=until)return true;
                if(SUCCEEDED(selection->Select()))return true;
            }
            com_ptr<IUIAutomationInvokePattern> invoke;
            if(SUCCEEDED(item->GetCurrentPatternAs(UIA_InvokePatternId,guid_of<IUIAutomationInvokePattern>(),invoke.put_void()))&&invoke&&
               Foreground(hwnd,pid)&&GetTickCount64()<until)return SUCCEEDED(invoke->Invoke());
        }
    }
    return false;
}
inline void Navigate(ULONGLONG until) {
    wchar_t system[MAX_PATH]{};
    UINT size=GetSystemDirectoryW(system,MAX_PATH);
    if(!size||size>=MAX_PATH)return;
    auto expected=Canonical(std::wstring(system)+L"\\Taskmgr.exe");
    for(int i=0;i<26&&GetTickCount64()<until;++i){
        HWND hwnd=GetForegroundWindow();wchar_t cls[64]{};
        GetClassNameW(hwnd,cls,64);
        if(wcscmp(cls,L"TaskManagerWindow")){Sleep(65);continue;}
        DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
        if(!process.h||_wcsicmp(Canonical(Image(process.h)).c_str(),expected.c_str())||
           Session(pid)!=Session(GetCurrentProcessId())||Sid(process.h)!=Sid(GetCurrentProcess()))return;
        auto ui=winrt::create_instance<IUIAutomation>(__uuidof(CUIAutomation8),CLSCTX_INPROC_SERVER);
        if(auto options=ui.try_as<IUIAutomation2>()){
            options->put_ConnectionTimeout(350);
            options->put_TransactionTimeout(350);
        }
        for(int retry=0;retry<6&&GetTickCount64()<until&&Foreground(hwnd,pid)&&
            WaitForSingleObject(process.h,0)==WAIT_TIMEOUT;++retry){
            if(Select(hwnd,pid,ui.get(),until))return;
            Sleep(80+retry*45);
        }
        return;
    }
}
inline bool Queue(ULONGLONG until) {
    auto now=GetTickCount64();
    if(until<=now||until-now>2500||busy.test_and_set())return false;
    // Never stall Win+D or Dock waiting for the Task Manager UI provider.
    if(TrySubmitThreadpoolCallback([](PTP_CALLBACK_INSTANCE,void* deadline) noexcept {
        if(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))){
            try{Navigate(reinterpret_cast<ULONG_PTR>(deadline));}catch(...){}
            CoUninitialize();
        }
        busy.clear();
    },reinterpret_cast<void*>(static_cast<ULONG_PTR>(until)),nullptr))return true;
    busy.clear();return false;
}
}
