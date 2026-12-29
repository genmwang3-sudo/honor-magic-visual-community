#pragma once
// Own hidden HWND and generated tiles only. No desktop launch or user input.
inline int CheckFolderViewport(App &app){
    int count=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++count;};
    constexpr float width=560;constexpr int columns=5;
    constexpr float halo=6*NativeGlassMaterial::For(NativeMaterial::Panel,false).blur;
    float cell=(width-40-(columns-1)*15)/columns,step=cell+15;
    HWND hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Magic folder budget fixture",WS_POPUP,-30000,-30000,80,60,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!hwnd)throw_last_error();auto foreground=GetForegroundWindow();
    auto root=app.graphics.compositor.CreateContainerVisual();SpriteVisual glass{nullptr};
    try{
        for(float scale:{1.f,1.5f,2.f}){
            for(int rows=1;rows<=8;rows++){
                float height=84+rows*step-15;
                double bytes=(width+halo)*(height+halo)*scale*scale*4;
                bool bound=SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,width,height},scale,NativeMetrics::FloatingRadius,NativeMaterial::Panel,true);
                if(NativeGlassAvailable()){
                    expect(bound==(bytes<=8*1024*1024),"Folder glass boundary differs from the real backdrop allocation");
                    if(!bound)expect(NativeGlassStates()[hwnd].reason==L"surface-budget","Budget failure masked as another material failure");
                }
            }
            int shown=FolderShownRows(45,columns,std::min(818.f,NativeGlassHeightLimit(width,scale,NativeMaterial::Panel)),step);
            expect(shown==4,"35+ folder viewport does not show four rows at supported DPI");
            float height=84+shown*step-15;expect((width+halo)*(height+halo)*scale*scale*4<=8*1024*1024,"Four-row viewport exceeds 8 MiB");
            std::set<int> reached;
            for(int scroll=0;scroll<=9-shown;scroll++){
                auto range=FolderVisibleRange(45,columns,scroll,shown);
                expect(range.second-range.first<=4*columns,"Scrolled folder paints more than four rows");
                for(int i=range.first;i<range.second;i++)reached.insert(i);
            }
            expect(reached.size()==45,"Scrolling cannot reach every folder item");
        }
        for(int items:{0,1,5,6,10,20,21,35,45,2000}){
            int shown=FolderShownRows(items,columns,818,step);
            expect(shown>=1&&shown<=4&&shown==std::min(4,std::max(1,(items+columns-1)/columns)),"Folder row cap changed compact contents");
        }
        for(int items:{3,12})for(float left:{24.f,464.19354248f,1080.f}){
            int shown=FolderShownRows(items,columns,818,step);
            auto pane=D2D1::RectF(left,200,left+width,200+84+shown*step-15);
            auto content=D2D1::RectF(pane.left+20,pane.top+64,pane.right-20,pane.bottom-20);
            auto visible=FolderVisibleRange(items,columns,0,shown);
            expect(visible==std::make_pair(0,items),"Moving a folder dropped a complete or partial row from painting");
            for(int index=(shown-1)*columns;index<items;index++){
                auto cell=FolderCellBounds(content,columns,0,index);
                expect(FolderHitIndex(content,columns,0,items,(cell.left+cell.right)/2,(cell.top+cell.bottom)/2)==index,
                    "Last painted folder row is missing from hit testing");
            }
        }
        float narrowStep=(520.f-40-3*15)/4+15;
        expect(FolderShownRows(45,4,NativeGlassHeightLimit(520,2,NativeMaterial::Panel),narrowStep)==4,"The four-column panel did not use the rows that fit its new blur budget");
        float narrowHeight=84+4*narrowStep-15;
        if(NativeGlassAvailable())expect(SyncNativeGlass(app.graphics,hwnd,root,glass,{0,0,520,narrowHeight},2,NativeMetrics::FloatingRadius,NativeMaterial::Panel,true),"Narrow four-row panel lost its blur material");
        expect(FolderShownRows(45,columns,84+3*step-15,step)==3,"Smaller budget cannot reduce the viewport to three rows");
        expect(GetForegroundWindow()==foreground,"Hidden folder budget test stole focus");
    }catch(...){ReleaseNativeGlass(root,glass);NativeGlassStates().erase(hwnd);DestroyWindow(hwnd);throw;}
    ReleaseNativeGlass(root,glass);NativeGlassStates().erase(hwnd);DestroyWindow(hwnd);return count;
}
