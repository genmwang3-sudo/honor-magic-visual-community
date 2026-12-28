#pragma once
// Snap only the bitmap destination, in physical pixels after the D2D transform.
// Logical hit regions, desktop grids, bar sizes and Composition motion keep
// their existing coordinates. Rotated/skewed drawings keep subpixel sampling.
inline D2D1_RECT_F NativeRasterIconBounds(ID2D1DeviceContext *context,D2D1_RECT_F rect){
    D2D1_MATRIX_3X2_F m;context->GetTransform(&m);float dx=96,dy=96;context->GetDpi(&dx,&dy);
    if(m._12!=0||m._21!=0||m._11<=0||m._22<=0||dx<=0||dy<=0)return rect;
    auto snap=[](float value,float scale,float offset,float dpi){return (std::round((value*scale+offset)*dpi/96)*96/dpi-offset)/scale;};
    auto aligned=D2D1::RectF(snap(rect.left,m._11,m._31,dx),snap(rect.top,m._22,m._32,dy),snap(rect.right,m._11,m._31,dx),snap(rect.bottom,m._22,m._32,dy));
    return aligned.right>aligned.left&&aligned.bottom>aligned.top?aligned:rect;
}
inline void NativeRasterIcon(ID2D1DeviceContext *context,ID2D1Bitmap *bitmap,D2D1_RECT_F rect,float opacity=1){
    context->DrawBitmap(bitmap,NativeRasterIconBounds(context,rect),opacity,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
}
inline D2D1_RECT_F NativeIconFit(D2D1_RECT_F rect,float width,float height){
    float scale=std::min((rect.right-rect.left)/width,(rect.bottom-rect.top)/height);
    float cx=(rect.left+rect.right)/2,cy=(rect.top+rect.bottom)/2;
    return {cx-width*scale/2,cy-height*scale/2,cx+width*scale/2,cy+height*scale/2};
}
inline void NativeContainedRasterIcon(ID2D1DeviceContext *context,ID2D1Bitmap *bitmap,D2D1_RECT_F rect,float opacity=1){
    auto size=bitmap->GetSize();
    NativeRasterIcon(context,bitmap,NativeIconFit(rect,size.width,size.height),opacity);
}
