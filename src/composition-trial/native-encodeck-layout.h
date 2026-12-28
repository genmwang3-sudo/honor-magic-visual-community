#pragma once
// Shared native card layout. Capability indices remain the provider's indices.
inline constexpr wchar_t const *EncoModes[]={L"NoiseCancellation",L"Adaptive",L"Transparency",L"Off"};
inline constexpr wchar_t const *EncoLabels[]={L"降噪",L"自适应",L"通透",L"关闭"};
inline D2D1_RECT_F EncoModeRect(unsigned i,float width=376){float cell=(width-28)/4,x=14+i*cell;return{x,120,x+cell-4,148};}
inline D2D1_RECT_F EncoLevelRect(unsigned i,float width=376,unsigned count=4){float cell=(width-28)/std::max(1u,count),x=14+i*cell;return{x,154,x+cell-4,178};}
inline D2D1_RECT_F EncoVolumeTrack(float width=376){return {57,90,width-62,112};}
inline std::wstring EncoAudioName(std::wstring const &value){
 std::wstring lower(value.size(),L'\0');if(!value.empty())LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,value.data(),static_cast<int>(value.size()),lower.data(),static_cast<int>(lower.size()),nullptr,nullptr,0);
 std::wstring result;for(auto c:lower){WORD type=0;if(GetStringTypeW(CT_CTYPE1,&c,1,&type)&&(type&(C1_ALPHA|C1_DIGIT)))result+=c;}return result;
}
inline std::wstring EncoAudioTarget(JsonObject const &headset,JsonObject const &audio){
 if(!headset||!audio||!Bool(headset,L"deviceConnected")||!Bool(audio,L"available"))return L"";
 auto name=EncoAudioName(Str(headset,L"deviceName")),id=Str(audio,L"defaultDeviceId");if(name.size()<4||id.empty()||EncoAudioName(Str(audio,L"defaultDeviceName")).find(name)==std::wstring::npos)return L"";
 int matches=0;std::wstring found;for(auto const &value:audio.GetNamedArray(L"devices",JsonArray{})){auto item=value.GetObject();if(EncoAudioName(Str(item,L"name")).find(name)!=std::wstring::npos){++matches;found=Str(item,L"id");}}
 return matches==1&&found==id?id:L"";
}
inline int EncoModeIndex(JsonArray const &modes,unsigned slot){for(unsigned i=0;i<modes.Size()&&i<4;i++)if(Str(modes.GetAt(i).GetObject(),L"mode")==EncoModes[slot])return static_cast<int>(i);return -1;}
inline D2D1_RECT_F EncoModeBox(JsonArray const &modes,unsigned slot,float width){unsigned count=0,rank=0;for(unsigned i=0;i<4;i++)if(EncoModeIndex(modes,i)>=0){if(i<slot)++rank;++count;}float cell=(width-28)/std::max(1u,count),x=14+rank*cell;return {x,120,x+cell-4,148};}
inline bool EncoContains(D2D1_RECT_F r,float x,float y){return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;}
inline bool EncoNeedsLocation(std::wstring const &status){
 return status==L"not-found"||status==L"invalid-path"||status==L"multiple-instances";
}
inline std::pair<std::wstring,int> EncoAction(JsonObject const &data,float x,float y,float w=376){
 if(EncoContains({w-38,10,w-10,42},x,y))return{L"encodeck-open",-1};
 if(!data||!Bool(data,L"available")||!Bool(data,L"deviceConnected")){
  if(y<90)return{};
  return {data&&EncoNeedsLocation(Str(data,L"providerStatus"))?L"encodeck-location":L"encodeck-connect",-1};
 }
 if(!Bool(data,L"controlReady")||!Bool(data,L"canSetNoise"))return{};
 auto modes=data.GetNamedArray(L"modes",JsonArray{}),levels=data.GetNamedArray(L"levels",JsonArray{});
 for(unsigned i=0;i<4;i++){int index=EncoModeIndex(modes,i);if(index>=0&&Bool(modes.GetAt(index).GetObject(),L"enabled")&&EncoContains(EncoModeBox(modes,i,w),x,y))return{L"encodeck-mode",static_cast<int>(Num(modes.GetAt(index).GetObject(),L"index",index))};}
 for(unsigned i=0;i<levels.Size()&&i<4;i++){auto level=levels.GetAt(i).GetObject();int index=static_cast<int>(Num(level,L"index",-1));if(index>=0&&Bool(level,L"enabled")&&EncoContains(EncoLevelRect(i,w,levels.Size()),x,y))return{L"encodeck-level",index};}return{};
}

