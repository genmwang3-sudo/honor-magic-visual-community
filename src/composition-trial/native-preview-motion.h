#pragma once
namespace NativePreviewMotion {
constexpr float Gap=8,CardHeight=191,TitleHeight=32,CardRadius=10;
constexpr size_t LiveThumbnailLimit=6;
constexpr int ResizeMs=180, MediaWidth=224, MediaHeight=176;
using ResizeClock=std::chrono::steady_clock;
inline constexpr auto ResizeDuration=std::chrono::milliseconds(ResizeMs);

// Run only during a thumbnail reflow. The compositor paces destination updates;
// a slow UI thread gets the latest frame instead of a queue of stale ones.
struct ResizeFrames {
    using Wait=DWORD (WINAPI *)(UINT,HANDLE const *,DWORD);
    HWND target=nullptr;
    UINT message=0;
    UINT_PTR generation=0;
    ResizeClock::time_point end;
    std::atomic_bool stopped=false,queued=false;
    inline static std::atomic<UINT_PTR> nextGeneration=0;
    static Wait CompositorWait(){
        static const auto wait=[]{
            auto module=LoadLibraryExW(L"dcomp.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            return module?reinterpret_cast<Wait>(GetProcAddress(module,"DCompositionWaitForCompositorClock")):nullptr;
        }();
        return wait;
    }
    static void CALLBACK Work(PTP_CALLBACK_INSTANCE,void *context){
        std::unique_ptr<std::shared_ptr<ResizeFrames>> owner(static_cast<std::shared_ptr<ResizeFrames>*>(context));
        auto clock=*owner;
        auto wait=CompositorWait();
        while(!clock->stopped){
            auto result=wait(0,nullptr,48);
            if(clock->stopped)return;
            if(result!=0||ResizeClock::now()>=clock->end){
                PostMessageW(clock->target,clock->message,clock->generation,1);
                return;
            }
            if(!clock->queued.exchange(true)&&!PostMessageW(clock->target,clock->message,clock->generation,0))return;
        }
    }
    static std::shared_ptr<ResizeFrames> Start(HWND window,UINT msg,ResizeClock::time_point end){
        if(!CompositorWait())return {};
        auto clock=std::make_shared<ResizeFrames>();
        clock->target=window;
        clock->message=msg;
        clock->end=end;
        clock->generation=++nextGeneration;
        auto context=std::make_unique<std::shared_ptr<ResizeFrames>>(clock);
        if(!TrySubmitThreadpoolCallback(Work,context.get(),nullptr))return {};
        context.release();
        return clock;
    }
};
constexpr size_t SurfaceBudget=8*1024*1024;

inline SIZE WindowSize(HWND window)
{
    RECT bounds{};
    if(IsIconic(window)){
        WINDOWPLACEMENT place{sizeof(place)};
        if(GetWindowPlacement(window,&place))bounds=place.rcNormalPosition;
    }else if(FAILED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&bounds,sizeof(bounds)))&&
             !GetWindowRect(window,&bounds))return {};
    return {std::max(0L,bounds.right-bounds.left),std::max(0L,bounds.bottom-bounds.top)};
}

inline RECT CardPixels(D2D1_RECT_F box,float scale,float2 origin={})
{
    return {std::lround(origin.x+box.left*scale),std::lround(origin.y+box.top*scale),
        std::lround(origin.x+box.right*scale),std::lround(origin.y+box.bottom*scale)};
}

inline D2D1_RECT_F ImageBounds(D2D1_RECT_F card)
{
    card.bottom-=std::min(TitleHeight,std::max(0.f,card.bottom-card.top-1.f));
    return card;
}

inline D2D1_RECT_F CloseBounds(D2D1_RECT_F card)
{
    auto image=ImageBounds(card);
    float side=std::min(28.f,card.bottom-image.bottom);
    float top=(image.bottom+card.bottom-side)/2;
    return {card.right-side-2,top,card.right-2,top+side};
}

struct Card {
    D2D1_RECT_F rect{};
    SIZE window{};
    int line=0;
};

struct Layout {
    RECT bounds{};
    std::vector<Card> cards;
    float contentHeight=0;

    size_t VerticalNeighbor(size_t current,int direction)const{
        auto from=cards[current].rect;
        int line=cards[current].line+direction;
        size_t best=current;float distance=FLT_MAX;
        for(size_t i=0;i<cards.size();++i){
            auto r=cards[i].rect;
            if(cards[i].line!=line)continue;
            float next=std::abs((r.left+r.right)-(from.left+from.right));
            if(next<distance){distance=next;best=i;}
        }
        return best;
    }
};

