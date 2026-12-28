#pragma once
#include "native-file-selection-paint.h"
// Reference HTML uses a uniform glass film, not a moving top highlight.
// Retain vector backgrounds BELOW the unscaled file glyph/text raster. No
// backdrop sampling, per-file bitmap or CPU animation loop is needed.
namespace NativeFileSelection {
inline constexpr UINT CleanupTimer=112;
inline constexpr int PressMs=250;
inline Windows::UI::Color Color(D2D1_COLOR_F c){return {static_cast<BYTE>(std::round(c.a*255)),static_cast<BYTE>(std::round(c.r*255)),static_cast<BYTE>(std::round(c.g*255)),static_cast<BYTE>(std::round(c.b*255))};}
inline void Opacity(Compositor const &c,ContainerVisual const &v,float value){auto a=c.CreateScalarKeyFrameAnimation();a.InsertExpressionKeyFrame(0,L"this.StartingValue");a.InsertKeyFrame(1,value,c.CreateCubicBezierEasingFunction({.2f,.8f},{.2f,1}));a.Duration(std::chrono::milliseconds(FadeMs));v.StartAnimation(L"Opacity",a);}
struct Visual {
    ContainerVisual root{nullptr};ShapeVisual shape{nullptr};NativeCornerGeometry::Shape body{nullptr},band{nullptr},fringe{nullptr};
    bool active=false,down=false;ULONGLONG retiring=0;
    void Release(){if(root&&root.Parent())root.Parent().Children().Remove(root);root=nullptr;shape=nullptr;body=nullptr;band=nullptr;fringe=nullptr;active=false;retiring=0;}
    void Sync(Compositor const &c,ContainerVisual const &parent,D2D1_RECT_F r,float radius,float scale,bool motion,bool pressed){
        bool fresh=!root;if(fresh){root=c.CreateContainerVisual();shape=c.CreateShapeVisual();body=NativeCornerGeometry::Shape{c};band=NativeCornerGeometry::Shape{c};fringe=NativeCornerGeometry::Shape{c};
            auto fill=c.CreateSpriteShape(body);fill.FillBrush(c.CreateColorBrush(Color(Film(true))));shape.Shapes().Append(fill);
            auto rim=c.CreateSpriteShape(fringe);rim.StrokeBrush(c.CreateColorBrush(Color(NativeContour::Colors(NativeContour::Kind::DesktopFile).rim)));shape.Shapes().Append(rim);
            auto edge=c.CreateSpriteShape(band);edge.StrokeBrush(c.CreateColorBrush(Color(NativeContour::Band(NativeContour::Kind::DesktopFile))));shape.Shapes().Append(edge);root.Children().InsertAtTop(shape);parent.Children().InsertAtTop(root);root.Opacity(motion?0.f:1.f);}
        float w=(r.right-r.left)*scale,h=(r.bottom-r.top)*scale,corner=radius*scale;
        root.Offset({r.left*scale,r.top*scale,0});root.Size({w,h});root.CenterPoint({w/2,h/2,0});shape.Size({w,h});body.Size({w,h});body.CornerRadius({corner,corner});
        band.Offset({.5f*scale,.5f*scale});band.Size({std::max(0.f,w-scale),std::max(0.f,h-scale)});band.CornerRadius({std::max(0.f,corner-.5f*scale),std::max(0.f,corner-.5f*scale)});
        fringe.Offset({-.25f*scale,-.25f*scale});fringe.Size({w+.5f*scale,h+.5f*scale});fringe.CornerRadius({corner+.25f*scale,corner+.25f*scale});
        shape.Shapes().GetAt(1).as<CompositionSpriteShape>().StrokeThickness(.5f*scale);shape.Shapes().GetAt(2).as<CompositionSpriteShape>().StrokeThickness(scale);
        if(!motion){root.StopAnimation(L"Opacity");root.Opacity(1);}else if(fresh||!active)Opacity(c,root,1);
        if(fresh||down!=pressed){float s=pressed?.987f:1.f;if(motion)NativeInteractionMotion::Vector(c,root,L"Scale",{s,s,1},PressMs);else{root.StopAnimation(L"Scale");root.Scale({s,s,1});}}
        else if(!motion){root.StopAnimation(L"Scale");root.Scale({pressed?.987f:1.f,pressed?.987f:1.f,1});}
        active=true;down=pressed;retiring=0;
    }
    void Hide(Compositor const &c,bool motion){if(!active)return;active=false;if(motion){Opacity(c,root,0);retiring=GetTickCount64()+FadeMs+16;}else Release();}
};
}
struct NativeFileSelectionScene {
    ContainerVisual layer{nullptr};NativeMorphFrame folderFrame;bool folder=false;std::map<std::wstring,NativeFileSelection::Visual> items;
    float2 frameSize{};D2D1_COLOR_F frameTint{};float frameDpi=0;bool frameGlass=false;
    void Release(){for(auto &[_,v]:items)v.Release();items.clear();folderFrame.Release();if(layer&&layer.Parent())layer.Parent().Children().Remove(layer);layer=nullptr;}
    ~NativeFileSelectionScene(){Release();}
};
inline bool Window::RetainedFileSelection()const{return app.model.desktopRuntime&&root&&pageLayer&&desktop&&!GridEditing()&&!sessionPaused&&(!hwnd||(!IsIconic(hwnd)&&(!everShown||IsWindowVisible(hwnd))));}
inline void Window::ClearFileSelectionScene(){
    if(hwnd)KillTimer(hwnd,NativeFileSelection::CleanupTimer);
    if(fileSelection&&fileSelection->layer&&interactionHover){
        auto host=interactionHover->Host();
        if(host&&host.Parent()==fileSelection->layer){interactionHover->Release(root);interactionHover.reset();}
    }
    if(fileSelection)fileSelection->Release();fileSelection.reset();filePointerKnown=false;
}
inline void Window::SyncFileSelectionScene(){
    if(!RetainedFileSelection()){ClearFileSelectionScene();return;}
    if(folderMorph){if(fileSelection&&fileSelection->folderFrame.root)fileSelection->folderFrame.root.IsVisible(false);return;}
    bool folder=!folderId.empty();auto parent=folder?folderMotion:pageLayer;auto sibling=folder?panel:desktop;if(!parent||!sibling)return;
    if(fileSelection&&(fileSelection->folder!=folder||fileSelection->layer.Parent()!=parent))ClearFileSelectionScene();
    if(!fileSelection){fileSelection=std::make_shared<NativeFileSelectionScene>();fileSelection->folder=folder;fileSelection->layer=app.graphics.compositor.CreateContainerVisual();parent.Children().InsertBelow(fileSelection->layer,sibling);}
    auto &scene=*fileSelection;auto &c=app.graphics.compositor;float scale=dpi/96;bool motion=NativeMotion(app.model)&&!folderAvoidance;
    scene.layer.Size(folder?panel.Size():root.Size());auto clip=c.CreateInsetClip();
    if(folder){clip.LeftInset((contentRect.left-panelRect.left)*scale);clip.TopInset((contentRect.top-panelRect.top)*scale);clip.RightInset((panelRect.right-contentRect.right)*scale);clip.BottomInset((panelRect.bottom-contentRect.bottom)*scale);
        float2 size=panel.Size();auto tint=Preview70Theme{.dark=Preview70Theme::systemDark,.translucency=app.graphics.translucency}.Material(NativeMaterial::Panel,folderBackdrop||materialPreview);
        if(!scene.folderFrame.root||scene.frameSize!=size||scene.frameDpi!=dpi||memcmp(&scene.frameTint,&tint,sizeof(tint))){scene.folderFrame.Release();scene.folderFrame.Create(app.graphics,parent,size,size,FolderOpenRadius()*scale,tint,Preview70Theme::systemDark,nullptr,scale);parent.Children().Remove(scene.folderFrame.root);parent.Children().InsertBelow(scene.folderFrame.root,scene.layer);scene.frameSize=size;scene.frameDpi=dpi;scene.frameTint=tint;panelStamp.valid=false;}
        scene.folderFrame.root.IsVisible(true);
    }
    scene.layer.Clip(clip);std::set<std::wstring> wanted;
    auto hidden=[&](std::wstring const &key){return DragSourceHidden(key)||(!folder&&DropMotionOwns(key));};
    for(auto const &tile:Tiles()){
        if(folderAvoidance||tile.card||!tile.folder.empty()||
           (!selected.contains(tile.key)&&focusKey!=tile.key)||!IsOnscreen(tile.key))continue;
        if(wanted.size()>=512)break;auto r=Bounds(tile.key);float unit=folder?1.f:RootUnit();if(folder){r.left-=panelRect.left;r.right-=panelRect.left;r.top-=panelRect.top;r.bottom-=panelRect.top;}
        auto &v=scene.items[tile.key];v.Sync(c,scene.layer,r,NativeFileSelection::Radius*unit,scale,motion,pressed&&pressedKey==tile.key);
        v.root.IsVisible(!hidden(tile.key));wanted.insert(tile.key);
    }
    auto now=GetTickCount64();bool pending=false;
    for(auto at=scene.items.begin();at!=scene.items.end();){
        auto &v=at->second;
        if(!wanted.contains(at->first)){
            if(hidden(at->first))v.Release();else v.Hide(c,motion);
        }
        if(!v.root||v.retiring&&(!motion||v.retiring<=now)){v.Release();at=scene.items.erase(at);}
        else{pending|=v.retiring!=0;++at;}
    }
    // Very dense layouts retain static selected paint beyond the active-vector
    // budget; rapid scrolling may retire old films early instead of growing an
    // unbounded composition graph.
    while(scene.items.size()>1024){auto at=std::find_if(scene.items.begin(),scene.items.end(),[](auto const &entry){return !entry.second.active;});if(at==scene.items.end())break;at->second.Release();scene.items.erase(at);}
    if(hwnd){KillTimer(hwnd,NativeFileSelection::CleanupTimer);if(pending&&!SetTimer(hwnd,NativeFileSelection::CleanupTimer,NativeFileSelection::FadeMs+16,nullptr)){for(auto at=scene.items.begin();at!=scene.items.end();)if(at->second.retiring){at->second.Release();at=scene.items.erase(at);}else ++at;}}
}
