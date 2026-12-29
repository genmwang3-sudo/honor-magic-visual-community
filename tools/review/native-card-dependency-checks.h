#pragma once
// Product painters, owned metadata and offscreen targets only. Never opens a link.
inline int CheckCardDependencies(std::wstring const &catalog,std::wstring const &output){
    std::filesystem::create_directories(output);std::ifstream file{std::filesystem::path(catalog)};std::string text((std::istreambuf_iterator<char>(file)),{});
    App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.cardData=JsonObject{};
    app.model.saverKnown=true;app.model.honorSignedIn=true;
    app.model.honorData=JsonObject::Parse(LR"({"loading":true})");
    app.model.cardDefinitions=JsonObject::Parse(winrt::to_hstring(text)).GetNamedArray(L"types");int checks=0;
    // Use the same square grid as the live desktop and the approved picker prototype.
    Board board;board.id=L"picker-fixture";board.stepX=board.stepY=94;app.model.boards.push_back(board);
    Board reference=board;reference.id=L"picker-desktop-fixture";app.model.boards.push_back(reference);
    auto expect=[&](bool pass,char const *message){
        if(!pass){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<message;throw std::runtime_error(message);}
        ++checks;
    };
    auto openFrame=[&](std::wstring const &path){
        com_ptr<IWICBitmapDecoder> decoder;
        check_hresult(app.graphics.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));
        com_ptr<IWICFormatConverter> pixels;check_hresult(app.graphics.wic->CreateFormatConverter(pixels.put()));
        check_hresult(pixels->Initialize(frame.get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        return pixels;
    };
    auto cardSize=[&](IWICBitmapSource *image,D2D1_RECT_F slot,float dpi,bool dark){
        float scale=dpi/96;int x=static_cast<int>(std::ceil(slot.left*scale)),y=static_cast<int>(std::ceil(slot.top*scale));
        WICRect crop{x,y,static_cast<int>(std::floor(slot.right*scale))-x,static_cast<int>(std::floor(slot.bottom*scale))-y};
        auto stride=static_cast<UINT>(crop.Width)*4;
        std::vector<BYTE> data(static_cast<size_t>(stride)*crop.Height);
        check_hresult(image->CopyPixels(&crop,stride,static_cast<UINT>(data.size()),data.data()));
        std::vector<int> columns(crop.Width),rows(crop.Height);
        auto fill=NativeCardSurface::Background(dark);
        auto byte=[](float value){return static_cast<BYTE>(std::lround(value*255));};
        BYTE blue=byte(fill.b),green=byte(fill.g),red=byte(fill.r);
        for(int row=0;row<crop.Height;++row)for(int col=0;col<crop.Width;++col){
            auto pixel=data.data()+static_cast<size_t>(row)*stride+col*4;
            if(pixel[0]==blue&&pixel[1]==green&&pixel[2]==red&&pixel[3]==255){
                ++columns[col];++rows[row];
            }
        }
        // Ignore isolated matching pixels in the shadow. The solid card fill
        // spans multiple pixels in both directions even along rounded edges.
        auto span=[](std::vector<int> const &samples){
            auto solid=[](int count){return count>=6;};
            auto first=std::find_if(samples.begin(),samples.end(),solid);
            if(first==samples.end())return 0;
            auto end=std::find_if(samples.rbegin(),samples.rend(),solid).base();
            return static_cast<int>(end-first);
        };
        return std::array<int,2>{span(columns),span(rows)};
    };
    for(float dpi:{96.f,192.f})for(bool dark:{false,true})for(auto size:{float2{824,564},float2{1100,640}})for(auto type:{L"system.encodeck",L"system.weather"}){
        Preview70Theme::systemDark=dark;
        NativePopup p(app);p.kind=L"@magic/card-picker";p.packet=JsonObject::Parse(L"{\"data\":{},\"payload\":{}}");p.width=size.x;p.height=size.y;p.dpi=dpi;p.dark=dark;p.materialPreview=true;
        p.pickerBoard=board.id;p.pickerType=type;p.pickerDetail=true;p.BuildRows();
        auto dependency=NativeCardDependency(p.PickerDefinition());bool external=std::wstring(type)==L"system.encodeck";
        expect((dependency.Size()>0)==external,"Dependency flag escaped its card");
        int links=0;for(int i=0;i<static_cast<int>(p.rows.size());++i){auto const &r=p.rows[i];if(r.action!=L"picker-dependency")continue;++links;
            auto add=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &row){return row.action==L"picker-add";});
            expect(r.rect.top>=p.PickerViewport().bottom&&add!=p.rows.end()&&r.rect.right<=add->rect.left,
                "Dependency link overlaps size previews or add button");
            expect(p.Hit((r.rect.left+r.rect.right)/2,(r.rect.top+r.rect.bottom)/2)==i,"Download entry is not reachable");}
        expect(links==(external?1:0),"Incorrect dependency action count");
        if(external){expect(Str(dependency,L"url")==L"https://github.com/littletaro97-arch/EncoDeck-MagicCommunity/releases/tag/v1.14.0-magic.1","Wrong release target");
            expect(NativeNoticeHeight(app.graphics,Str(dependency,L"description"),p.PickerViewport().right-p.PickerViewport().left,NativePanelType::Caption)<=42,"Dependency description is clipped");
            expect(NativeNoticeHeight(app.graphics,Str(dependency,L"title"),p.PickerViewport().right-p.PickerViewport().left,NativePanelType::Caption,600)<=42,"Dependency title is clipped");}
        auto path=output+L"/picker-"+(external?L"encodeck":L"ordinary")+(dark?L"-dark-":L"-light-")+std::to_wstring(static_cast<int>(size.x))+L"-"+std::to_wstring(static_cast<int>(dpi))+L".png";
        AppearancePng(app.graphics,path,p.width,p.height,dpi,[&](auto dc){dc->Clear(D2D1::ColorF(dark?0x303238:0xdac1b0));p.PaintPicker(dc);});
    }
    for(float dpi:{96.f,192.f})for(bool dark:{false,true}){
        Preview70Theme::systemDark=dark;
        NativePopup p(app);p.kind=L"@magic/card-picker";p.packet=JsonObject::Parse(LR"({"data":{},"payload":{}})");
        p.width=1340;p.height=704;p.dpi=dpi;p.dark=dark;p.materialPreview=true;p.pickerBoard=board.id;
        p.BuildRows();
        auto byId=[&](std::wstring_view id){
            auto found=std::find_if(p.rows.begin(),p.rows.end(),[&](auto const &row){return row.id==id;});
            if(found==p.rows.end())throw std::runtime_error("Expected picker row is missing");
            return *found;
        };
        auto cardCount=[&]{return std::count_if(p.rows.begin(),p.rows.end(),[](auto const &row){return row.action==L"pick";});};
        auto preview=[&](std::wstring name){
            auto path=output+L"/"+name+(dark?L"-dark-":L"-light-")+std::to_wstring(static_cast<int>(dpi))+L".png";
            AppearancePng(app.graphics,path,p.width,p.height,dpi,[&](auto dc){
                dc->Clear(D2D1::ColorF(dark?0x38516a:0x79b6d8));p.PaintPicker(dc);
            });
            return path;
        };
        auto footprint=[&](PopupRow const &row,float columns,float rows){
            return std::abs(row.rect.right-row.rect.left-columns*board.stepX)<.01f&&
                std::abs(row.rect.bottom-row.rect.top-NativeCardPicker::Caption-rows*board.stepY)<.01f;
        };
        auto expectedAdded=std::count_if(app.model.cardDefinitions.begin(),app.model.cardDefinitions.end(),[](auto const&value){return NativeCardPicker::FirstNewSize(value.GetObject())>=0;});
        expect(p.pickerCategory==L"added"&&cardCount()==expectedAdded,"Default category lost its generated type/size difference");
        p.PickerActivate(byId(L"category:all"));
        auto handoff=byId(L"pick:system.handoff"),week=byId(L"pick:system.week");
        expect(footprint(handoff,2,2)&&footprint(week,4,2),"Gallery did not use the actual desktop grid");
        preview(L"picker-gallery");
        p.PickerActivate(byId(L"category:all"));
        expect(cardCount()==app.model.cardDefinitions.Size(),"All cards lost part of the built-in catalog");
        p.PickerActivate(byId(L"category:media"));
        expect(cardCount()==2,"Media category contains the wrong cards");
        p.pickerQuery=L"文本";p.BuildRows();
        expect(cardCount()==1&&footprint(byId(L"pick:system.handoff"),2,2),"Search did not find a card in another category");
        p.PickerActivate(byId(L"pick:system.handoff"));
        auto compact=byId(L"size:2"),square=byId(L"size:1"),wide=byId(L"size:0");
        expect(p.pickerDetail&&square.active&&footprint(compact,2,1)&&footprint(square,2,2)&&footprint(wide,4,2),
            "Size comparison changed the preferred size or board geometry");
        expect(compact.rect.right<square.rect.left&&square.rect.right<wide.rect.left&&compact.rect.top==wide.rect.top,
            "Sizes are not in a single row from small to large");
        auto pickerImage=preview(L"picker-sizes");
        auto desktopImage=output+(dark?L"/desktop-sizes-dark-":L"/desktop-sizes-light-")+std::to_wstring(static_cast<int>(dpi))+L".png";
        PopupRow variants[]{compact,square,wide};
        auto sizes=NativeCardPicker::Sizes(p.PickerDefinition());
        auto &placed=*app.model.Find(reference.id);
        Window desktop(app,placed.id);desktop.dpi=dpi;desktop.materialPreview=true;
        AppearancePng(app.graphics,desktopImage,p.width,p.height,dpi,[&](auto dc){
            dc->Clear(D2D1::ColorF(dark?0x38516a:0x79b6d8));p.PaintPanelSurface(dc);
            for(auto const &row:variants){
                auto size=sizes.GetAt(static_cast<unsigned>(row.value)).GetObject();
                int rows=static_cast<int>(Num(size,L"rows")),columns=static_cast<int>(Num(size,L"columns"));
                Tile tile;tile.key=L"fixture-card";tile.card=JsonObject::Parse(size.Stringify());
                Put(tile.card,L"type",p.pickerType);tile.card.Insert(L"settings",JsonObject{});
                placed.originX=row.rect.left;placed.originY=row.rect.top;
                placed.tiles={tile};placed.positions={{tile.key,{0,0,columns,rows}}};
                desktop.PaintCard(dc,tile,desktop.CardBounds(tile.key));
            }
        });
        auto pickerPixels=openFrame(pickerImage),desktopPixels=openFrame(desktopImage);
        for(auto const &row:variants){
            auto slot=row.rect;slot.bottom-=NativeCardPicker::Caption;
            auto previewSize=cardSize(pickerPixels.get(),slot,dpi,dark);
            auto desktopSize=cardSize(desktopPixels.get(),slot,dpi,dark);
            expect(previewSize[0]>0&&previewSize[1]>0&&std::abs(previewSize[0]-desktopSize[0])<=1&&
                std::abs(previewSize[1]-desktopSize[1])<=1,"Picker card frame differs from its desktop rendering");
        }
        p.width=524;p.height=535;p.BuildRows();
        expect(p.pickerMaxX==0&&p.pickerMaxY>0,"Narrow size comparison must scroll vertically");
        p.ScrollPicker(1000,true);
        expect(p.pickerX==0&&p.pickerY==0,"Horizontal input moved the size comparison");
        wide=byId(L"size:0");
        expect(wide.rect.right<=p.PickerViewport().right+.01f&&p.pickerDetailScale<=1.f&&
            std::abs((wide.rect.right-wide.rect.left)/(4*board.stepX)-
                (wide.rect.bottom-wide.rect.top-NativeCardPicker::Caption)/(2*board.stepY))<.01f,
            "Fitting to a narrow pane distorted the card");
        p.ScrollPicker(p.pickerMaxY,false);
        auto last=byId(L"size:2");
        expect(!last.offscreen&&last.rect.bottom<=p.PickerViewport().bottom+.01f,
            "The last size is unreachable after vertical scrolling");
        p.PickerActivate(wide);
        expect(p.pickerSize==0&&byId(L"size:0").active,"Selecting a size did not keep the catalog index");
        expect(p.BackPicker()&&!p.pickerDetail&&p.pickerQuery==L"文本"&&cardCount()==1,
            "Back did not restore gallery search");
        p.width=1340;p.height=704;p.pickerQuery=L"天气";p.BuildRows();
        p.PickerActivate(byId(L"pick:system.weather"));
        auto view=p.PickerViewport();
        std::vector<D2D1_RECT_F> weatherPreviews;
        auto weatherSizes=NativeCardPicker::Sizes(p.PickerDefinition());
        for(unsigned i=0;i<weatherSizes.Size();++i){
            auto row=byId(L"size:"+std::to_wstring(i));auto size=weatherSizes.GetAt(i).GetObject();
            expect(footprint(row,static_cast<float>(Num(size,L"columns")),static_cast<float>(Num(size,L"rows")))&&
                row.rect.right<=view.right+.01f&&row.rect.bottom<=view.bottom+.01f,
                "A weather size overflowed or did not use its actual desktop footprint");
            for(auto other:weatherPreviews)expect(row.rect.right<=other.left||row.rect.left>=other.right||
                row.rect.bottom<=other.top||row.rect.top>=other.bottom,"Size previews overlap");
            weatherPreviews.push_back(row.rect);
        }
        expect(weatherPreviews.size()==4&&p.pickerMaxX==0&&p.pickerMaxY==0,"Weather sizes must fit together at normal panel width");
        preview(L"picker-weather-sizes");
    }
    {
        auto foreground=GetForegroundWindow();
        NativePopup p(app);p.kind=L"@magic/card-picker";p.width=900;p.height=560;p.dpi=96;p.pickerBoard=board.id;
        p.packet=JsonObject::Parse(LR"({"data":{},"payload":{}})");
        WNDCLASSW host{};host.hInstance=GetModuleHandleW(nullptr);host.lpfnWndProc=NativePopup::Proc;
        host.lpszClassName=L"MagicPickerMotionFixture";RegisterClassW(&host);
        p.hwnd=CreateWindowExW(p.HostStyle(),host.lpszClassName,L"",WS_POPUP,-30000,-30000,900,560,
            nullptr,nullptr,host.hInstance,&p);
        if(!p.hwnd)throw_last_error();
        p.popupRoot=app.graphics.compositor.CreateContainerVisual();
        p.BuildRows();
        auto pick=[&]{
            auto row=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &r){return r.action==L"pick";});
            if(row==p.rows.end())throw std::runtime_error("Fixture lost its gallery");
            p.Activate(static_cast<int>(row-p.rows.begin()));
        };
        bool motion=NativeMotion(app.model)&&NativeMotion(app.model,true);
        pick();
        expect(p.pickerDetail&&static_cast<bool>(p.pickerPaneMotion)==motion,
            "Gallery transition did not honor the system animation setting");
        SendMessageW(p.hwnd,WM_TIMER,NativePopup::PickerMotionTimer,0);
        expect(!p.pickerPaneMotion&&p.pickerDetail,"Transition did not release its surface");
        expect(p.BackPicker()&&!p.pickerDetail&&static_cast<bool>(p.pickerPaneMotion)==motion,
            "Back did not run the return transition");
        app.model.saverActive=true;pick();
        expect(!p.pickerPaneMotion&&p.pickerDetail,"Energy saver retained a transition surface");
        app.model.saverActive=false;
        p.DestroyHost();UnregisterClassW(host.lpszClassName,host.hInstance);
        expect(GetForegroundWindow()==foreground,"Offscreen picker changed the foreground");
    }
    NativeToolbarSvg icons;
    for(bool dark:{false,true})AppearancePng(app.graphics,output+(dark?L"/recycle-dark.png":L"/recycle-light.png"),100,64,192,[&](auto dc){
        dc->Clear(D2D1::ColorF(dark?0x303238:0xf3f3f6));for(auto [name,x]:{std::pair{L"PiTrashDuotone",12.f},std::pair{L"FaRegTrashAlt",58.f}})expect(icons.Draw(dc,name,{x,20,x+24,44},Preview70Theme{dark}.Ink()),"Recycle glyph did not resolve");});
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"externalLinksOpened\":0,\"formalDesktopLoaded\":false}";return 0;
}