inline void EncoOpenIcon(NativePaint &p,D2D1_RECT_F r,D2D1_COLOR_F ink){p.Icon(L"external-link",r,ink);}
inline void EncoIcon(NativePaint &p,unsigned mode,D2D1_RECT_F r,D2D1_COLOR_F ink){
    constexpr wchar_t const *keys[]={L"headphones",L"locate",L"volume-2",L"circle-off"};p.Icon(keys[std::min(mode,3u)],r,ink);
}
inline void PaintNativeEnco(Window &window,NativePaint &p,Tile const &tile,float w,float h,bool retainSlider=true){
 auto data=window.app.model.encodeckData,audio=window.app.model.encodeckAudioData;auto ink=p.theme.Ink(),muted=p.theme.MaterialMuted(),accent=p.theme.Accent();
 bool linked=data&&Bool(data,L"deviceConnected"),ready=linked&&Bool(data,L"controlReady")&&Bool(data,L"canSetNoise"),connecting=Bool(data,L"connecting");
 p.Fill({14,10,42,38},p.theme.SectionFilm(),8);EncoIcon(p,0,{20,16,36,32},muted);
 auto name=Str(data,L"deviceName");p.Text(name.empty()?L"EncoDeck 耳机":name,{52,8,w-46,28},12.5f,ink,600);
 auto provider=linked?std::wstring{}:Str(data,L"providerStatus");bool stopped=provider==L"installed-not-running";
 auto status=stopped?L"EncoDeck 未启动":provider==L"invalid-path"?L"安装位置已失效":provider==L"not-found"?L"未找到 EncoDeck":provider==L"multiple-instances"?L"检测到多个 EncoDeck 实例":L"未连接 · 保留上次读数";
 p.Text(connecting?L"正在连接…":ready?L"已连接 · 可调整":linked?L"已连接 · 控制暂不可用":status,{52,28,w-44,44},9,muted);
 EncoOpenIcon(p,{w-31,17,w-15,33},muted);
 int n=0;for(auto key:{L"left",L"right",L"case"}){
  auto value=data?data.TryLookup(key):nullptr;auto b=value&&value.ValueType()==JsonValueType::Object?value.GetObject():JsonObject{};
  double level=Num(b,L"level",-1);bool stale=!linked||Bool(b,L"stale",true);auto color=stale?muted:level<=15?D2D1::ColorF(p.theme.dark?0xff8b91:0xc93443):ink;
  float cell=(w-36)/3,left=14+n*(cell+4),center=left+cell/2;
  p.Fill({left,48,left+cell,83},p.theme.SectionFilm(),6);
  p.Icon(L"battery",{center-38,51,center-20,67},color);if(level>=0){auto fill=stale?muted:D2D1::ColorF(level<=15?0xef4444:level<=30?0xf59e0b:0x10b981);p.Fill({center-34.5f,56.5f,center-34.5f+9.f*static_cast<float>(level)/100,61.5f},fill,.7f);}p.Text(level>=0?CardNumber(level)+L"%":L"—",{center-15,47,left+cell-5,68},14,color,600);
  p.Text(n==0?L"左耳":n==1?L"右耳":L"充电盒",{left+4,67,left+cell-4,82},9,muted,400,DWRITE_TEXT_ALIGNMENT_CENTER);
  if(Bool(b,L"charging"))p.Icon(L"zap",{left+cell-13,68,left+cell-3,79},color);++n;
 }
 if(!linked){
  auto action=connecting?L"正在重新连接…":EncoNeedsLocation(provider)?L"指定安装位置":stopped?L"启动并连接 EncoDeck":L"连接耳机";
  p.Fill({14,90,w-14,h-10},p.theme.Raised(),7);p.Text(action,{14,90,w-14,h-10},11,accent,500,DWRITE_TEXT_ALIGNMENT_CENTER);return;
 }
 bool audioReady=!EncoAudioTarget(data,audio).empty();double volume=audio?std::clamp(Num(audio,L"volume"),0.,1.):0;bool mutedAudio=Bool(audio,L"muted");
 p.Icon(mutedAudio||volume==0?L"volume-x":L"volume-2",{18,94,34,110},audioReady?ink:muted);
 auto slider=window.encoSliders.find(tile.key);
 if(!retainSlider||!audioReady||slider==window.encoSliders.end()||!slider->second.root)p.Slider(EncoVolumeTrack(w),mutedAudio?0:volume,audioReady,9);
 p.Text(audioReady?CardNumber(volume*100)+L"%":L"—",{w-45,88,w-12,114},10,muted,400,DWRITE_TEXT_ALIGNMENT_TRAILING);
 auto modes=data.GetNamedArray(L"modes",JsonArray{}),levels=data.GetNamedArray(L"levels",JsonArray{});auto current=Str(data,L"noiseMode");
 for(unsigned slot=0;slot<4;slot++){
  int index=EncoModeIndex(modes,slot);if(index<0)continue;auto mode=modes.GetAt(index).GetObject();bool enabled=ready&&Bool(mode,L"enabled"),selected=Str(mode,L"mode")==current;
  auto rect=EncoModeBox(modes,slot,w);auto fill=selected?accent:p.theme.SectionFilm();if(!enabled)fill.a*=.45f;p.Fill(rect,fill,6);auto color=enabled?(selected?p.theme.OnAccent():ink):muted;
  EncoIcon(p,slot,{rect.left+7,rect.top+7,rect.left+21,rect.top+21},color);p.Text(EncoLabels[slot],{rect.left+25,rect.top,rect.right-3,rect.bottom},9.5f,color,500,DWRITE_TEXT_ALIGNMENT_CENTER);
 }
 for(unsigned i=0;i<levels.Size()&&i<4;i++){
  auto level=levels.GetAt(i).GetObject();bool selected=Bool(level,L"selected"),enabled=ready&&Bool(level,L"enabled");auto rect=EncoLevelRect(i,w,levels.Size());
  auto film=selected?p.theme.Accent(.14f):p.theme.SectionFilm();p.Fill(rect,film,5);p.Text(Str(level,L"label"),rect,9,enabled?(selected?accent:muted):muted,500,DWRITE_TEXT_ALIGNMENT_CENTER);
 }
}
inline void Window::ClearEncoSliders(){bool held=!encoVolumeKey.empty();encoVolumeKey.clear();encoVolumeDevice.clear();for(auto &[_,slider]:encoSliders)slider.Release();encoSliders.clear();encoVolumeFocus=false;if(held&&GetCapture()==hwnd)ReleaseCapture();}
inline void Window::SyncEncoSliders(){
 if(!pageLayer)return;auto board=app.model.Find(boardId);auto audio=app.model.encodeckAudioData;auto target=EncoAudioTarget(app.model.encodeckData,audio);bool enabled=!target.empty();std::set<std::wstring> live;
 if(!encoVolumeKey.empty()&&target!=encoVolumeDevice){encoVolumeKey.clear();encoVolumeDevice.clear();if(GetCapture()==hwnd)ReleaseCapture();}
 if(enabled&&board&&!sessionPaused)for(auto const &tile:board->tiles){
  if(!tile.card||Str(tile.card,L"type")!=L"system.encodeck"||live.size()>=8||!IsOnscreen(tile.key))continue;
  auto r=CardBounds(tile.key);auto size=NativeCardGeometry::RenderContent(tile,r);float scale=(r.right-r.left)/size.x;auto track=EncoVolumeTrack(size.x);
  D2D1_RECT_F centers{r.left+track.left*scale,r.top+track.top*scale,r.left+track.right*scale,r.top+track.bottom*scale};bool held=encoVolumeKey==tile.key;
  Preview70Theme theme{Preview70Theme::systemDark};auto &slider=encoSliders[tile.key];double volume=held?encoVolumeValue:Bool(audio,L"muted")?0:Num(audio,L"volume");
  slider.Sync(app.graphics.compositor,pageLayer,centers,{0,0,width,height},dpi/96,static_cast<float>(volume),true,held,NativeMotion(app.model),theme.SectionFilm(),theme.Accent(),9*scale);
  if(slider.root)slider.root.IsVisible(!DragSourceHidden(tile.key)&&!DropMotionOwns(tile.key)&&(!cardContentMotion.root||cardContentMotion.key!=tile.key));live.insert(tile.key);
 }
 for(auto i=encoSliders.begin();i!=encoSliders.end();)if(!live.contains(i->first)){i->second.Release();i=encoSliders.erase(i);}else ++i;
}
inline void Window::EncoVolumeSend(std::wstring const &key,std::wstring const &kind,double value){
 auto tile=Find(key);if(!tile||!tile->card)return;auto id=EncoAudioTarget(app.model.encodeckData,app.model.encodeckAudioData);if(id.empty()||(!encoVolumeDevice.empty()&&id!=encoVolumeDevice))return;
 JsonObject request;Put(request,L"op",std::wstring(L"card-action"));Put(request,L"board",boardId);Put(request,L"cardId",Str(tile->card,L"id"));Put(request,L"kind",kind);Put(request,L"deviceId",id);Put(request,L"value",std::clamp(value,0.,1.));app.Request(request);
}
inline bool Window::EncoPointer(UINT message,float x,float y){
 if(message==WM_CAPTURECHANGED){bool had=!encoVolumeKey.empty();encoVolumeKey.clear();encoVolumeDevice.clear();return had;}
 if(!encoVolumeKey.empty()){
  auto tile=Find(encoVolumeKey);if(!tile){encoVolumeKey.clear();return true;}auto r=CardBounds(tile->key);auto pt=NativeCardGeometry::Point(*tile,r,x,y);
  if(EncoAudioTarget(app.model.encodeckData,app.model.encodeckAudioData)!=encoVolumeDevice){encoVolumeKey.clear();if(GetCapture()==hwnd)ReleaseCapture();SyncEncoSliders();return true;}
  encoVolumeValue=NativeSlider::Fraction(EncoVolumeTrack(NativeCardGeometry::RenderContent(*tile,r).x),pt.x);bool released=message==WM_LBUTTONUP;
  if(auto i=encoSliders.find(encoVolumeKey);i!=encoSliders.end())i->second.Target(static_cast<float>(encoVolumeValue),!released,i->second.allowMotion);
  if(released){auto key=encoVolumeKey;EncoVolumeSend(key,L"encodeck-volume",encoVolumeValue);encoVolumeKey.clear();encoVolumeDevice.clear();ReleaseCapture();}
  return true;
 }
 if(message!=WM_LBUTTONDOWN)return false;encoVolumeFocus=false;auto tile=Find(Hit(x,y));if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.encodeck")return false;
 auto id=EncoAudioTarget(app.model.encodeckData,app.model.encodeckAudioData);if(id.empty())return false;auto pt=NativeCardGeometry::Point(*tile,CardBounds(tile->key),x,y);
 if(EncoContains({14,88,39,115},pt.x,pt.y)){EncoVolumeSend(tile->key,L"encodeck-mute",0);return true;}
 if(!EncoContains(NativeSlider::Body(EncoVolumeTrack(NativeCardGeometry::RenderContent(*tile,CardBounds(tile->key)).x),9),pt.x,pt.y))return false;
 Select(tile->key);encoVolumeFocus=true;encoVolumeKey=tile->key;encoVolumeDevice=id;SetCapture(hwnd);SyncEncoSliders();EncoPointer(WM_MOUSEMOVE,x,y);return true;
}
inline bool Window::EncoKey(UINT key){
 if(!encoVolumeFocus||GetKeyState(VK_CONTROL)&0x8000)return false;auto tile=Find(focusKey);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.encodeck")return false;
 if(key==VK_ESCAPE||key==VK_TAB){encoVolumeFocus=false;return key==VK_ESCAPE;}
 if(key!=VK_LEFT&&key!=VK_RIGHT&&key!=VK_UP&&key!=VK_DOWN&&key!=VK_HOME&&key!=VK_END&&key!=VK_SPACE)return false;
 auto audio=app.model.encodeckAudioData;if(EncoAudioTarget(app.model.encodeckData,audio).empty())return false;
 if(key==VK_SPACE){EncoVolumeSend(tile->key,L"encodeck-mute",0);return true;}
 auto now=GetTickCount64();double base=now-encoKeyAt<500?encoVolumeValue:Num(audio,L"volume");encoKeyAt=now;
 encoVolumeValue=key==VK_HOME?0:key==VK_END?1:std::clamp(base+(key==VK_LEFT||key==VK_DOWN?-.02:.02),0.,1.);
 if(auto i=encoSliders.find(tile->key);i!=encoSliders.end())i->second.Target(static_cast<float>(encoVolumeValue),false,i->second.allowMotion);
 EncoVolumeSend(tile->key,L"encodeck-volume",encoVolumeValue);return true;
}
