#pragma once
// Desktop icons keep their existing 128px working set. Bar icons can retain
// more source detail, but every visible key must still fit the same byte cap.
namespace NativeShellIconDensity {
inline UINT Requested(float pixels){return static_cast<UINT>(std::clamp(std::ceil(pixels/16)*16,128.f,256.f));}
inline UINT BudgetEdge(size_t count){return static_cast<UINT>(std::clamp(std::floor(std::sqrt(static_cast<double>(IconLimit)/(std::max<size_t>(1,count)*4))/16)*16,128.,256.));}
inline void Limit(std::map<std::wstring,UINT> &edges){auto cap=BudgetEdge(edges.size());for(auto &[_,edge]:edges)edge=std::min(edge,cap);}
}
