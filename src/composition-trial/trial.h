#pragma once
#include <optional>
#define NOMINMAX
#include "native-popup-ids.h"
#include "trial-geometry.h"
#include "native-folder-cover.h"
#include <UIAutomation.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <commctrl.h>
#include <condition_variable>
#include <cstdio>
#include <d2d1_3.h>
#include <d2d1svg.h>
#include <d3d11_4.h>
#include <deque>
#include <dispatcherqueue.h>
#include <dwrite.h>
#include <dxgi1_4.h>
#include <fstream>
#include <functional>
#include <imm.h>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>
#include <wincodec.h>
#include <wincrypt.h>
#include <windows.h>
#include "../shared/native-ui-font.h"
#include "../shared/native-ui-font-dwrite.h"
#include "native-file-label.h"
#include <wtsapi32.h>
#include <windows.ui.composition.interop.h>
#include <windowsx.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <winrt/Windows.UI.Composition.h>
using namespace winrt;
using namespace Windows::Data::Json;
using namespace Windows::UI::Composition;
using namespace Windows::Foundation::Numerics;
namespace abiComposition = ABI::Windows::UI::Composition;
#include "native-corner-geometry.h"
#include "native-motion.h"
#include "native-desktop-refresh.h"
#include "native-slider-motion.h"
#include "native-wheel-motion.h"
constexpr UINT PacketMessage = WM_APP + 1, AnimationMessage = WM_APP + 2;
constexpr size_t PacketLimit = 1024 * 1024, IconLimit = 8 * 1024 * 1024, SurfaceLimit = 64 * 1024 * 1024;
#include "native-icon-cache.h"
#include "native-raster-icon.h"
inline std::wstring Str(JsonObject const &value, wchar_t const *key)
{
    auto v = value ? value.TryLookup(key) : nullptr;
    return v && v.ValueType() == JsonValueType::String ? std::wstring(v.GetString()) : L"";
}
inline double Num(JsonObject const &value, wchar_t const *key, double fallback = 0)
{
    auto v = value ? value.TryLookup(key) : nullptr;
    return v && v.ValueType() == JsonValueType::Number ? v.GetNumber() : fallback;
}
inline bool Bool(JsonObject const &value, wchar_t const *key, bool fallback = false)
{
    auto v = value ? value.TryLookup(key) : nullptr;
    return v && v.ValueType() == JsonValueType::Boolean ? v.GetBoolean() : fallback;
}
inline JsonValue Text(std::wstring const &text)
{
    return JsonValue::CreateStringValue(text);
}
inline void Put(JsonObject const &obj, wchar_t const *key, std::wstring const &value)
{
    obj.Insert(key, Text(value));
}
inline void Put(JsonObject const &obj, wchar_t const *key, double value)
{
    obj.Insert(key, JsonValue::CreateNumberValue(value));
}
inline float Clamp(float value, float low, float high)
{
    return std::max(low, std::min(high, value));
}
inline long long Clock()
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}
inline double Millis(long long from,long long until=Clock())
{
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return (until - from) * 1000.0 / frequency.QuadPart;
}
// Native shell metrics in DIP. Shape-specific circles/tracks retain their geometry.
struct NativeMetrics {
    static constexpr float ControlRadius=6, PanelRadius=10, FloatingRadius=16;
    static constexpr float PopupInset=10, ToolbarPopupGap=10, WorkEdgeGap=12;
};
#include "native-folder-groups.h"
struct Tile
{
    std::wstring key, name, target, folder;
    std::vector<Tile> items;
    JsonObject card{nullptr};
    bool isVirtual = false, isFolder = false, showItemCount = true, showFolderName = true;
    std::wstring iconExecutable;
    std::wstring coverLayout, sourceDirectory;
    bool hasSourceShortcut = false,hasDirectoryLink=false;
    std::wstring folderSortMode=L"custom",folderSortLastMode=L"name",folderGroupBy=L"none";
    bool folderSortDescending=false;
    std::vector<NativeFolderGroup> folderGroups;

