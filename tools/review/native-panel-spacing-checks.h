#pragma once
struct NativePanelSpacingReceipt {int checks=0,failures=0,images=0;};
// The same fixture runs against the unmodified parent and the candidate.
// Expected insets are independent of production helpers; every comparison uses
// the real painter and a same-coordinate, text-free control raster.
inline NativePanelSpacingReceipt CheckPanelSpacing(App &app,std::wstring const &output){
    std::filesystem::create_directories(output);NativePanelSpacingReceipt receipt;JsonArray assertions,geometry;
    auto previous=app.model.preferences;bool known=app.model.saverKnown,saver=app.model.saverActive;
    struct Restore{App &app;JsonObject preferences;bool known,saver;~Restore(){app.model.preferences=preferences;app.model.saverKnown=known;app.model.saverActive=saver;app.RefreshRenderPolicy();}}restore{app,previous,known,saver};
    app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject{};Put(app.model.preferences,L"cornerSmoothing",.6);app.RefreshRenderPolicy();
    std::wstring scene;
    auto check=[&](bool pass,wchar_t const *name){++receipt.checks;receipt.failures+=!pass;JsonObject a;Put(a,L"scene",scene);Put(a,L"name",std::wstring(name));a.Insert(L"pass",JsonValue::CreateBooleanValue(pass));assertions.Append(a);};
    struct Pixels{UINT w=0,h=0;std::vector<BYTE> data;};
    auto read=[&](std::wstring const &path){Pixels p;com_ptr<IWICBitmapDecoder> decoder;check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(frame->GetSize(&p.w,&p.h));com_ptr<IWICFormatConverter> format;check_hresult(app.graphics.wic->CreateFormatConverter(format.put()));check_hresult(format->Initialize(frame.get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));p.data.resize(size_t(p.w)*p.h*4);check_hresult(format->CopyPixels(nullptr,p.w*4,UINT(p.data.size()),p.data.data()));return p;};
    auto paint=[&](NativePopup &p,std::function<void()> clear,std::function<void()> restoreText,D2D1_RECT_F box){
        auto actual=output+L"/"+scene+L".png",base=output+L"/"+scene+L"-underlay.png";
        auto render=[&](std::wstring const &path){AppearancePng(app.graphics,path,p.width,p.height,p.dpi,[&](auto c){c->Clear(D2D1::ColorF(p.dark?0x283541:0x8cb5d6));p.PaintPreview70(c);});++receipt.images;};
        render(actual);clear();try{render(base);}catch(...){restoreText();throw;}restoreText();auto a=read(actual),b=read(base);float unit=p.dpi/96;
        int left=std::max(0,int(std::floor(box.left*unit))),right=std::min(int(a.w),int(std::ceil(box.right*unit))),top=std::max(0,int(std::floor(box.top*unit))),bottom=std::min(int(a.h),int(std::ceil(box.bottom*unit)));
        int minX=right,maxX=-1,minY=bottom,maxY=-1;
        for(int y=top;y<bottom;y++)for(int x=left;x<right;x++){bool diff=false;for(int k=0;k<4;k++)diff|=a.data[(size_t(y)*a.w+x)*4+k]!=b.data[(size_t(y)*b.w+x)*4+k];if(diff){minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);}}
        check(maxX>=minX&&maxY>=minY,L"real text was painted inside the offered row");
        check(minX>=int(std::floor((box.left+12)*unit))-1,L"text has 12 DIP leading padding (one physical pixel ink allowance)");
        check(maxX<int(std::ceil((box.right-12)*unit))+1,L"text has 12 DIP trailing padding (one physical pixel ink allowance)");
        JsonObject row;Put(row,L"scene",scene);Put(row,L"boxLeft",box.left);Put(row,L"boxRight",box.right);Put(row,L"dpi",p.dpi);Put(row,L"textLeftPx",minX);Put(row,L"textRightPx",maxX);Put(row,L"visibleTopPx",minY);Put(row,L"visibleBottomPx",maxY);geometry.Append(row);
    };
    for(float width:{300.f,440.f})for(float dpi:{96.f,192.f})for(bool dark:{false,true})for(int offset:{0,1}){
        NativePopup p(app);p.kind=L"@magic/media-popup";p.generic=true;p.materialPreview=true;p.width=width;p.height=180;p.dpi=dpi;p.dark=dark;p.scroll=offset;
        JsonObject data=JsonObject::Parse(LR"({"nativeMusicView":true,"rows":[{"id":"source:a","control":"music-source","label":"风轻云暖 Snuggy Breeze 很长的中文标题与 English text","detail":"HOYO-MiX · QQMusic.exe","enabled":true,"active":true},{"id":"source:b","control":"music-source","label":"中英文混排的第二个播放源 English playback source","detail":"歌手与软件 · Music Player","enabled":true,"active":true},{"id":"source:c","control":"music-source","label":"第三个播放源","detail":"音乐软件","enabled":true}]})");p.packet=JsonObject{};p.packet.Insert(L"data",data);p.BuildRows();
        auto selected=std::find_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.control==L"music-source"&&!r.offscreen;});if(selected==p.rows.end())throw std::runtime_error("No visible music source");int index=int(selected-p.rows.begin());auto box=selected->rect;
        scene=L"music-w"+std::to_wstring(int(width))+L"-d"+std::to_wstring(int(dpi))+L"-dark"+std::to_wstring(dark)+L"-scroll"+std::to_wstring(offset);
        auto text=selected->label,detail=selected->detail;p.hover=p.focus=index;check(p.Hit((box.left+box.right)/2,(std::max(box.top,p.functionalTop)+std::min(box.bottom,p.functionalBottom))/2)==index,L"music hit still identifies the same offered source");
        paint(p,[&]{p.rows[index].label=L"";p.rows[index].detail=L"";},[&]{p.rows[index].label=text;p.rows[index].detail=detail;},box);
    }
    for(bool capture:{false,true})for(float dpi:{96.f,192.f,288.f})for(bool dark:{false,true}){
        NativePopup p(app);p.kind=L"@magic/flyouts";p.generic=true;p.materialPreview=true;p.width=380;p.height=160;p.dpi=dpi;p.dark=dark;
        JsonObject data=JsonObject::Parse(LR"({"title":"截图工具","text":"屏幕截图已复制到剪贴板。\n已自动保存到屏幕截图文件夹。","openSource":true,"notificationId":"owned","rows":[]})");if(capture)data.Insert(L"capture",JsonObject::Parse(LR"({"path":"C:\\OwnedSpacing\\missing.png","png":""})"));p.packet=JsonObject{};p.packet.Insert(L"data",data);p.BuildRows();
        auto info=std::find_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.id==L"flyout-source-title";});if(info==p.rows.end())throw std::runtime_error("No source hit frame");auto box=info->rect,bounds=p.MaterialBounds();
        scene=L"flyout-capture"+std::to_wstring(capture)+L"-d"+std::to_wstring(int(dpi))+L"-dark"+std::to_wstring(dark);
        check(box.left-bounds.left>=12&&box.top-bounds.top>=12,L"source nested frame has 12 DIP leading/top gutters");
        if(capture){check(std::abs(bounds.bottom-box.bottom-12)<.001f,L"capture source bottom gutter equals its leading/top gutter");auto image=std::find_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.control==L"capture-preview";});check(image!=p.rows.end()&&image->rect.left-box.right>=8,L"preview and source retain a separate 8 DIP inter-column gap");}
        auto title=Str(data,L"title"),body=Str(data,L"text");paint(p,[&]{Put(data,L"title",L"");Put(data,L"text",L"");},[&]{Put(data,L"title",title);Put(data,L"text",body);},box);
        check(p.flyoutBody.left-box.left>=12,L"notification body shares the source frame horizontal padding");
    }
    for(bool capture:{false,true})for(float width:{260.f,330.f})for(float dpi:{96.f,192.f})for(int offset:{0,1}){
        NativePopup p(app);p.kind=L"@magic/notifications";p.generic=true;p.materialPreview=true;p.width=width;p.height=240;p.dpi=dpi;p.scroll=offset;
        JsonObject data=JsonObject::Parse(LR"({"rows":[{"id":"notification:owned","label":"截图工具","detail":"包含中文与 English 的通知标题\n很长的通知正文用于验证正确的可用宽度、换行、滚动裁切与内部间距。很长的通知正文用于验证正确的可用宽度、换行、滚动裁切与内部间距。","control":"button","enabled":true},{"id":"dismiss:owned","label":"关闭","control":"button","enabled":true}]})");
        if(capture)data.GetNamedArray(L"rows").GetAt(0).GetObject().Insert(L"capture",JsonObject::Parse(LR"({"path":"C:\\OwnedSpacing\\missing.png","png":""})"));p.packet=JsonObject{};p.packet.Insert(L"data",data);p.BuildRows();
        auto notice=std::find_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.id==L"notification:owned";});if(notice==p.rows.end())throw std::runtime_error("Notification not laid out");int index=int(notice-p.rows.begin());auto box=notice->rect;
        scene=L"center-capture"+std::to_wstring(capture)+L"-w"+std::to_wstring(int(width))+L"-d"+std::to_wstring(int(dpi))+L"-scroll"+std::to_wstring(offset);
        auto label=notice->label,detail=notice->detail;auto region=p.InteractionRegion(index);check(!p.PanelContains(p.MaterialBounds().left+.1f,p.MaterialBounds().top+.1f),L"outer corner remains outside input mask");check(region.Valid(),L"notification input region remains offered while partially visible");
        paint(p,[&]{p.rows[index].label=L"";p.rows[index].detail=L"";},[&]{p.rows[index].label=label;p.rows[index].detail=detail;},box);
    }
    JsonObject result;result.Insert(L"allPass",JsonValue::CreateBooleanValue(receipt.failures==0));Put(result,L"checks",receipt.checks);Put(result,L"failures",receipt.failures);Put(result,L"images",receipt.images);result.Insert(L"assertions",assertions);result.Insert(L"geometry",geometry);Put(result,L"scope",std::wstring(L"Actual painters and row/input geometry on the private test desktop; same-coordinate text-free raster comparison; no real notifications, files, media or input"));std::ofstream(std::filesystem::path(output)/L"spacing.json")<<to_string(result.Stringify());return receipt;
}
