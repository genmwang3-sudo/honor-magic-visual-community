#pragma once
#include <array>
#include <optional>
#include <cmath>
// Shared foreground contrast and hysteresis; no sampling or stored preference.
struct NativeContrastPolicy {
    static double Luminance(BYTE r,BYTE g,BYTE b){
        // Input channels are bytes. Build the exact sRGB transfer curve once,
        // shared by all bars, instead of evaluating pow three times per pixel.
        static const auto linear=[]{
            std::array<double,256> values{};
            for(unsigned i=0;i<values.size();++i){
                double x=i/255.;
                values[i]=x<=.04045?x/12.92:std::pow((x+.055)/1.055,2.4);
            }
            return values;
        }();
        return .2126*linear[r]+.7152*linear[g]+.0722*linear[b];
    }
    static bool SampleToolbar(bool adaptive,bool transparent,bool glass){
        // A fully transparent bar still exposes the desktop without a glass brush.
        return adaptive&&(transparent||glass);
    }
    static bool ToolbarLight(bool adaptive,bool transparent,bool systemDark,std::optional<bool> sampled){
        if(adaptive&&sampled)return *sampled;
        return transparent||systemDark;
    }
    static bool Light(double luminance,std::optional<bool> previous={}){
        // Hysteresis near the equal-contrast boundary suppresses color chatter.
        if(previous&&luminance>.16&&luminance<.20)return *previous;
        return 1.05/(luminance+.05)>=(luminance+.05)/.05;
    }
};