inline Layout Place(RECT work,POINT anchor,std::wstring const &alignX,std::wstring const &alignY,
                    float scale,std::span<const SIZE> windows,bool media=false)
{
    int maxWidth=std::max(1,static_cast<int>(work.right-work.left-std::ceil(20*scale)));
    int maxHeight=std::max(1,static_cast<int>(work.bottom-work.top-std::ceil(20*scale)));
    Layout layout;
    float desiredWidth=MediaWidth,desiredHeight=MediaHeight;
    if(!media){
        // Keep a full row inside the raster budget. When a wide window hits
        // the width cap, shrink its image area with it to avoid a tall empty card.
        float height=std::clamp(maxHeight/scale-2*Gap,1.f,CardHeight);
        auto oneRow=std::max(1,static_cast<int>(std::ceil((height+2*Gap)*scale)));
        maxWidth=std::min(maxWidth,std::max(1,static_cast<int>(SurfaceBudget/4/oneRow)));
        float available=std::max(1.f,maxWidth/scale-2*Gap);
        float imageHeight=ImageBounds({0,0,0,height}).bottom,titleHeight=height-imageHeight;
        struct Line {size_t first=0;int count=0;float width=0,height=0;};
        std::vector<Line> lines(1);
        float widest=0;
        for(auto size:windows){
            float aspect=size.cx>0&&size.cy>0?size.cx/static_cast<float>(size.cy):16.f/9;
            float width=std::clamp(imageHeight*aspect,std::min(76.f,available),available);
            float cardHeight=std::min(imageHeight,std::max(1.f,width/aspect))+titleHeight;
            if(lines.back().count==4||(lines.back().count&&lines.back().width+Gap+width>available+.01f))
                lines.push_back({layout.cards.size()});
            auto &line=lines.back();
            float x=line.count?line.width+Gap:0.f;
            layout.cards.push_back({{x,0,x+width,cardHeight},size,static_cast<int>(lines.size()-1)});
            line.width=x+width;line.height=std::max(line.height,cardHeight);
            ++line.count;widest=std::max(widest,line.width);
        }
        float y=Gap;
        for(auto const &line:lines){
            float inset=Gap+(widest-line.width)/2;
            for(size_t i=line.first;i<line.first+line.count;++i){
                auto &rect=layout.cards[i].rect;rect.left+=inset;rect.right+=inset;
                rect.top=y+line.height-rect.bottom;
                rect.bottom=y+line.height;
            }
            y+=line.height+Gap;
        }
        desiredWidth=widest+2*Gap;
        desiredHeight=layout.contentHeight=y;
    }
    int width=std::min(maxWidth,static_cast<int>(std::ceil(desiredWidth*scale)));
    int height=std::min(maxHeight,static_cast<int>(std::ceil(desiredHeight*scale)));
    height=std::min(height,std::max(1,static_cast<int>(SurfaceBudget/4/width)));
    // Window thumbnails already reserve Gap inside their viewport. The
    // artwork touches its host edge, so give it that same clearance here.
    int outerGap=media?static_cast<int>(std::lround(Gap*scale)):0;
    auto offset=[outerGap](std::wstring const &align,int length){
        return align==L"Center"?length/2:align==L"End"?length+outerGap:-outerGap;
    };
    LONG x=std::clamp(anchor.x-offset(alignX,width),work.left,std::max(work.left,work.right-width));
    LONG y=std::clamp(anchor.y-offset(alignY,height),work.top,std::max(work.top,work.bottom-height));
    layout.bounds={x,y,x+width,y+height};
    return layout;
}
struct Options{int duration=150;float scale=.88f,shift=8;};
inline Options Read(JsonObject const &dock){Options o;auto value=dock.TryLookup(L"previewMotion");if(!value||value.ValueType()!=JsonValueType::Object)return o;auto v=value.GetObject();o.duration=static_cast<int>(std::clamp(Num(v,L"duration",150),80.,600.));o.scale=static_cast<float>(std::clamp(Num(v,L"scale",.88),.6,1.));o.shift=static_cast<float>(std::clamp(Num(v,L"shift",8),0.,24.));return o;}
inline float3 Shift(std::wstring const &side,float amount){if(side==L"Left")return {-amount,0,0};if(side==L"Right")return {amount,0,0};return {0,side==L"Top"?-amount:amount,0};}
// Convex envelope of the complete icon and the facing outer corners of the
// complete preview group. Extend to the icon's far edge, so diagonal travel
// over neighbouring Dock slots remains safe. All coordinates are physical;
// the invisible corridor never creates a window or intercepts input.
inline bool Bridge(POINT point,RECT icon,RECT panel,std::wstring const &side){
    std::array<POINT,4> q;
    if(side==L"Top"){if(icon.bottom>panel.top)return false;q={POINT{icon.left,icon.top},POINT{icon.right,icon.top},POINT{panel.right,panel.top},POINT{panel.left,panel.top}};}
    else if(side==L"Left"){if(icon.right>panel.left)return false;q={POINT{icon.left,icon.top},POINT{panel.left,panel.top},POINT{panel.left,panel.bottom},POINT{icon.left,icon.bottom}};}
    else if(side==L"Right"){if(panel.right>icon.left)return false;q={POINT{panel.right,panel.top},POINT{icon.right,icon.top},POINT{icon.right,icon.bottom},POINT{panel.right,panel.bottom}};}
    else{if(panel.bottom>icon.top)return false;q={POINT{panel.left,panel.bottom},POINT{panel.right,panel.bottom},POINT{icon.right,icon.bottom},POINT{icon.left,icon.bottom}};}
    long long sign=0;for(int i=0;i<4;++i){auto a=q[i],b=q[(i+1)%4];long long cross=(b.x-a.x)*static_cast<long long>(point.y-a.y)-(b.y-a.y)*static_cast<long long>(point.x-a.x);if(cross){long long next=cross>0?1:-1;if(sign&&next!=sign)return false;sign=next;}}return sign!=0;
}
}
