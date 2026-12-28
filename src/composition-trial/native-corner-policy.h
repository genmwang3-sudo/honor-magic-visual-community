#pragma once
#include "../shared/native-continuous-corners.h"
#include <cstdint>
// The existing render-policy event owns changes. No observer, timer or frame loop.
namespace NativeCornerPolicy {
inline thread_local double smoothing=NativeContinuousCorners::DefaultSmoothing;
inline thread_local uint64_t generation=1;
inline thread_local bool pathsSupported=true;
inline thread_local unsigned assetDepth=0;
inline bool Asset(){return assetDepth!=0;}
inline double RequestedSmoothing(){return smoothing;}
inline double Smoothing(){return pathsSupported?smoothing:0.;}
inline bool PathsSupported(){return pathsSupported;}
inline bool ConfigureCapability(bool value){if(pathsSupported==value)return false;pathsSupported=value;++generation;return true;}
inline uint64_t Generation(){return generation;}
inline bool Configure(double value){
    value=NativeContinuousCorners::Smoothing(value);
    if(smoothing==value)return false;
    smoothing=value;++generation;return true;
}
// Vector icon internals are assets, not panel outlines. Keep their original
// circles/arcs without mutating the persisted setting or its generation.
struct AssetScope {
    double previous=smoothing;
    AssetScope(){++assetDepth;smoothing=0;}
    ~AssetScope(){smoothing=previous;--assetDepth;}
};
}
