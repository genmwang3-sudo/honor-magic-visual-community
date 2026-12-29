#pragma once
inline int CheckPanelTitles(std::wstring const &output){
 std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
 int checks=0,images=0;auto expect=[&](bool ok,char const *why){++checks;if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}};
 for(float dpi:{96.f,144.f,192.f})for(bool dark:{false,true}){
  com_ptr<ID2D1DeviceContext> context;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,context.put()));NativePaint p(context.get(),app.graphics,dark);
  for(auto title:{L"通知中心",L"控制中心",L"用户",L"音乐",L"蓝牙",L"声音",L"网络",L"电量与性能",L"应用音频",L"Notifications — long title 中文 🎵"})for(float width:{1.f,80.f,240.f}){
   D2D1_RECT_F bounds{24,20,24+width,48};auto layout=p.PanelHeadingLayout(title,bounds);expect(static_cast<bool>(layout),"Heading layout missing");float size=0;DWRITE_FONT_WEIGHT weight{};check_hresult(layout->GetFontSize(0,&size));check_hresult(layout->GetFontWeight(0,&weight));expect(std::abs(size-NativePanelType::Title)<.01f&&weight==NativePanelType::TitleWeight,"Peer heading font or weight differs");
   DWRITE_TRIMMING trimming{};com_ptr<IDWriteInlineObject> sign;check_hresult(layout->GetTrimming(&trimming,sign.put()));expect(trimming.granularity==DWRITE_TRIMMING_GRANULARITY_CHARACTER&&sign,"Heading has no actual ellipsis");
   DWRITE_LINE_METRICS line{};UINT32 count=0;layout->GetLineMetrics(&line,1,&count);expect(count==1&&line.baseline>0&&line.baseline<=line.height,"Heading baseline/line count inconsistent");auto at=NativePaint::CardTextOrigin(layout.get(),bounds);expect(at.x>=bounds.left&&at.y>=bounds.top&&at.y+line.height<=bounds.bottom+.1f,"Heading glyph line escapes allocated bounds");
  }
  expect(!p.PanelHeadingLayout(L"空",{24,20,24,48}),"Zero width must not allocate/paint title");
  for(bool icon:{false,true})for(bool thumbnail:{false,true}){
   D2D1_RECT_F frame{24,58,306,260};auto first=NativeNotificationLayout::Notice(frame,icon,true,true);auto preview=thumbnail?NativeNoticePreviewBounds(frame,true,first.contentTop):D2D1_RECT_F{};auto row=NativeNotificationLayout::Notice(frame,icon,true,true,preview);
   expect(row.body.right>=row.body.left&&row.title.right>=row.title.left,"Notice content has negative width");
   if(icon)expect(row.title.left>=row.icon.right,"Source icon overlaps app heading");
   if(thumbnail)expect(row.body.right<=preview.left,"Preview overlaps content");
   expect(row.body.top>=frame.top&&row.body.bottom<=frame.bottom,"Notice content escapes its variable-height card");
  }
  auto suffix=(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
  AppearancePng(app.graphics,output+L"/panel-titles-"+suffix+L".png",640,432,dpi,[&](auto c){NativePaint paint(c,app.graphics,dark);paint.Fill({0,0,640,432},paint.theme.Surface(),16);paint.Text(L"原通知标题 20 DIP（旧源码）",{20,8,310,40},13,paint.theme.Muted());paint.Text(L"同级标题 16 DIP / 600",{330,8,620,40},13,paint.theme.Muted());paint.Text(L"通知中心",{24,52,290,80},20,paint.theme.Ink(),600);int y=52;for(auto title:{L"通知中心",L"控制中心",L"音乐",L"蓝牙",L"声音",L"网络",L"用户",L"电量与性能"}){paint.PanelHeading(title,{334,float(y),616,float(y+28)});y+=40;}});++images;
 }
 JsonObject report;Put(report,L"checks",double(checks));Put(report,L"images",double(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));report.Insert(L"applicationHwndCreated",JsonValue::CreateBooleanValue(false));Put(report,L"titleDip",NativePanelType::Title);Put(report,L"titleWeight",NativePanelType::TitleWeight);std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