    bool HasFolderCaption() const { return !folder.empty()&&(showFolderName||showItemCount); }
    std::wstring DesktopCaption() const
    {
        if(folder.empty())return name;
        std::wstring caption=showFolderName?name:L"";
        if(showItemCount)caption+=(caption.empty()?L"(":L" (")+std::to_wstring(items.size())+L")";
        return caption;
    }
};
#include "native-card-geometry.h"
struct Place
{
    int x = 0, y = 0, w = 1, h = 1;
};
struct Board
{
    std::wstring id, name, displayDevice;
    std::vector<Tile> tiles;
    std::map<std::wstring, Place> positions;
    int x = 30, y = 30, width = 1280, height = 850;
    float projectionScale=0;
    float originX=14,originY=76,stepX=96,stepY=96;
    std::wstring pageId,sortMode=L"custom",gridNotice;
    bool sortDescending=false;
    std::vector<std::wstring> pages;
    bool activityCards=false;
    bool paged=true;int pageLimit=128,gridColumns=128,gridRows=128;
    std::map<std::wstring,int> pageCounts;
    std::vector<std::pair<std::wstring,std::wstring>> unplaced;
    int PageStart()const{int n=std::min(14,static_cast<int>(pages.size()));auto found=std::find(pages.begin(),pages.end(),pageId);return std::clamp(static_cast<int>(std::distance(pages.begin(),found))-n/2,0,std::max(0,static_cast<int>(pages.size())-n));}
};
#include "native-desktop-placement.h"
#include "native-activity-data.h"
struct Model
{
    Board *overlay = nullptr;
    int recoveryCount = 0;
    std::wstring session, fixtureRoot;
    long long revision = 0, workspaceVersion = 0, cardCatalogVersion = 0;
    bool synthetic = false, components = false, desktopRuntime = false, fileDropAllowed = false;
    std::wstring desktopDirectory;
    bool saverKnown=false,saverActive=false,saverModern=false,recycleFull=false;
    std::wstring frontendVersion;
    JsonObject cardData{nullptr},weatherData{nullptr},preferences{nullptr},encodeckData{nullptr},encodeckAudioData{nullptr},todoData{nullptr},honorData{nullptr},mediaData{nullptr},bilibiliData{nullptr},weiboData{nullptr};
    NativeActivityData activity;
    JsonArray handoffData{};uint64_t handoffVersion=0;
    JsonArray cardDefinitions{};
    bool honorSignedIn=false;double iconIdentityVersion=0;
    std::vector<Board> boards;
    bool AcceptsSnapshot(JsonObject const &value)const{
        return session.empty()||(Str(value,L"session")==session&&static_cast<long long>(Num(value,L"revision",-1))>=revision);
    }
    void ReadBilibili(JsonObject const &value){
        if(bilibiliData&&!Str(bilibiliData,L"sourceSession").empty()){
            if(Str(value,L"sourceSession").empty())return;
            if(Str(value,L"sourceSession")==Str(bilibiliData,L"sourceSession")&&Num(value,L"sourceRevision")<Num(bilibiliData,L"sourceRevision"))return;
        }
        bilibiliData=value;
    }
    void Read(JsonObject const &value)
    {
        session = Str(value, L"session");
        fixtureRoot = Str(value, L"fixtureRoot");
        revision = static_cast<long long>(Num(value, L"revision"));
        recoveryCount=static_cast<int>(Num(value,L"recoveryCount"));
        workspaceVersion=static_cast<long long>(Num(value,L"workspaceVersion"));cardCatalogVersion=static_cast<long long>(Num(value,L"cardCatalogVersion"));
        synthetic = Bool(value, L"syntheticIcons");
        components=Bool(value,L"components");desktopRuntime=Bool(value,L"desktopRuntime");fileDropAllowed=Bool(value,L"fileDropAllowed");
        desktopDirectory=Str(value,L"desktopDirectory");
        if(auto bili=value.TryLookup(L"bilibiliData");bili&&bili.ValueType()==JsonValueType::Object)ReadBilibili(bili.GetObject());
        if(auto flow=value.TryLookup(L"handoffData");flow&&flow.ValueType()==JsonValueType::Array){handoffData=flow.GetArray();++handoffVersion;}
        honorSignedIn=Bool(value,L"honorSignedIn");iconIdentityVersion=Num(value,L"iconIdentityVersion");
        if(auto services=value.TryLookup(L"honorData");services&&services.ValueType()==JsonValueType::Object)honorData=services.GetObject();
        if(auto tasks=value.TryLookup(L"todoData");tasks&&tasks.ValueType()==JsonValueType::Object)todoData=tasks.GetObject();
        activity.Read(value);
        frontendVersion=Str(value,L"frontendVersion");recycleFull=Bool(value,L"recycleBinFull");
        if(auto p=value.TryLookup(L"preferences");p&&p.ValueType()==JsonValueType::Object)preferences=p.GetObject();
        if(auto definitions=value.TryLookup(L"cardDefinitions");definitions&&definitions.ValueType()==JsonValueType::Array)cardDefinitions=definitions.GetArray();
        std::vector<Board> next;
        for (auto const &item : value.GetNamedArray(L"boards"))
        {
            auto obj = item.GetObject();
            Board b;
            b.gridColumns=static_cast<int>(Num(obj,L"gridColumns",128));b.gridRows=static_cast<int>(Num(obj,L"gridRows",128));
            b.id = Str(obj, L"id");
            b.name = Str(obj, L"name");b.paged=Bool(obj,L"paged",true);b.pageLimit=static_cast<int>(Num(obj,L"pageLimit",128));
            if(auto counts=obj.TryLookup(L"pageCounts");counts&&counts.ValueType()==JsonValueType::Object)for(auto const &count:counts.GetObject())b.pageCounts[count.Key().c_str()]=static_cast<int>(count.Value().GetNumber());
            if(auto pending=obj.TryLookup(L"unplaced");pending&&pending.ValueType()==JsonValueType::Array)for(auto const &v:pending.GetArray()){auto entry=v.GetObject();b.unplaced.push_back({Str(entry,L"key"),Str(entry,L"name")});}
            if(auto v=obj.TryLookup(L"projection");v&&v.ValueType()==JsonValueType::Object){auto p=v.GetObject();b.projectionScale=static_cast<float>(Num(p,L"scale"));b.originX=static_cast<float>(Num(p,L"originX",14));b.originY=static_cast<float>(Num(p,L"originY",76));b.stepX=static_cast<float>(Num(p,L"stepX",96));b.stepY=static_cast<float>(Num(p,L"stepY",96));}
            b.pageId=Str(obj,L"pageId");b.sortMode=Str(obj,L"sortMode");if(b.sortMode.empty())b.sortMode=L"custom";b.sortDescending=Bool(obj,L"sortDescending");b.gridNotice=Str(obj,L"gridNotice");
            if(auto v=obj.TryLookup(L"pages");v&&v.ValueType()==JsonValueType::Array)for(auto const &p:v.GetArray())b.pages.push_back(std::wstring(p.GetString()));
            auto screen = obj.TryLookup(L"screen");
            if (screen && screen.ValueType() == JsonValueType::Object)
            {
                auto s = screen.GetObject();
                b.displayDevice=Str(s,L"device");
                b.x = static_cast<int>(Num(s, L"x"));
                b.y = static_cast<int>(Num(s, L"y"));
                b.width = static_cast<int>(Num(s, L"width", 1280));
                b.height = static_cast<int>(Num(s, L"height", 850));
            }
            for (auto const &p : obj.GetNamedArray(L"placements"))
            {
                auto s = p.GetObject();
                b.positions[Str(s, L"key")] = {static_cast<int>(Num(s, L"x")), static_cast<int>(Num(s, L"y")),
                                               static_cast<int>(Num(s, L"w", 1)),
                                               static_cast<int>(Num(s, L"h", 1))};
            }
            auto tiles=obj.GetNamedArray(L"tiles");
            b.tiles.reserve(tiles.Size());
            for (auto const &t : tiles)
            {
                auto s = t.GetObject();
                Tile tile{Str(s, L"key"), Str(s, L"name"), Str(s, L"target"), Str(s, L"folderId"), {}};
                tile.isVirtual=Bool(s,L"isVirtual");tile.isFolder=Bool(s,L"isFolder");tile.showItemCount=Bool(s,L"showItemCount",true);tile.iconExecutable=Str(s,L"iconExecutable");
                tile.coverLayout=Str(s,L"coverLayout");tile.sourceDirectory=Str(s,L"sourceDirectory");tile.hasSourceShortcut=Bool(s,L"hasSourceShortcut");tile.hasDirectoryLink=Bool(s,L"hasDirectoryLink");
                tile.showFolderName=Bool(s,L"showFolderName",true);
                if(auto sort=s.TryLookup(L"folderSort");sort&&sort.ValueType()==JsonValueType::Object){
                    auto value=sort.GetObject();auto mode=Str(value,L"mode"),last=Str(value,L"lastMode"),group=Str(value,L"groupBy");
                    auto systemMode=[](auto const &v){return v==L"name"||v==L"modified"||v==L"type"||v==L"size";};
                    if(mode==L"custom"||systemMode(mode))tile.folderSortMode=mode;
                    if(systemMode(last))tile.folderSortLastMode=last;
                    if(group==L"none"||group==L"type"||group==L"modified")tile.folderGroupBy=group;
                    tile.folderSortDescending=Bool(value,L"descending");
                }
                if(auto card=s.TryLookup(L"card");card&&card.ValueType()==JsonValueType::Object)tile.card=card.GetObject();
                auto children = s.TryLookup(L"items");
                if (children && children.ValueType() == JsonValueType::Array)
                {
                    auto entries=children.GetArray();
                    tile.items.reserve(entries.Size());
                    for (auto const &f : entries)
                    {
                        auto c = f.GetObject();
                        Tile child{Str(c,L"key"),Str(c,L"name"),Str(c,L"target"),L"",{}};
                        child.isVirtual=Bool(c,L"isVirtual");child.isFolder=Bool(c,L"isFolder");child.iconExecutable=Str(c,L"iconExecutable");tile.items.push_back(std::move(child));
                    }
                }
                if(auto value=s.TryLookup(L"folderGroups");value&&value.ValueType()==JsonValueType::Array&&value.GetArray().Size()<=2000)for(auto const &entry:value.GetArray()){
                    if(entry.ValueType()!=JsonValueType::Object){tile.folderGroups.clear();break;}auto group=entry.GetObject();double start=Num(group,L"start",-1),count=Num(group,L"count",-1);
                    if(!std::isfinite(start)||!std::isfinite(count)||start<0||start>2000||count<1||count>2000||start!=std::floor(start)||count!=std::floor(count)){tile.folderGroups.clear();break;}
                    tile.folderGroups.push_back({Str(group,L"key"),Str(group,L"label"),static_cast<int>(start),static_cast<int>(count)});
                }
                if((tile.folderGroupBy!=L"type"&&tile.folderGroupBy!=L"modified")||!NativeFolderGroupLayout::Valid(tile.folderGroups,static_cast<int>(tile.items.size())))tile.folderGroups.clear();
                if(tile.card&&!b.activityCards)b.activityCards=NativeActivityData::Supports(Str(tile.card,L"type"));
                b.tiles.push_back(std::move(tile));
            }
            next.push_back(std::move(b));
        }
        boards = std::move(next);
    }
    Board *Find(std::wstring const &id)
    {
        if(overlay&&overlay->id==id)return overlay;
        auto i = std::find_if(boards.begin(), boards.end(), [&](auto const &x) { return x.id == id; });
        return i == boards.end() ? nullptr : &*i;
    }
};
// Synchronous COM/font/wallpaper calls can pump window messages. Never enter
// a second draw, replace the model or destroy visuals while render state is in use.
inline constexpr UINT DeferredRenderPackets=WM_APP+125;
struct NativeRenderScope {
    inline static thread_local bool busy=false,needsDrain=false;
    HWND relay=nullptr;bool owns=false;
    explicit NativeRenderScope(HWND target):relay(target),owns(!busy){if(owns)busy=true;}
    explicit operator bool()const{return owns;}
    ~NativeRenderScope(){if(owns){busy=false;if(needsDrain){needsDrain=false;if(relay)PostMessageW(relay,DeferredRenderPackets,0,0);}}}
};
struct App;
class PipeClient
{
    friend struct NativeStartSearchChecks; // Own private EDIT/serialized search requests only.
    friend struct NativeTrayHoverChecks; // Own hidden HWND input and disconnected hover packets.
    friend struct NativeBarSizingAvatarChecks;
    friend struct NativeWindowsFolderCardChecks;
    friend void CheckRecoveryDrag(App &,std::filesystem::path const &);
    friend void CheckOleFailureCleanup(App &,std::filesystem::path const &);
    friend void CheckGridOverflow(App &,std::filesystem::path const &);
    friend void CheckSleepConfirmation(App &,std::filesystem::path const &);
    friend void CheckRecycleMenuRouting(App &,std::filesystem::path const &);
    friend int CheckRecycleMenus(std::wstring const &); // Owned Dock/desktop Shell packets, never a connected adapter.
    friend int CheckDockInput(App &,std::filesystem::path const &); // Owned desktop input and queued menu requests; no live adapter.
    friend int CheckCapturePreviews(App &,std::filesystem::path const &); // Owned PNG decoding and token-bound image requests only.
    friend void CheckWifiCorners(App &,std::filesystem::path const &);
    friend int CheckTrayRouting(std::wstring const &); // Owned input and serialized commands; no connected peer.
    friend int CheckCenterPanels(std::wstring const &); // Owned fixture inspects serialized output without a connected peer.
    friend int CheckFolderDragReturn(std::wstring const &); // Owned OLE messages, no connected adapter or file operations.
    friend struct NativeFolderReorderChecks; // Private folder preview and disconnected reorder requests.
    friend struct NativeFolderHostChecks; // Private transient HWNDs and disconnected folder/drop packets only.
    friend int CheckMixedSelection(std::wstring const &); // Private mixed groups and disconnected layout requests.
    friend int CheckFolderTypes(std::wstring const &); // Owned new-cover menu/input packets without a connected peer.
    friend int CheckAppDrawer(std::wstring const &); // Owned drawer packets; no connected peer or real applications.
    friend int CheckDockFollowup(std::wstring const &); // Owned Dock input with no connected peer.
    friend int CheckAppsInputs(App &,std::function<void(char const*)>,bool); // Owned input; verify the query sent to the adapter.
    friend int CheckDesktopMore(std::wstring const &,std::wstring const &); // Recorded replies without a connected adapter.
    friend int CheckUiBatch(std::wstring const &); // Exercise a stalled peer without creating a desktop session.
    friend int CheckV071Handoff(std::wstring const &);
    friend int CheckHandoffHover(std::wstring const &); // Private self-HWND hover messages, owned pointer and delayed replies.
    friend int CheckCardMenuSettings(std::wstring const &);
    friend int CheckMusicSources(std::wstring const &); // Music gestures with no connected adapter.
    friend int CheckMusicWidth(std::wstring const &); // No-window music width and disconnected command checks.
    friend int CheckMusicApplicationAudio(std::wstring const &); // No-window music source/disclosure command checks.
    friend int CheckPanelDesignRules(std::wstring const &); // No-window shared slots and retained feedback geometry.
    friend int CheckCardResponsive(std::wstring const &); // Owned no-window card layout and serialized action checks.
    friend int CheckMediaFollow(std::wstring const &); // Owned media slider input and disconnected seek reconciliation.
    friend int CheckPanelCornerActions(std::wstring const &); // Private desktop, actual header bounds and paint.
    friend int CheckWindowsQuickLinks(std::wstring const &); // Owned Start-menu gestures, disconnected adapter.
    friend int CheckToolbarVolumeWheel(std::wstring const &); // Hidden owned HWND, disconnected audio commands.
    friend struct NativeDesktopVisibilityChecks; // Owned disconnected visibility packets only.
    friend int CheckFolderSortMenus(std::wstring const &); // Private desktop, actual cascades, disconnected sorting commands.
    friend int CheckFolderContexts(std::wstring const &); // Private desktop folder-background menu contract.
    friend int CheckCardLifecycle(std::wstring const &); // Owned private-desktop lifecycle and disconnected commands.
    friend int CheckFolderLifecycle(std::wstring const &); // Owned menu/commit/visual lifecycle; no real file operations.
    friend int CheckDesktopRefreshFeedback(std::wstring const &); // Owned refresh packets, no connected adapter.
    HANDLE pipe = INVALID_HANDLE_VALUE;
    std::thread reader, writer;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::string> outgoing;
    std::atomic<bool> stopping = false;
    HWND relay = nullptr;
    static void Exact(HANDLE handle, void *bytes, DWORD length, bool write)
    {
        auto p = static_cast<char *>(bytes);
        while (length)
        {
            OVERLAPPED operation{};
            operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!operation.hEvent)
                throw_last_error();
            DWORD done = 0;
            BOOL ok = write ? WriteFile(handle, p, length, &done, &operation)
                            : ReadFile(handle, p, length, &done, &operation);
            if (!ok && GetLastError() == ERROR_IO_PENDING)
                ok = GetOverlappedResult(handle, &operation, &done, TRUE);
            CloseHandle(operation.hEvent);
            if (!ok || !done)
                throw std::runtime_error("Pipe disconnected");
            p += done;
            length -= done;
        }
    }

  public:
    enum class Priority { Background, Action, Protocol };
    enum class SendResult { Queued, Busy, Oversize, Closed };

    void Start(std::wstring const &name, DWORD parent, HWND window)
    {
        relay = window;
        pipe = CreateFileW((L"\\\\.\\pipe\\" + name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (pipe == INVALID_HANDLE_VALUE)
            throw_last_error();
        ULONG server = 0;
        if (!GetNamedPipeServerProcessId(pipe, &server) || server != parent)
            throw std::runtime_error("Unexpected pipe server");
        reader = std::thread([this] {
            try
            {
                while (!stopping)
                {
                    DWORD length = 0;
                    Exact(pipe, &length, 4, false);
                    if (length < 2 || length > PacketLimit)
                        throw std::runtime_error("Packet bound");
                    auto packet = std::make_unique<std::string>(length, '\0');
                    Exact(pipe, packet->data(), length, false);
                    if (!PostMessageW(relay, PacketMessage, 0, reinterpret_cast<LPARAM>(packet.get())))
                        break;
                    packet.release();
                }
            }
            catch (...)
            {
                if (!stopping)
                    PostMessageW(relay, PacketMessage, 1, 0);
            }
        });
        writer = std::thread([this] {
            try
            {
                while (true)
                {
                    std::string packet;
                    {
                        std::unique_lock lock(mutex);
                        changed.wait(lock, [&] { return stopping || !outgoing.empty(); });
                        if (stopping)
                            break;
                        packet = std::move(outgoing.front());
                        outgoing.pop_front();
                    }
                    DWORD length = static_cast<DWORD>(packet.size());
                    Exact(pipe, &length, 4, true);
                    Exact(pipe, packet.data(), length, true);
                }
            }
            catch (...)
            {
                if (!stopping)
                    PostMessageW(relay, PacketMessage, 1, 0);
            }
        });
    }
    SendResult Send(JsonObject const &value,Priority priority=Priority::Action)
    {
        auto packet=to_string(value.Stringify());
        if(packet.size()>PacketLimit)return SendResult::Oversize;
        // Keep slots for user actions and for completing an accepted operation.
        size_t limit=128;
        if(priority==Priority::Background)limit=96;
        if(priority==Priority::Action)limit=120;
        {
            std::lock_guard lock(mutex);
            if(stopping)return SendResult::Closed;
            if(outgoing.size()>=limit)return SendResult::Busy;
            outgoing.push_back(std::move(packet));
        }
        changed.notify_one();
        return SendResult::Queued;
    }
    void Stop()
    {
        if (stopping.exchange(true))
            return;
        changed.notify_all();
        if (pipe != INVALID_HANDLE_VALUE)
            CancelIoEx(pipe, nullptr);
        if (reader.joinable())
            CancelSynchronousIo(reader.native_handle());
        if (writer.joinable())
            CancelSynchronousIo(writer.native_handle());
        if (reader.joinable())
            reader.join();
        if (writer.joinable())
            writer.join();
        if (pipe != INVALID_HANDLE_VALUE)
        {
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
        }
    }
    ~PipeClient()
    {
        Stop();
    }
};
#include "dwm-shared-thumbnail.h"

enum class NativeTranslucency { Low=0, Medium=1, High=2 };
enum class NativeMaterial { Dock=1, Panel=2, Menu=3, Card=4, Bar=5 };

#include "native-liquid-options.h"

struct Graphics
{
    com_ptr<ID3D11Device> d3d;
    com_ptr<ID2D1Device> d2d;
    com_ptr<IDWriteFactory> text;
    NativeUiFont::DirectWriteFonts fonts;
    NativeFileLabel::Cache fileLabels;
    // Paint-only DirectWrite layouts for short status/storage fields. Fixed
    // bound across all displays. No packet JSON, image or GPU surface retained.
    struct ResourceLabel {
        std::wstring value;
        float width{},height{},size{};
        int weight{},face{};
        DWRITE_TEXT_ALIGNMENT align{};
        bool numeric{};
        uint64_t age{};
        com_ptr<IDWriteTextLayout> layout;
    };
    std::unique_ptr<std::array<ResourceLabel,16>> resourceLabels;
    uint64_t labelAge=0;
    std::map<std::tuple<float, bool, int, int>, com_ptr<IDWriteTextFormat>> formats;
    com_ptr<IWICImagingFactory> wic;
    com_ptr<IDXGIAdapter3> adapter;
    Windows::System::DispatcherQueueController queue{nullptr};
    Compositor compositor{nullptr};
    CompositionGraphicsDevice composition{nullptr};
    NativeSharedPreview::PreviewGraphics previews;
    NativeTranslucency translucency=NativeTranslucency::Medium;
    std::map<std::tuple<int,NativeMaterial,NativeTranslucency,bool,int>,CompositionEffectFactory> glassFactories;
    NativeLiquidOptions liquid;
    bool liquidFailed=false,liquidPermitted=true;
    HRESULT liquidError=S_OK;
    uint64_t liquidGeneration=0,liquidFieldBuilds=0;
    CompositionBackdropBrush liquidBackdrop{nullptr};
    std::map<std::tuple<NativeMaterial,NativeTranslucency,bool,int,int,int,int>,CompositionEffectFactory> liquidFactories;
    void ClearLiquidResources(){
        liquidFactories.clear();liquidBackdrop=nullptr;++liquidGeneration;
    }
    com_ptr<ID2D1Bitmap1> glassGrain;
    struct LucideIcon {
        com_ptr<ID2D1SvgDocument> document;
        D2D1_COLOR_F ink{};
        float stroke{};
        bool styled=false;
    };
    std::map<std::wstring,LucideIcon> lucide;
    struct PanelShadowMask{com_ptr<ID2D1Bitmap1> bitmap;size_t bytes=0;uint64_t age=0;};
    std::map<std::tuple<int,int,bool,int,double>,PanelShadowMask> panelShadowMasks;
    size_t panelShadowMaskBytes=0;uint64_t panelShadowMaskAge=0;
    struct CornerMask{com_ptr<ID2D1Bitmap1> bitmap;size_t bytes=0;uint64_t age=0;};
    std::map<std::pair<std::array<int,6>,double>,CornerMask> cornerMasks;
    size_t cornerMaskBytes=0;
    uint64_t cornerMaskAge=0;
    CompositionEffectFactory dissolveFactory{nullptr}; // Lazy shader graph only; no retained animation surfaces.
    HANDLE budgetEvent = nullptr;
    DWORD budgetCookie = 0;
    unsigned long long budgetEvents=0,budgetTrims=0;ULONGLONG lastBudgetTrim=0;
    int recoveries = 0;
    bool warp = false;
    void Device()
    {
        resourceLabels.reset();
        fileLabels.Clear();
        NativeCornerGeometry::Clear();
        com_ptr<ID3D11DeviceContext> context;
        D3D_FEATURE_LEVEL level;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
                                       D3D11_SDK_VERSION, d3d.put(), &level, context.put());
        warp = FAILED(hr);
        if (warp)
            check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                            D3D11_SDK_VERSION, d3d.put(), &level, context.put()));
        com_ptr<ID2D1Factory1> factory;
        check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), nullptr,
                                        factory.put_void()));
        auto dxgi = d3d.as<IDXGIDevice>();
        check_hresult(factory->CreateDevice(dxgi.get(), d2d.put()));
        com_ptr<IDXGIAdapter> base;
        check_hresult(dxgi->GetAdapter(base.put()));
        adapter = base.try_as<IDXGIAdapter3>();
    }
    void Start()
    {
        NativeCornerPolicy::ConfigureCapability(NativeCornerGeometry::SystemSupportsPaths());
        DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
        check_hresult(CreateDispatcherQueueController(
            options, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController **>(put_abi(queue))));
        compositor = Compositor();
        Device();
        auto interop = compositor.as<abiComposition::ICompositorInterop>();
        check_hresult(interop->CreateGraphicsDevice(
            d2d.get(),
            reinterpret_cast<abiComposition::ICompositionGraphicsDevice **>(put_abi(composition))));
        check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                          reinterpret_cast<IUnknown **>(text.put())));
        fonts.Initialize(text.get());
        wic = create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
        budgetEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (adapter && budgetEvent)
            check_hresult(
                adapter->RegisterVideoMemoryBudgetChangeNotificationEvent(budgetEvent, &budgetCookie));
    }
    void Recover()
    {
        // A device loss disables only the optional layer until a deliberate
        // off/on change or restart. Rebuild ordinary acrylic as before.
        liquidFailed=liquid.enabled;liquidError=liquid.enabled?DXGI_ERROR_DEVICE_REMOVED:S_OK;
        ClearLiquidResources();
        glassGrain=nullptr;
        panelShadowMasks.clear();panelShadowMaskBytes=0;
        cornerMasks.clear();cornerMaskBytes=0;
        lucide.clear();
        if (++recoveries > 3)
            throw std::runtime_error("Device recovery bound exceeded");
        if (adapter && budgetCookie)
            adapter->UnregisterVideoMemoryBudgetChangeNotification(budgetCookie);
        budgetCookie = 0;
        adapter = nullptr;
        d2d = nullptr;
        d3d = nullptr;
        Device();
        check_hresult(composition.as<abiComposition::ICompositionGraphicsDeviceInterop>()->SetRenderingDevice(
            d2d.get()));
        previews.Recover(d2d.get());
        if (adapter && budgetEvent)
            check_hresult(
                adapter->RegisterVideoMemoryBudgetChangeNotificationEvent(budgetEvent, &budgetCookie));
    }
    bool BudgetPressure(){
        if(!adapter)return false;
        for(auto segment:{DXGI_MEMORY_SEGMENT_GROUP_LOCAL,DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL}){
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};if(SUCCEEDED(adapter->QueryVideoMemoryInfo(0,segment,&info))&&info.Budget>0&&info.CurrentUsage>info.Budget-info.Budget/8)return true;
        }return false;
    }
    bool MaintainBudget(){++budgetEvents;if(!BudgetPressure()||GetTickCount64()-lastBudgetTrim<2000)return false;lastBudgetTrim=GetTickCount64();++budgetTrims;return true;}
    JsonObject Metrics()
    {
        JsonObject out;
        Put(out, L"warp", warp ? 1.0 : 0.0);Put(out,L"d2dTextureCacheLimit",static_cast<double>(d2d?d2d->GetMaximumTextureMemory():0));
        Put(out,L"budgetEvents",static_cast<double>(budgetEvents));Put(out,L"budgetTrims",static_cast<double>(budgetTrims));
        if (adapter)
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO local{}, other{};
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)))
            {
                Put(out, L"dxgiLocalUsage", static_cast<double>(local.CurrentUsage));
                Put(out, L"dxgiLocalBudget", static_cast<double>(local.Budget));
            }
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &other)))
                Put(out, L"dxgiNonLocalUsage", static_cast<double>(other.CurrentUsage));
        }
        return out;
    }
    IDWriteTextFormat *Format(float size, bool center, int weight=400, int face=0)
    {
        // Legacy card face hints now share the product-wide family.
        face=0;
        auto key = std::make_tuple(size, center, weight, face);
        auto found = formats.find(key);
        if (found != formats.end())
            return found->second.get();
        // Bounded shared typography for desktop and declarative cards.
        if (formats.size() >= 32) {
            resourceLabels.reset();
            fileLabels.Clear();
            formats.clear();
        }
        com_ptr<IDWriteTextFormat> format;
        check_hresult(text->CreateTextFormat(fonts.family.c_str(), fonts.collection.get(), static_cast<DWRITE_FONT_WEIGHT>(weight),
                                             DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                             L"zh-CN", format.put()));
        format->SetTextAlignment(center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        auto result = format.get();
        formats.emplace(key, std::move(format));
        return result;
    }
    void Trim()
    {
        ClearLiquidResources();
        resourceLabels.reset();
        fileLabels.Clear();
        NativeCornerGeometry::Clear();
        panelShadowMasks.clear();panelShadowMaskBytes=0;
        cornerMasks.clear();cornerMaskBytes=0;
        com_ptr<ID3D11DeviceContext> context;d3d->GetImmediateContext(context.put());context->ClearState();context->Flush();
        auto device = d3d.try_as<IDXGIDevice3>();
        if (device)
            device->Trim();
    }
    ~Graphics()
    {
        NativeCornerGeometry::Clear();
        if (adapter && budgetCookie)
            adapter->UnregisterVideoMemoryBudgetChangeNotification(budgetCookie);
        if (budgetEvent)
            CloseHandle(budgetEvent);
    }
};
#include "native-honor-icons.h"
enum class NativeCardRenderPurpose{Desktop,Preview,Detached};
struct DragTileAppearance {bool separateShadow=false,folderGlass=false;};
class TrialDragImage;
struct Window;
struct CardResultSurface;
struct Preview70Icons;
struct NativeFolderAvoidance;
struct NativeFolderMorph;
struct NativeFolderResizeScene;
struct NativeFlyoutResize;
struct NativePopup;
struct NativeShell;
struct NativeRecovery;
void NativeDesktopCornersChanged(App &);
void OpenDesktopRecovery(App &, HWND);
struct NativeMenus;
#include "native-label-background.h"
struct ProviderState
{
    HWND hwnd = nullptr;
    std::atomic<bool> alive = true;
    std::map<std::wstring, int> ids;
    int nextId = 0;
};
struct Icon
{
    com_ptr<ID2D1Bitmap1> bitmap;
    size_t bytes = 0;
    unsigned long long age = 0;
    bool neutralTrayGlyph = false;
    // Only the desktop decoder assigns this tag. No retained PNG or extra
    // bitmap owner survives eviction, invalidation or graphics device reset.
    std::array<BYTE,32> desktopStamp{};
    int desktopDeviceGeneration=0;
};
// Only the first pinned Start grid survives popup teardown; the bitmap is
// shared with an open popup and is cleared before a D2D device reset.
struct NativeStartIconCache
{
    static constexpr UINT_PTR IdleTimer=79;
    static constexpr UINT WarmMs=30000;
    struct Entry {
        std::wstring source,path,executable;
        UINT edge=0;
        Icon icon;
    };
    static constexpr size_t MaxEntries=48,MaxBytes=5*1024*1024;
    std::map<std::wstring,Entry> values;
    size_t bytes=0;
    unsigned long long age=0;
    void Erase(std::map<std::wstring,Entry>::iterator item){
        bytes-=item->second.icon.bytes;
        values.erase(item);
    }
    void Invalidate(std::wstring const &path){
        for(auto item=values.begin();item!=values.end();){
            if(CompareStringOrdinal(item->second.path.c_str(),-1,path.c_str(),-1,TRUE)==CSTR_EQUAL)Erase(item++);
            else ++item;
        }
    }
    void Clear(){values.clear();bytes=0;}
    Entry const *Find(std::wstring const &key,std::wstring const &source,UINT edge){
        auto item=values.find(key);
        if(item==values.end())return nullptr;
        if(item->second.source!=source){Erase(item);return nullptr;}
        if(item->second.edge<edge)return nullptr;
        item->second.icon.age=++age;
        return &item->second;
    }
    void Remember(std::wstring const &key,Entry next){
        if(!next.icon.bitmap||next.icon.bytes>MaxBytes)return;
        if(auto item=values.find(key);item!=values.end()){
            if(item->second.source==next.source&&item->second.edge>next.edge)return;
            Erase(item);
        }
        while(!values.empty()&&(bytes+next.icon.bytes>MaxBytes||values.size()>=MaxEntries)){
            auto cold=std::min_element(values.begin(),values.end(),[](auto const &a,auto const &b){
                return a.second.icon.age<b.second.icon.age;
            });
            Erase(cold);
        }
        next.icon.age=++age;
        bytes+=next.icon.bytes;
        values.emplace(key,std::move(next));
    }
};
// Exactly one stamp per retained drawing surface. Selection is copied only
// after painting, with no per-file image/layout cache added here.
struct NativeCardTitle {ContainerVisual clip{nullptr};SpriteVisual visual{nullptr};CompositionDrawingSurface pixels{nullptr};std::wstring key;size_t bytes=0;};
struct SurfaceStamp
{
    bool valid = false;
    long long revision = -1;
    unsigned long long iconVersion = 0;
    int scroll = 0;
    std::wstring folder, focus, status;
    std::vector<std::wstring> selection;
    bool Matches(long long rev, unsigned long long icons, int row, std::wstring const &dir,
                 std::wstring const &focused, std::wstring const &message, std::set<std::wstring> const &selected) const
    {
        return valid && revision == rev && iconVersion == icons && scroll == row && folder == dir &&
            focus == focused && status == message && selection.size() == selected.size() &&
            std::equal(selection.begin(),selection.end(),selected.begin());
    }
    void Capture(long long rev, unsigned long long icons, int row, std::wstring const &dir,
                 std::wstring const &focused, std::wstring const &message, std::set<std::wstring> const &selected)
    {
        revision=rev;iconVersion=icons;scroll=row;folder=dir;focus=focused;status=message;
        selection.assign(selected.begin(),selected.end());valid=true;
    }
};
struct NativeHoverVisual;
struct NativeInteractionRegion;
struct NativeFileSelectionScene;
struct NativeBiliCardState {
    bool detail=false,account=false;
    int page=0,scroll=0,interval=0;
    ULONGLONG rotateAt=0;
};
struct NativeCardContentMotion {
    static constexpr UINT_PTR Timer=143;
    std::wstring key,kind,artIdentity;Tile sourceTile;D2D1_RECT_F bounds{};unsigned variant=0;
    ContainerVisual root{nullptr};
    std::array<CompositionDrawingSurface,2> surfaces{nullptr,nullptr};
    size_t bytes=0;
};
struct NativeCardLifecycle;
struct Window
{
    App &app;
    HWND hwnd = nullptr, edit = nullptr, renameHost=nullptr;
    // A transient view uses the same folder scene/input, never the desktop's
    // HWND or its registration. Destruction is deferred outside message/OLE stacks.
    bool foregroundFolder=false,folderHostOpening=false,folderHostRetiring=false,folderObserveOutside=true,folderHostHidePending=false;
    std::shared_ptr<ProviderState> folderDesktop;
    std::wstring folderHostPage;
    long long folderHostWorkspace=0;
    std::unique_ptr<struct NativeOutsidePointer> folderOutside;
    HWND BackendWindow()const;
    bool FolderHostValid()const;
    bool FolderHostFamily(HWND)const;
    void RetireFolderHost(bool deferHide=false);void FolderHostRegion(bool animated=false);void ObserveFolderOutside();
    std::optional<LRESULT> FolderHostMessage(UINT,WPARAM,LPARAM);
    SpriteVisual renameChrome{nullptr};
    bool renameDark=false;
    HFONT editFont = nullptr;
    std::shared_ptr<ProviderState> providerState = std::make_shared<ProviderState>();
    std::wstring boardId, folderId, focusKey, renameKey,
        status = L"隔离样本 · 双击打开 · F2 重命名 · Ctrl 多选 · 拖放 · F6 "
                 L"切换显示区 · F8 资源快照";
    std::set<std::wstring> selected, pendingIcons,pendingCreatedKeys;
    std::wstring pendingCreatedPage;
    std::map<std::wstring, Icon> icons;
    // Negative lookup hints only. Stale bits after an individual eviction
    // are harmless; a match always checks the full digest and device.
    std::array<uint64_t,16> desktopIconHints{};
    size_t iconBytes = 0;
    struct CountdownImage {
        std::wstring asset;
        unsigned preset=0;
        UINT side=0;
        double luma=-1;
        bool low=false,pending=true;
        com_ptr<ID2D1Bitmap1> source,bitmap;
    };
    std::map<std::wstring,std::shared_ptr<CountdownImage>> countdownImages;
    void SyncCountdownImages(std::vector<Tile> const &);
    unsigned long long iconAge = 0, iconVersion = 0, iconRequestEpoch = 0;
    void ResetIconRequests(){++iconRequestEpoch;pendingIcons.clear();}
    void CompleteIcons(unsigned long long epoch,JsonObject const &response);
    SurfaceStamp desktopStamp, panelStamp;
    NativeLabelBackground labelBackground;
    SpriteVisual desktopNameVisual{nullptr};CompositionDrawingSurface desktopNameSurface{nullptr};
    std::wstring desktopNameKey,desktopNameStamp;size_t desktopNameBytes=0;unsigned long long desktopNameDraws=0;
    void PaintDesktopName(ID2D1DeviceContext*,Tile const&,D2D1_RECT_F,float,std::optional<D2D1_RECT_F> = {});
    void SyncDesktopName(std::wstring const&,bool withinDraw=false);void ClearDesktopName();
    long long surfaceCacheHits = 0;
    long long redraws = 0, rootRedraws = 0, panelRedraws = 0, drawnTiles = 0, cardRedraws = 0;
    unsigned long long cardUpdatePixels = 0;
    com_ptr<ID2D1SolidColorBrush> paintBrush;
    bool dragOutPreview = false, sessionPaused = false, everShown = false;
    std::optional<bool> desktopVisibility; // Last observed effective visibility, not an IPC acknowledgement.
    std::map<std::wstring,float> todoScrolls;std::map<std::wstring,std::wstring> todoSelectedDays;
    std::map<std::wstring,std::pair<std::wstring,int>> weatherHourPages;
    int pageEdge = 0;
    int AvailablePageEdge(int direction)const;
    D2D1_RECT_F PageCueBounds()const;
    bool HitPageCue(float x,float y)const;
    void SyncPageCue();
    void ReleasePageCue();
    std::function<void()> dragPageDwell;
    JsonObject gridEdit{nullptr};
    std::optional<Board> gridPreview;
    bool gridOpening=false,gridBusy=false,gridBarHidden=false,gridCancelPending=false,gridSizingTab=false;
    float gridPanelScroll=0,gridPanelScrollMax=0,gridDockHoverAxis=-FLT_MAX;std::wstring gridSizeDrag;
    long long gridWorkspace=0;
    std::wstring gridPreviousFocus,gridError;
    std::vector<Tile> gridControls;
    std::set<std::wstring> gridEnabled;
    std::vector<std::pair<std::wstring,D2D1_RECT_F>> gridButtons;
    D2D1_RECT_F gridPanel{};
    struct GridChromeGeometry {
        RECT bounds{};
        std::wstring side;
        float icon=0,gap=0,radius=0,scale=1,yieldRoom=0;
        bool Vertical()const{return side==L"Left"||side==L"Right";}
    };
    struct GridChromeVisual {
        ShapeVisual layer{nullptr},iconsLayer{nullptr};
        NativeCornerGeometry::Shape bodyContour{nullptr};
        std::array<CompositionRoundedRectangleGeometry,8> shapes{
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr};
        std::array<CompositionColorBrush,8> brushes{
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr};
        GridChromeGeometry last;
        ImplicitAnimationCollection hoverTransforms{nullptr},hoverGeometry{nullptr};
        NativeInteractionMotion::DockHoverTrack<float> hoverOutset;
        std::array<NativeInteractionMotion::DockHoverTrack<float4>,7> hoverIcons{};
        float hoverAxis=-FLT_MAX;
        int hoverPercent=0,hoverLift=NativeInteractionMotion::DefaultDockLiftPixels;
        bool hoverExample=false,hoverYields=false,hoverMotion=false,dark=false;
        void Clear();
        bool Contains(float x,float y)const;
        void Sync(Compositor const &,ContainerVisual const &,Visual const &,GridChromeGeometry const &,bool dock,bool dark,
            int percent=0,float axis=-FLT_MAX,bool example=false,bool yields=false,bool motion=true,
            int liftPixels=NativeInteractionMotion::DefaultDockLiftPixels);
    };
    std::array<GridChromeVisual,2> gridChrome;
    ContainerVisual gridLayer{nullptr},gridDockLayer{nullptr};SpriteVisual gridVisual{nullptr},gridBackdrop{nullptr};CompositionDrawingSurface gridSurface{nullptr};
    std::map<std::wstring,NativeSliderVisual> gridSliders;
    void ReleaseGridSliders(){for(auto &[_,slider]:gridSliders)slider.Release();gridSliders.clear();}
    size_t gridSurfaceBytes=0,gridDockBytes=0;std::wstring gridSurfaceKey;bool gridClosing=false,gridSceneReady=false,gridBarCollapsing=false;
    void SyncGridScene();void AnimateGrid(bool close=false);void FinishGridMotion();void ReleaseGridScene(bool restoreBars=true);void SyncGridBars(bool suppress);
    std::array<GridChromeGeometry,2> GridChromeLayout()const;
    void SyncGridChrome();
    D2D1_RECT_F GridPanelBounds()const;
    bool GridEditing()const{return gridOpening||static_cast<bool>(gridEdit);}
    bool GridNumberEditing()const{return GridEditing()&&(renameKey==L"grid:columns"||renameKey==L"grid:rows");}
    void BeginGridEdit();void GridRequest(std::wstring const &);void GridAction(std::wstring const &);
    void GridKey(UINT);bool GridPointer(UINT,float,float);bool GridSizingPointer(UINT,float,float);
    void PaintGridLines(ID2D1DeviceContext *);void PaintGridEditor(ID2D1DeviceContext *,D2D1_RECT_F bounds);
    float RootUnit()const;
    void PaintPageDots(ID2D1DeviceContext *c);
    void PaintPageCue(ID2D1DeviceContext *c,D2D1_RECT_F bounds);
    void PaintFolder(ID2D1DeviceContext *c);
    void OpenFolderSort();
    bool SyncCardBackdrops();
    std::map<std::wstring,SpriteVisual> cardBackdrops;
    size_t cardBackdropBytes=0;float cardBlurRadius=0;
    ContainerVisual folderMotion{nullptr};
    SpriteVisual folderBackdrop{nullptr},pageBackdrop{nullptr},pageCue{nullptr};
    CompositionDrawingSurface pageCueSurface{nullptr};
    std::wstring pageCueStamp;
    size_t pageCueBytes=0;
    bool materialPreview=false;
    bool ClickPage(float x,float y);
    int folderLayoutCount=-1,folderVisibleRows=1;
    NativeFolderGroupLayout folderGroupLayout;
    long long folderGroupRevision=-1;
    int scrollRow = 0, columns = 5, animationGeneration = 0, renameGeneration = 0;
    // Only pointer activation suppresses the desktop's implicit raise. Shell
    // Show Desktop must retain its normal activation/ordering request.
    static constexpr UINT DesktopPointerActivationCleanup=WM_APP+194;
    bool desktopPointerRaisePending=false;
    WPARAM desktopPointerRaiseSerial=0;
    unsigned desktopPointerFocusDepth=0;
    uint64_t desktopShowIntentPending=0;
    void ClearDesktopShowIntentGroup();
    void FocusFromPointer();
    bool freshOpen = true, closing = false, dragging = false, pressed = false, renaming = false,
         composing = false, renameCommitPending=false, benchmark = false;
    POINT pressedPoint{};
    std::wstring pressedKey;
    std::wstring activityButton,activityHover;
    bool activityEdge=false;
    // View-local only: folder data and item order stay in the existing Box.
    std::map<std::wstring,NativeFolderCover::ScrollOffsets> drawerScrolls;
    std::wstring drawerFocusKey;
    int drawerFocusIndex=-1;
    struct DrawerScrollbarDrag {std::wstring key;int lane=0;float grab=0;};
    std::optional<DrawerScrollbarDrag> drawerScrollbar;
    static constexpr UINT_PTR DrawerWheelTimer=115;
    NativeWheelMotion drawerWheelMotion;
    std::wstring drawerWheelKey;
    int drawerWheelLane=0;
    void PruneDrawers();bool DrawerWheel(float,float,float);bool DrawerKey(UINT);
    void StopDrawerWheel();void TickDrawerWheel(ULONGLONG now=NativeInteractionMotion::DockHoverNow());
    void PaintDrawerScroll(D2D1_RECT_F,bool iconsChanged);
    bool DrawerScrollbarInput(UINT,WPARAM,LPARAM);void EndDrawerScrollbar();
    void DrawerPress(Tile const &,float,float);void DrawerOpen(Tile const &,int);
    void PaintDrawer(ID2D1DeviceContext *,Tile const &,NativeFolderCover::Layout<D2D1_RECT_F> const &);
    std::wstring renameClickKey;
    ULONGLONG selectedClickAt=0;
    bool renameClick=false;
    std::set<std::wstring> dragKeys,pendingDragKeys,pressLiftKeys;
    std::unique_ptr<TrialDragImage> pressLift;
    bool pressLiftPreparing=false;
    bool cardPressGesture=false;
    static constexpr UINT_PTR PressLiftTimer=119;
    void CancelCardPress(bool redraw=true);
    void StartPressLift(std::wstring const &key);
    void EndPressLift(bool animate=false,bool redraw=true);
    std::wstring cardLifecycleHidden;
    std::set<std::wstring> folderLifecycleHidden;
    bool DragSourceHidden(std::wstring const &key)const{
        return cardLifecycleHidden==key||folderLifecycleHidden.contains(key)||pendingDragKeys.contains(key)||pressLiftKeys.contains(key)||(dragging&&dragKeys.contains(key));
    }
    std::shared_ptr<NativeFolderMorph> folderMorph;
    JsonObject ResponsiveDefinition(Tile const &tile) const;
    struct FolderResizeGesture {
        std::wstring cardType;
        std::wstring key,page,layout;
        unsigned axes=3;
        Place original,target;
        D2D1_POINT_2F pointer{};
        float stepX=0,stepY=0;
        long long revision=0,requestId=0;
        bool saving=false,confirmed=false;
        ULONGLONG settleUntil=0;
        std::vector<Place> sizes;
        std::shared_ptr<NativeFolderResizeScene> scene;
        bool sceneVisible=false;
    };
    std::optional<FolderResizeGesture> folderResize;
    std::shared_ptr<NativeFolderResizeScene> folderStyleScene;
    std::wstring folderStyleKey;
    std::wstring folderResizeGrip;
    static constexpr UINT_PTR FolderResizeTimer=113;
    static constexpr UINT_PTR FolderStyleTimer=114;
    void ShowFolderResizeGrip(std::wstring const &);
    void PaintFolderResizeGrip(struct NativePaint &,NativeFolderCover::Layout<D2D1_RECT_F> const &);
    void PaintFolderMember(struct NativePaint &,Tile const &,D2D1_RECT_F,std::wstring const &scheme);
    bool FolderResizeInput(UINT,WPARAM,LPARAM);
    void SnapFolderResize(float,float);
    void PaintFolderResizePreview(bool animate);
    D2D1_RECT_F FolderResizeAllocated() const;
    NativeFolderCover::Layout<D2D1_RECT_F> PreviewFolderCover(Tile const &,D2D1_RECT_F);
    bool FolderResizeOwns(std::wstring const &) const;
    bool MonitorCoveredByFullscreen() const;
    void RequestFolderStyle(JsonObject const &,Tile const &);
    void EndFolderStyleMotion();
    void EndFolderResize(bool save);
    void ValidateFolderResize();
    void ResetFolderMorph();
    void PaintIcon(ID2D1DeviceContext *,Tile const &,D2D1_RECT_F);
    void PaintShellIcon(ID2D1DeviceContext *,Tile const &,D2D1_RECT_F,float opacity=1);
    std::shared_ptr<NativeFolderAvoidance> folderAvoidance;
    bool folderPreviewActive=false,folderPreviewCommitted=false;long long folderPreviewRevision=0;std::vector<std::wstring> folderPreviewOrder;std::set<std::wstring> folderPreviewKeys;std::wstring folderPreviewStamp;
    void ResetFolderAvoidance();bool PreviewFolderDrag(JsonObject const &,float,float);int FolderDropIndex(JsonObject const &,float,float);
    ShapeVisual dropVisual{nullptr};
    bool dropGuidePlacement=false;
    std::wstring dropStamp;
    bool dropGuideVisible=false;
    NativeDesktopPlacement::Pointer dropPointer;
    JsonObject dropGuideDrag{nullptr};
    void DropPreview(JsonObject const *drag=nullptr,float x=0,float y=0,bool valid=false,bool forecast=true);
    void HideDropGuide(bool immediate=false);
    void RecheckDropGuide();
    void TrackDropPointer(float x,float y);
    struct DropFootprint {D2D1_RECT_F bounds;float radius;};
    DropFootprint DropShape(Tile const *,Board const &,Place const &);
    ContainerVisual dropSettle{nullptr};
    std::set<std::wstring> dropSettleKeys;
    std::wstring dropSettlePage;
    uint64_t dropSettleSerial=0;
    ULONGLONG dropSettleEnd=0;
    bool dropSettleResolved=false;
    bool DropMotionOwns(std::wstring const &) const;
    uint64_t StartDropMotion(JsonObject const &,std::vector<Place> const &,float,float);
    bool ClearDropMotion(bool restore=false);
    bool ReturnsToDropOrigin(JsonObject const &,std::span<const Place>) const;
    void FinishDropMotion(uint64_t,bool);
    void TickDropMotion();
    std::wstring dropPlanStamp;
    std::vector<Place> dropPlanPlaces;
    std::vector<Place> DropPlaces(JsonObject const &drag,float x,float y,bool forecast=true);
    float dpi = 96, width = 1000, height = 700;
    D2D1_RECT_F panelRect{}, contentRect{};
    int panelPixelWidth = 0, panelPixelHeight = 0, rootPixelWidth = 0, rootPixelHeight = 0;
    size_t estimatedSurfaceBytes = 0;
    Windows::UI::Composition::Desktop::DesktopWindowTarget target{nullptr};
    ContainerVisual root{nullptr},pageLayer{nullptr};
    ContainerVisual outgoingPage{nullptr};size_t outgoingPageBytes=0;
    std::wstring presentedPage;int presentedPageIndex=-1;
    void ResetPageMotion();void SyncPageMotion();void StartPageTransition(int direction,bool stationary);
    SpriteVisual desktop{nullptr}, scrim{nullptr}, panel{nullptr},surfaceVeil{nullptr},refreshVeil{nullptr};
    NativeDesktopRefresh::Motion refreshMotion;
    std::shared_ptr<NativeHoverVisual> interactionHover;
    std::shared_ptr<NativeFileSelectionScene> fileSelection;
    D2D1_POINT_2F filePointerPoint{};bool filePointerKnown=false;
    bool RetainedFileSelection()const;
    void SyncFileSelectionScene();void ClearFileSelectionScene();
    void SyncInteraction(float x,float y,bool leave=false);
    std::map<std::wstring,NativeCardTitle> mediaTitles;void ClearMediaTitles();void SyncMediaTitles();size_t AdditionalSurfaceBytes()const;bool MediaKey(UINT);bool MediaPointer(UINT,float,float);
    std::wstring mediaSeekKey,mediaSeekSession,mediaSeekTrack;double mediaSeekValue=0;int mediaControlFocus=0;uint64_t mediaSeekEpoch=0;
    std::map<std::wstring,NativeSliderVisual> mediaSliders,encoSliders;
    std::wstring encoVolumeKey,encoVolumeDevice;double encoVolumeValue=0;bool encoVolumeFocus=false;ULONGLONG encoKeyAt=0;
    bool EncoKey(UINT);
    void SyncEncoSliders();void ClearEncoSliders();bool EncoPointer(UINT,float,float);void EncoVolumeSend(std::wstring const &,std::wstring const &,double=0);
    void CancelMediaSeek();bool MediaSeekCurrent();
    void SyncMediaSliders();void ClearMediaSliders(){CancelMediaSeek();for(auto &[_,slider]:mediaSliders)slider.Release();mediaSliders.clear();}
    void MediaSend(std::wstring const &,std::wstring const &,double=0,std::wstring const &session=L"",std::wstring const &track=L"");
    std::unique_ptr<NativePopup> fileDropHint;std::wstring fileDropHintText;DWORD fileDropHintEffect=0;
    std::unique_ptr<NativePopup> fileTooltip;std::wstring fileHoverKey,fileHoverIdentity;uint64_t fileHoverEpoch=0;bool fileHoverWaiting=false;int fileHoverIndex=-1;
    BOOL (WINAPI *fileHoverCursor)(LPPOINT)=GetCursorPos; // Real pointer by default; owned input provider in private checks.
    com_ptr<IDWriteTextLayout> handoffHoverLayout;std::vector<std::pair<uint32_t,int>> handoffHoverMarkers;std::wstring handoffHoverKey;D2D1_RECT_F handoffHoverBounds{};
    std::map<std::wstring,std::wstring> bilibiliViews;std::map<std::wstring,std::array<D2D1_RECT_F,2>> bilibiliTabs;void BilibiliClick(Tile const &,float,float,float,float);bool BilibiliKey(UINT);
    std::map<std::wstring,NativeBiliCardState> bilibiliStates;
    NativeCardContentMotion cardContentMotion;
    static constexpr UINT_PTR BilibiliRotateTimer=144;
    void ChangeBilibili(Tile const &,std::function<void()>);void ChangeCardContent(Tile const &,std::function<void()>);
    void ResetCardContentMotion(bool repaint=false);bool KeepCardContentMotion();
    void ScheduleBilibiliRotation();void TickBilibiliRotation();
    bool BilibiliWheel(Tile const &,int);
    std::wstring handoffPressKey,handoffPressAction;bool HandoffPointer(UINT,float,float);
    static constexpr UINT StartSearchBlurMessage=WM_APP+189;
    HWND startSearchHost=nullptr,startSearchEdit=nullptr;HFONT startSearchFont=nullptr;int startSearchFontPixels=0;
    std::map<std::wstring,std::wstring> startSearchDrafts;
    std::wstring startSearchKey,startSearchPage,startSearchBefore;
    bool startSearchComposing=false,startSearchDeferredBlur=false,startSearchDark=false;uint64_t startSearchGeneration=0;
    std::wstring StartSearchText(std::wstring const&)const;void RememberStartSearch();
    void BeginStartSearch(std::wstring);void EndStartSearch(bool cancel=false,bool restoreFocus=false);
    HWND searchPopup=nullptr;
    std::shared_ptr<CardResultSurface> resultSurface;
    std::vector<std::wstring> resultIcons;
    int searchLine=1,searchVisible=0,searchIndex=0,searchOffset=0,searchPressed=-1;
    bool searchAwaitEnter=false,searchBusy=false,searchScheduled=false;
    std::shared_ptr<int> searchLife;
    std::wstring searchQuery,searchTicket,searchStatus;
    std::vector<std::pair<std::wstring,std::wstring>> searchRows;
    static LRESULT CALLBACK CardResultsProc(HWND,UINT,WPARAM,LPARAM);
    void QueueCardResults();void ShowCardResults();void NavigateCardResults(int);void RequestCardResults(std::wstring);
    void SyncStartSearch();void SubmitStartSearch();bool StartSearchPointer(float,float);
    static LRESULT CALLBACK StartSearchHostProc(HWND,UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK StartSearchEditProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);

