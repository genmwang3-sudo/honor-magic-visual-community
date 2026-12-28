#pragma once
#include "../shared/liquid-glass-availability.h"
// The permission process only receives five bounded presentation values at
// launch. It needs no path, access to the settings file or additional IPC.
struct PermissionGlass {
    int refraction=0,width10=0,blur10=0,highlight=0,tier=0;
    static PermissionGlass Parse(wchar_t const *raw) {
        int fields[5]{};
        for(int i=0;i<5;++i){
            if(!raw||*raw<L'0'||*raw>L'9')return {};
            while(*raw>=L'0'&&*raw<=L'9'){
                fields[i]=fields[i]*10+(*raw++-L'0');
                if(fields[i]>400)return {};
            }
            if(i<4&&*raw++!=L',')return {};
        }
        if(*raw||fields[0]>100||fields[1]<10||fields[3]>100||fields[4]<1||fields[4]>2)return {};
        return {fields[0],fields[1],fields[2],fields[3],fields[4]};
    }
    static PermissionGlass Read(){
        if(!MagicLiquidGlassAvailable)return {};
        wchar_t raw[32]{};
        auto size=GetEnvironmentVariableW(L"MAGIC_COMMUNITY_LIQUID",raw,32);
        return size&&size<32?Parse(raw):PermissionGlass{};
    }
    float Opacity(bool dark) const {
        if(!tier)return (dark?224.f:230.f)/255;
        return (tier==2?.42f:.62f)+(dark?.04f:.08f)+blur10*.0002f;
    }
    // Mirror the WPF rim treatment. DWM retains control of Acrylic blur.
    void Rim(ID2D1RenderTarget *target,ID2D1SolidColorBrush *brush,float w,float h) const {
        float width=std::min(.1f*width10,.32f*std::min(w,h));
        if(width<=0||!brush)return;
        float strength=refraction*.01f,shine=highlight*.01f,soft=blur10/400.f;
        float band=width/8;
        for(int i=0;i<8;++i){
            float t=(i+.5f)/8,d=t*width,r=std::max(0.f,8-d);
            float glint=shine*(1-t)*(.44f-.3f*soft);
            float shade=strength*t*(1-t)*(.54f-.15f*soft);
            brush->SetColor(D2D1::ColorF(0xffffff,glint));
            target->DrawRoundedRectangle(D2D1::RoundedRect({d,d,w-d,h-d},r,r),brush,band);
            brush->SetColor(D2D1::ColorF(0x102030,shade));
            target->DrawRoundedRectangle(D2D1::RoundedRect({d,d,w-d,h-d},r,r),brush,band);
        }
    }
};
