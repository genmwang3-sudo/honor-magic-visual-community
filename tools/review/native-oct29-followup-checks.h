#pragma once
inline int CheckOct29Followup(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;int count=0;
    auto expect=[&](bool value,char const *reason){if(!value){std::ofstream f{std::filesystem::path(output+L"/failure.txt")};f<<count<<" "<<reason;throw std::runtime_error(reason);}++count;};
    for(float dpi:{96.f,144.f,192.f,240.f})for(auto size:{float2{824,510},float2{760,490},float2{620,390},float2{420,320},float2{320,250}}){
        NativePopup popup(app);popup.kind=L"@magic/apps-menu";popup.generic=true;popup.width=size.x;popup.height=size.y;popup.dpi=dpi;JsonObject packet,data;JsonArray offered;
        Put(data,L"appsView",std::wstring(L"all"));
        int capacity=NativeAppsPanel::Columns(size.x)*NativeAppsPanel::Rows(size.y,NativeAppsPanel::Top(data));
        PopupRow search;search.key=search.id=L"search";search.control=L"text";popup.rows.push_back(search);
        for(int i=0;i<capacity;++i){PopupRow row;row.key=row.id=L"app:"+std::to_wstring(i);row.label=L"Owned application with a long title";popup.rows.push_back(row);JsonObject source;Put(source,L"id",row.id);offered.Append(source);}
        data.Insert(L"rows",offered);packet.Insert(L"data",data);popup.packet=packet;popup.LayoutPreview70();int visible=0;
        for(auto const &row:popup.rows)if(row.id.rfind(L"app:",0)==0){expect(!row.offscreen,"Page contains an invisible application");expect(row.rect.top>=92&&row.rect.bottom<=size.y-NativeAppsPanel::Footer,"App rows overlap header or footer");expect(row.rect.right<=size.x-18.01f+.1f&&row.rect.bottom>row.rect.top,"Invalid tile geometry");visible++;}
        expect(visible==capacity,"Viewport capacity differs from painted tiles");expect(popup.appearanceOverflow<.1f,"A full viewport still requires scrolling");
    }
    {
        NativePopup warm(app);warm.kind=L"@magic/apps-menu";warm.generic=true;warm.width=824;warm.height=510;
        auto packet=JsonObject::Parse(LR"({"data":{"appsView":"all","rows":[{"id":"app:warm","image":"C:/owned/icon.png","iconPng":"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGNgaPj/HwAEggJ/59habAAAAABJRU5ErkJggg=="}]}})");warm.packet=packet;
        warm.LayoutPreview70();expect(warm.appearanceIcons.values.contains(L"app:warm"),"First layout did not decode warm icon");expect(!warm.Data().GetNamedArray(L"rows").GetAt(0).GetObject().HasKey(L"iconPng"),"Encoded icon retained after decode");
        warm.appearanceIcons.Clear();warm.LayoutPreview70();expect(warm.appearanceIcons.values.empty(),"Invalidated icon was replaced by stale first-frame PNG");expect(warm.appearanceIcons.bytes==0,"Clearing page icons retained bitmap bytes");
    }
    auto tasks=JsonObject::Parse(LR"({"items":[{"id":"done","text":"done","order":1,"done":true},{"id":"b","text":"second","order":3,"done":false},{"id":"a","text":"first","order":2,"done":false}]})");
    expect(NativeTodoHit(tasks,350,60).second==2,"Todo toggle used sorted position instead of persistent identity");expect(NativeTodoHit(tasks,60,60).first==L"todo-edit","Todo text cannot open editing");expect(NativeTodoHit(tasks,-2,48).first.empty(),"Pointer released outside card invoked a task");
    expect(NativeTodoHit(JsonObject{},100,15).first==L"todo-edit","Empty todo card cannot be edited");expect(NativeTodoHit(tasks,350,20).first==L"todo-add","Todo add button missing");expect(NativeTodoHit(tasks,220,20).first==L"todo-edit","Todo header edit route missing");
    Window window(app,L"owned-todo");window.materialPreview=true;Tile tile;tile.card=JsonObject::Parse(LR"({"type":"system.todo","columns":4,"rows":2,"settings":{"items":[]}})");
    for(bool dark:{false,true})for(float dpi:{96.f,192.f}){Preview70Theme::systemDark=dark;AppearancePng(app.graphics,output+(dark?L"/todo-dark-":L"/todo-light-")+std::to_wstring(static_cast<int>(dpi))+L".png",376,184,dpi,[&](ID2D1DeviceContext*c){expect(PaintPresetCard(window,c,tile,{0,0,376,184}),"Native todo painter not registered");});}
    std::ofstream result{std::filesystem::path(output+L"/result.json")};result<<"{\"allPass\":true,\"count\":"<<count<<",\"visibleWindowsCreated\":false,\"realDesktopAcceptance\":false}";return 0;
}
