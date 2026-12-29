#pragma once
inline void LoadNativeUserAvatar(App &app,std::wstring const &png){
    if(png==app.userAvatarPng&&app.userAvatar.bitmap)return;
    ++app.userAvatarVersion;app.userAvatar={};app.userAvatarPng.clear();if(png.empty()||png.size()>87384)return;
    try{Preview70Icons decode;decode.Load(app.graphics,L"user-avatar",png,true);if(auto found=decode.values.find(L"user-avatar");found!=decode.values.end()&&found->second.bytes<=128*128*4){app.userAvatar=std::move(found->second);app.userAvatarPng=png;}}catch(...){app.userAvatar={};}
}
inline bool PaintNativeUserAvatar(App &app,NativePaint &p,D2D1_RECT_F rect){
    if(!app.userAvatar.bitmap)return false;
    com_ptr<ID2D1BitmapBrush1> brush;check_hresult(p.c->CreateBitmapBrush(app.userAvatar.bitmap.get(),brush.put()));auto size=app.userAvatar.bitmap->GetSize();
    brush->SetTransform(D2D1::Matrix3x2F::Scale((rect.right-rect.left)/size.width,(rect.bottom-rect.top)/size.height)*D2D1::Matrix3x2F::Translation(rect.left,rect.top));
    p.c->FillEllipse({{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2},(rect.right-rect.left)/2,(rect.bottom-rect.top)/2},brush.get());return true;
}
