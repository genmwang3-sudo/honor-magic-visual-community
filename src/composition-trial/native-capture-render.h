#pragma once
// Existing capture geometry/painter, shared by live previews and no-window checks.
inline D2D1_RECT_F NativeCaptureBounds(D2D1_RECT_F r)
{
    auto inner=NativePanelLayout::Content(r,NativePanelLayout::TextPadding,NativePanelLayout::TextPadding);
    return {std::min(inner.right,inner.left+(inner.right-inner.left)*2/3+NativePanelLayout::NestedGap/2),inner.top,inner.right,inner.bottom};
}

// Split notification headers keep application identity/time/actions independent
// of a right-hand media preview. Legacy/flyout bounds remain unchanged.
inline D2D1_RECT_F NativeNoticePreviewBounds(D2D1_RECT_F r,bool splitHeader,float header=32){
    auto b=NativeCaptureBounds(r);if(!splitHeader)return b;
    b.top=std::min(b.bottom,r.top+header+NativePanelLayout::TextVertical);
    b.bottom=std::min(b.bottom,b.top+std::max(0.f,b.right-b.left)*.75f);return b;
}

inline D2D1_RECT_F NativePopup::CapturePreviewImageBounds(PopupRow const &row)const{
    auto inner=NativeContour::Inset(row.rect,CapturePreviewRadius(row.rect),4).rect;
    auto found=captureImages.values.find(row.id);if(found==captureImages.values.end())return inner;
    auto size=found->second.bitmap->GetSize();return NativeIconFit(inner,size.width,size.height);
}
inline void NativePopup::PaintCapturePreview(NativePaint &p,PopupRow const &row)
{
    auto rect=row.rect;
    float radius=CapturePreviewRadius(rect);
    NativeContour::RoundedLayer frame(app.graphics,p.c,rect,radius);
    p.Fill(rect,p.theme.SectionFilm(),radius);
    auto image=CapturePreviewImageBounds(row);
    float imageRadius=NativeContour::NestedRadius(rect,radius,image);
    bool shown=false;
    {NativeContour::RoundedLayer pixels(app.graphics,p.c,image,imageRadius);shown=captureImages.Draw(p.c,row.id,image);}
    if(!shown||row.active){
        float x=(rect.left+rect.right)/2,y=(rect.top+rect.bottom)/2;
        p.Fill({x-12,y-12,x+12,y+12},shown?D2D1::ColorF(0,0,0,.7f):p.theme.SectionFilm(),12);
        p.Icon(row.active?(shown?L"play":L"video"):L"image",{x-8,y-8,x+8,y+8},
            shown?D2D1::ColorF(D2D1::ColorF::White):p.theme.MaterialMuted());
    }
}
