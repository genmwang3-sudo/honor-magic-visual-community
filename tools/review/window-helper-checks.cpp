// Exercises the production framed channel on private pipes; never elevates.
#define wWinMain UnusedHelperEntry
#include "../../src/window-action-helper/window-action-helper.cpp"
#undef wWinMain
#include <thread>
#include <future>
#include <functional>
#include <iostream>
#include <atomic>
#include <chrono>
namespace {
HANDLE TestProcess(){static Handle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId()));return process.h;}
JsonObject checks;
void Check(wchar_t const* name,bool value){checks.Insert(name,JsonValue::CreateBooleanValue(value));if(!value)throw std::runtime_error(winrt::to_string(name));}
JsonObject Request(std::wstring action=L"shutdown"){
 JsonObject r;Text(r,L"protocol",L"Magic.WindowAction/1");Text(r,L"id",L"0123456789abcdef0123456789abcdef");Text(r,L"sequence",L"1");Text(r,L"action",action);return r;
}
std::string Channel(std::function<void(HANDLE)> const& test,bool fakeServer=false) {
 static unsigned counter=0;std::wstring name=L"\\\\.\\pipe\\Magic.WindowAction.Test."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(++counter);
 Handle server(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,PIPE_TYPE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,16384,16384,0,nullptr));
 if(server.h==INVALID_HANDLE_VALUE)throw 1;
 std::promise<std::string> result;auto completion=result.get_future();
 std::thread client([&]{
  winrt::init_apartment(winrt::apartment_type::multi_threaded);
  try{
   Handle pipe(CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr));
   if(pipe.h==INVALID_HANDLE_VALUE)throw 1;
   Serve(pipe.h,TestProcess(),fakeServer?1:GetCurrentProcessId(),Created(TestProcess()),Session(GetCurrentProcessId()),Sid(TestProcess()),L"0123456789abcdef0123456789abcdef");
   result.set_value("closed");
  }catch(...){result.set_value("rejected");}
 });
 Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));OVERLAPPED ov{};ov.hEvent=event.h;BOOL connected=ConnectNamedPipe(server.h,&ov);DWORD error=connected?0:GetLastError();
 if(!connected&&error==ERROR_IO_PENDING){if(WaitForSingleObject(event.h,2000)!=WAIT_OBJECT_0)throw 1;DWORD n;GetOverlappedResult(server.h,&ov,&n,FALSE);}else if(!connected&&error!=ERROR_PIPE_CONNECTED)throw 1;
 try{auto hello=Receive(server.h,TestProcess());if(hello.GetNamedString(L"protocol")!=L"Magic.WindowAction/1")throw 1;test(server.h);}catch(...){DisconnectNamedPipe(server.h);client.join();throw;}
 DisconnectNamedPipe(server.h);client.join();return completion.get();
}
}
int wmain(){
 Check(L"unpackaged_helper_rejects_development_directory",!magic::installed::Tree(std::filesystem::current_path()));
 Check(L"unpackaged_install_root_is_program_files",magic::installed::Root().filename()==L"MagicCommunityDesktop");
 Check(L"unpackaged_helper_refuses_missing_image",!magic::installed::Protected(magic::installed::Root()/L"__missing_check_image__"));
 Check(L"unpackaged_helper_refuses_null_owner",!magic::installed::Privileged(nullptr));
 Check(L"volume_root_modify_is_not_child_replacement",(magic::installed::UnsafeWriteMask(true,true)&0x1301bfu)==0);
 Check(L"volume_root_delete_child_rejected",(magic::installed::UnsafeWriteMask(true,true)&FILE_DELETE_CHILD)!=0);
 Check(L"volume_root_write_dac_rejected",(magic::installed::UnsafeWriteMask(true,true)&WRITE_DAC)!=0);
 Check(L"volume_root_write_owner_rejected",(magic::installed::UnsafeWriteMask(true,true)&WRITE_OWNER)!=0);
 Check(L"volume_root_generic_all_rejected",(magic::installed::UnsafeWriteMask(true,true)&GENERIC_ALL)!=0);
 Check(L"ordinary_ancestor_modify_rejected",(magic::installed::UnsafeWriteMask(true,false)&0x1301bfu)!=0);
 Check(L"installed_file_modify_rejected",(magic::installed::UnsafeWriteMask(false,true)&0x1301bfu)!=0);
 Check(L"subdirectory_never_root_exemption",!magic::installed::FixedVolumeRoot(std::filesystem::current_path()));
 Check(L"unc_never_root_exemption",!magic::installed::FixedVolumeRoot(L"\\\\server\\share\\"));
 for(wchar_t letter=L'A';letter<=L'Z';++letter){std::wstring root{letter,L':',L'\\'};if(magic::installed::FixedVolumeRoot(root)){
  PSECURITY_DESCRIPTOR sd=nullptr;PSID owner=nullptr;auto status=GetNamedSecurityInfoW(root.c_str(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,&owner,nullptr,nullptr,nullptr,&sd);
  bool privileged=status==ERROR_SUCCESS&&magic::installed::Privileged(owner);if(sd)LocalFree(sd);
  auto key=L"physical_volume_retains_owner_protection_"+std::wstring(1,letter);Check(key.c_str(),magic::installed::Protected(root,true)==privileged);
 }}
 try{
 winrt::init_apartment(winrt::apartment_type::multi_threaded);
 Check(L"canonical_directory_handle",Canonical(L"C:\\Windows").find(L"Windows")!=std::wstring::npos);
 Check(L"integer_reject_negative",[]{JsonObject r;Text(r,L"x",L"-1");try{Integer(r,L"x");return false;}catch(...){return true;}}());
 Check(L"integer_reject_overflow",[]{JsonObject r;Text(r,L"x",L"99999999999999999999");try{Integer(r,L"x");return false;}catch(...){return true;}}());
 Check(L"invalid_hwnd_rejected",!magic::window_action::Perform(nullptr,L"restore").accepted);
 Check(L"same_process_foreground_is_not_equivalence",!magic::window_action::Foreground(reinterpret_cast<HWND>(123)));
 Check(L"authenticated_shutdown",Channel([](HANDLE p){Send(p,TestProcess(),Request());auto r=Receive(p,TestProcess());if(!r.GetNamedBoolean(L"accepted"))throw 1;})=="closed");
 Check(L"unsupported_action_rejected",Channel([](HANDLE p){Send(p,TestProcess(),Request(L"execute"));auto r=Receive(p,TestProcess());if(r.GetNamedString(L"status")!=L"unsupported_action")throw 1;})=="rejected");
 Check(L"protocol_mismatch",Channel([](HANDLE p){auto r=Request();Text(r,L"protocol",L"Magic.WindowAction/99");Send(p,TestProcess(),r);if(Receive(p,TestProcess()).GetNamedString(L"status")!=L"protocol_mismatch")throw 1;})=="closed");
 Check(L"replay_sequence",Channel([](HANDLE p){auto r=Request();Text(r,L"sequence",L"0");Send(p,TestProcess(),r);})=="rejected");
 Check(L"bad_request_id",Channel([](HANDLE p){auto r=Request();Text(r,L"id",L"../../x");Send(p,TestProcess(),r);})=="rejected");
 Check(L"forged_server_cannot_shutdown",Channel([](HANDLE p){auto r=Request();r.Insert(L"uiProcessId",JsonValue::CreateNumberValue(GetCurrentProcessId()));Send(p,TestProcess(),r);},true)=="rejected");
 Check(L"target_identity_mismatch",Channel([](HANDLE p){auto r=Request(L"restore");Text(r,L"hwnd",L"0");Text(r,L"pid",std::to_wstring(GetCurrentProcessId()));Text(r,L"created",L"0");Text(r,L"path",L"C:\\fake.exe");Send(p,TestProcess(),r);auto result=Receive(p,TestProcess());if(result.GetNamedString(L"status")!=L"target_expired"||result.GetNamedBoolean(L"accepted"))throw 1;})=="rejected");
 Check(L"close_still_validates_target_identity",Channel([](HANDLE p){auto r=Request(L"close");Text(r,L"hwnd",L"0");Text(r,L"pid",std::to_wstring(GetCurrentProcessId()));Text(r,L"created",L"0");Text(r,L"path",L"C:\\fake.exe");Send(p,TestProcess(),r);auto result=Receive(p,TestProcess());if(result.GetNamedString(L"status")!=L"target_expired"||result.GetNamedBoolean(L"accepted"))throw 1;})=="rejected");
 Check(L"performance_names",task_performance::Page(L"性能")&&task_performance::Page(L"Performance")&&!task_performance::Page(L"进程")&&!task_performance::Page(L"Performance App"));
 Check(L"performance_stale_ignored",!task_performance::Queue(0)&&!task_performance::Queue(GetTickCount64()+4000));
 Check(L"invalid_close_hwnd_rejected",!magic::window_action::Perform(nullptr,L"close").accepted);
 Check(L"oversized_frame",Channel([](HANDLE p){DWORD n=16385;if(!Transfer(p,TestProcess(),&n,4,true,1000))throw 1;})=="rejected");
 Check(L"zero_frame",Channel([](HANDLE p){DWORD n=0;if(!Transfer(p,TestProcess(),&n,4,true,1000))throw 1;})=="rejected");
 Check(L"truncated_frame",Channel([](HANDLE p){DWORD n=100;if(!Transfer(p,TestProcess(),&n,4,true,1000))throw 1;})=="rejected");
 Check(L"malformed_json",Channel([](HANDLE p){DWORD n=1;char b='{';if(!Transfer(p,TestProcess(),&n,4,true,1000)||!Transfer(p,TestProcess(),&b,1,true,1000))throw 1;})=="rejected");
 Check(L"owner_disconnect_exits",Channel([](HANDLE){})=="rejected");
 // A real offscreen fixture on a separate message-pumping thread.
 std::promise<HWND> ready;auto future=ready.get_future();bool closedBeforeCleanup=false;
 std::thread fixture([&]{auto h=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Magic owned action check",WS_OVERLAPPEDWINDOW,-30000,-30000,120,90,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);ShowWindow(h,SW_SHOWNOACTIVATE);ready.set_value(h);MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(m.message==WM_APP+79){closedBeforeCleanup=!IsWindow(h);break;}TranslateMessage(&m);DispatchMessageW(&m);}if(IsWindow(h))DestroyWindow(h);});
 HWND hwnd=future.get();DWORD thread=GetWindowThreadProcessId(hwnd,nullptr);
 auto minimized=magic::window_action::Perform(hwnd,L"minimize");bool minOk=minimized.accepted&&IsIconic(hwnd);
 auto restored=magic::window_action::Perform(hwnd,L"restore");bool restoreOk=restored.restored&&!IsIconic(hwnd);
 bool truthful=restored.accepted==(restored.restored&&restored.activated);
 auto closed=magic::window_action::Perform(hwnd,L"close");PostThreadMessageW(thread,WM_APP+79,0,0);fixture.join();
 Check(L"owned_window_close_posts_wm_close",closed.accepted&&closed.error==0);Check(L"owned_window_close_processed_before_cleanup",closedBeforeCleanup);
 Check(L"owned_window_minimize_real_state",minOk);Check(L"owned_window_restore_real_state",restoreOk);Check(L"activation_result_uses_real_foreground",truthful);
 JsonObject report;Flag(report,L"allPass",true);report.Insert(L"checks",checks);Text(report,L"scope",L"Private pipes and owned offscreen window. No UAC, cross-session identity or production desktop acceptance.");
 std::cout<<winrt::to_string(report.Stringify());return 0;
 }catch(...){JsonObject report;Flag(report,L"allPass",false);report.Insert(L"checks",checks);std::cout<<winrt::to_string(report.Stringify());return 1;}
}