    int HandoffAttachmentHit(Tile const &,float,float);
    std::map<std::wstring,int> honorServicePages,honorServiceFocus;bool HonorContext(POINT);void HonorPage(Tile const &,int);bool HonorKey(UINT);
    std::map<std::wstring,std::wstring> weiboFocus;bool WeiboKey(UINT);
    void FileHover(float x,float y);void HideFileHover(bool releaseLayout=false);void ShowFileHover();
    void ValidateFileHover();
    void FileHoverInfo(std::wstring const &,uint64_t,int,std::wstring const &,JsonObject const &);
    void ShowFileDropHint(POINTL point,DWORD effect,std::wstring text);void HideFileDropHint();
    CompositionDrawingSurface desktopSurface{nullptr}, panelSurface{nullptr};
    CompositionScopedBatch batch{nullptr};
    winrt::event_token batchToken{};
    Window(App &owner, std::wstring board) : app(owner), boardId(std::move(board))
    {
    }
    ~Window();
    void Create(int index);
    void Initialize();
    void Layout();
    bool ProjectionReady();
    POINT rootPixelOrigin{};
    SIZE RootSurfacePixels(POINT *origin=nullptr);
    RECT RootDirtyPixels(D2D1_RECT_F bounds) const;
    RECT ToRootRaster(RECT pixels) const;
    bool EnsureRootSurface(SIZE extent,POINT origin);
    void Draw(bool rootChanged = true);
    ID2D1SolidColorBrush *ColorBrush(ID2D1DeviceContext *context, D2D1_COLOR_F color);
    void DragPreview(bool outside);
    bool FolderDropOpen()const{return !folderId.empty()&&!closing&&!dragOutPreview;}
    Tile const *DropTarget(float x,float y);
    std::wstring DropFolder(JsonObject const &drag,float x,float y);
    bool CanDrop(JsonObject const &drag,float x,float y,bool forecast=true);
    void DrawSurface(CompositionDrawingSurface surface, bool folder, RECT const *dirty=nullptr);
    void DrawIfChanged(CompositionDrawingSurface surface, bool folder);
    void PaintTile(ID2D1DeviceContext *context, Tile const &tile, D2D1_RECT_F rect, int index,bool inFolder=false,bool detached=false,DragTileAppearance const *drag=nullptr);
    void PaintSurfaceSelection(ID2D1DeviceContext *,Tile const &,NativeInteractionRegion const &);
    void PaintCard(ID2D1DeviceContext *context, Tile const &tile, D2D1_RECT_F rect,NativeCardRenderPurpose purpose=NativeCardRenderPurpose::Desktop);
    void PaintCardContent(ID2D1DeviceContext *context, Tile const &tile, D2D1_RECT_F rect,NativeCardRenderPurpose purpose);
    void CardAction(std::wstring const &key, std::wstring const &kind, int index=0);
    void ConfirmBilibiliLogout(JsonObject const &,std::wstring const &key);
    UINT countdownDay=0;
    void UpdateCardClock();
    void SyncDesktopVisibility(bool shown,bool force=false);
    std::unique_ptr<struct NativeResourceFrame> resourceFrame;
    NativeResourceFrame *collectingResources=nullptr;
    bool cardPaintFailed=false;
    void RefreshResourceCards();
    struct {
        std::array<WORD,5> local{};
        long long root=-1;
        float dpi{};
    } minutePaint;
    void PaintReadyCards(bool resources,std::wstring const &filter,SYSTEMTIME const *tick);
    void DrawCards(bool resources,std::wstring const &filter=L"",SYSTEMTIME const *tick=nullptr);
    bool registering=false, registerAgain=false, frameReported=false;
    int registerAttempts=0;
    void Register(bool reset=true);
    void VerifyDesktopFrame();
    void TextDraw(ID2D1DeviceContext *context, std::wstring const &text, D2D1_RECT_F rect, float size,
                  D2D1_COLOR_F color, bool center = false);
    std::vector<Tile> const &Tiles();
    Tile const *Find(std::wstring const &key);
    D2D1_RECT_F Bounds(std::wstring const &key);
    bool GroupedFolder()const{return folderGroupLayout.active;}
    D2D1_RECT_F FolderMemberBounds(int index)const{return GroupedFolder()?folderGroupLayout.Bounds(index,scrollRow):FolderCellBounds(contentRect,columns,scrollRow,index);}
    std::pair<int,int> FolderMemberVisibleRange(int count)const{return GroupedFolder()?folderGroupLayout.Visible(scrollRow):FolderVisibleRange(count,columns,scrollRow,folderVisibleRows);}
    D2D1_RECT_F RootBounds(std::wstring const &key);
    D2D1_RECT_F RootSurfaceBounds(std::wstring const &key);
    Tile const *DropContainerTarget(JsonObject const &,float x,float y);
    Tile const *DropCardFusionTarget(JsonObject const &,float x,float y);
    float FolderOpenRadius()const{return NativeCardGeometry::Corner;}
    D2D1_RECT_F CardBounds(std::wstring const &key);
    std::wstring Hit(float x, float y);
    void Apply();
    void Select(std::wstring const &key, bool control = false, bool extend = false);
    void Focus(std::wstring const &key);
    void Activate(std::wstring const &key);
    void OpenFolder(std::wstring const &key);
    void OpenFolderContents(std::wstring const &key);
    void CloseFolder(bool immediate = false);
    void Animate(bool close);
    void AnimationDone(int generation);
    void Key(UINT key);
    void RefreshDesktop();
    void PlayRefreshFeedback();void LegacyRefreshFeedback();void ResetRefreshFeedback(bool releaseVeil=false);
    void Scroll(int delta);
    void Menu(POINT screen);
    static LRESULT CALLBACK RenameHostProc(HWND,UINT,WPARAM,LPARAM);
    NativeFolderCover::Layout<D2D1_RECT_F> CoverLayout(Tile const &,D2D1_RECT_F,int columns=0,int rows=0);
    D2D1_RECT_F NameBounds(Tile const &,D2D1_RECT_F,bool,float unit=1);
    Tile const *RenameItem();
    D2D1_RECT_F RenameBounds();
    void Rename(std::wstring key=L"");
    void ResizeRename();
    bool marquee=false,marqueeControl=false;
    std::set<std::wstring> marqueeBase;
    ShapeVisual marqueeVisual{nullptr};
    void MarqueePreview(float x=0,float y=0);
    std::wstring renameOriginal;
    void SaveRename();
    void EndRename();
    void MoveTo(std::wstring const &destination, bool out = false);
    void BeginDrag(std::wstring const &key);
    JsonObject DragPayload(std::wstring const &key);
    std::vector<std::wstring> DragFiles(JsonObject const &payload);
    void Drop(JsonObject const &drag, POINTL point, DWORD *effects, DWORD keys=0,DWORD offered=DROPEFFECT_COPY|DROPEFFECT_MOVE);
    std::optional<std::wstring> ExternalDropFolder(float x,float y);
    void CommitDrop(JsonObject const &request,JsonObject const &drag,bool leaving,uint64_t settleSerial=0);
    bool AcceptDrag(JsonObject const &drag);
    void RequestIcons();
    void ReceiveIcons(JsonObject const &result);
    void ClearIcons();
    void ReleaseSurfaces(bool force=false,bool preserveGridBars=false);
    bool surfaceReleasePending=false;
    bool displayChangePending=false,dpiChangePending=false,applyingDisplayChange=false;
    RECT pendingDpiRect{};
    void QueueDisplayChange(RECT const *dpiRect=nullptr);
    bool RepeatDesktopSize(WPARAM kind,LPARAM extent,UINT currentDpi) const;
    void RefreshDisplay();
    void Snapshot(std::wstring const &phase);
    void NotifyFocus();
    void NotifySelection();
    bool IsOnscreen(std::wstring const &key);
    void CancelBenchmark();
    LRESULT Message(UINT message, WPARAM w, LPARAM l);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM w, LPARAM l);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data);
};
struct DesktopCutFeedback {
    DWORD sequence=0,token=0;
    uint64_t cancelGeneration=0;
    std::set<std::wstring> keys;

