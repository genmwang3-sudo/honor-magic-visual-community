#pragma once
#include <algorithm>
#include <cmath>
#include <climits>
#include <string>
#include <vector>

namespace NativeRenameLayout {
inline constexpr DWORD Style=ES_MULTILINE|ES_AUTOVSCROLL|ES_CENTER;

inline int SelectionEnd(std::wstring const &name,bool file){
    auto dot=name.find_last_of(L'.');
    return file&&dot!=std::wstring::npos&&dot>0?static_cast<int>(dot):-1;
}

// Client pixels throughout. Keep the EDIT in charge of shaping, soft breaks and
// caret indices: resizing the formatting width does not insert CR/LF in the name.
inline RECT Fit(HWND edit,RECT label,RECT work,int textWidth,int line,int padding,
                std::vector<RECT> const &neighbors){
    const int available=work.right-work.left,high=work.bottom-work.top;
    const int cell=std::clamp<int>(label.right-label.left,1,available);
    const int center=label.left+(label.right-label.left)/2;
    const int top=label.top;
    int left=work.left,right=work.right;
    for(auto const &other:neighbors){
        if(other.bottom<=top||other.top>=top+line+2*padding)continue;
        if(other.right<=label.left)left=std::max<int>(left,other.right);
        if(other.left>=label.right)right=std::min<int>(right,other.left);
    }
    // Grow sideways for long names, but prefer wrapping within the free lane
    // over covering a sibling. Only exceed it when vertical space runs out.
    const int desired=std::max(cell,static_cast<int>(std::ceil(std::sqrt(3.0*line*textWidth))));
    int w=std::clamp(std::min({textWidth,desired,std::max(cell,right-left)}),std::min(8*padding,available),available);
    int h=0;
    for(;;){
        RECT current{};GetClientRect(edit,&current);
        const int inner=std::max(1,w-2*padding);
        if(current.right!=inner)
            SetWindowPos(edit,nullptr,0,0,inner,std::max<int>(line,current.bottom),
                SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW);
        const int lines=std::max(1,static_cast<int>(SendMessageW(edit,EM_GETLINECOUNT,0,0)));
        h=std::max<int>(label.bottom-label.top,lines*line+2+2*padding);
        if(h<=high||w==available)break;
        w=std::min(available,w*2);
    }
    h=std::min(h,high);
    RECT best{};long long least=LLONG_MAX;
    // Center below the icon first, then try left/right growth and the space
    // above. At the screen edge always keep the entire host in the work area.
    const int aligned=right-left>=w?std::clamp(center-w/2,left,right-w):center-w/2;
    for(int y:{top,top-h})for(int x:{aligned,int(label.left),int(label.right)-w}){
        x=std::clamp<int>(x,work.left,work.right-w);
        y=std::clamp<int>(y,work.top,work.bottom-h);
        RECT candidate{x,y,x+w,y+h};
        long long overlap=0;
        for(auto const &other:neighbors){
            RECT hit{};
            if(IntersectRect(&hit,&other,&candidate))
                overlap+=static_cast<long long>(hit.right-hit.left)*(hit.bottom-hit.top);
        }
        if(!overlap)return candidate;
        if(overlap<least){least=overlap;best=candidate;}
    }
    return best;
}
}
