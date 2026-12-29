#pragma once
#include "native-clock-contrast.h"
#include "native-folder-style-icons.h"
#include "native-folder-sort.h"
#include "native-folder-address.h"
// Compact, GPU-drawn menu; every Shell verb remains in the bounded STA worker.
// One shared popup is used only while a menu is visible. No shell extensions in
// the renderer.
inline void NativePopup::BuildContextRows() {
  rows.clear();contextQuick.clear();auto values=Data().GetNamedArray(L"rows");
  auto layout=NativeContextLayout::Arrange(NativeContextStyle::Items(values),ContextChildView(),Str(Data(),L"menuStyle")==L"toolbar",width,height,contextColumnWidth>0?contextColumnWidth:width,contextColumns>1);
  contextQuick=layout.quick;contextTotal=0;
  for(UINT i=0;i<values.Size()&&i<256;++i){auto v=values.GetAt(i).GetObject();PopupRow row;
    row.id=row.key=Str(v,L"id");row.label=Str(v,L"label");row.detail=Str(v,L"detail");row.control=Str(v,L"control");row.enabled=Bool(v,L"enabled",true)&&row.control!=L"separator"&&row.control!=L"header";
    row.active=Bool(v,L"checked");row.dimmed=Bool(v,L"dimmed");row.value=Num(v,L"previewColumns");
    auto access=Str(v,L"mnemonic");
    row.mnemonic=access.size()==1?access.front():0;
    row.action=L"context";auto r=layout.rows[i];
    contextTotal=std::max(contextTotal,r.bottom-NativeContextLayout::Padding);
    row.rect={r.left,r.top-contextScroll,r.right,r.bottom-contextScroll};
    float inset=contextVertical?NativeContextLayout::Padding:6.f;
    row.offscreen=row.rect.bottom<=inset||row.rect.top>=height-inset;
    rows.push_back(std::move(row));
    auto png=Str(v,L"icon");if(png.starts_with(L"data:image/png;base64,")&&!appearanceIcons.values.contains(rows.back().id))appearanceIcons.Load(app.graphics,rows.back().id,png.substr(22));
  }
  if(!contextExpanded.empty()&&std::none_of(rows.begin(),rows.end(),[&](auto const&r){return r.id==contextExpanded;}))contextExpanded.clear();
}
inline void NativePopup::PaintContext(ID2D1DeviceContext *c) {
  NativePaint p(c,app.graphics,dark);auto &t=p.theme;float radius=MaterialRadius();
  if(!NativeLowPower(app.model))p.PanelShadow(MaterialBounds(),radius);
  p.Material(MaterialBounds(),NativeMaterial::Menu,Glass(),radius);
  float inset=contextVertical?NativeContextLayout::Padding:6.f;
  c->PushAxisAlignedClip({6,inset,width-(contextVertical?12.f:6.f),height-inset},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  for(int i=0;i<static_cast<int>(rows.size());++i){auto const &row=rows[i];if(row.offscreen)continue;auto rect=row.rect;
    if(row.control==L"separator"){p.Line(rect.left+10,(rect.top+rect.bottom)/2,rect.right-10,(rect.top+rect.bottom)/2,t.Edge(),.5f);continue;}
    bool quick=i<static_cast<int>(contextQuick.size())&&contextQuick[i],expanded=row.id==contextExpanded;
    if(row.enabled&&(expanded||hover<0&&contextExpanded.empty()&&i==focus||i==hover&&(materialPreview||!popupRoot)))p.Fill(rect,NativeContextStyle::Hover(dark),NativeContextLayout::ItemRadius);
    auto ink=!row.enabled||row.dimmed?t.MaterialMuted():row.control==L"danger"?t.Danger():t.Ink();
    auto label=row.label;auto tab=label.find(L'\t');auto shortcut=tab==label.npos?L"":label.substr(tab+1);if(tab!=label.npos)label.resize(tab);
    if(row.control==L"header"){p.Text(label,{rect.left+10,rect.top,rect.right-10,rect.bottom},NativePanelType::Caption,t.MaterialMuted(),500);continue;}
    float cy=(rect.top+rect.bottom)/2,cx=(rect.left+rect.right)/2;
    if(row.control==L"folder-style"){
        if(row.active)p.Fill(rect,NativeContextStyle::Hover(dark),NativeContextLayout::ItemRadius);
        float y=rect.top+5,side=23;
        if(row.id==L"cover:app-drawer"&&row.value>=4){
            int lanes=std::min(3,static_cast<int>(row.value)/2);side=lanes==2?17.f:15.f;y+=3;
            float start=cx-(lanes*side+(lanes-1)*2)/2;
            for(int lane=0;lane<lanes;++lane){float x=start+lane*(side+2);NativeFolderStyleIcons::Draw(p,row.id,{x,y,x+side,y+side},ink);}
        }else NativeFolderStyleIcons::Draw(p,row.id,{cx-side/2,y,cx+side/2,y+side},ink);
        p.Text(label,{rect.left+1,rect.top+28,rect.right-1,rect.bottom},NativePanelType::Caption,ink,row.active?600:400,DWRITE_TEXT_ALIGNMENT_CENTER);
        continue;
    }
    D2D1_RECT_F box=quick?D2D1::RectF(cx-8,rect.top+7,cx+8,rect.top+23):D2D1::RectF(rect.left+10,cy-8,rect.left+26,cy+8);
    auto glyph=NativeContextStyle::Icon(row.id,row.detail);bool radio=row.control==L"radio",drawn=radio||(!glyph.empty()&&NativeLucide::Draw(app.graphics,c,glyph,box,ink));
    if(!drawn&&contextIcon)drawn=contextIcon(c,row.id,box);
    if(!drawn)drawn=appearanceIcons.Draw(c,row.id,box);
    if(!drawn)p.Icon(L"app-window",box,ink);
    if(quick){p.Text(NativeContextStyle::ActionLabel(label),{rect.left+3,rect.top+25,rect.right-3,rect.top+40},NativePanelType::Caption,ink,400,DWRITE_TEXT_ALIGNMENT_CENTER);p.Text(NativeContextStyle::ShortcutLabel(row.detail),{rect.left+3,rect.top+40,rect.right-3,rect.bottom-1},NativePanelType::Caption,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_CENTER);continue;}
    float trailing=(row.control==L"submenu"||row.active)?30.f:10.f,shortcutWidth=shortcut.empty()?0.f:std::min((rect.right-rect.left)*.4f,NativeContextStyle::TextWidth(app.graphics,shortcut,NativePanelType::Caption));
    p.Text(label,{rect.left+(radio?12.f:38.f),rect.top,rect.right-trailing-shortcutWidth-(shortcut.empty()?0:8),rect.bottom},NativePanelType::Body,ink,row.active?600:400);
    if(!shortcut.empty())p.Text(shortcut,{rect.right-trailing-shortcutWidth,rect.top,rect.right-trailing,rect.bottom},NativePanelType::Caption,t.MaterialMuted(),400,DWRITE_TEXT_ALIGNMENT_TRAILING);
    if(row.control==L"submenu")p.Icon(expanded?L"down":L"right",{rect.right-24,cy-8,rect.right-8,cy+8},t.MaterialMuted());
    else if(row.active)p.Icon(L"check",{rect.right-24,cy-8,rect.right-8,cy+8},t.Accent());
  }
  c->PopAxisAlignedClip();
  if(ContextOverflows()){
      float view=ContextViewport(),thumb=std::min(view,std::max(24.f,view*view/contextTotal));
      float y=inset+(view-thumb)*contextScroll/(contextTotal-view);
      p.Fill({width-9,y,width-6,y+thumb},t.Gray(600,contextScrollbarHover?.65f:.42f),1.5f);
  }
}
struct NativeDesktopMenu : std::enable_shared_from_this<NativeDesktopMenu> {
  static bool CanExpandFolder(Tile const &tile, bool onDesktop) {
    return tile.folder.empty() && !tile.card && !tile.isVirtual &&
           (tile.isFolder || (onDesktop && tile.target.size() > 4 &&
              _wcsicmp(tile.target.c_str() + tile.target.size() - 4, L".lnk") == 0));
  }
  App &app;
  HWND owner;
  std::wstring recycleDockKey,recycleMonitor;
  HWND recycleWindow=nullptr;
  std::function<bool()> recycleAlive;
  std::function<void()> recycleClosed;
  std::function<void(std::wstring const&)> recycleModule;
  bool recycleSelection=false;
  bool RecycleBin() const {return !recycleDockKey.empty()||recycleSelection;}
  void FinishDock(){if(recycleClosed){auto closed=std::move(recycleClosed);closed();}}
  std::wstring board, folder, requestId, automatic, deletablePage;
  bool permanentDelete=false;
  POINT point;
  POINT cell{};
  JsonArray keys{};
  JsonArray recycleControls{};
  JsonArray rootEntries{}, entries{}, moreEntries{};
  bool optimized=false,fullLoading=false,prefetchPending=false;
  JsonObject readyFull{nullptr};
  struct PreparedChild {JsonObject reply{nullptr};std::vector<std::function<void(JsonObject const&)>> readers;};
  std::map<std::vector<int>,PreparedChild> preparedChildren;
  size_t preparingChildren=0;
  unsigned long long childGeneration=0;
  long long fullNavigation=0;
  std::vector<int> path;
  std::vector<std::pair<JsonArray, std::vector<int>>> parents;
  std::vector<std::pair<JsonArray,std::vector<int>>> levels;
  std::map<std::wstring, JsonObject> shellEntries;
  std::map<std::wstring, std::wstring> destinations;
  bool live = true, physical = false, missingReference = false;
  long long entrySerial = 0, navigation = 0, layoutRevision=0;
  uint64_t shownMenuGeneration=0;
  std::optional<NativeFolderSort::Snapshot> folderSort;
  NativeDesktopMenu(Window &w, POINT p)
      : app(w.app), owner(w.hwnd), board(w.boardId), folder(w.folderId), point(p) {
    POINT client=p;ScreenToClient(w.hwnd,&client);auto b=app.model.Find(board);
    if(b)cell={NativeDesktopPlacement::ContainingCell(client.x,w.dpi,b->originX,b->stepX,b->gridColumns),NativeDesktopPlacement::ContainingCell(client.y,w.dpi,b->originY,b->stepY,b->gridRows)};
    requestId=NewRequestId();layoutRevision=app.model.revision;
    for (auto const &key : w.selected)
      keys.Append(::Text(key));
    if(keys.Size()==1&&b)for(auto const &tile:b->tiles)if(tile.key==std::wstring(keys.GetStringAt(0)))
      recycleSelection=!_wcsicmp(tile.target.c_str(),L"::{645FF040-5081-101B-9F08-00AA002F954E}");
  }
  static std::wstring NewRequestId(){
    std::wstring id;
    GUID guid{};
    check_hresult(CoCreateGuid(&guid));
    wchar_t text[40];
    StringFromGUID2(guid, text, 40);
    for (wchar_t c : std::wstring(text))
      if (iswxdigit(c))
        id += c;
    return id;
  }
  Window *WindowNow() {
    if(recycleAlive&&!recycleAlive())return nullptr;
    for (auto const &w : app.windows)
      if (w->hwnd == owner && w->boardId == board &&
          (folder.empty() || keys.Size()!=0 || w->folderId==folder))
        return w.get();
    return nullptr;
  }
  static JsonObject Row(std::wstring id, std::wstring label,
                        std::wstring icon = L"", bool enabled = true,
                        std::wstring control = L"") {
    JsonObject row;
    Put(row, L"id", id);
    Put(row, L"label", label);
    Put(row, L"detail", icon);
    Put(row, L"control", control);
    row.Insert(L"enabled", JsonValue::CreateBooleanValue(enabled));
    return row;
  }
  void Request(std::wstring action, JsonArray commandPath = {},
               std::function<void(JsonObject const &)> reply = {}) {
    if(desktopUnqueried&&action==L"dismiss")return;
    if(action==L"native-query"||action==L"locate")desktopUnqueried=false;
    JsonObject r;
    Put(r, L"op", std::wstring(L"context-menu"));
    Put(r, L"board", board);
    Put(r, L"requestId", requestId);
    if(!recycleDockKey.empty()){
      Put(r,L"recycleDockKey",recycleDockKey);Put(r,L"monitor",recycleMonitor);
      Put(r,L"window",static_cast<double>(reinterpret_cast<UINT_PTR>(recycleWindow)));
    }
    if(!folder.empty()){Put(r,L"folder",folder);Put(r,L"menuRevision",static_cast<double>(layoutRevision));}
    Put(r, L"action", action);
    r.Insert(L"keys", keys);
    r.Insert(L"path", commandPath);
    if(action==L"invoke")r.Insert(L"permanentDelete",JsonValue::CreateBooleanValue(permanentDelete));
    Put(r, L"x", static_cast<double>(point.x));
    Put(r, L"y", static_cast<double>(point.y));
    Put(r,L"cellX",static_cast<double>(cell.x));Put(r,L"cellY",static_cast<double>(cell.y));
    r.Insert(L"extended",JsonValue::CreateBooleanValue((GetKeyState(VK_SHIFT)&0x8000)!=0));
    app.Request(r, std::move(reply));
  }
  void LowerDesktopWindows() const {
    if (!app.model.desktopRuntime)
      return;
    for (auto const &win : app.windows)
      if (win->hwnd && win->folderId.empty())
        SetWindowPos(win->hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  void Cancel() {
    if (!live)
      return;
    live = false;ResetPreparedChildren();
    Menus(app).Close(false);
    LowerDesktopWindows();
    if (physical)
      Request(L"dismiss");
    FinishDock();
  }
  void Close() {
    Menus(app).Close(false);
    LowerDesktopWindows();
    live = false;ResetPreparedChildren();
    FinishDock();
  }
  void Display(JsonArray const &values) {
    if (!live)
      return;
    if(recycleAlive&&!WindowNow()){Cancel();return;}
    entries = values;
    auto depth=parents.size();levels.resize(depth+1);levels[depth]={values,path};
    auto &cascade=Menus(app);shownMenuGeneration=cascade.outsideGeneration;cascade.Show(depth,values);
  }
  void ActionAt(size_t depth,std::wstring const &id){
    auto &cascade=Menus(app);
    if(!live||!CurrentDesktop()||shownMenuGeneration!=cascade.outsideGeneration||depth>=cascade.visibleLevels||depth>=cascade.levels.size()||levels.empty())return;
    // Declarative local children are revealed by NativeMenus itself; unlike a
    // Shell query they never pass through Display to register their level.
    for(size_t i=1;i<=depth;++i){
      if(i-1>=levels.size())return;
      for(auto const &value:levels[i-1].first){auto row=value.GetObject();
        if(Str(row,L"id")!=cascade.levels[i-1].opened)continue;
        if(auto child=row.TryLookup(L"children");child&&child.ValueType()==JsonValueType::Array){
          auto local=child.GetArray();
          if(local.Stringify()!=cascade.levels[i].values.Stringify())return;
          auto inheritedPath=levels[i-1].second;
          if(levels.size()<=i)levels.resize(i+1);
          levels[i]={local,std::move(inheritedPath)};
        }
        break;
      }
    }
    if(depth>=levels.size()||levels[depth].first.Stringify()!=cascade.levels[depth].values.Stringify())return;
    bool offered=false;
    for(auto const &value:levels[depth].first){auto row=value.GetObject();
      if(Str(row,L"id")==id&&Bool(row,L"enabled",true)&&Str(row,L"control")!=L"header"&&Str(row,L"control")!=L"separator"){offered=true;break;}
    }
    if(!offered)return;
    entries=levels[depth].first;path=levels[depth].second;
    parents.assign(levels.begin(),levels.begin()+depth);Action(id);
  }
  void ResetPreparedChildren(){++childGeneration;preparedChildren.clear();preparingChildren=0;}
  void Children(std::vector<int> const &next,std::function<void(JsonObject const&)> reader={}){
    if(auto it=preparedChildren.find(next);it!=preparedChildren.end()){
      if(it->second.reply){if(reader)reader(it->second.reply);}
      else if(reader)it->second.readers.push_back(std::move(reader));
      return;
    }
    // At most one speculative request. Explicit navigation may queue behind
    // that one, never behind an eager walk of all installed extension menus.
    if(!reader&&(preparingChildren||preparedChildren.size()>=16))return;
    auto &entry=preparedChildren[next];if(reader)entry.readers.push_back(std::move(reader));
    ++preparingChildren;JsonArray commandPath;for(auto n:next)commandPath.Append(JsonValue::CreateNumberValue(n));
    auto self=shared_from_this();auto lease=requestId;auto generation=childGeneration;
    Request(L"items",commandPath,[self,next,lease,generation](JsonObject const &reply){
      if(!self->live||self->requestId!=lease||self->childGeneration!=generation)return;
      if(self->preparingChildren)--self->preparingChildren;
      auto it=self->preparedChildren.find(next);if(it==self->preparedChildren.end())return;
      auto readers=std::move(it->second.readers);
      bool valid=Bool(reply,L"ok");
      if(valid){auto payload=reply.TryLookup(L"result");valid=payload&&payload.ValueType()==JsonValueType::Object;if(valid){auto items=payload.GetObject().TryLookup(L"items");valid=items&&items.ValueType()==JsonValueType::Array;}}
      if(valid)it->second.reply=reply;else self->preparedChildren.erase(it); // failures are retryable
      auto response=reply;
      if(!valid&&Bool(reply,L"ok")){response=JsonObject::Parse(reply.Stringify());response.Insert(L"ok",JsonValue::CreateBooleanValue(false));Put(response,L"error",std::wstring(L"Windows 子菜单返回了无效内容，可重试。"));}
      for(auto &callback:readers)callback(response);
    });
  }
  void PrepareAt(size_t depth,std::wstring const &id){
    if(!live||depth>=levels.size()||preparingChildren||!CurrentDesktop())return;
    if(depth==0&&(id==L"desktop-new"||id==L"more"))EnsureDesktopQuery();
    if(desktopPending&&depth==0&&id==L"desktop-new"){prepareNew=true;return;}
    auto found=shellEntries.find(id);if(found==shellEntries.end()||!Bool(found->second,L"submenu")||Bool(found->second,L"disabled"))return;
    auto next=levels[depth].second;if(next.size()>=16)return;
    next.push_back(static_cast<int>(Num(found->second,L"index")));Children(next);
  }
  std::wstring DeletablePage() const {
    auto b=app.model.Find(board);
    if(!folder.empty()||!b||!b->paged||b->pageId.empty()||b->pages.size()<=1||
       std::find(b->pages.begin(),b->pages.end(),b->pageId)==b->pages.end())return {};
    auto count=b->pageCounts.find(b->pageId);
    return count!=b->pageCounts.end()&&count->second==0?b->pageId:L"";
  }
  static JsonArray DesktopNewRows(JsonArray rows, bool physical) {
    if(physical&&!rows.Size()){
      rows.Append(Row(L"desktop-create-folder",L"文件夹",L"folder"));
      rows.Append(Row(L"desktop-create-text",L"文本文档",L"document"));
    }
    if(rows.Size())rows.Append(Row(L"new-divider",L"",L"",false,L"separator"));
    rows.Append(Row(L"new-folder",L"新建大文件夹",L"folder"));
    rows.Append(Row(L"new-card",L"新建卡片",L"add"));
    return rows;
  }
  bool FolderBackground() const { return !folder.empty() && keys.Size()==0; }
  bool VirtualBackground() const {
    if(!FolderBackground())return false;
    auto b=app.model.Find(board);if(!b)return true;
    auto cover=std::find_if(b->tiles.begin(),b->tiles.end(),[&](auto const &entry){return entry.folder==folder;});
    return cover==b->tiles.end()||cover->sourceDirectory.empty();
  }
  JsonArray NewRows(JsonArray rows,bool windows) const {
    if(!FolderBackground())return DesktopNewRows(rows,windows);
    // The captured directory's Windows New table owns its command IDs and
    // registered templates, including virtual collections' backing directory.
    if(!rows.Size()){
      rows=JsonArray{};
      rows.Append(Row(L"desktop-create-folder",L"文件夹",L"folder"));
      rows.Append(Row(L"desktop-create-text",L"文本文档",L"document"));
    }
    return rows;
  }
  void Extras(JsonArray &rows) {
    if(!recycleDockKey.empty()){
      rows.Append(Row(L"module-divider",L"",L"",false,L"separator"));
      auto settings=Row(L"recycle-module",L"模块设置",L"settings",true,L"submenu");settings.Insert(L"children",recycleControls);rows.Append(settings);return;
    }
    auto w = WindowNow();
    if (!w)
      return;
    auto tile = w->Find(w->focusKey);
    auto b = app.model.Find(board);
    if(rows.Size())rows.Append(Row(L"separator", L"", L"", false, L"separator"));
    if(FolderBackground()){
      if(b){auto cover=std::find_if(b->tiles.begin(),b->tiles.end(),[&](auto const &entry){return entry.folder==folder;});
        if(cover!=b->tiles.end()){
          folderSort=NativeFolderSort::Capture(board,*cover,layoutRevision,!w->closing&&!w->renaming&&!w->dragging);
          rows.Append(NativeFolderSort::Entry(*folderSort));
        }
      }
      return;
    }
    if (tile && tile->card) {
      auto type = Str(tile->card, L"type");
      if (type == L"system.recorder") rows.Append(Row(L"recorder-folder",L"打开录音文件夹",L"folder"));
      if (type == L"system.clock") {
        auto settings=tile->card.GetNamedObject(L"settings",JsonObject{});int font=static_cast<int>(Num(settings,L"fontSize",82)),weight=static_cast<int>(Num(settings,L"fontWeight",900));bool compact=Num(tile->card,L"columns",4)<4;
        auto adaptive=Row(L"clock-adaptive-ink",L"颜色自适应",L"clock");
        adaptive.Insert(L"checked",JsonValue::CreateBooleanValue(NativeClockContrast::Enabled(settings)));
        rows.Append(adaptive);
        rows.Append(Row(L"clock-font-header",L"时间字号",L"",false,L"header"));
        int sizes[]{56,72,82,92,108};wchar_t const *labels[]{L"极小时间",L"小号时间",L"中号时间",L"大号时间",L"特大时间"};
        for(int i=0;i<5;i++){auto row=Row(L"font:"+std::to_wstring(sizes[i]),labels[i],L"clock");row.Insert(L"checked",JsonValue::CreateBooleanValue((compact?56:font)==sizes[i]));row.Insert(L"dimmed",JsonValue::CreateBooleanValue(compact&&sizes[i]>56));rows.Append(row);}
        if(compact)rows.Append(Row(L"clock-font-hint",L"这个尺寸只放得下 56 号时间",L"",false,L"header"));
        rows.Append(Row(L"clock-weight-header",L"字重",L"",false,L"header"));
        for(auto value:{300,900}){auto row=Row(L"weight:"+std::to_wstring(value),value==300?L"细体":L"粗体",L"clock");row.Insert(L"checked",JsonValue::CreateBooleanValue((weight==300?300:900)==value));rows.Append(row);}
      }
      if (type == L"system.storage" && app.model.honorSignedIn)
        rows.Append(Row(L"card-cleanup", L"打开管家清理", L"storage"));
      if (type == L"system.clipboard-image") {
        rows.Append(Row(L"image-copy", L"复制图片", L"copy", static_cast<bool>(app.clipboardBitmap)));
        rows.Append(Row(L"image-save", L"另存为…", L"save", static_cast<bool>(app.clipboardBitmap)));
        rows.Append(Row(L"image-clear", L"清除剪贴板", L"delete"));
      }
      if (type == L"system.weather") {
        bool hourly=Str(tile->card.GetNamedObject(L"settings",JsonObject{}),L"forecastView")==L"hourly";
        for(bool today:{false,true}){auto row=Row(today?L"weather-view:hourly":L"weather-view:daily",today?L"今日天气":L"多日天气",today?L"clock":L"calendar");row.Insert(L"checked",JsonValue::CreateBooleanValue(today==hourly));rows.Append(row);}
        rows.Append(Row(L"weather-refresh", L"立即刷新", L"refresh"));
        rows.Append(Row(L"weather-city", L"设置城市…", L"location"));
        rows.Append(Row(L"weather-info", L"定位信息", L"info"));
      }
      if(type==L"system.weibo"){rows.Append(Row(L"weibo-refresh",L"立即刷新",L"refresh"));rows.Append(Row(L"weibo-more",L"打开完整热搜榜",L"external-link"));}
      if(type==L"system.bilibili"){
        JsonArray durations;
        for(int value:{3000,4500,7000,0}){
          auto label=value==0?L"暂停轮播":value==4500?L"4.5 秒":value==3000?L"3 秒":L"7 秒";
          auto option=Row(L"bili-rotation:"+std::to_wstring(value),label,L"clock");
          option.Insert(L"checked",JsonValue::CreateBooleanValue(NativeBiliInterval(*tile)==value));
          durations.Append(option);
        }
        auto duration=Row(L"bili-rotation",L"轮播间隔",L"clock",true,L"submenu");duration.Insert(L"children",durations);rows.Append(duration);
      }
      if(type==L"system.media"){
        rows.Append(Row(L"media-sources",L"选择播放来源",L"volume-2"));
        if(Str(app.model.mediaData,L"applicationAudioPin").size())rows.Append(Row(L"media-unpin-application:"+Str(app.model.mediaData,L"applicationAudioPin"),L"取消固定应用音频",L"pin"));
      }
      bool countdown=type==L"system.countdown";
      bool hasImage=countdown&&!Str(tile->card.GetNamedObject(L"settings",nullptr),L"background").empty();
      if(countdown)rows.Append(Row(L"countdown-background",L"选择背景…",L"image"));
      if(type==L"system.media"||hasImage){
        JsonArray styles;for(auto key:{L"clear",L"ultra",L"mist"}){auto row=Row(std::wstring(countdown?L"countdown-":L"media-cover:")+key,std::wstring(key)==L"clear"?L"清晰通透":std::wstring(key)==L"ultra"?L"极清原画":L"柔雾质感");row.Insert(L"checked",JsonValue::CreateBooleanValue(NativeMusicPreset(*tile)==(std::wstring(key)==L"clear"?0:std::wstring(key)==L"ultra"?1:2)));styles.Append(row);}
        auto style=Row(countdown?L"countdown-style":L"media-cover",countdown?L"背景通透度":L"封面通透度",L"image",true,L"submenu");style.Insert(L"children",styles);rows.Append(style);
        if(countdown)rows.Append(Row(L"countdown-reset",L"恢复默认背景",L"undo"));
      }
      if(type==L"system.handoff"){rows.Append(Row(L"handoff-edit",L"编辑交接内容",L"edit"));rows.Append(Row(L"handoff-text",L"仅复制文本",L"copy"));}
      if(type==L"system.honor-service"&&app.model.honorSignedIn){rows.Append(Row(L"honor-refresh",L"刷新服务状态",L"refresh"));rows.Append(Row(L"honor-restore",L"全部恢复",L"undo"));}
      if(type==L"system.todo"||type==L"system.week"){
        auto state=NativeTodoData(*w,*tile);bool completed=Bool(state,L"hasCompleted"),undo=Bool(state,L"canUndo");
        if(type==L"system.week")rows.Append(Row(L"todo-today",L"回到今天",L"calendar"));
        rows.Append(Row(L"todo-edit",type==L"system.week"?L"编辑这一天的待办":L"编辑待办事项",L"edit"));rows.Append(Row(L"todo-completed",L"查看已完成",L"check",completed));
        rows.Append(Row(L"todo-clear",L"清除已完成",L"delete",completed));rows.Append(Row(L"todo-undo",L"撤销待办操作",L"undo",undo));
      }
      if (type == L"system.encodeck") {
        bool connected=app.model.encodeckData&&Bool(app.model.encodeckData,L"available");
        bool stopped=Str(app.model.encodeckData,L"providerStatus")==L"installed-not-running";
        rows.Append(Row(L"encodeck-refresh", connected?L"刷新耳机状态":stopped?L"启动并连接 EncoDeck":L"连接 EncoDeck", L"refresh"));
        rows.Append(Row(L"encodeck-configure",L"配置 EncoDeck",L"settings",true,L"submenu"));
      }
      if (auto custom=tile->card.TryLookup(L"custom"); custom && custom.ValueType()==JsonValueType::Object && Str(custom.GetObject(),L"kind")==L"shortcut") {
        int index=0;
        for(auto const &value:custom.GetObject().GetNamedObject(L"content").GetNamedArray(L"items"))
          rows.Append(Row(L"shortcut:"+std::to_wstring(index++),L"打开 "+Str(value.GetObject(),L"label"),L"open"));
      }
      if(Num(tile->card,L"stackCount",1)>1){
        if(rows.Size()&&Str(rows.GetObjectAt(rows.Size()-1),L"control")!=L"separator")
          rows.Append(Row(L"stack-divider",L"",L"",false,L"separator"));
        rows.Append(Row(L"card-stack-next",L"切换下一张卡片",L"refresh"));
        rows.Append(Row(L"card-stack-unfuse",L"拆出当前卡片",L"open"));
        rows.Append(Row(L"card-stack-dissolve",L"解散卡片组",L"ungroup"));
      }
      if(rows.Size()&&Str(rows.GetObjectAt(rows.Size()-1),L"control")!=L"separator")
        rows.Append(Row(L"card-divider",L"",L"",false,L"separator"));
      rows.Append(Row(L"card-remove", L"移除卡片", L"delete",true,L"danger"));
    } else if (tile && !tile->folder.empty()) {
      int columns=0;
      if(b)if(auto position=b->positions.find(tile->key);position!=b->positions.end())columns=position->second.w;
      bool drawer=tile->coverLayout==NativeFolderCover::AppDrawer;
      bool dense=tile->coverLayout==NativeFolderCover::Dense;
      bool hero=tile->coverLayout==NativeFolderCover::Hero;
      auto layoutRow=[&](wchar_t const *id,wchar_t const *label,bool checked,bool enabled){
        auto row=Row(id,label,L"",enabled,L"folder-style");
        Put(row,L"previewColumns",static_cast<double>(columns));
        row.Insert(L"checked",JsonValue::CreateBooleanValue(checked));rows.Append(row);
      };
      layoutRow(L"cover:app-drawer",L"应用抽屉",drawer,columns>=2&&columns%2==0);
      layoutRow(L"cover:grid-3x3",L"紧凑网格",dense,true);
      layoutRow(L"cover:standard",L"大图标",!drawer&&!dense&&!hero,true);
      layoutRow(L"cover:hero",L"主图标",hero,true);
      rows.Append(Row(L"folder-style-divider",L"",L"",false,L"separator"));
      rows.Append(Row(L"folder-open",L"打开",L"folder-open-expanded"));
      folderSort=NativeFolderSort::Capture(board,*tile,layoutRevision,keys.Size()==1&&!w->closing&&!w->renaming&&!w->dragging);
      rows.Append(NativeFolderSort::Entry(*folderSort));
      rows.Append(Row(L"folder-count",tile->showItemCount?L"隐藏文件数量":L"显示文件数量",L"info"));
      rows.Append(Row(L"folder-names",tile->showFolderName?L"隐藏文件名":L"显示文件名",L"type"));
      rows.Append(Row(L"rename",L"重命名\tF2",L"rename"));
      if(NativeFolderAddress::Offered(!tile->sourceDirectory.empty(),tile->hasSourceShortcut,tile->hasDirectoryLink)){
        JsonArray choices;choices.Append(Row(L"folder-address-current",NativeFolderAddress::Current(tile->sourceDirectory),L"folder",false));
        choices.Append(Row(L"folder-address-edit",L"选择或输入文件夹…",L"folder"));
        if(tile->hasDirectoryLink)choices.Append(Row(L"folder-address-clear",L"返回桌面收纳（恢复原成员）",L"undo"));
        auto address=Row(L"folder-address",L"指定文件夹地址",L"folder",keys.Size()==1,L"submenu");address.Insert(L"children",choices);rows.Append(address);
      }
      if (!tile->hasSourceShortcut&&!tile->hasDirectoryLink)
        rows.Append(Row(L"folder-dissolve",tile->sourceDirectory.empty()?L"解散大文件夹（保留文件）":L"解散大文件夹（保留文件）…",L"folder",true,L"danger"));
    } else if (!tile) {
      if(w->folderId.empty()){
        AppendInterconnect(rows);
        rows.Append(Row(L"grid-settings",L"桌面图标设置",L"settings"));
        rows.Append(Row(L"desktop-sort",L"排序方式",L"sort",true,L"submenu"));
        rows.Append(Row(L"desktop-organize",L"一键整理桌面",L"sort"));
      }
      if(b&&b->paged){
        if(w->folderId.empty())rows.Append(Row(L"page-divider",L"",L"",false,L"separator"));
        rows.Append(Row(L"pages",L"桌面页面",L"pages",true,L"submenu"));
        deletablePage=DeletablePage();
        if(!deletablePage.empty())rows.Append(Row(L"page-delete",L"删除当前空页",L"delete",true,L"danger"));
      }
      if (b && !b->unplaced.empty())
        rows.Append(
            Row(L"unplaced",
                L"待放置项目（" + std::to_wstring(b->unplaced.size()) + L"）",
                L"folder", true, L"submenu"));
    }
    if (tile) {
      if (!w->folderId.empty())
        rows.Append(Row(L"move-out", L"移出到桌面", L"folder"));
      if (!tile->card && tile->folder.empty())
        rows.Append(
            Row(L"folders", L"移入大文件夹", L"folder", true, L"submenu"));
      if (app.model.boards.size()>1||!tile->folder.empty())
        rows.Append(Row(L"screens",L"移动到屏幕",L"monitor",app.model.boards.size()>1,L"submenu"));
      if(keys.Size()==1&&CanExpandFolder(*tile,w->folderId.empty())){
        rows.Append(Row(L"expand-divider",L"",L"",false,L"separator"));
        rows.Append(Row(L"expand-windows-folder",L"展开为大文件夹",L"folder"));
      }
      if(!tile->folder.empty()&&!tile->sourceDirectory.empty()&&!tile->hasDirectoryLink&&keys.Size()==1){
        rows.Append(Row(L"restore-divider",L"",L"",false,L"separator"));
        rows.Append(Row(L"restore-windows-folder",tile->hasSourceShortcut?L"恢复为快捷方式":L"恢复Windows小文件夹",L"folder"));
      }
    }
  }
  JsonArray Compact(JsonArray const &source) {
    JsonArray out;
    for (auto const &value : source) {
      auto v = value.GetObject();
      auto key = Str(v, L"key");
      if(keys.Size()==0&&path.empty()){
        if(key==L"view"||key==L"sort"||key==L"sortby")continue;
        if(key==L"new"&&(!Bool(v,L"submenu")||Bool(v,L"disabled")))continue;
      }
      auto index = static_cast<int>(Num(v, L"index"));
      auto id = L"shell:" + std::to_wstring(++entrySerial) + L":" +
                std::to_wstring(index);
      if (shellEntries.size() >= 512)
        break;
      JsonObject offered;Put(offered,L"key",key);Put(offered,L"index",static_cast<double>(index));offered.Insert(L"disabled",JsonValue::CreateBooleanValue(Bool(v,L"disabled")));offered.Insert(L"submenu",JsonValue::CreateBooleanValue(Bool(v,L"submenu")));shellEntries[id]=offered;
      auto [label,mnemonic]=NativeContextStyle::ShellLabel(Str(v,L"label"));
      if(key==L"refresh"&&label.find(L'\t')==label.npos)label+=L"\tF5";
      auto row = Row(id, label, key, !Bool(v, L"disabled"),
                     Bool(v,L"separator")?L"separator":Bool(v, L"submenu") ? L"submenu" : L"");
      if(mnemonic)Put(row,L"mnemonic",std::wstring(1,mnemonic));
      row.Insert(L"checked",
                 JsonValue::CreateBooleanValue(Bool(v, L"checked")));
      if (!Str(v, L"icon").empty())
        Put(row, L"icon", Str(v, L"icon"));
      out.Append(row);
    }
    return NativeContextStyle::GroupFileActions(out);
  }
  void EnsureDesktopCommands(JsonArray &rows) {
    if(keys.Size()!=0||!recycleDockKey.empty())return;
    auto ensure=[&](std::wstring key,std::wstring label,std::wstring icon,std::wstring control=L""){
      for(auto const &value:rows){
        auto entry=shellEntries.find(Str(value.GetObject(),L"id"));
        if(entry!=shellEntries.end()&&Str(entry->second,L"key")==key)return;
      }
      auto [title,mnemonic]=NativeContextStyle::ShellLabel(label);
      auto row=Row(L"desktop-"+key,title,icon,true,control);
      if(mnemonic)Put(row,L"mnemonic",std::wstring(1,mnemonic));
      rows.Append(row);
    };
    ensure(L"refresh",L"刷新(&E)\tF5",L"refresh");
    ensure(L"new",L"新建(&W)",L"new",L"submenu");
    if(!FolderBackground()){
      AppendInterconnect(rows);
      ensure(L"display",L"显示设置(&D)",L"display");
      ensure(L"personalize",L"个性化(&R)",L"settings");
    }
  }
  void AppendInterconnect(JsonArray &rows){
    if(!Bool(app.model.preferences,L"interconnectContextMenu"))return;
    for(auto const &value:rows)if(Str(value.GetObject(),L"id")==L"interconnect-settings")return;
    rows.Append(Row(L"interconnect-settings",L"互联",L"link-2"));
  }
  JsonObject ExplorerFallback() const {
    for(auto const &key:keys)
      if(std::wstring_view{key.GetString()}.starts_with(L"item:"))
        return Row(L"native-locate",L"在资源管理器中定位",L"folder");
    return Row(L"native-locate",FolderBackground()?L"在资源管理器中打开文件位置":L"在资源管理器中打开桌面",L"folder");
  }
  void NativeError() {
    if(!live||!WindowNow())return;
    auto self=shared_from_this();Menus(app).Close(false);
    Menus(app).Begin(point,L"desktop",[self](size_t depth,std::wstring const &id){self->ActionAt(depth,id);},[self](){self->Cancel();});
    parents.clear();path.clear();levels.clear();JsonArray rows;
    rows.Append(Row(L"native-error",L"Windows 菜单未能打开",L"",false,L"header"));
    rows.Append(Row(L"native-direct",L"重试 Windows 原生菜单",L"refresh"));
    rows.Append(ExplorerFallback());
    rows.Append(Row(L"native-cancel",L"取消"));Display(rows);
  }
  void DirectNative() {
    if(!physical||!live||VirtualBackground())return;
    Request(L"dismiss");requestId=NewRequestId();ResetPreparedChildren();readyFull=nullptr;prefetchPending=false;
    auto sequence=++navigation;parents.clear();path.clear();levels.clear();JsonArray loading;
    loading.Append(Row(L"native-loading",L"正在读取 Windows 原生菜单…",L"",false,L"header"));loading.Append(Row(L"native-cancel",L"取消"));Display(loading);
    auto self=shared_from_this();auto epoch=app.inputEpoch;auto foreground=GetForegroundWindow();
    Request(L"native-query",{},[self,sequence,epoch,foreground](JsonObject const &reply){
      if(!self->live||self->navigation!=sequence)return;
      if(self->app.inputEpoch!=epoch||GetForegroundWindow()!=foreground){self->Cancel();return;}
      if(!Bool(reply,L"ok")||!Bool(reply.GetNamedObject(L"result",JsonObject{}),L"nativeReady")){self->NativeError();return;}
      Menus(self->app).Close(false,true);AllowSetForegroundWindow(self->app.parent);
      self->Request(L"native-track",{},[self,sequence](JsonObject const &result){
        if(!self->live||self->navigation!=sequence)return;
        if(Bool(result,L"ok"))self->Close();else self->NativeError();
      });
    });
  }
  // A transferable clipboard needs the Shell's actual Paste state. Use the
  // same format-only gate as DesktopClipboard.Inspect; never open the clipboard.
  static bool MayOfferPaste(){
    static const UINT ids=RegisterClipboardFormatW(L"Shell IDList Array");
    static const UINT files=RegisterClipboardFormatW(L"FileGroupDescriptorW");
    return PasteFormat(ids,files,[](UINT format){return IsClipboardFormatAvailable(format)!=FALSE;});
  }
  static bool PasteFormat(UINT ids,UINT files,auto available){
    return !ids||!files||available(CF_HDROP)||available(ids)||available(files);
  }
  bool localDesktop=false,desktopPending=false,desktopFailed=false,prepareNew=false;
  // SetForegroundWindow is advisory. A fullscreen application can keep
  // activation while the popup receives mouse input. Accept only that same
  // foreground owner, until this menu family takes focus.
  HWND retainedForeground=nullptr;
  DWORD retainedThread=0;
  static bool SameForeground(HWND saved,DWORD thread,HWND current,DWORD currentThread){
    return saved&&saved==current&&thread&&thread==currentThread;
  }
  bool CurrentDesktop(){
    if(!localDesktop)return true;
    auto &menus=Menus(app);
    if(!live||!WindowNow()||menus.outsideGeneration!=shownMenuGeneration||
       menus.outsideQueued||!menus.visibleLevels||menus.levels.empty())return false;
    auto current=GetForegroundWindow();
    if(!current)return app.model.synthetic&&!retainedForeground;
    if(menus.Family(current)){retainedForeground=nullptr;retainedThread=0;return true;}
    return SameForeground(retainedForeground,retainedThread,current,GetWindowThreadProcessId(current,nullptr));
  }
  std::wstring waitingFor;
  // Opening the local page must not launch a background Shell query (or
  // its extension prefetch). Join a single lease on pointer or keyboard intent.
  bool desktopUnqueried=false;
  void EnsureDesktopQuery(){
    if(!desktopUnqueried||!CurrentDesktop())return;
    desktopUnqueried=false;desktopPending=true;
    auto self=shared_from_this();
    auto generation=Menus(app).outsideGeneration;
    Request(L"open",{},[self,lease=requestId,generation](JsonObject const &reply){
      if(!self->live||self->requestId!=lease||!self->desktopPending)return;
      auto &menus=Menus(self->app);
      if(generation!=menus.outsideGeneration||!self->WindowNow())return;
      self->desktopPending=false;
      if(auto result=self->ReadFullReply(reply)){
        self->optimized=Bool(result,L"optimizedFile");
        if(!self->optimized)self->moreEntries=result.GetNamedArray(L"more");
        // Bind only the live New submenu. Other root actions are local.
        for(auto const &v:result.GetNamedArray(L"compact")){
          auto row=v.GetObject();
          if(Num(row,L"index",-1)>=0&&Str(row,L"key")==L"new"&&Bool(row,L"submenu")&&!Bool(row,L"disabled")&&!Bool(row,L"separator")){
            self->shellEntries[L"desktop-new"]=row;break;
          }
        }
      }else self->desktopFailed=true;
      auto pending=std::exchange(self->waitingFor,std::wstring{});
      if(!self->CurrentDesktop())return;
      if(self->optimized)self->PrefetchFull();
      auto &root=menus.levels[0];
      if(!pending.empty()&&root.opened==pending&&root.opening){
        // Resume only an explicitly requested submenu, never a verb.
        self->ActionAt(0,pending);
      }else if(self->prepareNew&&root.popup->hover>=0&&
               static_cast<size_t>(root.popup->hover)<root.popup->rows.size()&&
               root.popup->rows[root.popup->hover].id==L"desktop-new"){
        self->PrepareAt(0,L"desktop-new");
      }
    });
  }
  void DesktopRoot(bool show=true){
    localDesktop=true;desktopUnqueried=true;desktopPending=false;desktopFailed=false;prepareNew=false;waitingFor.clear();
    if(!show){EnsureDesktopQuery();return;}
    auto foreground=GetForegroundWindow();
    auto thread=foreground?GetWindowThreadProcessId(foreground,nullptr):0;
    JsonArray rows;EnsureDesktopCommands(rows);
    rows.Append(Row(L"more",L"显示更多选项",L"more",true,L"submenu"));
    rows.Append(Row(L"native-direct",L"Windows 原生菜单（测试）\tShift+F10",L"more"));
    rows.Append(ExplorerFallback());Extras(rows);rootEntries=rows;Display(rows);
    if(live&&foreground&&!Menus(app).Family(foreground)&&foreground==GetForegroundWindow()){
      retainedForeground=foreground;retainedThread=thread;
    }
    if(live&&Menus(app).visibleLevels){
      // Start binding immediately on hover. Existing dwell still controls
      // child enumeration. Desktop hover never dispatches a command.
      Menus(app).levels[0].popup->contextHover=[weak=weak_from_this()](std::wstring const &id){
        if(id==L"desktop-new"||id==L"more")if(auto self=weak.lock())self->EnsureDesktopQuery();
      };
    }
  }
  void Root() {
    auto w = WindowNow();
    if (!w) {
      Cancel();
      return;
    }
    auto tile = recycleDockKey.empty()?w->Find(w->focusKey):nullptr;
    physical = app.model.desktopRuntime &&
               (!tile || (!tile->card && tile->folder.empty()));
    if (!physical || !app.model.desktopRuntime) {
      JsonArray rows;
      if(!tile)rows.Append(Row(L"desktop-new",L"新建",L"new",true,L"submenu"));
      Extras(rows);
      rootEntries = rows;
      Display(rows);
      return;
    }
    if(automatic==L"native"&&!VirtualBackground()){DirectNative();return;}
    if(!tile&&keys.Size()==0&&folder.empty()&&recycleDockKey.empty()&&automatic.empty()){
      BlankRoot(!app.model.synthetic&&MayOfferPaste());return;
    }
    QueryRoot();
  }
  bool pasteCheck=false,pasteMoreReady=false;
  void BlankRoot(bool possiblePaste){
    pasteCheck=possiblePaste;
    if(possiblePaste)QueryRoot();else DesktopRoot();
  }
  void QueryRoot(){
    auto self = shared_from_this();
    auto sequence = ++navigation;
    pasteMoreReady=false;
    auto epoch=app.inputEpoch;auto foreground=GetForegroundWindow();
    Request(L"open", {}, [self, sequence, epoch, foreground](JsonObject const &reply) {
      if (!self->live || self->navigation != sequence)
        return;
      if(self->app.inputEpoch!=epoch||GetForegroundWindow()!=foreground){self->Cancel();return;}
      JsonArray rows;
      auto result=self->ReadFullReply(reply);
      if(result&&Bool(result,L"missingReference")){
        self->missingReference=true;
        rows.Append(Row(L"remove-missing-reference",L"移除失效引用",L"delete"));
        self->rootEntries=rows;
        self->Display(rows);
        return;
      }
      bool loaded=result&&!Bool(result,L"cancelled");
      if (loaded){
        rows = self->Compact(result.GetNamedArray(L"compact"));
        self->moreEntries=result.GetNamedArray(L"more");self->optimized=Bool(result,L"optimizedFile");
      }
      self->EnsureDesktopCommands(rows);
      if(!loaded){
        self->optimized=true; // Explicit More gets its own read even if the initial query failed.
        rows.Append(Row(L"retry", L"重试读取 Windows 菜单", L"refresh"));
      }
      if (!self->automatic.empty())
        for (auto const &v : rows) {
          auto row = v.GetObject();
          auto found = self->shellEntries.find(Str(row, L"id"));
          if (found != self->shellEntries.end() &&
              Str(found->second, L"key") == self->automatic &&
              Bool(row, L"enabled")) {
            self->Action(Str(row, L"id"));
            return;
          }
        }
      if(loaded&&self->keys.Size()&&self->recycleDockKey.empty()){
        auto send=result.TryLookup(L"sendToDevice");
        if(send&&send.ValueType()==JsonValueType::Object)rows.Append(send.GetObject());
      }
      self->permanentDelete=false; // An unavailable automatic verb must not arm later menu clicks.
      rows.Append(Row(L"more", L"显示更多选项", L"more",true,L"submenu"));
      if(self->recycleDockKey.empty()){
        if(!self->VirtualBackground())rows.Append(Row(L"native-direct",L"Windows 原生菜单（测试）\tShift+F10",L"more"));
        rows.Append(self->ExplorerFallback());
      }
      self->Extras(rows);
      self->rootEntries = rows;
      self->Display(rows);
      if(self->automatic==L"more"){self->Action(L"more");return;}
      // Start only after showing the fast page. Optional extensions live under
      // More; completion must never resize or reorder the menu under a pointer.
      // The first page's command table stays valid while this independent query
      // runs. A failed speculative query is silent and an explicit click retries.
      if(self->optimized&&loaded){
        if(!self->pasteCheck)self->PrefetchFull();
        else if(self->live&&Menus(self->app).visibleLevels){
          // Formats alone cannot establish Paste eligibility. Keep the compact
          // Shell table, but only start the second worker on actual More intent.
          self->pasteMoreReady=true;
          auto &popup=*Menus(self->app).levels[0].popup;
          popup.contextHover=[weak=self->weak_from_this(),lease=self->requestId](std::wstring const &id){
            if(id!=L"more")return;
            if(auto menu=weak.lock();menu&&menu->live&&menu->requestId==lease&&menu->optimized&&
               !menu->fullLoading&&menu->WindowNow()&&Menus(menu->app).outsideGeneration==menu->shownMenuGeneration&&
               !Menus(menu->app).outsideQueued)menu->PrefetchFull();
          };
        }
      }
    });
  }
  void PrefetchFull(){
    if(prefetchPending||readyFull)return;
    prefetchPending=true;
    Request(L"prefetch",{},[self=shared_from_this(),lease=requestId](JsonObject const &reply){
      if(!self->live||self->requestId!=lease)return;
      self->prefetchPending=false;
      self->readyFull=self->ReadFullReply(reply);
      if(self->fullLoading&&self->fullNavigation==self->navigation&&self->CurrentDesktop()){
        if(self->readyFull)self->ShowFull(self->readyFull);
        else self->LoadFull();
      }
    });
  }
  JsonObject ReadFullReply(JsonObject const &reply) const {
    if(!Bool(reply,L"ok"))return nullptr;
    auto payload=reply.TryLookup(L"result");
    if(!payload||payload.ValueType()!=JsonValueType::Object)return nullptr;
    auto result=payload.GetObject();
    if(Str(result,L"requestId")!=requestId||Bool(result,L"cancelled"))return nullptr;
    for(auto key:{L"compact",L"more"}){
      auto value=result.TryLookup(key);
      if(!value||value.ValueType()!=JsonValueType::Array)return nullptr;
      for(auto const &row:value.GetArray())if(row.ValueType()!=JsonValueType::Object)return nullptr;
    }
    return result;
  }
  JsonArray MoreRows(){
    JsonArray additional;
    std::set<std::pair<std::wstring,bool>> shown;
    if(keys.Size()>0||!recycleDockKey.empty()){
      // Separate queries own different command indexes. Built-in command keys
      // can be compared between the first level and its visible submenu.
      for(auto const &value:rootEntries){
        auto entry=shellEntries.find(Str(value.GetObject(),L"id"));
        if(entry==shellEntries.end()||Bool(entry->second,L"disabled"))continue;
        auto key=Str(entry->second,L"key");
        if(NativeContextLayout::QuickKey(key)||key==L"open"||key==L"runas"||
           key==L"opennewwindow"||key==L"openas"||key==L"pintohome"||key==L"pintostartscreen"||
           key==L"compress"||key==L"copyaspath"||key==L"sharing"||key==L"modernsharing"||key==L"properties")
          shown.emplace(key,Bool(entry->second,L"submenu"));
      }
    }
    IJsonValue separator{nullptr};
    for(auto const &value:moreEntries){
      auto row=value.GetObject();
      if(Bool(row,L"separator")){separator=value;continue;}
      auto key=Str(row,L"key");
      if((keys.Size()==0&&key==L"new")||shown.contains({key,Bool(row,L"submenu")}))continue;
      if(separator&&additional.Size())additional.Append(separator);
      separator=nullptr;
      additional.Append(value);
    }
    auto rows=Compact(additional);
    if(!rows.Size())rows.Append(Row(L"empty",L"没有更多可用选项",L"",false));
    return rows;
  }
  void ShowFull(JsonObject const &result){
    fullLoading=false;optimized=false;moreEntries=result.GetNamedArray(L"more");
    // The full query owns a separate command table. Never promote its classic
    // extensions into the already displayed first level (or change its IDs).
    parents.clear();path.clear();entries=rootEntries;levels.resize(1);levels[0]={rootEntries,{}};
    parents.push_back({rootEntries,{}});Display(MoreRows());readyFull=nullptr;
  }
  void LoadFull(){
    auto self=shared_from_this();auto sequence=fullNavigation;
    Request(L"full",{},[self,sequence](JsonObject const &reply){
      if(!self->live||self->navigation!=sequence)return;
      self->fullLoading=false;
      if(!self->CurrentDesktop())return;
      if(auto result=self->ReadFullReply(reply)){self->ShowFull(result);return;}
      // Failure in the separate full-menu worker must not disable root commands.
      JsonArray error;
      error.Append(Row(L"retry-more",L"重试加载更多选项",L"refresh"));
      error.Append(Row(L"native-direct",L"Windows 原生菜单（测试）",L"more"));
      error.Append(self->ExplorerFallback());
      self->Display(error);
    });
  }
  void Action(std::wstring const &id) {
    auto w = WindowNow();
    if (!live || !w || (id==L"retry-more"&&fullLoading))
      return;
    app.inputEpoch++;
    ++navigation;fullLoading=false;waitingFor.clear();
    if(path.empty()&&parents.empty()&&(id==L"desktop-new"||id==L"more")){
      EnsureDesktopQuery();
      if(desktopPending){waitingFor=id;return;}
      if(desktopFailed){
        parents.push_back({entries,path});JsonArray error;
        if(id==L"desktop-new")error=NewRows({},true);
        error.Append(Row(L"retry",L"重试读取 Windows 菜单",L"refresh"));
        Display(error);return;
      }
    }
    if(id==L"native-cancel"){Cancel();return;}
    if(!recycleDockKey.empty()&&(id==L"recycle-module-icon"||id==L"recycle-module-remove")){
      Close();Request(L"dismiss");if(recycleModule)recycleModule(id==L"recycle-module-icon"?L"edit-custom-icon":L"remove");return;
    }
    if(NativeFolderSort::Leaf(id)){
      if(!folderSort||w->closing||w->renaming||w->dragging)return;
      auto b=app.model.Find(board);if(!b)return;
      auto target=std::find_if(b->tiles.begin(),b->tiles.end(),[&](auto const &tile){return tile.key==folderSort->key&&tile.folder==folderSort->folder;});
      if(target==b->tiles.end()){Cancel();return;}
      JsonObject request;if(!NativeFolderSort::Command(*folderSort,id,request))return;
      Close();app.Request(request);return;
    }
    if(id==L"remove-missing-reference"&&missingReference&&keys.Size()==1){
      JsonObject request;
      Put(request,L"op",id);
      Put(request,L"board",board);
      Put(request,L"folder",folder);
      Put(request,L"key",std::wstring(keys.GetAt(0).GetString()));
      Put(request,L"menuRevision",static_cast<double>(layoutRevision));
      Close();
      app.Request(request);
      return;
    }
    if(id==L"native-direct"){DirectNative();return;}
    if(id==L"native-locate"){Close();Request(L"dismiss");requestId=NewRequestId();AllowSetForegroundWindow(app.parent);Request(L"locate");return;}
    if(id==L"retry-more"){
      fullLoading=true;fullNavigation=navigation;LoadFull();return;
    }
    if(id==L"grid-settings"){
      Close();if(physical)Request(L"dismiss");w->BeginGridEdit();return;
    }
    if(id.starts_with(L"send-device:")){
      if(!physical||!keys.Size()||!recycleDockKey.empty()){Cancel();return;}
      Close();Request(id);return;
    }
    if(id==L"interconnect-settings"){
      Close();if(physical)Request(L"dismiss");JsonObject request;Put(request,L"op",std::wstring(L"desktop-action"));Put(request,L"kind",std::wstring(L"interconnect"));Put(request,L"board",board);app.Request(request);return;
    }
    if(id.rfind(L"todo-",0)==0){auto tile=w->Find(w->focusKey);if(!tile||!tile->card||(Str(tile->card,L"type")!=L"system.todo"&&Str(tile->card,L"type")!=L"system.week"))return;Close();
        if(id==L"todo-today"){w->todoSelectedDays[tile->key]=NativeTodoToday();w->todoScrolls[tile->key]=0;w->DrawCards(true,L"system.week");}else w->CardAction(tile->key,id,-1);return;}
    if(id==L"encodeck-configure"){
      auto tile=w->Find(w->focusKey);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.encodeck")return;
      parents.push_back({entries,path});JsonArray rows;
      rows.Append(Row(L"encodeck-location",L"指定 EncoDeck 安装位置",L"folder"));
      rows.Append(Row(L"encodeck-restart",L"重启 EncoDeck",L"refresh"));
      rows.Append(Row(L"encodeck-open",L"打开主界面",L"open"));
      Display(rows);return;
    }
    if(id==L"desktop-sort"){
      parents.push_back({entries,path});JsonArray rows;auto b=app.model.Find(board);
      auto checked=[&](std::wstring const &id,std::wstring const &label,bool on){auto row=Row(id,label,L"");row.Insert(L"checked",JsonValue::CreateBooleanValue(on));rows.Append(row);};
      checked(L"sort-mode:custom",L"magic 视界自定义排序",!b||b->sortMode==L"custom");
      rows.Append(Row(L"sort-divider",L"",L"",false,L"separator"));
      for(auto const &[mode,label]:std::vector<std::pair<std::wstring,std::wstring>>{{L"name",L"名称"},{L"size",L"大小"},{L"type",L"项目类型"},{L"modified",L"修改日期"}})checked(L"sort-mode:"+mode,label,b&&b->sortMode==mode);
      rows.Append(Row(L"direction-divider",L"",L"",false,L"separator"));
      checked(L"sort-ascending",L"递增",!b||!b->sortDescending);checked(L"sort-descending",L"递减",b&&b->sortDescending);
      rows.Append(Row(L"sort-help",L"逐页排序 · 卡片与大文件夹固定 · Ctrl+Z 撤销",L"",false,L"header"));
      Display(rows);return;
    }
    if(id.rfind(L"sort-mode:",0)==0||id==L"sort-ascending"||id==L"sort-descending"){
      auto b=app.model.Find(board);if(!b)return;
      auto mode=id.rfind(L"sort-mode:",0)==0?id.substr(10):b->sortMode;
      bool descending=id==L"sort-descending"?true:id==L"sort-ascending"?false:b->sortDescending;
      Close();if(physical)Request(L"dismiss");JsonObject r;Put(r,L"op",std::wstring(L"desktop-sort"));Put(r,L"board",board);Put(r,L"mode",mode);r.Insert(L"descending",JsonValue::CreateBooleanValue(descending));app.Request(r);return;
    }
    if(id==L"desktop-organize"){
      Close();if(physical)Request(L"dismiss");JsonObject r;Put(r,L"op",std::wstring(L"desktop-organize"));Put(r,L"board",board);app.Request(r);return;
    }
    if (id == L"retry") {
      if(desktopFailed){
        auto retry=Menus(app).levels[0].opened;
        Request(L"dismiss");requestId=NewRequestId();ResetPreparedChildren();
        parents.clear();path.clear();levels.resize(1);entries=rootEntries;
        Menus(app).HideFrom(1);
        DesktopRoot(false);
        if(live&&(retry==L"desktop-new"||retry==L"more"))Menus(app).Dispatch(0,retry);
        return;
      }
      Request(L"dismiss");
      requestId=NewRequestId();
      readyFull=nullptr;prefetchPending=false;optimized=false;ResetPreparedChildren();shellEntries.clear();moreEntries=JsonArray{};
      QueryRoot();
      return;
    }
    if(id==L"desktop-new"&&!shellEntries.contains(id)){
      parents.push_back({entries,path});
      Display(NewRows({},physical));return;
    }
    if(id==L"desktop-create-folder"||id==L"desktop-create-text"){
      Close();if(!FolderBackground())Request(L"dismiss");JsonObject r;Put(r,L"op",std::wstring(L"desktop-create"));Put(r,L"board",board);
      if(FolderBackground()){Put(r,L"folder",folder);Put(r,L"menuRevision",static_cast<double>(layoutRevision));Put(r,L"requestId",requestId);}
      Put(r,L"action",std::wstring(id==L"desktop-create-folder"?L"folder":L"text"));Put(r,L"x",static_cast<double>(cell.x));Put(r,L"y",static_cast<double>(cell.y));app.Request(r);return;
    }
    if(id==L"desktop-refresh"){
      Close();Request(L"dismiss");w->RefreshDesktop();return;
    }
    if(id==L"desktop-display"||id==L"desktop-personalize"){
      AllowSetForegroundWindow(app.parent);SetWindowPos(w->hwnd,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
      Close();Request(L"dismiss");JsonObject r;
      Put(r,L"op",std::wstring(L"desktop-action"));Put(r,L"board",board);
      Put(r,L"kind",std::wstring(id==L"desktop-display"?L"display":L"personalize"));app.Request(r);return;
    }
    if (id == L"back") {
      if (parents.empty()) {
        path.clear();
        Display(rootEntries);
      } else {
        auto prior = parents.back();
        parents.pop_back();
        path = prior.second;
        Display(prior.first);
      }
      return;
    }
    if (id == L"pages" || id == L"screens" || id == L"folders" ||
        id == L"unplaced" || id.rfind(L"pending-page:", 0) == 0) {
      parents.push_back({entries, path});
      JsonArray rows;
      auto b = app.model.Find(board);
      int i = 0;
      if (b && (id == L"unplaced" || id.rfind(L"pending-page:", 0) == 0)) {
        if (id == L"unplaced" && b->unplaced.size() > 120) {
          for (size_t start = 0; start < b->unplaced.size(); start += 120)
            rows.Append(Row(
                L"pending-page:" + std::to_wstring(start),
                L"项目 " + std::to_wstring(start + 1) + L"–" +
                    std::to_wstring(std::min(start + 120, b->unplaced.size())),
                L"folder", true, L"submenu"));
        } else {
          size_t start =
              id == L"unplaced"
                  ? 0
                  : static_cast<size_t>(_wtoi(id.substr(13).c_str()));
          for (size_t j = start; j < b->unplaced.size() && j < start + 120;
               j++) {
            auto const &[key, name] = b->unplaced[j];
            auto rowId = L"restore:" + std::to_wstring(j);
            destinations[rowId] = key;
            rows.Append(Row(rowId, L"恢复 · " + name, L"add"));
          }
        }
      } else if (id == L"pages" && b) {
        rows.Append(Row(L"page-before",L"在前面新建页面",L"add",b->pages.size()<static_cast<size_t>(b->pageLimit)));
        for (auto const &p : b->pages) {
          auto key = L"page:" + std::to_wstring(i++);
          destinations[key] = p;
          auto row = Row(key, L"第 " + std::to_wstring(i) + L" 页", L"pages");
          row.Insert(L"checked", JsonValue::CreateBooleanValue(p == b->pageId));
          rows.Append(row);
        }
        rows.Append(Row(L"page-after",L"在后面新建页面",L"add",b->pages.size()<static_cast<size_t>(b->pageLimit)));
      } else if (id == L"screens") {
        for (auto const &other : app.model.boards)
          if (other.id != board) {
            auto key = L"screen:" + std::to_wstring(i++);
            destinations[key] = other.id;
            rows.Append(Row(key, other.name, L"display"));
          }
      } else if (id == L"folders" && b) {
        for (auto const &t : b->tiles)
          if (!t.folder.empty() && t.folder != w->folderId) {
            auto key = L"folder:" + std::to_wstring(i++);
            destinations[key] = t.folder;
            rows.Append(Row(key, t.name, L"folder"));
          }
      }
      if (rows.Size() == 0)
        rows.Append(Row(L"empty", L"暂无可用目标", L"", false));
      Display(rows);
      return;
    }
    if (shellEntries.contains(id)) {
      auto v = shellEntries[id];
      if (Bool(v, L"disabled"))
        return;
      if (Str(v, L"key") == L"refresh") {
        Close();
        Request(L"dismiss");
        w->RefreshDesktop();
        return;
      }
      if (Str(v, L"key") == L"rename" && !RecycleBin()) {
        Close();
        Request(L"dismiss");
        w->Rename();
        return;
      }
      if(Str(v,L"key")==L"paste"&&keys.Size()==0){
        Close();if(!FolderBackground())Request(L"dismiss");JsonObject r;Put(r,L"op",std::wstring(L"clipboard"));Put(r,L"board",board);Put(r,L"action",std::wstring(L"paste"));r.Insert(L"keys",keys);
        if(FolderBackground()){Put(r,L"folder",folder);Put(r,L"menuRevision",static_cast<double>(layoutRevision));Put(r,L"requestId",requestId);}
        Put(r,L"x",static_cast<double>(cell.x));Put(r,L"y",static_cast<double>(cell.y));auto state=w->providerState;app.Request(r,[state](JsonObject const &reply){if(auto window=Live(state);window&&Bool(reply,L"ok")){auto data=reply.GetNamedObject(L"result");window->pendingCreatedPage=Str(data,L"page");window->pendingCreatedKeys.clear();for(auto const &key:data.GetNamedArray(L"keys"))window->pendingCreatedKeys.insert(std::wstring(key.GetString()));window->Apply();}});return;
      }
      auto next = path;
      next.push_back(static_cast<int>(Num(v, L"index")));
      JsonArray commandPath;
      for (auto n : next)
        commandPath.Append(JsonValue::CreateNumberValue(n));
      if (Bool(v, L"submenu")) {
        if (path.size() >= 16)
          return;
        bool desktopNew=keys.Size()==0&&path.empty()&&Str(v,L"key")==L"new";
        parents.push_back({entries, path});
        auto self = shared_from_this();
        auto sequence = navigation;
        Children(next,
            [self, next, sequence, desktopNew](JsonObject const &reply) {
              if (!self->live || self->navigation != sequence || !self->CurrentDesktop())
                return;
              JsonArray rows;
              if (Bool(reply, L"ok")) {
                self->path = next;
                auto values = self->Compact(
                    reply.GetNamedObject(L"result").GetNamedArray(L"items"));
                for (auto const &v : values)
                  rows.Append(v);
              } else if(!desktopNew)
                rows.Append(Row(L"error", Str(reply, L"error"), L"", false));
              if(desktopNew)rows=self->NewRows(rows,true);
              else if(!rows.Size())rows.Append(Row(L"empty",L"没有可用的子选项",L"",false));
              self->Display(rows);
            });
        return;
      }
      // A selected Shell verb may open confirmation, progress or Properties UI.
      // Relay this gesture to our controller, then only its claimed Shell worker.
      AllowSetForegroundWindow(app.parent);
      if(recycleDockKey.empty()&&keys.Size()==0&&(Str(v,L"key")==L"personalize"||Str(v,L"key")==L"display")){
        SetWindowPos(w->hwnd,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
      }
      Close();
      Request(L"invoke", commandPath);
      return;
    }
    if (id == L"more") {
      parents.push_back({entries,path});path.clear();
      if(!optimized){
        bool recycle=std::any_of(moreEntries.begin(),moreEntries.end(),[](auto const &v){return Str(v.GetObject(),L"key")==L"empty-bin";});
        if(!recycle){Display(MoreRows());return;}
        auto self=shared_from_this();auto sequence=navigation;
        Request(L"items",{},[self,sequence](JsonObject const &reply){
          if(!self->live||self->navigation!=sequence)return;
          if(Bool(reply,L"ok"))self->moreEntries=reply.GetNamedObject(L"result").GetNamedArray(L"items");
          self->Display(self->MoreRows());
        });return;
      }
      // A completed preload is already in the renderer. No extra round trip,
      // loading placeholder, second layout or restarted reveal animation.
      if(readyFull){ShowFull(readyFull);return;}
      fullLoading=true;fullNavigation=navigation;
      if(!prefetchPending){
        if(pasteMoreReady)PrefetchFull();else LoadFull();
      }
      return;
    }
    JsonObject r;
    Put(r, L"board", board);
    Put(r,L"x",static_cast<double>(cell.x));Put(r,L"y",static_cast<double>(cell.y));
    auto tile = w->Find(w->focusKey);
    if (id == L"new-card") {
      Close();
      if (physical)
        Request(L"dismiss");
      JsonObject p, data, account, payload, anchor;
      Put(p, L"kind", std::wstring(L"@magic/card-picker"));
      Put(p, L"token", std::wstring(L"local-card-picker"));
      Put(anchor, L"x", static_cast<double>(point.x));
      Put(anchor, L"y", static_cast<double>(point.y));
      payload.Insert(L"desiredPosition", anchor);
      Put(payload, L"alignX", std::wstring(L"Center"));
      Put(payload, L"alignY", std::wstring(L"Center"));
      data.Insert(L"dark",
                  JsonValue::CreateBooleanValue(Preview70Theme::systemDark));
      data.Insert(L"rows", JsonArray{});
      Put(data, L"title", std::wstring(L"新建卡片"));
      p.Insert(L"data", data);
      p.Insert(L"account", account);
      p.Insert(L"payload", payload);
      app.popup->pickerBoard = board;
      app.popup->pickerCell=cell;app.popup->pickerHasCell=true;
      app.popup->Show(p);
      return;
    }
    if(id==L"page-delete"&&(deletablePage.empty()||deletablePage!=DeletablePage())){Cancel();return;}
    Close();
    if (physical)
      Request(L"dismiss");
    if (id == L"rename") {
      w->Rename();
      return;
    }
    if(id==L"expand-windows-folder"&&tile&&keys.Size()==1&&CanExpandFolder(*tile,w->folderId.empty())){
      Put(r,L"op",std::wstring(L"expand-windows-folder"));Put(r,L"itemId",tile->key.substr(5));Put(r,L"sourceFolder",w->folderId);Put(r,L"menuRevision",static_cast<double>(layoutRevision));AllowSetForegroundWindow(app.parent);app.Request(r);return;
    }
    if(id==L"restore-windows-folder"){
      if(!tile||tile->folder.empty()||tile->sourceDirectory.empty()||keys.Size()!=1)return;
      Put(r,L"op",std::wstring(L"folder-action"));Put(r,L"kind",id);Put(r,L"folderId",tile->folder);
      Put(r,L"menuRevision",static_cast<double>(layoutRevision));app.Request(r);return;
    }
    if (id == L"folder-open") {
      w->Activate(w->focusKey);
      return;
    }
    if (id == L"move-out") {
      w->MoveTo(board, true);
      return;
    }
    if (id.rfind(L"screen:", 0) == 0) {
      w->MoveTo(destinations[id]);
      return;
    }
    if (id.rfind(L"folder:", 0) == 0) {
      Put(r, L"op", std::wstring(L"moveAuto"));
      r.Insert(L"drag", w->DragPayload(w->focusKey));
      Put(r, L"destination", board);
      Put(r, L"destinationFolder", destinations[id]);
      app.Request(r);
      return;
    }
    if (id.rfind(L"restore:", 0) == 0) {
      Put(r, L"op", std::wstring(L"unplaced-action"));
      Put(r, L"kind", std::wstring(L"restore"));
      Put(r, L"key", destinations[id]);
    } else if (id == L"new-folder")
      Put(r, L"op", std::wstring(L"new-folder"));
    else if (id == L"page-before" || id == L"page-after") {
      Put(r, L"op", std::wstring(L"page-add"));
      r.Insert(L"before", JsonValue::CreateBooleanValue(id == L"page-before"));
      r.Insert(L"edge",JsonValue::CreateBooleanValue(true));
    } else if (id == L"page-delete") {
      Put(r, L"op", std::wstring(L"page-delete"));
      Put(r, L"page", deletablePage);
    } else if (id.rfind(L"page:", 0) == 0) {
      Put(r, L"op", std::wstring(L"page"));
      Put(r, L"page", destinations[id]);
    } else if (tile && tile->card) {
      if(Str(tile->card,L"type")==L"system.countdown"&&
          (id==L"countdown-background"||id==L"countdown-reset"||id==L"countdown-clear"||id==L"countdown-ultra"||id==L"countdown-mist")){
        if(layoutRevision!=app.model.revision)return;
        if(id==L"countdown-background")AllowSetForegroundWindow(app.parent);
        w->CardAction(tile->key,id);
        return;
      }
      if (id==L"recorder-folder" && Str(tile->card,L"type")==L"system.recorder") {
        w->CardAction(tile->key,id);
        return;
      }
      if (id==L"weibo-refresh" || id==L"weibo-more" || id==L"handoff-edit" || id==L"handoff-text" || id == L"honor-refresh" || id==L"honor-restore" || id == L"image-copy" || id == L"image-save" || id == L"image-clear" || id == L"weather-refresh" || id == L"weather-city" || id == L"weather-info" || id == L"encodeck-refresh" || id == L"encodeck-location" || id == L"encodeck-restart" || id == L"encodeck-open") {
        w->CardAction(tile->key,id);
        return;
      }
      if(id.rfind(L"shortcut:",0)==0){
        w->CardAction(tile->key,L"shortcut",_wtoi(id.substr(9).c_str()));
        return;
      }
      if (id == L"card-stack-next" || id == L"card-stack-unfuse" || id == L"card-stack-dissolve") {
        JsonObject stackReq;
        Put(stackReq, L"op", id == L"card-stack-next" ? L"card-stack-switch" : id);
        Put(stackReq, L"board", w->boardId);
        Put(stackReq, L"cardId", Str(tile->card, L"id"));
        if (id == L"card-stack-next") Put(stackReq, L"delta", 1.0);
        w->app.Request(stackReq);
        return;
      }
      if (id == L"card-cleanup" || id == L"card-remove") {
        w->CardAction(tile->key,
                      id == L"card-cleanup" ? L"cleanup" : L"remove");
        return;
      }
      Put(r, L"op", std::wstring(L"card-action"));
      Put(r, L"cardId", Str(tile->card, L"id"));
      if(id==L"media-sources"&&Str(tile->card,L"type")==L"system.media"){
        Put(r,L"kind",std::wstring(L"media-sources"));
      }else if(id.starts_with(L"media-unpin-application:")&&Str(tile->card,L"type")==L"system.media"){
        Put(r,L"kind",std::wstring(L"media-unpin-application"));Put(r,L"sessionId",id.substr(24));
      }else if(id.starts_with(L"media-cover:")&&Str(tile->card,L"type")==L"system.media"){
        auto value=id.substr(12);if(value!=L"clear"&&value!=L"ultra"&&value!=L"mist")return;
        auto settings=JsonObject::Parse(tile->card.GetNamedObject(L"settings",JsonObject{}).Stringify());Put(settings,L"coverAppearance",value);Put(r,L"kind",std::wstring(L"configure"));r.Insert(L"settings",settings);
        w->ChangeCardContent(*tile,[&]{tile->card.Insert(L"settings",settings);});
      }else if(id.starts_with(L"bili-rotation:")&&Str(tile->card,L"type")==L"system.bilibili"){
        int value=_wtoi(id.substr(14).c_str());if(value!=0&&value!=3000&&value!=4500&&value!=7000)return;
        Put(r,L"kind",std::wstring(L"configure"));auto settings=JsonObject::Parse(tile->card.GetNamedObject(L"settings",JsonObject{}).Stringify());
        settings.Insert(L"rotationMs",JsonValue::CreateNumberValue(value));r.Insert(L"settings",settings);
      }else if((id==L"weather-view:hourly"||id==L"weather-view:daily") && Str(tile->card,L"type")==L"system.weather"){
        Put(r,L"kind",std::wstring(L"configure"));auto settings=JsonObject::Parse(tile->card.GetNamedObject(L"settings",JsonObject{}).Stringify());
        Put(settings,L"forecastView",id.substr(13));r.Insert(L"settings",settings);w->weatherHourPages.erase(tile->key);
      } else if(id==L"clock-adaptive-ink"&&Str(tile->card,L"type")==L"system.clock"){
        Put(r,L"kind",std::wstring(L"configure"));
        r.Insert(L"settings",NativeClockContrast::Toggle(tile->card.GetNamedObject(L"settings",JsonObject{})));
      } else if (id.rfind(L"font:", 0) == 0 || id.rfind(L"weight:",0)==0) {
        Put(r, L"kind", std::wstring(L"configure"));
        auto settings = tile->card.GetNamedObject(L"settings");
        bool weight=id.rfind(L"weight:",0)==0;
        Put(settings, weight?L"fontWeight":L"fontSize",
            static_cast<double>(_wtoi(id.substr(weight?7:5).c_str())));
        r.Insert(L"settings", settings);
      } else
        return;
    } else if (tile && !tile->folder.empty()) {
      Put(r, L"op", std::wstring(L"folder-action"));
      Put(r, L"folderId", tile->folder);
      Put(r,L"menuRevision",static_cast<double>(layoutRevision));if(id==L"folder-dissolve")AllowSetForegroundWindow(app.parent);
      if(NativeFolderAddress::Command(id)){
        if(keys.Size()!=1||!NativeFolderAddress::Offered(!tile->sourceDirectory.empty(),tile->hasSourceShortcut,tile->hasDirectoryLink)||id==L"folder-address-clear"&&!tile->hasDirectoryLink)return;
        AllowSetForegroundWindow(app.parent);Put(r,L"kind",id);app.Request(r);return;
      }
      if(id==L"folder-dissolve"){
        if(tile->hasDirectoryLink)return;
        Put(r,L"kind",std::wstring(L"dissolve"));auto generation=app.PrepareFolderDissolve(*w,*tile);
        if(!app.Request(r)&&generation&&app.cardLifecycleGeneration==generation)app.CancelCardLifecycle();
        return;
      }
      else if(id==L"folder-count"||id==L"folder-names"){
        Put(r,L"kind",id);
        r.Insert(L"show",JsonValue::CreateBooleanValue(id==L"folder-count"?!tile->showItemCount:!tile->showFolderName));
      }else if(id==L"cover:standard"||id==L"cover:grid-3x3"||id==L"cover:app-drawer"||id==L"cover:hero"){
        auto b=app.model.Find(board);if(!b)return;
        auto position=b->positions.find(tile->key);if(position==b->positions.end())return;
        auto size=position->second;
        if(id==L"cover:app-drawer"&&(size.w<2||size.w%2))return;
        Put(r,L"kind",std::wstring(L"resize"));
        Put(r,L"columns",static_cast<double>(size.w));Put(r,L"rows",static_cast<double>(size.h));
        if(id!=L"cover:standard")Put(r,L"coverLayout",id.substr(6));
        w->RequestFolderStyle(r,*tile);
        return;
      }else return;
    } else
      return;
    app.Request(r);
  }
  static void Open(Window &window, POINT point, std::wstring automatic = L"",bool permanentDelete=false) {
    auto state = std::make_shared<NativeDesktopMenu>(window, point);
    state->automatic = automatic;
    state->permanentDelete=permanentDelete&&automatic==L"delete"&&state->keys.Size()>0&&
        std::all_of(state->keys.begin(),state->keys.end(),[](auto const &key){return std::wstring_view(key.GetString()).starts_with(L"item:");});
    auto &app = window.app;
    if (!app.popup)
      app.popup = std::make_unique<NativePopup>(app);
    app.popup->Hide();
    auto &menus=Menus(app);
    menus.Begin(point,L"desktop",[state](size_t depth,std::wstring const &id){state->ActionAt(depth,id);},[state](){state->Cancel();});
    if(window.folderId.empty())if(auto tile=window.Find(window.focusKey);tile&&window.ResponsiveDefinition(*tile)){
        menus.AvoidCard(window,*tile);
    }else if(tile&&!tile->folder.empty()){
        auto cover=window.CoverLayout(*tile,window.RootBounds(tile->key));
        POINT client{0,0};ClientToScreen(window.hwnd,&client);float scale=window.dpi/96;
        menus.folderBounds=RECT{client.x+static_cast<LONG>(std::floor(cover.bounds.left*scale)),
            client.y+static_cast<LONG>(std::floor(cover.bounds.top*scale)),
            client.x+static_cast<LONG>(std::ceil(cover.bounds.right*scale)),
            client.y+static_cast<LONG>(std::ceil((tile->HasFolderCaption()?cover.Caption().bottom:cover.bounds.bottom)*scale))};
    }
    window.ShowFolderResizeGrip(menus.folderBounds?window.focusKey:L"");
    menus.prepare=[state](size_t depth,std::wstring const &id){state->PrepareAt(depth,id);};
    state->Root();
  }
  static void OpenSort(Window &window){
    if(window.folderId.empty()||window.closing||window.renaming||window.dragging)return;
    auto board=window.app.model.Find(window.boardId);if(!board)return;
    auto tile=std::find_if(board->tiles.begin(),board->tiles.end(),[&](auto const &tile){return tile.folder==window.folderId;});if(tile==board->tiles.end())return;
    auto header=NativeFolderSort::Header(window.panelRect);
    POINT point{static_cast<LONG>(std::lround(header.sort.right*window.dpi/96)),static_cast<LONG>(std::lround((header.sort.bottom+6)*window.dpi/96))};ClientToScreen(window.hwnd,&point);
    auto state=std::make_shared<NativeDesktopMenu>(window,point);state->folderSort=NativeFolderSort::Capture(window.boardId,*tile,state->layoutRevision);
    auto &menus=Menus(window.app);menus.Begin(point,L"desktop",[state](size_t depth,std::wstring const &id){state->ActionAt(depth,id);},[state](){state->Cancel();});
    menus.rootAlignX=L"End";state->Display(NativeFolderSort::Options(*state->folderSort));
  }
};
// The Dock supplies only its offered module identity; Shell selection and
// command IDs still belong to the same bounded backend lease as desktop menus.
inline void NativeBar::RecycleMenu(int index){
    if(!dock||index<0||index>=static_cast<int>(entries.size())||Str(entries[index],L"nativeModule")!=L"magic.recycle")return;
    auto targetBoard=PageBoard();if(!targetBoard)return;
    Window *desktop=nullptr;for(auto const &candidate:app.windows)if(candidate->boardId==targetBoard->id&&candidate->folderId.empty()){desktop=candidate.get();break;}
    if(!desktop)return;
    auto item=entries[index];auto key=Str(item,L"key");if(key.empty())key=Str(item,L"id");if(key.empty())return;
    auto rowId=rows[index].id,boardId=targetBoard->id;auto source=life;
    POINT point{};GetCursorPos(&point);
    auto state=std::make_shared<NativeDesktopMenu>(*desktop,point);
    state->recycleControls.Append(NativeDesktopMenu::Row(L"recycle-module-icon",BarText(L"context_menu.edit_icon"),L"edit"));
    state->recycleControls.Append(NativeDesktopMenu::Row(L"recycle-module-remove",BarText(L"context_menu.remove_module"),L"delete"));
    state->keys=JsonArray{};state->folder.clear();state->recycleDockKey=key;state->recycleMonitor=monitor;state->recycleWindow=hwnd;
    state->recycleAlive=[source,rowId,key,boardId](){
      if(!source->owner)return false;auto bar=static_cast<NativeBar*>(source->owner);
      auto board=bar->PageBoard();if(!bar->dock||!IsWindow(bar->hwnd)||!board||board->id!=boardId)return false;
      for(size_t i=0;i<bar->rows.size()&&i<bar->entries.size();++i)if(bar->rows[i].id==rowId){
        auto entry=bar->entries[i];auto current=Str(entry,L"key");if(current.empty())current=Str(entry,L"id");
        return current==key&&Str(entry,L"nativeModule")==L"magic.recycle";
      }
      return false;
    };
    state->recycleClosed=[source](){if(source->owner){auto bar=static_cast<NativeBar*>(source->owner);bar->menuOpen=false;bar->ScheduleHide();}};
    state->recycleModule=[source,rowId](std::wstring const &verb){
      if(!source->owner)return;auto bar=static_cast<NativeBar*>(source->owner);
      for(size_t i=0;i<bar->rows.size()&&i<bar->entries.size();++i)if(bar->rows[i].id==rowId&&Str(bar->entries[i],L"nativeModule")==L"magic.recycle"){
        bar->SendBar(verb,L"",static_cast<int>(i));return;
      }
    };
    HideBarTooltip();KillTimer(hwnd,94);KillTimer(hwnd,100);shell.HidePreview(this);DockPointerLeft(false);
    if(app.popup)app.popup->Hide();
    auto &menus=Menus(app);menus.Begin(point,L"desktop",[state](size_t depth,std::wstring const &id){state->ActionAt(depth,id);},[state](){state->Cancel();});
    menus.prepare=[state](size_t depth,std::wstring const &id){state->PrepareAt(depth,id);};
    auto side=Str(settings,L"position");menus.rootAlignX=side==L"Left"?L"Start":side==L"Right"?L"End":L"Center";menus.rootAlignY=side==L"Top"?L"Start":side==L"Bottom"?L"End":L"Center";
    menus.barSide=side.empty()?L"Bottom":side;menus.barBoundary=side==L"Top"?full.bottom:side==L"Left"?full.right:side==L"Right"?full.left:full.top;
    if(side==L"Top")menus.origin.y=full.bottom;
    else if(side==L"Left")menus.origin.x=full.right;
    else if(side==L"Right")menus.origin.x=full.left;
    else menus.origin.y=full.top;
    menuItemKey.clear();menuJumpStamp.clear();menuOpen=true;state->Root();
}
inline void Window::OpenFolderSort(){NativeDesktopMenu::OpenSort(*this);}
