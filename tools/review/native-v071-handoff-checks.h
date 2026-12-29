#pragma once
#include "native-handoff-title-checks.h"
namespace NativeHandoffOleCheck{
    constexpr UINT ReplyMessage=WM_APP+417;
    struct Reply{App *app;bool ok=true;DWORD effect=DROPEFFECT_COPY;int dispatched=0;};
    inline LRESULT CALLBACK Dispatch(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR ref){
        auto &reply=*reinterpret_cast<Reply*>(ref);if(m!=ReplyMessage)return DefSubclassProc(h,m,w,l);
        auto found=reply.app->callbacks.find(reply.app->nextId);if(found==reply.app->callbacks.end())return 0;
        auto callback=std::move(found->second);reply.app->callbacks.erase(found);JsonObject response,result;response.Insert(L"ok",JsonValue::CreateBooleanValue(reply.ok));Put(result,L"effect",static_cast<double>(reply.effect));response.Insert(L"result",result);++reply.dispatched;callback(response);return 0;
    }
}
inline int CheckV071Handoff(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.components=true;app.model.preferences=JsonObject{};
    Board board;board.id=L"handoff-owned";board.stepX=board.stepY=96;
    Tile card;card.key=L"card:handoff";card.card=JsonObject::Parse(LR"({"id":"handoff","type":"system.handoff","columns":4,"rows":2,"settings":{}})");
    board.tiles={card};board.positions[card.key]={0,0,4,2};app.model.boards={board};
    auto data=JsonObject::Parse(LR"({"id":"handoff","chars":24,"images":1,"files":1,"flow":[{"t":"text","v":"交接说明 English "},{"t":"file","kind":"file","ext":"DOCX","name":"项目文档.docx"},{"t":"text","v":" 后面继续文字\n下一行 "},{"t":"file","kind":"image","ext":"PNG","name":"示意图.png"},{"t":"text","v":" 行内图文对齐"}]})");
    app.model.handoffData.Append(data);Window window(app,board.id);window.width=640;window.height=480;
    int checks=0,images=0;auto expect=[&](bool value,char const *message){if(!value){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<message;throw std::runtime_error(message);}++checks;};
    for(float w:{188.f,376.f,480.f}){
        auto flow=NativeHandoffFlow(app.graphics,data,w,184);UINT32 count=0;flow.text->GetLineMetrics(nullptr,0,&count);std::vector<DWRITE_LINE_METRICS> lines(count);check_hresult(flow.text->GetLineMetrics(lines.data(),count,&count));
        expect(count>1,"Mixed flow did not wrap");for(auto const &line:lines)expect(std::abs(line.height-28)<.1f&&std::abs(line.baseline-20)<.1f,"Text and capsules did not share uniform line metrics");
        for(auto [position,index]:flow.markers){com_ptr<IDWriteInlineObject> object;check_hresult(flow.text->GetInlineObject(position,object.put()));DWRITE_INLINE_OBJECT_METRICS m{};check_hresult(object->GetMetrics(&m));expect(m.height==24&&m.baseline==18,"Capsule baseline changed between attachment types");expect(m.width>=64&&m.width<=190&&m.width<=w-40,"Named capsule no longer fits its card");}
    }
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f}){
        Preview70Theme::systemDark=dark;window.dpi=dpi;
        for(int size=0;size<3;size++){
            float w=size==0?188.f:376.f,h=size==0?184.f:size==1?72.f:184.f;
            card.card.Insert(L"columns",JsonValue::CreateNumberValue(size==0?2:4));card.card.Insert(L"rows",JsonValue::CreateNumberValue(size==1?1:2));
            AppearancePng(app.graphics,output+L"/handoff-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(size)+L".png",w,h,dpi,[&](auto dc){window.PaintCard(dc,card,{0,0,w,h},NativeCardRenderPurpose::Detached);});++images;
        }

    }
    auto title=NativeHandoffTitleChecks::Run(app,window,card,output+L"/title-checks");checks+=title.checks;images+=title.images;
    card.card.Insert(L"rows",JsonValue::CreateNumberValue(2));app.model.boards.front().tiles={card};window.dpi=96;
    window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned handoff",WS_POPUP,-30000,-30000,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    auto c=app.graphics.compositor;window.root=c.CreateContainerVisual();window.pageLayer=c.CreateContainerVisual();window.root.Children().InsertAtTop(window.pageLayer);
    window.desktop=c.CreateSpriteVisual();
    window.pageLayer.Children().InsertAtBottom(window.desktop);
    window.rootPixelWidth=640;window.rootPixelHeight=480;window.desktopStamp.valid=true;
    window.desktopSurface=app.graphics.composition.CreateDrawingSurface({640,480},
        Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
    window.desktop.Brush(c.CreateSurfaceBrush(window.desktopSurface));
    {
        auto interop=window.desktopSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();
        com_ptr<ID2D1DeviceContext> context;POINT offset{};
        check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),context.put_void(),&offset));
        context->Clear(D2D1::ColorF(0,0));check_hresult(interop->EndDraw());
    }

    SetWindowPos(window.hwnd,nullptr,-30000,-30000,640,480,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
    auto position=window.CardBounds(card.key);auto children=window.pageLayer.Children().Count();auto bytes=window.AdditionalSurfaceBytes();
    window.CardAction(card.key,L"handoff-edit");
    expect(app.pipe.outgoing.size()==1,"Edit did not dispatch the ordinary independent-window request");
    auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
    expect(Str(request,L"op")==L"card-action"&&Str(request,L"kind")==L"handoff-edit"&&Str(request,L"cardId")==L"handoff","Edit lost its card identity");
    expect(!request.HasKey(L"editorToken")&&!request.HasKey(L"editorX"),"Independent editing still requested an inline input slot");
    expect(window.pageLayer.Children().Count()==children&&window.AdditionalSurfaceBytes()==bytes,"Editing replaced the desktop card with an expanding scene");
    auto current=window.CardBounds(card.key);expect(current.left==position.left&&current.top==position.top&&current.right==position.right&&current.bottom==position.bottom,"Editing moved the desktop card");
    data.Insert(L"editing",JsonValue::CreateBooleanValue(true));
    AppearancePng(app.graphics,output+L"/handoff-desktop-during-edit.png",position.right+4,position.bottom+4,96,[&](auto dc){window.PaintTile(dc,card,position,0);});++images;
    // Exercise real IDataObject / IDropTarget entry points. The owned queued
    // callback substitutes only the backend reply, never a Shell file move.
    app.model.desktopRuntime=true;app.model.session=L"owned-handoff-ole";app.model.revision=1;window.providerState->hwnd=window.hwnd;window.sessionPaused=true;SetWindowLongPtrW(window.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&window));
    NativeHandoffOleCheck::Reply reply{&app};SetWindowSubclass(window.hwnd,NativeHandoffOleCheck::Dispatch,417,reinterpret_cast<DWORD_PTR>(&reply));
    auto path=std::filesystem::path(output)/L"original-attachment.txt";std::ofstream(path)<<"owned source";
    com_ptr<TrialData> files;files.attach(new TrialData(JsonObject{},std::vector<std::wstring>{path.wstring()}));com_ptr<TrialDrop> drop;drop.attach(new TrialDrop(window.providerState));
    expect(Live(window.providerState)==&window&&HasFiles(files.get())&&!window.AcceptDrag(JsonObject{}),"External OLE fixture was confused with its authenticated internal drag");
    Tile source;source.key=L"item:owned-source";source.name=L"original-attachment.txt";source.target=path.wstring();app.model.boards.front().tiles.push_back(source);app.model.boards.front().positions[source.key]={5,0,1,1};
    auto internalDrag=JsonObject::Parse(LR"({"session":"owned-handoff-ole","revision":1,"board":"handoff-owned","folder":"","anchor":"item:owned-source","keys":["item:owned-source"],"grabX":20,"grabY":20})");
    com_ptr<TrialData> dual;dual.attach(new TrialData(internalDrag,std::vector<std::wstring>{path.wstring()}));JsonObject decoded;
    expect(HasFiles(dual.get())&&ReadDrag(dual.get(),decoded)&&window.AcceptDrag(decoded),"Owned source did not provide both valid drag and CF_HDROP formats");
    POINT point{static_cast<LONG>((position.left+position.right)/2),static_cast<LONG>((position.top+position.bottom)/2)};ClientToScreen(window.hwnd,&point);
    for(bool internal:{false,true})for(int mode=0;mode<3;++mode){
        auto object=internal?dual.get():files.get();
        app.pipe.outgoing.clear();app.callbacks.clear();DWORD effect=DROPEFFECT_COPY|DROPEFFECT_MOVE;
        drop->DragEnter(object,MK_SHIFT,{point.x,point.y},&effect);expect(effect==DROPEFFECT_COPY,internal?"Authenticated dual format source bypassed handoff copy priority":"Handoff hover offered a move instead of a reference copy");
        reply.ok=mode!=1;reply.effect=mode==2?DROPEFFECT_MOVE:DROPEFFECT_COPY;auto replies=reply.dispatched;PostMessageW(window.hwnd,NativeHandoffOleCheck::ReplyMessage,0,0);
        effect=DROPEFFECT_COPY|DROPEFFECT_MOVE;drop->Drop(object,MK_SHIFT,{point.x,point.y},&effect);
        expect(reply.dispatched==replies+1&&app.callbacks.empty(),"Drop did not wait for and retire the actual backend callback");
        expect(effect==(mode==0?DROPEFFECT_COPY:DROPEFFECT_NONE),"Failed or move replies were reported as an attached copy");
        auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(request,L"op")==L"card-action"&&Str(request,L"kind")==L"handoff-attach"&&Str(request,L"cardId")==L"handoff"&&!request.HasKey(L"folder")&&request.GetNamedArray(L"paths").Size()==1,"Desktop attachment drop used the Shell import path or lost card identity");
        auto placement=app.model.boards.front().positions.at(source.key);expect(placement.x==5&&placement.y==0&&window.pendingDragKeys.empty(),"Attaching changed or hid the source desktop placement");
    }
    for(auto object:{files.get(),dual.get()}){app.pipe.outgoing.clear();DWORD effect=DROPEFFECT_MOVE;drop->DragEnter(object,0,{point.x,point.y},&effect);expect(effect==DROPEFFECT_NONE,"Move-only OLE source was accepted by the handoff card");effect=DROPEFFECT_MOVE;drop->Drop(object,0,{point.x,point.y},&effect);expect(effect==DROPEFFECT_NONE&&app.pipe.outgoing.empty(),"Move-only source dispatched a desktop import or attachment write");}
    auto cardDrag=JsonObject::Parse(LR"({"session":"owned-handoff-ole","revision":1,"board":"handoff-owned","folder":"","anchor":"card:handoff","keys":["card:handoff"]})");com_ptr<TrialData> cardSource;cardSource.attach(new TrialData(cardDrag,{}));DWORD effect=DROPEFFECT_COPY|DROPEFFECT_MOVE;
    expect(!HasFiles(cardSource.get()),"Card drag fixture unexpectedly offers file paths");drop->DragEnter(cardSource.get(),0,{point.x,point.y},&effect);expect(effect!=DROPEFFECT_COPY,"Card without file format was converted to an attachment");drop->DragLeave();
    app.model.boards.front().tiles.back().isFolder=true;effect=DROPEFFECT_COPY|DROPEFFECT_MOVE;drop->DragEnter(dual.get(),0,{point.x,point.y},&effect);expect(effect!=DROPEFFECT_COPY,"Internal directory drag bypassed its normal folder movement");drop->DragLeave();app.model.boards.front().tiles.back().isFolder=false;
    app.pipe.outgoing.clear();com_ptr<TrialData> oversized;oversized.attach(new TrialData(JsonObject{},std::vector<std::wstring>(101,path.wstring())));effect=DROPEFFECT_COPY;drop->DragEnter(oversized.get(),0,{point.x,point.y},&effect);drop->Drop(oversized.get(),0,{point.x,point.y},&effect);expect(effect==DROPEFFECT_NONE&&app.pipe.outgoing.empty(),"Oversized external payload dispatched a partial attachment batch");
    expect(std::filesystem::exists(path)&&std::filesystem::file_size(path)==12,"OLE fixture moved or changed its source attachment");
    RemoveWindowSubclass(window.hwnd,NativeHandoffOleCheck::Dispatch,417);SetWindowLongPtrW(window.hwnd,GWLP_USERDATA,0);window.providerState->alive=false;window.desktop.Brush(nullptr);window.desktopSurface=nullptr;window.desktop=nullptr;window.pageLayer.Children().RemoveAll();window.root.Children().RemoveAll();window.pageLayer=nullptr;window.root=nullptr;DestroyWindow(window.hwnd);window.hwnd=nullptr;
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(title.failures==0));Put(report,L"checks",checks);Put(report,L"images",images);Put(report,L"titleFailures",title.failures);std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return title.failures==0?0:1;
}
