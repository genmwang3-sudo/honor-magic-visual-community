#pragma once

inline com_ptr<ID2D1Bitmap1> DecodeNativeMediaArtwork(Graphics &graphics,std::wstring_view encoded,
                                                        size_t &size,UINT maxSide=512,double *luminance=nullptr)
{
    size=0;if(luminance)*luminance=-1;
    if(!graphics.wic||!graphics.d2d||encoded.empty()||encoded.size()>349528)return {};
    try{
        DWORD length=0;
        auto flags=CRYPT_STRING_BASE64;
        if(!CryptStringToBinaryW(encoded.data(),static_cast<DWORD>(encoded.size()),flags,nullptr,&length,nullptr,nullptr)||
           !length||length>256*1024)return {};
        std::vector<BYTE> bytes(length);
        if(!CryptStringToBinaryW(encoded.data(),static_cast<DWORD>(encoded.size()),flags,bytes.data(),&length,nullptr,nullptr))return {};
        // WIC only borrows the bytes until the synchronous upload below.
        com_ptr<IWICStream> stream;
        check_hresult(graphics.wic->CreateStream(stream.put()));
        check_hresult(stream->InitializeFromMemory(bytes.data(),length));
        com_ptr<IWICBitmapDecoder> decoder;
        check_hresult(graphics.wic->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnDemand,decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;
        check_hresult(decoder->GetFrame(0,frame.put()));
        UINT w=0,h=0;
        check_hresult(frame->GetSize(&w,&h));
        if(!w||!h||w>2048||h>2048)return {};
        float ratio=std::min(1.f,static_cast<float>(maxSide)/std::max(w,h));
        UINT dw=std::max(1u,static_cast<UINT>(w*ratio)),dh=std::max(1u,static_cast<UINT>(h*ratio));
        com_ptr<IWICBitmapScaler> scaler;
        check_hresult(graphics.wic->CreateBitmapScaler(scaler.put()));
        check_hresult(scaler->Initialize(frame.get(),dw,dh,WICBitmapInterpolationModeFant));
        com_ptr<IWICFormatConverter> converter;
        check_hresult(graphics.wic->CreateFormatConverter(converter.put()));
        check_hresult(converter->Initialize(scaler.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        std::vector<BYTE> pixels;
        if(luminance){
            pixels.resize(static_cast<size_t>(dw)*dh*4);check_hresult(converter->CopyPixels(nullptr,dw*4,static_cast<UINT>(pixels.size()),pixels.data()));
            double sum=0,alpha=0;for(size_t i=0;i<pixels.size();i+=4){sum+=.0722*pixels[i]+.7152*pixels[i+1]+.2126*pixels[i+2];alpha+=pixels[i+3];}
            if(alpha>=dw*static_cast<double>(dh)*128)*luminance=sum/std::max(1.,alpha)*255;
        }
        com_ptr<ID2D1DeviceContext> context;
        check_hresult(graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,context.put()));
        com_ptr<ID2D1Bitmap1> cover;
        auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
        if(pixels.empty())check_hresult(context->CreateBitmapFromWicBitmap(converter.get(),&properties,cover.put()));
        else check_hresult(context->CreateBitmap({dw,dh},pixels.data(),dw*4,properties,cover.put()));
        size=static_cast<size_t>(dw)*dh*4;
        return cover;
    }catch(hresult_error const &){return {};}
}