    static std::set<std::wstring> FileKeys(JsonArray const &items){
        std::set<std::wstring> files;
        for(auto const &item:items){
            std::wstring key(item.GetString());
            if(key.starts_with(L"item:"))files.insert(std::move(key));
        }
        return files;
    }
    static bool Matches(DWORD requested,DWORD current,DWORD issuedToken=0,DWORD clipboardToken=0){
        return requested&&current&&(requested==current||(issuedToken&&issuedToken==clipboardToken));
    }
    bool Accepts(DWORD requested,DWORD current,uint64_t generation,DWORD issuedToken=0,DWORD clipboardToken=0)const{
        return generation==cancelGeneration&&Matches(requested,current,issuedToken,clipboardToken);
    }
    static DWORD ReadToken(){
        static UINT const format=RegisterClipboardFormatW(L"MagicCommunity.DesktopCutToken");
        if(!format||!IsClipboardFormatAvailable(format)||!OpenClipboard(nullptr))return 0;
        struct ClipboardScope {~ClipboardScope(){CloseClipboard();}} clipboard;
        auto memory=GetClipboardData(format);
        if(!memory||GlobalSize(memory)<sizeof(DWORD))return 0;
        auto value=static_cast<DWORD const*>(GlobalLock(memory));
        if(!value)return 0;
        auto token=*value;GlobalUnlock(memory);
        return token;
    }
    float IconOpacity(std::wstring const &key)const{return keys.contains(key)?.50f:1.f;}
};

