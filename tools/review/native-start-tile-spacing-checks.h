#pragma once

namespace NativeStartTileSpacingChecks {
struct RasterBounds {float left=0,top=0,right=0,bottom=0;bool present=false;};
// Read back the real painter, with no decoration, to distinguish ink/plate
// bounds from the unused second caption line. Targets never exceed 256 KiB.
inline RasterBounds ContentBounds(NativePopup &menu,float dpi,D2D1_RECT_F tile,bool dark){
    auto &g=menu.app.graphics;
    UINT w=static_cast<UINT>(std::ceil((tile.right+16)*dpi/96)),h=static_cast<UINT>(std::ceil((tile.bottom+16)*dpi/96));
    if(static_cast<size_t>(w)*h*4>256*1024)throw std::runtime_error("Start tile raster budget");
    com_ptr<ID2D1DeviceContext> c;check_hresult(g.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,c.put()));
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),dpi,dpi);
    com_ptr<ID2D1Bitmap1> target;check_hresult(c->CreateBitmap({w,h},nullptr,0,&props,target.put()));c->SetTarget(target.get());c->SetDpi(dpi,dpi);
    c->BeginDraw();c->Clear(D2D1::ColorF(0,0));NativePaint paint(c.get(),g,dark);menu.PaintAppsTile(paint,0,tile,false);check_hresult(c->EndDraw());
    props.bitmapOptions=D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
    com_ptr<ID2D1Bitmap1> read;check_hresult(c->CreateBitmap({w,h},nullptr,0,&props,read.put()));check_hresult(read->CopyFromBitmap(nullptr,target.get(),nullptr));
    D2D1_MAPPED_RECT mapped{};check_hresult(read->Map(D2D1_MAP_OPTIONS_READ,&mapped));
    UINT left=w,top=h,right=0,bottom=0;
    for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x)if(mapped.bits[y*mapped.pitch+x*4+3]>8){left=std::min(left,x);top=std::min(top,y);right=std::max(right,x+1);bottom=std::max(bottom,y+1);}
    check_hresult(read->Unmap());float scale=96/dpi;
    return {left*scale,top*scale,right*scale,bottom*scale,left<right&&top<bottom};
}
inline bool Run(App &app,std::wstring const &output){
    NativePopup tile(app);tile.kind=L"@magic/apps-menu";tile.width=240;tile.height=220;tile.materialPreview=true;
    JsonObject data,packet,value;JsonArray values;Put(data,L"appsView",std::wstring(L"favorites"));Put(value,L"id",std::wstring(L"app:spacing-owned"));
    values.Append(value);data.Insert(L"rows",values);packet.Insert(L"data",data);tile.packet=packet;tile.rows.resize(1);tile.rows[0].id=L"app:spacing-owned";tile.rows[0].control=L"button";tile.appsRootGrid.viewport={6,6,234,214};
    int checks=0,failures=0,scenes=0;JsonArray observations;
    auto expect=[&](bool ok){++checks;if(!ok)++failures;};
    for(float dpi:{96.f,120.f,144.f,192.f})for(bool dark:{false,true})for(float width:{70.f,100.f})
    for(auto kind:{L"app",L"group",L"category"})for(auto label:{L"WorkBuddy",L"工作助手",L"中英文混合 Very long application title"}){
        tile.dpi=dpi;tile.rows[0].label=label;Put(value,L"folderKind",std::wstring(kind));value.Insert(L"folder",JsonValue::CreateBooleanValue(std::wstring_view(kind)!=L"app"));
        auto bounds=D2D1::RectF(16,16,16+width,16+NativeAppsPanel::TileHeight);tile.rows[0].rect=bounds;
        auto ink=ContentBounds(tile,dpi,bounds,dark);++scenes;
        float dx=(ink.left+ink.right-bounds.left-bounds.right)/2,dy=(ink.top+ink.bottom-bounds.top-bounds.bottom)/2;
        // One physical pixel of independent edge rasterization, plus half a
        // DIP for the shared icon plate inset. Do not tolerate the old ~10 DIP.
        float tolerance=96/dpi+.5f;
        expect(ink.present);expect(std::abs(dx)<=tolerance);expect(std::abs(dy)<=tolerance);
        expect(ink.left>=bounds.left+2&&ink.right<=bounds.right-2&&ink.top>=bounds.top+2&&ink.bottom<=bounds.bottom-2);
        JsonObject observation;Put(observation,L"dpi",dpi);Put(observation,L"dark",dark);Put(observation,L"width",width);Put(observation,L"kind",std::wstring(kind));Put(observation,L"label",std::wstring(label));
        Put(observation,L"dx",dx);Put(observation,L"dy",dy);Put(observation,L"left",ink.left-bounds.left);Put(observation,L"right",bounds.right-ink.right);Put(observation,L"top",ink.top-bounds.top);Put(observation,L"bottom",bounds.bottom-ink.bottom);observations.Append(observation);
    }
    for(bool dark:{false,true})for(float dpi:{96.f,192.f}){
        tile.dpi=dpi;tile.rows[0].label=L"WorkBuddy";Put(value,L"folderKind",std::wstring(L"app"));value.Insert(L"folder",JsonValue::CreateBooleanValue(false));
        auto bounds=D2D1::RectF(20,20,120,102);tile.rows[0].rect=bounds;
        for(int state=0;state<3;++state){tile.rows[0].active=state==2;tile.hover=state==1?0:-1;tile.focus=-1;
            AppearancePng(app.graphics,output+L"/tile-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(state)+L".png",140,122,dpi,[&](auto c){
                c->Clear(D2D1::ColorF(dark?0x303943:0xc6e6fc));NativePaint p(c,app.graphics,dark);tile.PaintAppsTile(p,0,bounds,true);
            });
            // Whole-tile interaction belongs to the material, never the
            // caption's new baseline. Host coordinates include its inset.
            expect(tile.Hit(70+tile.contentX,61+tile.contentY)==0);
            expect(tile.Hit(24+tile.contentX,61+tile.contentY)==0);
            expect(tile.Hit(116+tile.contentX,61+tile.contentY)==0);
            expect(tile.Hit(70+tile.contentX,106+tile.contentY)!=0);
        }
    }
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(failures==0));Put(report,L"checks",checks);Put(report,L"failures",failures);Put(report,L"scenes",scenes);report.Insert(L"observations",observations);
    std::ofstream file{std::filesystem::path(output)/L"tile-spacing.json"};file<<to_string(report.Stringify());return failures==0;
}
}