struct App
{
    ~App();
    std::unique_ptr<TrialDragImage> const *dragImage=nullptr;
    Model model;
    bool stageDesktopHidden=false;
    std::wstring activeDragLease,lastPacketKind;
    JsonObject pendingShellData{nullptr};
    std::deque<std::unique_ptr<std::string>> deferredRenderPackets;size_t deferredRenderBytes=0;
    bool shutdownRequested=false,deviceRecoveryPending=false;
    void QueueRenderWork(){if(NativeRenderScope::busy)NativeRenderScope::needsDrain=true;else if(relay)PostMessageW(relay,DeferredRenderPackets,0,0);}
    Graphics graphics;
    NativeHonorBitmapCache honor;
    NativeStartIconCache startIcons;
    std::shared_ptr<Preview70Icons> usageIcons;
    std::map<std::wstring,Icon> handoffImages;std::map<std::wstring,std::wstring> handoffImageKeys;uint64_t handoffImageAge=0;
    Icon userAvatar;std::wstring userAvatarPng;uint64_t userAvatarVersion=0;
    Icon bilibiliLogo;bool bilibiliLogoTried=false;
    std::map<std::wstring,Icon> bilibiliIcons;std::map<std::wstring,winrt::hstring> bilibiliPng;
    std::map<std::wstring,Icon> honorServiceIcons;std::map<std::wstring,std::wstring> honorServicePng;
    com_ptr<ID2D1Bitmap1> clipboardBitmap;
    com_ptr<ID2D1Bitmap1> mediaArtwork;
    hstring mediaArtworkEncoded;std::wstring mediaArtworkIdentity;
    size_t mediaArtworkBytes=0,mediaOpticsBytes=0;double mediaArtworkLuma=-1;unsigned mediaOpticsPrepared=0;
    std::array<com_ptr<ID2D1Bitmap1>,3> mediaOptics;
    std::optional<uint64_t> pendingMusicChoices;
    std::vector<BYTE> clipboardImageBytes;
    DesktopCutFeedback cutFeedback;
    void ApplyCutReply(JsonObject const &,JsonArray const &,uint64_t generation);
    void SetCutFeedback(DWORD sequence,std::set<std::wstring> keys={},DWORD token=0);
    void CancelCutFeedback(){++cutFeedback.cancelGeneration;SetCutFeedback(0);}
    PipeClient pipe;
    HWND relay = nullptr;
    std::vector<HPOWERNOTIFY> powerNotifications;
    void SubscribePower();void RefreshRenderPolicy();
    bool powerPolicyPending=false;
    bool CheckPowerStatus();
    void QueuePowerPolicy(){
        if(!std::exchange(powerPolicyPending,true))QueueRenderWork();
    }
    bool glassEnvironmentPending=false;
    void CheckGlassEnvironment(){
        if(graphics.liquid.enabled&&!glassEnvironmentPending){glassEnvironmentPending=true;QueueRenderWork();}
    }
    DWORD parent = 0;
    HANDLE parentHandle = nullptr;
    int cycles = 0, tick = 0, popupCycles = 0;
    bool allDisplays = false, started = false, graphicsReady=false, stopping = false, operationErrorVisible=false;
    long long nextId = 0, inputEpoch=0;
    unsigned long long waitWakes=0;std::map<UINT,unsigned long long> messageCounts;std::map<std::wstring,unsigned long long> packetCounts;
    void CountMessage(UINT id){auto found=messageCounts.find(id);if(found!=messageCounts.end())++found->second;else if(messageCounts.size()<64)messageCounts.emplace(id,1);}
    std::vector<std::unique_ptr<Window>> windows;
    std::shared_ptr<ProviderState> pendingFolderDesktop;
    std::wstring pendingFolderKey,pendingFolderPage;
    long long pendingFolderWorkspace=0;
    HWND pendingFolderForeground=nullptr;
    DWORD pendingFolderForegroundPid=0;
    unsigned windowDispatchDepth=0;
    bool folderHostDrainPending=false,mutatingFolderHosts=false;
    void OpenFolderHost(Window &,std::wstring const &);
    void FlushFolderHosts(BOOL (WINAPI *activate)(HWND)=SetForegroundWindow,bool observePointer=true,HWND (WINAPI *foreground)()=GetForegroundWindow);
    void CloseFolderHosts();
    std::unique_ptr<NativePopup> popup, aiWebPopup;
    std::unique_ptr<NativeCardLifecycle> cardLifecycle;uint64_t cardLifecycleGeneration=0;
    uint64_t PrepareCardAdd(NativePopup &);uint64_t PrepareCardRemove(Window &,Tile const &);
    uint64_t PrepareFolderDissolve(Window &,Tile const &);
    void CardLifecycleReply(JsonObject const &);void CardLifecycleSnapshot();
    void CancelCardLifecycle(bool repaint=true);void InvalidateCardLifecycle(Window const &);void ValidateCardLifecycle(Window const &);
    bool CardLifecycleRunning(uint64_t)const;size_t CardLifecycleBytes()const;
    static constexpr UINT_PTR CardLifecycleTimer=0x4c43;
    static constexpr UINT CardLifecycleComplete=WM_APP+170;
    static constexpr UINT_PTR RetiringPopupTimer=77;
    std::vector<std::unique_ptr<NativePopup>> retiringPopups; // At most one noninteractive closing panel.
    void RetirePopup(std::wstring const &nextKind);void ClearRetiringPopups();
    std::unique_ptr<NativeShell> shell;
    std::unique_ptr<NativeRecovery> recovery;
    std::unique_ptr<class NativeDesktopCorners> desktopCorners;
    std::unique_ptr<NativeMenus> menus;
    std::map<long long, std::function<void(JsonObject const &)>> callbacks;
    ULONGLONG nextQueueReport=0,nextBusyNotice=0;
    static PipeClient::Priority RequestPriority(std::wstring const &op,JsonObject const &request)
    {
        using Priority=PipeClient::Priority;
        if(op==L"register"||op==L"shell-ready"||op==L"finishOutbound"||op==L"popup-result"||
           op==L"popup-shown"||op==L"resource-report"||(op==L"context-menu"&&Str(request,L"action")==L"dismiss"))
            return Priority::Protocol;
        if(op==L"telemetry"||op==L"icons"||op==L"shell-icons"||op==L"popup-icons"||op==L"recovery-icons"||
           op==L"file-info"||op==L"handoff-info"||op==L"dock-media-artwork"||op==L"user-avatar-refresh")
            return Priority::Background;
        if(op==L"shell-command"&&request.HasKey(L"command")&&Str(request.GetNamedObject(L"command"),L"verb")==L"jump-prefetch")
            return Priority::Background;
        return Priority::Action;
    }
    bool Request(JsonObject request,std::function<void(JsonObject const &)> callback={})
    {
        long long id=++nextId;
        Put(request,L"id",static_cast<double>(id));
        Put(request,L"session",model.session);
        Put(request,L"revision",static_cast<double>(model.revision));
        auto op=Str(request,L"op");
        auto action=Str(request,L"action");
        if(model.desktopRuntime&&((op==L"clipboard"&&(action==L"cut"||action==L"paste"))||op==L"menu"||
           (op==L"context-menu"&&(action==L"invoke"||action==L"native-track"||action==L"native")))){
            auto keys=request.GetNamedArray(L"keys",JsonArray{});
            auto generation=cutFeedback.cancelGeneration;
            callback=[this,keys,generation,next=std::move(callback)](JsonObject const &reply){
                ApplyCutReply(reply,keys,generation);
                if(next)next(reply);
            };
        }
        auto priority=RequestPriority(op,request);
        auto result=pipe.Send(request,priority);
        if(result==PipeClient::SendResult::Queued){
            if(callback)callbacks.emplace(id,std::move(callback));
            return true;
        }

        const bool busy=result==PipeClient::SendResult::Busy;
        auto now=GetTickCount64();
        if(busy&&op!=L"telemetry"&&now>=nextQueueReport){
            nextQueueReport=now+2000;
            JsonObject detail;Put(detail,L"operation",op);
            RecordLocal(L"ipc-backpressure",detail);
        }
        bool notice=result!=PipeClient::SendResult::Closed&&priority==PipeClient::Priority::Action&&now>=nextBusyNotice;
        if(notice)nextBusyNotice=now+2000;
        if(!callback&&!notice)return false;

        JsonObject reply;
        Put(reply,L"id",static_cast<double>(id));
        reply.Insert(L"ok",JsonValue::CreateBooleanValue(false));
        reply.Insert(L"background",JsonValue::CreateBooleanValue(!notice));
        Put(reply,L"error",std::wstring(busy?L"桌面服务正在处理其他操作，请稍后重试。":
            result==PipeClient::SendResult::Oversize?L"操作数据过大，未能提交。":L"桌面连接已结束。"));
        if(relay){
            auto packet=std::make_unique<std::string>(to_string(reply.Stringify()));
            if(PostMessageW(relay,PacketMessage,0,reinterpret_cast<LPARAM>(packet.get()))){
                packet.release();
                if(callback)callbacks.emplace(id,std::move(callback));
                return false;
            }
        }
        if(callback)callback(reply);
        return false;
    }
    void RecordLocal(std::wstring const &phase,JsonObject const &detail)
    {
        if (!model.fixtureRoot.empty())
        {
            JsonObject record;
            SYSTEMTIME now{};GetSystemTime(&now);wchar_t at[32]{};
            swprintf_s(at,L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds);
            Put(record,L"at",std::wstring(at));
            Put(record, L"phase", phase);
            record.Insert(L"detail", detail);
            auto bytes = to_string(record.Stringify()) + "\n";
            HANDLE file = CreateFileW((model.fixtureRoot + L"\\native-renderer.jsonl").c_str(),
                                      FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                DWORD written = 0;
                WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
                CloseHandle(file);
            }
        }
    }
    void Telemetry(std::wstring const &phase,JsonObject const &detail=JsonObject{})
    {
        RecordLocal(phase,detail);
        JsonObject request;
        Put(request, L"op", std::wstring(L"telemetry"));
        Put(request, L"phase", phase);
        request.Insert(L"detail", detail);
        Request(request);
    }
    void Packet(std::string const &bytes);
    void StartWindows();
    void BenchmarkTick();
    void PopupBenchmarkTick();
    void PopupSnapshot(std::wstring const &phase);
    void Shutdown();
    void Recover();
    static LRESULT CALLBACK RelayProc(HWND hwnd, UINT message, WPARAM w, LPARAM l);
};
inline bool Inside(D2D1_RECT_F rect, float x, float y)
{
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}
inline Window *Live(std::shared_ptr<ProviderState> const &state)
{
    return state && state->alive && IsWindow(state->hwnd)
               ? reinterpret_cast<Window *>(GetWindowLongPtrW(state->hwnd, GWLP_USERDATA))
               : nullptr;
}
IRawElementProviderSimple *MakeProvider(std::shared_ptr<ProviderState> const &,
                                        std::wstring const &key = L"");
void InstallDrop(Window &window);
void RemoveDrop(Window &window);
using NativeOleLoop=HRESULT(STDAPICALLTYPE *)(IDataObject *,IDropSource *,DWORD,DWORD *);
void OleDrag(Window &window,JsonObject const &payload,std::vector<std::wstring> const &files,NativeOleLoop loop=DoDragDrop,BOOL (WINAPI *cursor)(LPPOINT)=GetCursorPos);
